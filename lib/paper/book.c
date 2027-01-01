// EPUB books: chapters of HTML, set on pages by Pango. All chapters are set once to know the pages; after that only
// the ones in view are kept.
#include "paper.h"
#include <libxml/HTMLparser.h>
#include <libxml/parser.h>
#include <libxml/uri.h>
#include <pango/pangocairo.h>

#define PAGE_W 420.0
#define PAGE_H 595.0
#define SIDE 44.0
#define TOP 48.0
#define TEXT_W (PAGE_W - 2 * SIDE)
#define TEXT_H (PAGE_H - 2 * TOP)

enum { TEXT, PICTURE, RULE };
typedef struct { guint from, to; char *href; } Link;
typedef struct { guint at; char *id; } Anchor;
typedef struct {
    int kind;
    bool fresh;            // Begins a page.
    GString *text;
    PangoAttrList *looks;
    GArray *links;         // Link
    GArray *anchors;       // Anchor
    char *picture, *alt;
    char *mark;            // What stands before an entry of a list.
    double left, before, after, first;
    double size;           // Times the size of the text.
    int align;
    bool pre;
    PangoLayout *set;
} Block;
typedef struct { guint block; int line; double x, y, w, h; int from, to; } Piece;
typedef struct { GPtrArray *blocks; GArray *pages; } Chapter;   // pages: GArray* of Piece
typedef struct { char *name; int w, h; cairo_surface_t *px; } Picture;
typedef struct { int depth; char *title, *to; } Entry;

static GPtrArray *chapters;      // Names of the files in reading order.
static int *first_page, page_count;
static GHashTable *places;       // "file#id" and "file": page and how far down, as page * 1000 + y.
static GPtrArray *pictures;
static GArray *toc;              // Entry
static Css *css;
static PangoContext *pc;
static double font = 11;
static struct { int at; Chapter *c; } kept[3] = {{-1, NULL}, {-1, NULL}, {-1, NULL}};

// ---- Names and files

static char *resolve(const char *base, const char *to) {
    // `to` as written in the file `base`, without what comes after #.
    char *t = g_uri_unescape_string(to, NULL), *cut = t ? strchr(t, '#') : NULL;
    if (!t) t = g_strdup(to);
    if (cut) *cut = 0; else if ((cut = strchr(t, '#'))) *cut = 0;
    if (!*t) { g_free(t); return g_strdup(base); }
    char *dir = g_path_get_dirname(base), *all = *t == '/' ? g_strdup(t + 1) : strcmp(dir, ".") ? g_strconcat(dir, "/", t, NULL) : g_strdup(t);
    char **w = g_strsplit(all, "/", 100);
    GPtrArray *out = g_ptr_array_new();
    for (char **x = w; *x; x++) { if (!strcmp(*x, "..")) { if (out->len) g_ptr_array_remove_index(out, out->len - 1); } else if (**x && strcmp(*x, ".")) g_ptr_array_add(out, *x); }
    g_ptr_array_add(out, NULL);
    char *r = g_strjoinv("/", (char **)out->pdata);
    g_ptr_array_free(out, TRUE);
    g_strfreev(w); g_free(dir); g_free(all); g_free(t);
    return r;
}

static char *attr(xmlNode *n, const char *name) {
    // Whatever its namespace.
    for (xmlAttr *a = n->properties; a; a = a->next) if (!strcmp((const char *)a->name, name)) { xmlChar *v = xmlNodeListGetString(n->doc, a->children, 1); char *r = g_strdup(v ? (char *)v : ""); xmlFree(v); return r; }
    return NULL;
}

static bool is(xmlNode *n, const char *name) { return n->type == XML_ELEMENT_NODE && !g_ascii_strcasecmp((const char *)n->name, name); }

// The next element called `name` after `from` inside of `top`.
static xmlNode *find(xmlNode *top, xmlNode *from, const char *name) {
    xmlNode *n = from ? from : top;
    while (n) {
        if (n->type == XML_ELEMENT_NODE && n->children) n = n->children;
        else { while (n && n != top && !n->next) n = n->parent; if (!n || n == top) return NULL; n = n->next; }
        if (is(n, name)) return n;
    }
    return NULL;
}

static void quiet(void *c, const char *m, ...) {}

// Names such as &nbsp; are only known to the reader for HTML.
static bool has_names(const char *d, gsize len) {
    for (const char *p = d, *end = d + len; (p = memchr(p, '&', (size_t)(end - p))); ) {
        size_t n = 0;
        p++;
        while (p + n < end && g_ascii_isalnum(p[n])) n++;
        if (n && p + n < end && p[n] == ';' && !(n == 3 && !strncmp(p, "amp", 3)) && !(n == 2 && p[1] == 't') && !(n == 4 && (!strncmp(p, "quot", 4) || !strncmp(p, "apos", 4)))) return true;
    }
    return false;
}

static xmlDoc *parse(const char *name, bool html) {
    GBytes *b = file_in(name, MOST);
    if (!b) return NULL;
    gsize len;
    const char *d = g_bytes_get_data(b, &len);
    xmlDoc *doc = len < (64u << 20) && !(html && has_names(d, len)) ? xmlReadMemory(d, (int)len, NULL, NULL, XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING | XML_PARSE_NOCDATA | (html ? 0 : XML_PARSE_RECOVER)) : NULL;
    if (!doc && html && len < (64u << 20)) doc = htmlReadMemory(d, (int)len, NULL, g_utf8_validate(d, (gssize)len, NULL) ? "UTF-8" : NULL, HTML_PARSE_RECOVER | HTML_PARSE_NOERROR | HTML_PARSE_NOWARNING | HTML_PARSE_NONET | HTML_PARSE_NOIMPLIED);
    g_bytes_unref(b);
    return doc;
}

static void clean(char *t) {
    char *to = t;
    bool gap = true;
    for (char *p = t; *p; p++) { if ((unsigned char)*p <= 32) { if (!gap) *to++ = ' '; gap = true; } else { *to++ = *p; gap = false; } }
    while (to > t && to[-1] == ' ') to--;
    *to = 0;
}

static char *text_of(xmlNode *n) { xmlChar *v = xmlNodeGetContent(n); char *r = g_strdup(v ? (char *)v : ""); xmlFree(v); clean(r); return r; }

// ---- The book

static void add_entry(int depth, xmlNode *title, const char *base, char *href) {
    char *t = title ? text_of(title) : g_strdup("");
    char *file = href ? resolve(base, href) : NULL, *id = href ? strchr(href, '#') : NULL;
    Entry e = {depth, t, file ? g_strconcat(file, id, NULL) : g_strdup("")};
    if (*t && toc->len < 10000) g_array_append_val(toc, e); else { g_free(e.title); g_free(e.to); }
    g_free(file); g_free(href);
}

static void read_nav(xmlNode *list, int depth, const char *base) {
    for (xmlNode *li = list->children; li; li = li->next) {
        if (!is(li, "li")) continue;
        for (xmlNode *n = li->children; n; n = n->next) {
            if (is(n, "a") || is(n, "span")) add_entry(depth, n, base, is(n, "a") ? attr(n, "href") : NULL);
            else if (is(n, "ol") && depth < 12) read_nav(n, depth + 1, base);
        }
    }
}

static void read_ncx(xmlNode *map, int depth, const char *base) {
    for (xmlNode *p = map->children; p; p = p->next) {
        if (!is(p, "navPoint")) continue;
        xmlNode *title = NULL, *c = NULL;
        for (xmlNode *n = p->children; n; n = n->next) { if (is(n, "navLabel")) title = n; else if (is(n, "content")) c = n; }
        add_entry(depth, title, base, c ? attr(c, "src") : NULL);
        if (depth < 12) read_ncx(p, depth + 1, base);
    }
}

int book_open(GString *title, bool *from_right) {
    xmlSetGenericErrorFunc(NULL, quiet);
    chapters = g_ptr_array_new_with_free_func(g_free);
    places = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    pictures = g_ptr_array_new();
    toc = g_array_new(FALSE, FALSE, sizeof(Entry));
    css = css_new();
    xmlDoc *box = parse("META-INF/container.xml", false);
    xmlNode *root = box ? xmlDocGetRootElement(box) : NULL, *rf = root ? find(root, NULL, "rootfile") : NULL;
    char *opf = rf ? attr(rf, "full-path") : NULL;
    if (box) xmlFreeDoc(box);
    if (!opf) return 0;
    xmlDoc *doc = parse(opf, false);
    root = doc ? xmlDocGetRootElement(doc) : NULL;
    xmlNode *spine = root ? find(root, NULL, "spine") : NULL;
    if (!spine) { if (doc) xmlFreeDoc(doc); g_free(opf); return 0; }
    xmlNode *n = find(root, NULL, "title");
    if (n) { char *t = text_of(n); g_string_append(title, t); g_free(t); }
    char *way = attr(spine, "page-progression-direction"), *ncx_id = attr(spine, "toc"), *nav = NULL, *ncx = NULL;
    *from_right = way && !strcmp(way, "rtl");
    GHashTable *items = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    for (n = find(root, NULL, "item"); n; n = find(root, n, "item")) {
        char *id = attr(n, "id"), *href = attr(n, "href"), *type = attr(n, "media-type"), *what = attr(n, "properties");
        char *file = href ? resolve(opf, href) : NULL;
        if (file && what && strstr(what, "nav")) { g_free(nav); nav = g_strdup(file); }
        if (file && ((type && strstr(type, "dtbncx")) || (id && ncx_id && !strcmp(id, ncx_id)))) { g_free(ncx); ncx = g_strdup(file); }
        if (file && type && !strcmp(type, "text/css")) {
            GBytes *b = file_in(file, MOST);
            if (b) { gsize len; const char *d = g_bytes_get_data(b, &len); char *t = g_strndup(d, MIN(len, 4u << 20)); css_add(css, t); g_free(t); g_bytes_unref(b); }
        }
        if (id && file) { g_hash_table_replace(items, id, file); id = file = NULL; }
        g_free(id); g_free(href); g_free(type); g_free(what); g_free(file);
    }
    for (n = find(spine, NULL, "itemref"); n; n = find(spine, n, "itemref")) {
        char *id = attr(n, "idref"), *linear = attr(n, "linear");
        const char *file = id ? g_hash_table_lookup(items, id) : NULL;
        if (file && !(linear && !strcmp(linear, "no")) && chapters->len < 20000) g_ptr_array_add(chapters, g_strdup(file));
        g_free(id); g_free(linear);
    }
    g_hash_table_unref(items);
    xmlFreeDoc(doc);
    if (nav && (doc = parse(nav, true))) {
        root = xmlDocGetRootElement(doc);
        for (n = root ? find(root, NULL, "nav") : NULL; n; n = find(root, n, "nav")) {
            char *type = attr(n, "type");
            xmlNode *list = find(n, NULL, "ol");
            if (list && !toc->len && (!type || !strcmp(type, "toc"))) read_nav(list, 0, nav);
            g_free(type);
        }
        xmlFreeDoc(doc);
    }
    if (!toc->len && ncx && (doc = parse(ncx, false))) {
        root = xmlDocGetRootElement(doc);
        n = root ? find(root, NULL, "navMap") : NULL;
        if (n) read_ncx(n, 0, ncx);
        xmlFreeDoc(doc);
    }
    g_free(way); g_free(ncx_id); g_free(nav); g_free(ncx); g_free(opf);
    pc = pango_font_map_create_context(pango_cairo_font_map_get_default());
    cairo_font_options_t *o = cairo_font_options_create();
    cairo_font_options_set_hint_metrics(o, CAIRO_HINT_METRICS_OFF);
    cairo_font_options_set_hint_style(o, CAIRO_HINT_STYLE_NONE);
    pango_cairo_context_set_font_options(pc, o);
    cairo_font_options_destroy(o);
    // One point is one unit.
    pango_cairo_context_set_resolution(pc, 72);
    return chapters->len > 0;
}

// ---- From HTML to blocks

typedef struct { double size, left; int align; double indent; bool pre, list_ol; int list_at, depth; char *href; const char *base; } Around;
typedef struct { GPtrArray *blocks; Block *now; GArray *pending; bool gap, fresh; double before; } Maker;

static Block *block_new(int kind) {
    Block *b = g_new0(Block, 1);
    b->kind = kind; b->text = g_string_new(""); b->looks = pango_attr_list_new(); b->size = 1;
    b->links = g_array_new(FALSE, FALSE, sizeof(Link)); b->anchors = g_array_new(FALSE, FALSE, sizeof(Anchor));
    return b;
}

static void block_free(gpointer p) {
    Block *b = p;
    for (guint i = 0; i < b->links->len; i++) g_free(g_array_index(b->links, Link, i).href);
    for (guint i = 0; i < b->anchors->len; i++) g_free(g_array_index(b->anchors, Anchor, i).id);
    g_array_free(b->links, TRUE); g_array_free(b->anchors, TRUE);
    g_string_free(b->text, TRUE); pango_attr_list_unref(b->looks);
    if (b->set) g_object_unref(b->set);
    g_free(b->picture); g_free(b->alt); g_free(b->mark); g_free(b);
}

static void finish(Maker *m) {
    Block *b = m->now;
    m->now = NULL;
    m->gap = false;
    if (!b) return;
    if (b->kind == TEXT && !b->pre) while (b->text->len && b->text->str[b->text->len - 1] == ' ') g_string_truncate(b->text, b->text->len - 1);
    g_ptr_array_add(m->blocks, b);
}

static Block *begin(Maker *m, int kind, const Around *a) {
    finish(m);
    Block *b = m->now = block_new(kind);
    b->left = a->left; b->align = a->align; b->size = a->size; b->pre = a->pre; b->first = a->indent;
    b->before = m->before; m->before = 0;
    b->fresh = m->fresh; m->fresh = false;
    g_array_append_vals(b->anchors, m->pending->data, m->pending->len);
    g_array_set_size(m->pending, 0);
    return b;
}

static void put(Maker *m, const Around *a, const char *text) {
    if (!m->now || m->now->kind != TEXT) { const char *p = text; while (!a->pre && *p && (unsigned char)*p <= 32) p++; if (!*p) return; begin(m, TEXT, a); m->gap = true; }
    GString *t = m->now->text;
    if (a->pre) { g_string_append(t, text); return; }
    for (const char *p = text; *p; p++) {
        if (*p == ' ' || *p == '\n' || *p == '\t' || *p == '\r') { if (!m->gap) g_string_append_c(t, ' '); m->gap = true; }
        else { g_string_append_c(t, *p); m->gap = false; }
    }
}

static void look(Maker *m, guint from, PangoAttribute *x) {
    if (!m->now || m->now->text->len <= from) { pango_attribute_destroy(x); return; }
    x->start_index = from; x->end_index = (guint)m->now->text->len;
    pango_attr_list_insert(m->now->looks, x);
}

static bool one_of(const char *tag, const char *all) {
    // `all` is like " p div ".
    char *t = g_strconcat(" ", tag, " ", NULL);
    bool yes = strstr(all, t) != NULL;
    g_free(t);
    return yes;
}

static void walk(Maker *m, xmlNode *n, Around a) {
    if (a.depth++ > 200) return;
    for (; n; n = n->next) {
        if (n->type == XML_TEXT_NODE || n->type == XML_CDATA_SECTION_NODE) { if (n->content) put(m, &a, (const char *)n->content); continue; }
        if (n->type != XML_ELEMENT_NODE) continue;
        char *tag = g_ascii_strdown((const char *)n->name, -1), *classes = attr(n, "class"), *own = attr(n, "style"), *id = attr(n, "id");
        Style s;
        css_look(css, tag, classes, own, &s);
        if (!id && !strcmp(tag, "a")) id = attr(n, "name");
        if (id && *id) { Anchor x = {m->now ? (guint)m->now->text->len : 0, g_strdup(id)}; g_array_append_val(m->now ? m->now->anchors : m->pending, x); }
        bool block = one_of(tag, " p div h1 h2 h3 h4 h5 h6 blockquote ul ol li pre section article header footer aside nav figure figcaption dl dt dd table tr caption center address main hgroup body details summary form ");
        Around in = a;
        if (s.before == 1) { finish(m); m->fresh = true; }
        if (s.hidden == 1 || one_of(tag, " head script style title template iframe object audio video math-alt rt rp ")) { /* not for reading */ }
        else if (!strcmp(tag, "br")) { if (m->now && m->now->kind == TEXT) { g_string_append(m->now->text, "\xe2\x80\xa8"); m->gap = true; } }
        else if (!strcmp(tag, "hr")) { begin(m, RULE, &a); finish(m); }
        else if (!strcmp(tag, "img") || !strcmp(tag, "image")) {
            char *src = attr(n, !strcmp(tag, "img") ? "src" : "href");
            if (src && *src && !strstr(src, "://") && strncmp(src, "data:", 5)) {
                // A small one in the middle of a line gets a line for itself too.
                Around own_line = a;
                own_line.align = 1;
                Block *b = begin(m, PICTURE, &own_line);
                b->picture = resolve(a.base, src);
                b->alt = attr(n, "alt");
                finish(m);
            }
            g_free(src);
        }
        else if (!strcmp(tag, "td") || !strcmp(tag, "th")) {
            if (m->now && m->now->text->len) { g_string_append(m->now->text, "\xe2\x80\x83"); m->gap = true; }
            guint from = m->now ? (guint)m->now->text->len : 0;
            walk(m, n->children, a);
            if (*tag == 't' && tag[1] == 'h') look(m, from, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
        }
        else {
            bool strong = one_of(tag, " b strong h1 h2 h3 h4 h5 h6 dt "), slant = one_of(tag, " i em cite var dfn address ");
            double space = 0;
            if (s.bold >= 0) strong = s.bold;
            if (s.italic >= 0) slant = s.italic;
            if (block) {
                finish(m);
                if (one_of(tag, " p ul ol dl blockquote pre figure table ")) space = 0.6;
                if (tag[0] == 'h' && tag[1] >= '1' && tag[1] <= '6' && !tag[2]) {
                    static const double sizes[] = {1.7, 1.45, 1.25, 1.1, 1.0, 0.9};
                    in.size = a.size * sizes[tag[1] - '1']; space = 1.1; in.indent = 0;
                    if (s.size > 0) in.size = a.size * MAX(s.size, 1);
                } else if (s.size > 0) in.size = a.size * s.size;
                if (s.align >= 0) in.align = s.align;
                if (!strcmp(tag, "center")) in.align = 1;
                // Paragraphs that are set in have no space between them.
                if (s.indent > -900) { in.indent = s.indent; if (!strcmp(tag, "p") && s.indent > 0) space = 0.1; }
                if (!strcmp(tag, "pre") || s.pre == 1) in.pre = true;
                if (one_of(tag, " blockquote dd ")) in.left += 24;
                if (one_of(tag, " ul ol ") && in.left < TEXT_W / 2) { in.left += 20; in.list_ol = *tag == 'o'; char *from = attr(n, "start"); in.list_at = from ? atoi(from) - 1 : 0; g_free(from); in.indent = 0; }
                m->before = MAX(m->before, space * font * in.size);
            }
            guint from = m->now ? (guint)m->now->text->len : 0;
            guint made = m->blocks->len;
            if (!strcmp(tag, "li")) {
                a.list_at++;
                Block *b = begin(m, TEXT, &in);
                b->mark = a.list_ol ? g_strdup_printf("%d.", a.list_at) : g_strdup("•");
                m->gap = true;
            }
            if (!strcmp(tag, "q")) put(m, &a, "“");
            char *href = !strcmp(tag, "a") ? attr(n, "href") : NULL;
            walk(m, n->children, in);
            if (!strcmp(tag, "q")) put(m, &a, "”");
            // What was said here counts for all the blocks that came of it.
            for (guint i = made; i <= m->blocks->len; i++) {
                Block *b = i < m->blocks->len ? m->blocks->pdata[i] : m->now;
                guint to = b ? (guint)b->text->len : 0, at = i == made && !block && b ? MIN(from, to) : 0;
                if (!b || b->kind != TEXT || at >= to) continue;
                PangoAttribute *all[8];
                int c = 0;
                if (strong) all[c++] = pango_attr_weight_new(PANGO_WEIGHT_BOLD);
                if (slant) all[c++] = pango_attr_style_new(PANGO_STYLE_ITALIC);
                if (s.under == 1 || one_of(tag, " u ins ")) all[c++] = pango_attr_underline_new(PANGO_UNDERLINE_SINGLE);
                if (one_of(tag, " s del strike ")) all[c++] = pango_attr_strikethrough_new(TRUE);
                if (one_of(tag, " code tt kbd samp pre ")) all[c++] = pango_attr_family_new("monospace");
                if (one_of(tag, " sup sub ")) { all[c++] = pango_attr_rise_new((int)((*tag == 's' && tag[2] == 'p' ? 0.35 : -0.15) * font * PANGO_SCALE)); all[c++] = pango_attr_scale_new(0.7); }
                else if (!block && s.size > 0) all[c++] = pango_attr_scale_new(s.size);
                else if (one_of(tag, " small ")) all[c++] = pango_attr_scale_new(0.85);
                else if (one_of(tag, " big ")) all[c++] = pango_attr_scale_new(1.2);
                if (href && *href) { all[c++] = pango_attr_foreground_new(0x2000, 0x4000, 0xa000); Link l = {at, to, g_strdup(href)}; g_array_append_val(b->links, l); }
                // Inner things are added first, and the outer ones must not win over them.
                while (c) { all[--c]->start_index = at; all[c]->end_index = to; pango_attr_list_insert_before(b->looks, all[c]); }
            }
            g_free(href);
            if (block) { finish(m); m->before = MAX(m->before, space * font * in.size); }
        }
        g_free(tag); g_free(classes); g_free(own); g_free(id);
    }
}

// ---- Setting

static Picture *picture_of(const char *name) {
    for (guint i = 0; i < pictures->len; i++) if (!strcmp(((Picture *)pictures->pdata[i])->name, name)) return pictures->pdata[i];
    return NULL;
}

void book_picture(const char *name, int w, int h, const uint8_t *px) {
    Picture *p = picture_of(name);
    if (!p) { p = g_new0(Picture, 1); p->name = g_strdup(name); g_ptr_array_add(pictures, p); }
    if (!px) { p->w = w; p->h = h; return; }
    // A few are kept.
    int held = 0;
    for (guint i = 0; i < pictures->len; i++) held += ((Picture *)pictures->pdata[i])->px != NULL;
    for (guint i = 0; held > 12 && i < pictures->len; i++) g_clear_pointer(&((Picture *)pictures->pdata[i])->px, cairo_surface_destroy);
    if (p->px) cairo_surface_destroy(p->px);
    p->px = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    uint8_t *to = cairo_image_surface_get_data(p->px);
    int stride = cairo_image_surface_get_stride(p->px);
    for (int y = 0; to && y < h; y++) for (int x = 0; x < w; x++) {
        const uint8_t *s = px + ((size_t)y * (size_t)w + (size_t)x) * 4;
        uint32_t a = s[3], v = a;
        for (int i = 0; i < 3; i++) v = v << 8 | s[i] * a / 255;
        ((uint32_t *)(void *)(to + (size_t)y * (size_t)stride))[x] = v;
    }
    cairo_surface_mark_dirty(p->px);
}

static PangoLayout *set(const Block *b, double width) {
    PangoLayout *l = pango_layout_new(pc);
    PangoFontDescription *d = pango_font_description_from_string(b->pre ? "monospace" : "serif");
    pango_font_description_set_size(d, (int)(font * b->size * (b->pre ? 0.85 : 1) * PANGO_SCALE));
    pango_layout_set_font_description(l, d);
    pango_font_description_free(d);
    pango_layout_set_width(l, (int)(MAX(width, 20) * PANGO_SCALE));
    pango_layout_set_wrap(l, PANGO_WRAP_WORD_CHAR);
    pango_layout_set_line_spacing(l, 1.3f);
    if (!b->mark && !b->pre && b->align != 1) pango_layout_set_indent(l, (int)(b->first * font * b->size * PANGO_SCALE));
    pango_layout_set_alignment(l, b->align == 1 ? PANGO_ALIGN_CENTER : b->align == 2 ? PANGO_ALIGN_RIGHT : PANGO_ALIGN_LEFT);
    pango_layout_set_justify(l, b->align == 3);
    pango_layout_set_text(l, b->text->str, (int)b->text->len);
    pango_layout_set_attributes(l, b->looks);
    return l;
}

static void chapter_free(Chapter *c) {
    for (guint i = 0; i < c->pages->len; i++) g_array_free(g_array_index(c->pages, GArray *, i), TRUE);
    g_array_free(c->pages, TRUE);
    g_ptr_array_free(c->blocks, TRUE);
    g_free(c);
}

static void new_page(Chapter *c) { GArray *p = g_array_new(FALSE, FALSE, sizeof(Piece)); g_array_append_val(c->pages, p); }

static void note(const char *file, const char *id, int page, double y) {
    char *key = id ? g_strconcat(file, "#", id, NULL) : g_strdup(file);
    g_hash_table_replace(places, key, GINT_TO_POINTER(page * 1000 + (int)CLAMP(y, 0, 999) + 1));
}

// Sets a chapter that begins on page `first`. With `notes` it also writes down where its anchors are.
static Chapter *make(int at, int first, bool notes) {
    Chapter *c = g_new0(Chapter, 1);
    const char *file = chapters->pdata[at];
    Maker m = {.blocks = g_ptr_array_new_with_free_func(block_free), .pending = g_array_new(FALSE, FALSE, sizeof(Anchor))};
    xmlDoc *doc = parse(file, true);
    xmlNode *root = doc ? xmlDocGetRootElement(doc) : NULL, *body = root ? (is(root, "body") ? root : find(root, NULL, "body")) : NULL;
    Around a = {.size = 1, .align = 0, .base = file};
    if (body) { Style s; char *k = attr(body, "class"), *o = attr(body, "style"); css_look(css, "body", k, o, &s); if (s.align >= 0) a.align = s.align; g_free(k); g_free(o); walk(&m, body->children, a); }
    finish(&m);
    if (doc) xmlFreeDoc(doc);
    c->blocks = m.blocks;
    c->pages = g_array_new(FALSE, FALSE, sizeof(GArray *));
    new_page(c);
    double y = 0;
    if (notes) note(file, NULL, first, 0);
#define HERE (g_array_index(c->pages, GArray *, c->pages->len - 1))
#define PAGE (first + (int)c->pages->len - 1)
#define NEXT do { new_page(c); y = 0; } while (0)
    for (guint i = 0; i < c->blocks->len; i++) {
        Block *b = c->blocks->pdata[i];
        if (b->fresh && HERE->len) NEXT;
        if (HERE->len) y += b->before;
        if (b->kind == PICTURE) {
            Picture *p = picture_of(b->picture);
            double w = p ? p->w * 0.75 : 0, h = p ? p->h * 0.75 : 0, k = w > 0 ? MIN(1, MIN(TEXT_W / w, TEXT_H / h)) : 0;
            w *= k; h *= k;
            if (h > 0) {
                if (y + h > TEXT_H && HERE->len) NEXT;
                Piece x = {i, -1, SIDE + (TEXT_W - w) / 2, TOP + y, w, h, 0, 0};
                g_array_append_val(HERE, x);
            }
            if (notes) for (guint k2 = 0; k2 < b->anchors->len; k2++) note(file, g_array_index(b->anchors, Anchor, k2).id, PAGE, TOP + y);
            y += h;
            continue;
        }
        if (b->kind == RULE) {
            y += font;
            if (y + font > TEXT_H && HERE->len) NEXT;
            Piece x = {i, -2, SIDE + TEXT_W * 0.3, TOP + y, TEXT_W * 0.4, 0.6, 0, 0};
            g_array_append_val(HERE, x);
            y += font;
            continue;
        }
        if (!b->text->len && !b->mark) { if (notes) for (guint k = 0; k < b->anchors->len; k++) note(file, g_array_index(b->anchors, Anchor, k).id, PAGE, TOP + y); continue; }
        b->set = set(b, TEXT_W - b->left);
        PangoLayoutIter *it = pango_layout_get_iter(b->set);
        int lines = pango_layout_get_line_count(b->set), line = 0;
        // A heading stays with what follows it.
        bool head = b->size > 1.05 && lines <= 3 && i + 1 < c->blocks->len;
        do {
            PangoLayoutLine *l = pango_layout_iter_get_line_readonly(it);
            PangoRectangle r;
            pango_layout_iter_get_line_extents(it, NULL, &r);
            double h = r.height / (double)PANGO_SCALE, need = head && !line ? h * lines + 3 * font * 1.3 : h;
            if (!line && lines > 1 && !head) need = 2 * h;
            if (y + need > TEXT_H && HERE->len) NEXT;
            bool rtl = pango_layout_line_get_resolved_direction(l) == PANGO_DIRECTION_RTL;
            Piece x = {i, line, SIDE + (rtl ? 0 : b->left) + r.x / (double)PANGO_SCALE, TOP + y, r.width / (double)PANGO_SCALE, h, pango_layout_line_get_start_index(l), pango_layout_line_get_start_index(l) + pango_layout_line_get_length(l)};
            g_array_append_val(HERE, x);
            if (notes) for (guint k = 0; k < b->anchors->len; k++) { Anchor *n = &g_array_index(b->anchors, Anchor, k); if ((int)n->at >= x.from && ((int)n->at < x.to || line == lines - 1)) note(file, n->id, PAGE, x.y); }
            y += h;
            line++;
        } while (pango_layout_iter_next_line(it));
        pango_layout_iter_free(it);
        if (notes) g_clear_object(&b->set);
    }
    if (notes) for (guint k = 0; k < m.pending->len; k++) note(file, g_array_index(m.pending, Anchor, k).id, PAGE, TOP + y);
    for (guint k = 0; k < m.pending->len; k++) g_free(g_array_index(m.pending, Anchor, k).id);
    g_array_free(m.pending, TRUE);
    return c;
}

static void forget(void) { for (int i = 0; i < 3; i++) { if (kept[i].c) chapter_free(kept[i].c); kept[i].c = NULL; kept[i].at = -1; } }

void book_layout(double size) {
    font = CLAMP(size, 6, 40);
    forget();
    g_hash_table_remove_all(places);
    g_free(first_page);
    first_page = g_new0(int, chapters->len + 1);
    page_count = 0;
    for (guint i = 0; i < chapters->len; i++) {
        first_page[i] = page_count;
        Chapter *c = make((int)i, page_count, true);
        page_count += (int)c->pages->len;
        chapter_free(c);
    }
    first_page[chapters->len] = page_count;
}

static GArray *page_at(int p, Chapter **of, const char **file) {
    int lo = 0, hi = (int)chapters->len - 1;
    while (lo < hi) { int mid = (lo + hi + 1) / 2; if (first_page[mid] <= p) lo = mid; else hi = mid - 1; }
    int slot = -1;
    for (int i = 0; i < 3; i++) if (kept[i].at == lo) slot = i;
    if (slot < 0) {
        if (kept[2].c) chapter_free(kept[2].c);
        kept[2].at = lo; kept[2].c = make(lo, first_page[lo], false);
        slot = 2;
    }
    // The one that was used last stays longest.
    __typeof__(kept[0]) k = kept[slot];
    for (int i = slot; i > 0; i--) kept[i] = kept[i - 1];
    kept[0] = k;
    *of = k.c;
    if (file) *file = chapters->pdata[lo];
    guint n = (guint)(p - first_page[lo]);
    return n < k.c->pages->len ? g_array_index(k.c->pages, GArray *, n) : g_array_index(k.c->pages, GArray *, 0);
}

static int pages(void) { return page_count; }
static void size_of(int p, double *w, double *h) { *w = PAGE_W; *h = PAGE_H; }

static void draw(int p, cairo_t *c, bool paper) {
    Chapter *of;
    GArray *all = page_at(p, &of, NULL);
    pango_cairo_update_context(c, pc);
    for (guint i = 0; i < all->len; i++) {
        Piece *x = &g_array_index(all, Piece, i);
        Block *b = of->blocks->pdata[x->block];
        if (b->kind == RULE) { cairo_set_source_rgb(c, 0.6, 0.6, 0.6); cairo_rectangle(c, x->x, x->y, x->w, x->h); cairo_fill(c); continue; }
        if (b->kind == PICTURE) {
            Picture *k = picture_of(b->picture);
            cairo_save(c);
            cairo_translate(c, x->x, x->y);
            if (k && k->px) {
                cairo_scale(c, x->w / cairo_image_surface_get_width(k->px), x->h / cairo_image_surface_get_height(k->px));
                cairo_set_source_surface(c, k->px, 0, 0);
                cairo_pattern_set_filter(cairo_get_source(c), CAIRO_FILTER_GOOD);
                cairo_paint(c);
            } else { cairo_set_source_rgb(c, 0.9, 0.9, 0.9); cairo_rectangle(c, 0, 0, x->w, x->h); cairo_fill(c); }
            cairo_restore(c);
            continue;
        }
        PangoLayoutLine *l = b->set ? pango_layout_get_line_readonly(b->set, x->line) : NULL;
        if (!l) continue;
        PangoRectangle r;
        pango_layout_line_get_extents(l, NULL, &r);
        cairo_set_source_rgb(c, 0, 0, 0);
        double base = x->y - r.y / (double)PANGO_SCALE;
        cairo_move_to(c, x->x, base);
        pango_cairo_show_layout_line(c, l);
        if (b->mark && x->line == 0) {
            PangoLayout *k = pango_layout_new(pc);
            PangoFontDescription *d = pango_font_description_from_string("serif");
            pango_font_description_set_size(d, (int)(font * b->size * PANGO_SCALE));
            pango_layout_set_font_description(k, d);
            pango_layout_set_text(k, b->mark, -1);
            int w, h;
            pango_layout_get_size(k, &w, &h);
            bool rtl = pango_layout_line_get_resolved_direction(l) == PANGO_DIRECTION_RTL;
            cairo_move_to(c, rtl ? PAGE_W - SIDE - b->left + 6 : SIDE + b->left - 6 - w / (double)PANGO_SCALE, base - pango_layout_get_baseline(k) / (double)PANGO_SCALE);
            pango_cairo_show_layout(c, k);
            pango_font_description_free(d);
            g_object_unref(k);
        }
    }
}

static void layer(int p, Layer *to) {
    Chapter *of;
    GArray *all = page_at(p, &of, NULL);
    for (guint i = 0; i < all->len; i++) {
        Piece *x = &g_array_index(all, Piece, i);
        Block *b = of->blocks->pdata[x->block];
        if (b->kind != TEXT || !b->set) continue;
        PangoLayoutLine *l = pango_layout_get_line_readonly(b->set, x->line);
        const char *t = b->text->str, *s = t + x->from, *e = t + MIN((gsize)x->to, b->text->len);
        for (const char *c = s; c < e; c = g_utf8_next_char(c)) {
            int a = 0, z = 0;
            pango_layout_line_index_to_x(l, (int)(c - t), FALSE, &a);
            pango_layout_line_index_to_x(l, (int)(c - t), TRUE, &z);
            Box k = {x->x + MIN(a, z) / (double)PANGO_SCALE, x->y, x->x + MAX(a, z) / (double)PANGO_SCALE, x->y + x->h};
            g_string_append_len(to->text, c, g_utf8_next_char(c) - c);
            g_array_append_val(to->boxes, k);
        }
        Box end = {x->x + x->w, x->y, x->x + x->w, x->y + x->h};
        g_string_append_c(to->text, '\n');
        g_array_append_val(to->boxes, end);
    }
}

static int place_of(const char *to, double *y) {
    gpointer v = g_hash_table_lookup(places, to);
    if (!v) { char *file = g_strdup(to), *cut = strchr(file, '#'); if (cut) *cut = 0; v = g_hash_table_lookup(places, file); g_free(file); }
    int n = GPOINTER_TO_INT(v) - 1;
    *y = n >= 0 ? n % 1000 : 0;
    return n >= 0 ? n / 1000 : -1;
}

static void links(int p, GString *to) {
    Chapter *of;
    const char *file;
    GArray *all = page_at(p, &of, &file);
    for (guint i = 0; i < all->len; i++) {
        Piece *x = &g_array_index(all, Piece, i);
        Block *b = of->blocks->pdata[x->block];
        if (b->kind != TEXT || !b->set) continue;
        for (guint k = 0; k < b->links->len; k++) {
            Link *l = &g_array_index(b->links, Link, k);
            int from = MAX((int)l->from, x->from), end = MIN((int)l->to, x->to), n = 0, *ranges = NULL;
            if (from >= end) continue;
            bool out = strstr(l->href, "://") || !strncmp(l->href, "mailto:", 7);
            double y = 0;
            int there = -1;
            if (!out) { char *f = resolve(file, l->href), *id = strchr(l->href, '#'), *key = g_strconcat(f, id, NULL); there = place_of(key, &y); g_free(f); g_free(key); if (there < 0) continue; }
            if (strpbrk(l->href, "\n\x1f")) continue;
            pango_layout_line_get_x_ranges(pango_layout_get_line_readonly(b->set, x->line), from, end, &ranges, &n);
            PangoRectangle r;
            pango_layout_get_line_readonly(b->set, x->line);
            pango_layout_index_to_line_x(b->set, x->from, FALSE, NULL, NULL);
            pango_layout_line_get_extents(pango_layout_get_line_readonly(b->set, x->line), NULL, &r);
            double w = pango_layout_get_width(b->set) / (double)PANGO_SCALE;
            // The ranges count from the edge of the paragraph and not of the line.
            double left = x->x - (b->align == 1 ? (w - x->w) / 2 : b->align == 2 ? w - x->w : 0);
            for (int q = 0; q < n; q++) g_string_append_printf(to, "%d\x1f%d\x1f%d\x1f%d\x1f%d\x1f%d\x1f%s\n", (int)(left + ranges[2 * q] / PANGO_SCALE), (int)x->y, (int)(left + ranges[2 * q + 1] / PANGO_SCALE) + 1, (int)(x->y + x->h), there, (int)y, out ? l->href : "");
            g_free(ranges);
        }
    }
}

static void contents(GString *to) {
    for (guint i = 0; i < toc->len; i++) {
        Entry *e = &g_array_index(toc, Entry, i);
        double y = 0;
        int p = place_of(e->to, &y);
        g_string_append_printf(to, "%d\x1f%d\x1f%d\x1f%s\n", e->depth, p, (int)y, e->title);
    }
}

void book_wants(int p, GString *names) {
    Chapter *of;
    GArray *all = page_at(p, &of, NULL);
    for (guint i = 0; i < all->len; i++) {
        Block *b = of->blocks->pdata[g_array_index(all, Piece, i).block];
        Picture *k = b->kind == PICTURE ? picture_of(b->picture) : NULL;
        if (k && !k->px) g_string_append_printf(names, "%s\n", b->picture);
    }
}

const Kind book_kind = {pages, size_of, draw, layer, links, contents};

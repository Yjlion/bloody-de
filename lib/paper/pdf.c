// PDF files, by Poppler.
#include "paper.h"
#include <poppler.h>

static PopplerDocument *doc;
static PopplerPage *kept;
static int kept_page = -1;

static PopplerPage *page_at(int p) {
    if (p != kept_page) { g_clear_object(&kept); kept = poppler_document_get_page(doc, p); kept_page = p; }
    return kept;
}

int pdf_open(const char *path, const char *password, GString *title) {
    GError *e = NULL;
    GFile *f = g_file_new_for_path(path);
    doc = poppler_document_new_from_gfile(f, *password ? password : NULL, NULL, &e);
    g_object_unref(f);
    if (!doc) { int why = e && g_error_matches(e, POPPLER_ERROR, POPPLER_ERROR_ENCRYPTED) ? -1 : -2; g_clear_error(&e); return why; }
    char *t = poppler_document_get_title(doc);
    if (t) { char *ok = g_utf8_make_valid(t, -1); g_string_append(title, ok); g_free(ok); g_free(t); }
    return poppler_document_get_n_pages(doc) > 0 ? 0 : -2;
}

static int pages(void) { return poppler_document_get_n_pages(doc); }
static void size(int p, double *w, double *h) { PopplerPage *g = page_at(p); *w = 595; *h = 842; if (g) poppler_page_get_size(g, w, h); }
static void draw(int p, cairo_t *c, bool paper) {
    PopplerPage *g = page_at(p);
    if (g && paper) poppler_page_render_for_printing(g, c); else if (g) poppler_page_render(g, c);
}

static void layer(int p, Layer *to) {
    PopplerPage *g = page_at(p);
    PopplerRectangle *all = NULL;
    guint n = 0;
    char *t = g ? poppler_page_get_text(g) : NULL;
    if (t && poppler_page_get_text_layout(g, &all, &n)) {
        g_string_append(to->text, t);
        for (guint i = 0; i < n; i++) { Box b = {all[i].x1, all[i].y1, all[i].x2, all[i].y2}; g_array_append_val(to->boxes, b); }
        // Some versions leave out the box of the last line break.
        glong want = g_utf8_strlen(t, -1);
        while (to->boxes->len && (glong)to->boxes->len < want) { Box b = g_array_index(to->boxes, Box, to->boxes->len - 1); b.l = b.r; g_array_append_val(to->boxes, b); }
        g_free(all);
    }
    g_free(t);
}

// Where a link or an entry of the contents leads: a page, and how far down.
static int place(PopplerAction *a, double *y) {
    *y = 0;
    if (!a || a->type != POPPLER_ACTION_GOTO_DEST || !a->goto_dest.dest) return -1;
    PopplerDest *d = a->goto_dest.dest, *found = NULL;
    if (d->type == POPPLER_DEST_NAMED) { found = poppler_document_find_dest(doc, d->named_dest); d = found; }
    int p = d && d->page_num >= 1 && d->page_num <= pages() ? d->page_num - 1 : -1;
    if (p >= 0 && d->change_top && (d->type == POPPLER_DEST_XYZ || d->type == POPPLER_DEST_FITH || d->type == POPPLER_DEST_FITR)) { double w, h; size(p, &w, &h); *y = CLAMP(h - d->top, 0, h); }
    if (found) poppler_dest_free(found);
    return p;
}

static void links(int p, GString *to) {
    PopplerPage *g = page_at(p);
    if (!g) return;
    double w, h;
    size(p, &w, &h);
    GList *all = poppler_page_get_link_mapping(g);
    for (GList *l = all; l; l = l->next) {
        PopplerLinkMapping *m = l->data;
        const char *uri = m->action->type == POPPLER_ACTION_URI ? m->action->uri.uri : NULL;
        double y = 0;
        int there = uri ? -1 : place(m->action, &y);
        if (!uri && there < 0) continue;
        char *ok = g_utf8_make_valid(uri ? uri : "", -1);
        if (!strpbrk(ok, "\n\x1f")) g_string_append_printf(to, "%d\x1f%d\x1f%d\x1f%d\x1f%d\x1f%d\x1f%s\n", (int)m->area.x1, (int)(h - m->area.y2), (int)m->area.x2, (int)(h - m->area.y1), there, (int)y, ok);
        g_free(ok);
    }
    poppler_page_free_link_mapping(all);
}

static void entries(PopplerIndexIter *it, int depth, int *left, GString *to) {
    do {
        PopplerAction *a = poppler_index_iter_get_action(it);
        if (a) {
            double y;
            int p = place(a, &y);
            char *t = g_utf8_make_valid(a->any.title ? a->any.title : "", -1);
            for (char *c = t; *c; c++) if ((unsigned char)*c < 32) *c = ' ';
            g_string_append_printf(to, "%d\x1f%d\x1f%d\x1f%s\n", depth, p, (int)y, g_strstrip(t));
            g_free(t);
            poppler_action_free(a);
        }
        // A damaged file can have entries inside themselves.
        PopplerIndexIter *in = depth < 12 && *left > 0 ? poppler_index_iter_get_child(it) : NULL;
        if (in) { entries(in, depth + 1, left, to); poppler_index_iter_free(in); }
    } while (--*left > 0 && poppler_index_iter_next(it));
}

static void contents(GString *to) {
    PopplerIndexIter *it = poppler_index_iter_new(doc);
    int left = 10000;
    if (it) { entries(it, 0, &left, to); poppler_index_iter_free(it); }
}

const Kind pdf_kind = {pages, size, draw, layer, links, contents};

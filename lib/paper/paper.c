// What the program calls. It runs in a process of its own, because documents come from anywhere: a damaged one
// ends this process, and not the window.
#include "paper.h"
#include <archive.h>
#include <archive_entry.h>
#include <locale.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <sys/resource.h>
#include <unistd.h>
#include <cairo-pdf.h>

enum { PDF = 0, BOOK = 1, COMIC = 2, LOCKED = -1, BROKEN = -2, PROTECTED = -3, UNKNOWN = -4 };

static const Kind *kind;
static GByteArray *answer;
static char *archive_path;
GPtrArray *names_in;

// ---- Files in an archive

static struct archive *unpack(void) {
    struct archive *a = archive_read_new();
    archive_read_support_filter_all(a);
    archive_read_support_format_zip(a); archive_read_support_format_rar(a); archive_read_support_format_rar5(a);
    archive_read_support_format_7zip(a); archive_read_support_format_tar(a);
    if (archive_read_open_filename(a, archive_path, 65536) != ARCHIVE_OK) { archive_read_free(a); return NULL; }
    return a;
}

static char *name_of(struct archive_entry *e) {
    const char *n = archive_entry_pathname_utf8(e);
    if (!n) n = archive_entry_pathname(e);
    while (n && !strncmp(n, "./", 2)) n += 2;
    return n ? g_utf8_make_valid(n, -1) : NULL;
}

GBytes *file_in(const char *name, size_t most) {
    struct archive *a = archive_path ? unpack() : NULL;
    struct archive_entry *e;
    GByteArray *out = NULL;
    while (a && archive_read_next_header(a, &e) >= ARCHIVE_WARN) {
        char *n = name_of(e);
        bool it = n && !strcmp(n, name);
        g_free(n);
        if (!it) continue;
        out = g_byte_array_new();
        uint8_t *buf = g_malloc(65536);
        la_ssize_t got;
        while (out->len < most && (got = archive_read_data(a, buf, 65536)) > 0) g_byte_array_append(out, buf, (guint)got);
        g_free(buf);
        break;
    }
    if (a) archive_read_free(a);
    return out ? g_byte_array_free_to_bytes(out) : NULL;
}

// 2 before 10, as people count.
static int by_number(gconstpointer pa, gconstpointer pb) {
    const char *a = *(char *const *)pa, *b = *(char *const *)pb;
    while (*a && *b) {
        if (g_ascii_isdigit(*a) && g_ascii_isdigit(*b)) {
            while (*a == '0') a++;
            while (*b == '0') b++;
            size_t na = strspn(a, "0123456789"), nb = strspn(b, "0123456789");
            if (na != nb) return na < nb ? -1 : 1;
            int c = strncmp(a, b, na);
            if (c) return c;
            a += na; b += nb;
            continue;
        }
        int x = g_ascii_tolower(*a), y = g_ascii_tolower(*b);
        if (x != y) return (unsigned char)x < (unsigned char)y ? -1 : 1;
        a++; b++;
    }
    return *a ? 1 : *b ? -1 : strcmp(*(char *const *)pa, *(char *const *)pb);
}

static bool picture_name(const char *n) {
    static const char *ends[] = {".jpg", ".jpeg", ".png", ".webp", ".gif", ".bmp", ".tif", ".tiff", ".svg"};
    char *low = g_ascii_strdown(n, -1);
    bool yes = false;
    for (size_t i = 0; i < G_N_ELEMENTS(ends); i++) yes = yes || g_str_has_suffix(low, ends[i]);
    const char *base = strrchr(low, '/');
    // What a Mac leaves beside the real files.
    yes = yes && !strstr(low, "__macosx") && (base ? base[1] : low[0]) != '.';
    g_free(low);
    return yes;
}

// ---- Comics: each picture is a page, and the program unpacks them itself.

static GPtrArray *sheets;
static double *sheet_sizes;
static cairo_surface_t *sheet;
static int sheet_page = -1;

static int comic_pages(void) { return sheets ? (int)sheets->len : 0; }
static void comic_size(int p, double *w, double *h) { *w = sheet_sizes[2 * p]; *h = sheet_sizes[2 * p + 1]; }
static void comic_draw(int p, cairo_t *c, bool paper) {
    if (sheet_page != p || !sheet) return;
    cairo_scale(c, sheet_sizes[2 * p] / cairo_image_surface_get_width(sheet), sheet_sizes[2 * p + 1] / cairo_image_surface_get_height(sheet));
    cairo_set_source_surface(c, sheet, 0, 0);
    cairo_paint(c);
}
static void comic_layer(int p, Layer *to) {}
static void comic_none(int p, GString *to) {}
static void comic_contents(GString *to) {}
static const Kind comic_kind = {comic_pages, comic_size, comic_draw, comic_layer, comic_none, comic_contents};

// ---- What the program asks for

static void *watch(void *data) {
    // Nobody is there any more: whatever takes so long is for nothing.
    struct pollfd p = {.fd = 0, .events = 0};
    while (poll(&p, 1, -1) < 0 || !(p.revents & (POLLHUP | POLLERR | POLLNVAL))) {}
    _exit(0);
}

static char *word(const uint8_t *b, size_t len) { return g_strndup((const char *)b, len); }

static int open_it(const char *path, const char *password, GString *title, bool *from_right) {
    FILE *f = fopen(path, "rbe");
    if (!f) return BROKEN;
    char head[1024] = {0};
    size_t n = fread(head, 1, sizeof head, f);
    fclose(f);
    if (memmem(head, n, "%PDF-", 5)) { kind = &pdf_kind; return pdf_open(path, password, title); }
    archive_path = g_strdup(path);
    names_in = g_ptr_array_new_with_free_func(g_free);
    sheets = g_ptr_array_new();
    struct archive *a = unpack();
    if (!a) return UNKNOWN;
    struct archive_entry *e;
    bool book = false;
    while (names_in->len < 100000 && archive_read_next_header(a, &e) >= ARCHIVE_WARN) {
        if (archive_entry_filetype(e) != AE_IFREG) continue;
        char *name = name_of(e);
        if (!name) continue;
        if (!strcmp(name, "META-INF/container.xml")) book = true;
        g_ptr_array_add(names_in, name);
        if (picture_name(name)) g_ptr_array_add(sheets, name);
    }
    archive_read_free(a);
    if (book) { kind = &book_kind; return book_open(title, from_right) ? BOOK : BROKEN; }
    if (!sheets->len) return UNKNOWN;
    // What comic readers write beside the pages.
    for (guint i = 0; i < names_in->len; i++) {
        const char *name = names_in->pdata[i], *last = strrchr(name, '/');
        if (g_ascii_strcasecmp(last ? last + 1 : name, "ComicInfo.xml")) continue;
        GBytes *info = file_in(name, 1 << 20);
        size_t len = 0;
        const char *data = info ? g_bytes_get_data(info, &len) : NULL;
        if (data && memmem(data, len, "YesAndRightToLeft", 17)) *from_right = true;
        if (info) g_bytes_unref(info);
        break;
    }
    g_ptr_array_sort(sheets, by_number);
    sheet_sizes = g_new(double, 2 * sheets->len);
    for (guint i = 0; i < sheets->len; i++) { sheet_sizes[2 * i] = 600; sheet_sizes[2 * i + 1] = 900; }
    kind = &comic_kind;
    return COMIC;
}

static void say(const char *data, size_t len) { g_byte_array_append(answer, (const guint8 *)data, (guint)len); }
static void say_u32(uint32_t v) { uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)}; say((char *)b, 4); }

// Answers go to where `take` finds them. Returns their length, or what went wrong as a negative number.
int64_t bloody_paper_open(const uint8_t *path, uint64_t path_len, const uint8_t *password, uint64_t password_len) {
    if (!answer) {
        answer = g_byte_array_new();
        setlocale(LC_ALL, "C.UTF-8");
        struct rlimit most = {(rlim_t)6 << 30, (rlim_t)6 << 30};
        setrlimit(RLIMIT_AS, &most);
        pthread_t t;
        if (!pthread_create(&t, NULL, watch, NULL)) pthread_detach(t);
    }
    g_byte_array_set_size(answer, 0);
    char *p = word(path, path_len), *w = word(password, password_len);
    GString *title = g_string_new("");
    bool from_right = false;
    int what = open_it(p, w, title, &from_right);
    g_free(p); g_free(w);
    for (size_t i = 0; i < title->len; i++) if ((unsigned char)title->str[i] < 32) title->str[i] = ' ';
    g_strstrip(title->str);
    say(from_right ? "1" : "0", 1);
    say(title->str, strlen(title->str));
    g_string_free(title, TRUE);
    return what;
}

enum { PAGES, CONTENTS, LINKS, LAYER, WANTS, SHEETS, NAMES };

int64_t bloody_paper_ask(int32_t what, int32_t page) {
    g_byte_array_set_size(answer, 0);
    if (!kind || ((what == LINKS || what == LAYER || what == WANTS) && (page < 0 || page >= kind->pages()))) return 0;
    GString *out = g_string_new("");
    switch (what) {
    case PAGES: for (int i = 0; i < kind->pages(); i++) { double w = 0, h = 0; kind->size(i, &w, &h); say_u32((uint32_t)(w * 100 + 0.5)); say_u32((uint32_t)(h * 100 + 0.5)); } break;
    case CONTENTS: kind->contents(out); break;
    case LINKS: kind->links(page, out); break;
    case WANTS: if (kind == &book_kind) book_wants(page, out); break;
    case SHEETS: for (guint i = 0; kind == &comic_kind && i < sheets->len; i++) g_string_append_printf(out, "%s\n", (char *)sheets->pdata[i]); break;
    case NAMES: for (guint i = 0; names_in && i < names_in->len; i++) if (picture_name(names_in->pdata[i])) g_string_append_printf(out, "%s\n", (char *)names_in->pdata[i]); break;
    case LAYER: {
        Layer l = {g_string_new(""), g_array_new(FALSE, FALSE, sizeof(Box))};
        kind->layer(page, &l);
        if ((glong)l.boxes->len != g_utf8_strlen(l.text->str, -1)) { g_string_truncate(l.text, 0); g_array_set_size(l.boxes, 0); }
        say_u32((uint32_t)l.text->len);
        say(l.text->str, l.text->len);
        for (guint i = 0; i < l.boxes->len; i++) {
            Box b = g_array_index(l.boxes, Box, i);
            double all[4] = {b.l, b.t, b.r, b.b};
            for (int k = 0; k < 4; k++) say_u32((uint32_t)(int32_t)(CLAMP(all[k], -20000, 20000) * 100));
        }
        g_string_free(l.text, TRUE);
        g_array_free(l.boxes, TRUE);
    } break;
    }
    say(out->str, out->len);
    g_string_free(out, TRUE);
    return answer->len;
}

// At most `most` bytes of a file, or all of it for 0.
int64_t bloody_paper_file(const uint8_t *name, uint64_t len, uint64_t most) {
    char *n = word(name, len);
    GBytes *b = file_in(n, most ? most : MOST);
    g_free(n);
    g_byte_array_set_size(answer, 0);
    if (!b) return -1;
    gsize size;
    const char *d = g_bytes_get_data(b, &size);
    say(d, size);
    g_bytes_unref(b);
    return answer->len;
}

uint64_t bloody_paper_size(void) { return answer->len; }

void bloody_paper_take(uint8_t *to, uint64_t len) { memcpy(to, answer->data, MIN(len, answer->len)); }

void bloody_paper_layout(double font) { if (kind == &book_kind) book_layout(font); }

// The pixels of a picture in a book, or only its size while `len` is 0; for a comic that of page `page`.
void bloody_paper_picture(const uint8_t *name, uint64_t name_len, int32_t page, int32_t w, int32_t h, const uint8_t *px, uint64_t len) {
    if (w < 1 || h < 1 || (len && len < (uint64_t)w * (uint64_t)h * 4)) return;
    if (kind == &book_kind) { char *n = word(name, name_len); book_picture(n, w, h, len ? px : NULL); g_free(n); return; }
    if (kind != &comic_kind || page < 0 || page >= (int)sheets->len) return;
    // As large as a page, whatever the picture's own size.
    if (!len) { double k = 900.0 / MAX(w, h); sheet_sizes[2 * page] = w * k; sheet_sizes[2 * page + 1] = h * k; return; }
    if (sheet) cairo_surface_destroy(sheet);
    sheet = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
    uint8_t *to = cairo_image_surface_get_data(sheet);
    int stride = cairo_image_surface_get_stride(sheet);
    for (int y = 0; to && y < h; y++) for (int x = 0; x < w; x++) {
        const uint8_t *s = px + ((size_t)y * (size_t)w + (size_t)x) * 4;
        uint32_t a = s[3], v = 0;
        for (int i = 0; i < 3; i++) v = v << 8 | ((s[i] * a + 255 * (255 - a)) / 255);
        ((uint32_t *)(void *)(to + (size_t)y * (size_t)stride))[x] = v;
    }
    cairo_surface_mark_dirty(sheet);
    sheet_page = page;
}

// Draws a page as RGBA.
int32_t bloody_paper_draw(int32_t page, int32_t w, int32_t h, uint8_t *out, uint64_t len) {
    if (!kind || page < 0 || page >= kind->pages() || w < 1 || h < 1 || len < (uint64_t)w * (uint64_t)h * 4) return -1;
    double pw = 1, ph = 1;
    kind->size(page, &pw, &ph);
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
    cairo_t *c = cairo_create(s);
    cairo_set_source_rgb(c, 1, 1, 1);
    cairo_paint(c);
    cairo_scale(c, w / MAX(pw, 1), h / MAX(ph, 1));
    kind->draw(page, c, false);
    cairo_destroy(c);
    cairo_surface_flush(s);
    const uint8_t *from = cairo_image_surface_get_data(s);
    int stride = cairo_image_surface_get_stride(s);
    for (int y = 0; from && y < h; y++) {
        const uint32_t *row = (const void *)(from + (size_t)y * (size_t)stride);
        uint8_t *to = out + (size_t)y * (size_t)w * 4;
        for (int x = 0; x < w; x++) { uint32_t v = row[x]; *to++ = (uint8_t)(v >> 16); *to++ = (uint8_t)(v >> 8); *to++ = (uint8_t)v; *to++ = 255; }
    }
    int32_t bad = from ? 0 : -1;
    cairo_surface_destroy(s);
    return bad;
}

// For the printer: a new PDF file, one page at a time. Page -1 begins it, -2 ends it.
int32_t bloody_paper_print(int32_t page, const uint8_t *path, uint64_t len) {
    static cairo_surface_t *s;
    if (page == -1) { char *p = word(path, len); s = cairo_pdf_surface_create(p, 595, 842); g_free(p); return s ? cairo_surface_status(s) != CAIRO_STATUS_SUCCESS : -1; }
    if (!s) return -1;
    if (page == -2) { cairo_surface_finish(s); int bad = cairo_surface_status(s); cairo_surface_destroy(s); s = NULL; return bad; }
    if (!kind || page < 0 || page >= kind->pages()) return -1;
    double w = 595, h = 842;
    kind->size(page, &w, &h);
    cairo_pdf_surface_set_size(s, w, h);
    cairo_t *c = cairo_create(s);
    kind->draw(page, c, true);
    cairo_show_page(c);
    cairo_destroy(c);
    return cairo_surface_status(s);
}

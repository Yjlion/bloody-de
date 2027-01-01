// Web pages for a program that draws its own window. WebKit lives on one thread; the program sends it
// lines of text and gets lines and pictures back, and hears through one descriptor that there are some.
#define _GNU_SOURCE
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include "view.h"
#if __has_include(<wpe/headless/wpe-headless.h>)
#include "platform_new.h"
#else
#include "platform_old.h"
#pragma comment(lib, "WPEBackend-fdo-1.0")
#pragma comment(lib, "wpe-1.0")
#pragma comment(lib, "wayland-server")
#endif
#pragma comment(lib, "WPEWebKit-2.0")
#pragma comment(lib, "soup-3.0")
#pragma comment(lib, "gio-2.0")
#pragma comment(lib, "gobject-2.0")
#pragma comment(lib, "glib-2.0")

typedef struct Page {
    int id;
    Surface s;
    // Guarded by `mu`: the newest picture, RGBA without gaps.
    uint8_t *px;
    size_t cap;
    int w, h;
    bool fresh;
    struct Page *next;
} Page;

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static Page *pages;
static GQueue news = G_QUEUE_INIT;
static int wake = -1;
static WebKitNetworkSession *session;
static WebKitSettings *settings;

static void ring(void) { uint64_t one = 1; if (write(wake, &one, sizeof one) < 0) { /* already ringing */ } }

// Fields are separated by 0x1f, which addresses and titles cannot contain.
static void tell(const char *format, ...) G_GNUC_PRINTF(1, 2);
static void tell(const char *format, ...) {
    va_list a;
    va_start(a, format);
    char *line = g_strdup_vprintf(format, a);
    va_end(a);
    pthread_mutex_lock(&mu);
    g_queue_push_tail(&news, line);
    pthread_mutex_unlock(&mu);
    ring();
}

static void on_drawn(void *data, const uint8_t *px, size_t len, int w, int h, int stride) {
    Page *p = data;
    if (w <= 0 || h <= 0 || stride < w * 4 || (size_t)stride * (size_t)(h - 1) + (size_t)w * 4 > len) return;
    pthread_mutex_lock(&mu);
    size_t need = (size_t)w * (size_t)h * 4;
    if (need > p->cap) { p->px = g_realloc(p->px, need); p->cap = need; }
    for (int y = 0; y < h; y++) {
        const uint32_t *from = (const uint32_t *)(const void *)(px + (size_t)y * (size_t)stride);
        uint32_t *to = (uint32_t *)(void *)(p->px + (size_t)y * (size_t)w * 4);
        for (int x = 0; x < w; x++) { uint32_t c = from[x]; to[x] = 0xff000000u | (c & 0xff00u) | (c >> 16 & 0xffu) | (c & 0xffu) << 16; }
    }
    p->w = w; p->h = h;
    bool first = !p->fresh;
    p->fresh = true;
    pthread_mutex_unlock(&mu);
    if (first) ring();
}

static Page *find(int id) { for (Page *p = pages; p; p = p->next) if (p->id == id) return p; return NULL; }

static void on_load(WebKitWebView *web, WebKitLoadEvent e, Page *p) { tell("load\x1f%d\x1f%d\x1f%s", p->id, (int)e, webkit_web_view_get_uri(web) ? webkit_web_view_get_uri(web) : ""); }
static void on_title(WebKitWebView *web, GParamSpec *spec, Page *p) { tell("title\x1f%d\x1f%s", p->id, webkit_web_view_get_title(web) ? webkit_web_view_get_title(web) : ""); }
static gboolean on_crash(WebKitWebView *web, WebKitWebProcessTerminationReason why, Page *p) { tell("gone\x1f%d\x1f%d", p->id, (int)why); return TRUE; }

static void do_open(int id) {
    Page *p = g_new0(Page, 1);
    p->id = id;
    p->s.drawn = on_drawn;
    p->s.data = p;
    WebKitUserContentManager *content = webkit_user_content_manager_new();
    platform_view(&p->s, session, settings, content, NULL);
    g_object_unref(content);
    g_signal_connect(p->s.web, "load-changed", G_CALLBACK(on_load), p);
    g_signal_connect(p->s.web, "notify::title", G_CALLBACK(on_title), p);
    g_signal_connect(p->s.web, "web-process-terminated", G_CALLBACK(on_crash), p);
    pthread_mutex_lock(&mu);
    p->next = pages;
    pages = p;
    pthread_mutex_unlock(&mu);
}

static void do_close(Page *p) {
    pthread_mutex_lock(&mu);
    for (Page **at = &pages; *at; at = &(*at)->next) if (*at == p) { *at = p->next; break; }
    pthread_mutex_unlock(&mu);
    g_signal_handlers_disconnect_by_data(p->s.web, p);
    g_object_unref(p->s.web);
    platform_free(&p->s);
    g_free(p->px);
    g_free(p);
}

static gboolean on_command(gpointer data) {
    char **a = data;
    guint n = g_strv_length(a);
    int id = n > 1 ? atoi(a[1]) : 0;
    Page *p = find(id);
#define D(i) (n > (i) ? g_ascii_strtod(a[i], NULL) : 0.0)
#define I(i) (n > (i) ? atoi(a[i]) : 0)
    if (!strcmp(a[0], "open")) do_open(id);
    else if (!p) { }
    else if (!strcmp(a[0], "close")) do_close(p);
    else if (!strcmp(a[0], "go") && n > 2) webkit_web_view_load_uri(p->s.web, a[2]);
    else if (!strcmp(a[0], "size")) platform_size(&p->s, I(2), I(3), D(4));
    else if (!strcmp(a[0], "focus")) platform_focus(&p->s, I(2));
    else if (!strcmp(a[0], "shown")) platform_shown(&p->s, I(2));
    else if (!strcmp(a[0], "move")) platform_move(&p->s, D(2), D(3), I(4));
    else if (!strcmp(a[0], "press")) platform_press(&p->s, I(2), I(3), D(4), D(5), I(6), I(7));
    else if (!strcmp(a[0], "wheel")) platform_wheel(&p->s, D(2), D(3), D(4), D(5), I(6), I(7));
    else if (!strcmp(a[0], "key")) platform_key(&p->s, (uint32_t)I(2), (uint32_t)I(3), I(4), I(5));
    g_strfreev(a);
    return G_SOURCE_REMOVE;
}

static void *work(void *data) {
    char *why = NULL;
    if (!platform_start(&why)) { tell("broken\x1f%s", why); g_free(why); return NULL; }
    session = webkit_network_session_new_ephemeral();
    settings = webkit_settings_new();
    tell("ready\x1f%u.%u.%u", webkit_get_major_version(), webkit_get_minor_version(), webkit_get_micro_version());
    g_main_loop_run(g_main_loop_new(NULL, FALSE));
    return NULL;
}

int32_t bloody_web_start(void) {
    if (wake >= 0) return wake;
    wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    pthread_t t;
    if (wake < 0 || pthread_create(&t, NULL, work, NULL)) return -1;
    pthread_detach(t);
    return wake;
}

void bloody_web_send(const uint8_t *text, uint64_t len) {
    char *line = g_strndup((const char *)text, len);
    // Not g_main_context_invoke: before the thread runs its loop, that would call us right here.
    GSource *s = g_idle_source_new();
    g_source_set_priority(s, G_PRIORITY_DEFAULT);
    g_source_set_callback(s, on_command, g_strsplit(line, "\x1f", -1), NULL);
    g_source_attach(s, NULL);
    g_source_unref(s);
    g_free(line);
}

// Copies the next message. 0 if there is none; the size needed, negative, if it does not fit.
int64_t bloody_web_next(uint8_t *out, uint64_t cap) {
    uint64_t n;
    if (read(wake, &n, sizeof n) < 0) { /* nothing new */ }
    pthread_mutex_lock(&mu);
    char *line = g_queue_peek_head(&news);
    int64_t r = 0;
    if (line) {
        size_t len = strlen(line);
        if (len > cap) r = -(int64_t)len;
        else { memcpy(out, line, len); r = (int64_t)len; g_free(g_queue_pop_head(&news)); }
    }
    pthread_mutex_unlock(&mu);
    return r;
}

// Copies the newest picture of a page if it was not fetched before. Without room, only tells its size.
int64_t bloody_web_frame(int32_t id, uint8_t *out, uint64_t cap, int32_t *w, int32_t *h) {
    int64_t r = 0;
    pthread_mutex_lock(&mu);
    Page *p = find(id);
    if (p && p->fresh) {
        size_t need = (size_t)p->w * (size_t)p->h * 4;
        *w = p->w; *h = p->h;
        if (need <= cap) { memcpy(out, p->px, need); p->fresh = false; }
        r = (int64_t)need;
    }
    pthread_mutex_unlock(&mu);
    return r;
}

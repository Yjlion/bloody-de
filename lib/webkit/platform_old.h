// libwpe with its "fdo" backend, before WebKit 2.50: pictures arrive in shared memory.
#include <wayland-server.h>
#include <wpe/fdo.h>
#include <wpe/unstable/fdo-shm.h>

#define PLATFORM_MENUS 0

typedef struct { struct wpe_view_backend_exportable_fdo *out; guint tick; bool due; } Old;

// The program enlarges its window by itself; the page only has to be told that it happened.
static gboolean on_fulled(gpointer view) { wpe_view_backend_dispatch_did_enter_fullscreen(view); return G_SOURCE_REMOVE; }
static gboolean on_unfulled(gpointer view) { wpe_view_backend_dispatch_did_exit_fullscreen(view); return G_SOURCE_REMOVE; }
static bool on_full(void *view, bool full) { g_idle_add(full ? on_fulled : on_unfulled, view); return true; }

static bool platform_start(char **why) {
    if (wpe_loader_init("libWPEBackend-fdo-1.0.so.1") && wpe_fdo_initialize_shm()) return true;
    *why = g_strdup("libWPEBackend-fdo cannot be used");
    return false;
}

static gboolean on_tick(gpointer data) {
    Surface *s = data;
    Old *o = s->own;
    o->tick = 0;
    o->due = false;
    wpe_view_backend_exportable_fdo_dispatch_frame_complete(o->out);
    return G_SOURCE_REMOVE;
}

static void on_shm(void *data, struct wpe_fdo_shm_exported_buffer *b) {
    Surface *s = data;
    Old *o = s->own;
    struct wl_shm_buffer *shm = wpe_fdo_shm_exported_buffer_get_shm_buffer(b);
    int w = wl_shm_buffer_get_width(shm), h = wl_shm_buffer_get_height(shm), stride = wl_shm_buffer_get_stride(shm);
    wl_shm_buffer_begin_access(shm);
    s->drawn(s->data, wl_shm_buffer_get_data(shm), (size_t)stride * (size_t)h, w, h, stride);
    wl_shm_buffer_end_access(shm);
    wpe_view_backend_exportable_fdo_dispatch_release_shm_exported_buffer(o->out, b);
    if (!o->due) { o->due = true; o->tick = g_timeout_add(16, on_tick, s); }
}

static struct wpe_view_backend *wpe_of(Surface *s) { return wpe_view_backend_exportable_fdo_get_view_backend(((Old *)s->own)->out); }

static void platform_view(Surface *s, WebKitNetworkSession *session, WebKitSettings *settings, WebKitUserContentManager *content, WebKitWebView *related) {
    static const struct wpe_view_backend_exportable_fdo_client client = { .export_shm_buffer = on_shm };
    Old *o = g_new0(Old, 1);
    s->own = o;
    o->out = wpe_view_backend_exportable_fdo_create(&client, s, 800, 600);
    WebKitWebViewBackend *backend = webkit_web_view_backend_new(wpe_of(s), NULL, NULL);
    s->web = g_object_new(WEBKIT_TYPE_WEB_VIEW, "backend", backend, "settings", settings, "user-content-manager", content,
        related ? "related-view" : "network-session", related ? (void *)related : (void *)session, NULL);
    wpe_view_backend_set_fullscreen_handler(wpe_of(s), on_full, wpe_of(s));
    wpe_view_backend_add_activity_state(wpe_of(s), wpe_view_activity_state_visible | wpe_view_activity_state_in_window);
}

static void platform_size(Surface *s, int w, int h, double scale) {
    wpe_view_backend_dispatch_set_device_scale_factor(wpe_of(s), (float)scale);
    wpe_view_backend_dispatch_set_size(wpe_of(s), (uint32_t)w, (uint32_t)h);
}
static void platform_focus(Surface *s, bool on) {
    if (on) wpe_view_backend_add_activity_state(wpe_of(s), wpe_view_activity_state_focused);
    else wpe_view_backend_remove_activity_state(wpe_of(s), wpe_view_activity_state_focused);
}
static void platform_shown(Surface *s, bool on) {
    if (on) wpe_view_backend_add_activity_state(wpe_of(s), wpe_view_activity_state_visible);
    else wpe_view_backend_remove_activity_state(wpe_of(s), wpe_view_activity_state_visible);
}

static uint32_t ms(void) { return (uint32_t)(g_get_monotonic_time() / 1000); }

// This interface counts left, right, middle, and not left, middle, right like everybody else.
static uint32_t button_of(int button) { return button == 2 ? 3 : button == 3 ? 2 : (uint32_t)button; }

static uint32_t mods_of(int held) {
    return (held & 1 ? wpe_input_keyboard_modifier_control : 0) | (held & 2 ? wpe_input_keyboard_modifier_shift : 0) | (held & 4 ? wpe_input_keyboard_modifier_alt : 0) | (held & 8 ? wpe_input_keyboard_modifier_meta : 0)
        | (held & 1 << 16 ? wpe_input_pointer_modifier_button1 : 0) | (held & 1 << 17 ? wpe_input_pointer_modifier_button3 : 0) | (held & 1 << 18 ? wpe_input_pointer_modifier_button2 : 0);
}
static void platform_move(Surface *s, double x, double y, int held) {
    int button = held & 1 << 16 ? 1 : held & 1 << 17 ? 2 : held & 1 << 18 ? 3 : 0;
    struct wpe_input_pointer_event e = { wpe_input_pointer_event_type_motion, ms(), (int)x, (int)y, button_of(button), button ? 1 : 0, mods_of(held) };
    wpe_view_backend_dispatch_pointer_event(wpe_of(s), &e);
}
static void platform_press(Surface *s, int button, bool down, double x, double y, int held, int clicks) {
    struct wpe_input_pointer_event e = { wpe_input_pointer_event_type_button, ms(), (int)x, (int)y, button_of(button), down ? 1 : 0, mods_of(held) };
    wpe_view_backend_dispatch_pointer_event(wpe_of(s), &e);
}
static void platform_wheel(Surface *s, double x, double y, double dx, double dy, bool precise, int held) {
    struct wpe_input_axis_2d_event e = { { (enum wpe_input_axis_event_type)(wpe_input_axis_event_type_mask_2d | wpe_input_axis_event_type_motion_smooth), ms(), (int)x, (int)y, 0, 0, mods_of(held) }, dx, dy };
    wpe_view_backend_dispatch_axis_event(wpe_of(s), &e.base);
}
static void platform_key(Surface *s, uint32_t keyval, uint32_t code, bool down, int held) {
    struct wpe_input_keyboard_event e = { ms(), keyval, code, down, mods_of(held) };
    wpe_view_backend_dispatch_keyboard_event(wpe_of(s), &e);
}
static void platform_dark(bool on) { (void)on; }

// The clipboard the pages see. It is only in memory; the program passes texts on in both directions.
static char *given;
static void platform_give(const char *text) {
    struct wpe_pasteboard_string_pair pair = { { NULL, 0 }, { NULL, 0 } };
    wpe_pasteboard_string_initialize(&pair.type, "text/plain;charset=utf-8", 24);
    wpe_pasteboard_string_initialize(&pair.string, text, strlen(text));
    struct wpe_pasteboard_string_map map = { &pair, 1 };
    wpe_pasteboard_write(wpe_pasteboard_get_singleton(), &map);
    wpe_pasteboard_string_free(&pair.type);
    wpe_pasteboard_string_free(&pair.string);
    g_free(given);
    given = g_strdup(text);
}
static char *platform_taken(void) {
    struct wpe_pasteboard_string got = { NULL, 0 };
    wpe_pasteboard_get_string(wpe_pasteboard_get_singleton(), "text/plain;charset=utf-8", &got);
    char *text = got.data ? g_strndup(got.data, got.length) : NULL;
    wpe_pasteboard_string_free(&got);
    if (!text || !g_strcmp0(text, given)) { g_free(text); return NULL; }
    g_free(given);
    given = g_strdup(text);
    return text;
}

static void platform_free(Surface *s) {
    Old *o = s->own;
    if (!o) return;
    if (o->tick) g_source_remove(o->tick);
    wpe_view_backend_exportable_fdo_destroy(o->out);
    g_free(o);
    s->own = NULL;
}

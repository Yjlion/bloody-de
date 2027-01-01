// WPEPlatform, from WebKit 2.50 on: a display that exists in memory only.
#include <wpe/headless/wpe-headless.h>
#include <wpe/wpe-platform.h>

#define PLATFORM_MENUS 1

static WPEDisplay *the_display;

static bool platform_start(char **why) {
    GError *e = NULL;
    the_display = wpe_display_headless_new();
    if (the_display && wpe_display_connect(the_display, &e)) return true;
    *why = g_strdup(e ? e->message : "no display in memory");
    g_clear_error(&e);
    return false;
}

static void on_rendered(WPEView *view, WPEBuffer *buffer, Surface *s) {
    GError *e = NULL;
    GBytes *px = wpe_buffer_import_to_pixels(buffer, &e);  // belongs to the buffer
    if (!px) { g_warning("cannot read a page's picture: %s", e ? e->message : "?"); g_clear_error(&e); return; }
    int w = wpe_buffer_get_width(buffer), h = wpe_buffer_get_height(buffer);
    gsize len = 0;
    const uint8_t *p = g_bytes_get_data(px, &len);
    int stride = WPE_IS_BUFFER_SHM(buffer) ? (int)wpe_buffer_shm_get_stride(WPE_BUFFER_SHM(buffer)) : (h ? (int)(len / (gsize)h) : 0);
    s->drawn(s->data, p, len, w, h, stride);
}

// A display in memory has no window to enlarge; the program does that, and the page only has to be told.
static gboolean on_full(WPEToplevel *top, gboolean full) {
    WPEToplevelState now = wpe_toplevel_get_state(top);
    wpe_toplevel_state_changed(top, full ? now | WPE_TOPLEVEL_STATE_FULLSCREEN : now & ~WPE_TOPLEVEL_STATE_FULLSCREEN);
    return TRUE;
}

static WPEView *wpe_of(Surface *s) { return webkit_web_view_get_wpe_view(s->web); }

static void platform_view(Surface *s, WebKitNetworkSession *session, WebKitSettings *settings, WebKitUserContentManager *content, WebKitWebView *related) {
    s->web = g_object_new(WEBKIT_TYPE_WEB_VIEW, "settings", settings, "user-content-manager", content,
        related ? "related-view" : "network-session", related ? (void *)related : (void *)session, related ? NULL : "display", the_display, NULL);
    WPEToplevel *top = wpe_view_get_toplevel(wpe_of(s));
    if (top) WPE_TOPLEVEL_GET_CLASS(top)->set_fullscreen = on_full;
    g_signal_connect(wpe_of(s), "buffer-rendered", G_CALLBACK(on_rendered), s);
}

static void platform_size(Surface *s, int w, int h, double scale) {
    WPEToplevel *top = wpe_view_get_toplevel(wpe_of(s));
    if (!top) return;
    wpe_toplevel_scale_changed(top, scale);
    wpe_toplevel_resize(top, w, h);
}

static void platform_focus(Surface *s, bool on) { if (on) wpe_view_focus_in(wpe_of(s)); else wpe_view_focus_out(wpe_of(s)); }
static void platform_shown(Surface *s, bool on) { if (on) wpe_view_map(wpe_of(s)); else wpe_view_unmap(wpe_of(s)); }

static void give(Surface *s, WPEEvent *e) { wpe_view_event(wpe_of(s), e); wpe_event_unref(e); }
static uint32_t ms(void) { return (uint32_t)(g_get_monotonic_time() / 1000); }

// held: 1 Control, 2 Shift, 4 Alt, 8 Super; bits 16 and up are the pressed buttons.
static WPEModifiers mods_of(int held) {
    int m = (held & 1 ? WPE_MODIFIER_KEYBOARD_CONTROL : 0) | (held & 2 ? WPE_MODIFIER_KEYBOARD_SHIFT : 0) | (held & 4 ? WPE_MODIFIER_KEYBOARD_ALT : 0) | (held & 8 ? WPE_MODIFIER_KEYBOARD_META : 0);
    return m | (held & 1 << 16 ? WPE_MODIFIER_POINTER_BUTTON1 : 0) | (held & 1 << 17 ? WPE_MODIFIER_POINTER_BUTTON2 : 0) | (held & 1 << 18 ? WPE_MODIFIER_POINTER_BUTTON3 : 0);
}
static void platform_move(Surface *s, double x, double y, int held) {
    give(s, wpe_event_pointer_move_new(WPE_EVENT_POINTER_MOVE, wpe_of(s), WPE_INPUT_SOURCE_MOUSE, ms(), mods_of(held), x, y, 0, 0));
}
static void platform_press(Surface *s, int button, bool down, double x, double y, int held, int clicks) {
    give(s, wpe_event_pointer_button_new(down ? WPE_EVENT_POINTER_DOWN : WPE_EVENT_POINTER_UP, wpe_of(s), WPE_INPUT_SOURCE_MOUSE, ms(), mods_of(held), (guint)button, x, y, down ? (guint)clicks : 0));
}
static void platform_wheel(Surface *s, double x, double y, double dx, double dy, bool precise, int held) {
    give(s, wpe_event_scroll_new(wpe_of(s), precise ? WPE_INPUT_SOURCE_TOUCHPAD : WPE_INPUT_SOURCE_MOUSE, ms(), mods_of(held), dx, dy, precise, FALSE, x, y));
}
static void platform_key(Surface *s, uint32_t keyval, uint32_t code, bool down, int held) {
    give(s, wpe_event_keyboard_new(down ? WPE_EVENT_KEYBOARD_KEY_DOWN : WPE_EVENT_KEYBOARD_KEY_UP, wpe_of(s), WPE_INPUT_SOURCE_KEYBOARD, ms(), mods_of(held), code, keyval));
}
static void platform_dark(bool on) { wpe_settings_set_boolean(wpe_display_get_settings(the_display), WPE_SETTING_DARK_MODE, on, WPE_SETTINGS_SOURCE_APPLICATION, NULL); }

// The clipboard the pages see. It is only in memory; the program passes texts on in both directions.
static void platform_give(const char *text) {
    WPEClipboardContent *c = wpe_clipboard_content_new();
    wpe_clipboard_content_set_text(c, text);
    wpe_clipboard_set_content(wpe_display_get_clipboard(the_display), c);
    wpe_clipboard_content_unref(c);
}
static char *platform_taken(void) {
    static gint64 seen = -1;
    WPEClipboard *c = wpe_display_get_clipboard(the_display);
    gint64 now = wpe_clipboard_get_change_count(c);
    if (now == seen) return NULL;
    seen = now;
    gsize n = 0;
    return wpe_clipboard_read_text(c, "text/plain;charset=utf-8", &n);
}

static void platform_free(Surface *s) { (void)s; }

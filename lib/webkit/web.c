// Web pages for a program that draws its own window. WebKit lives on one thread; the program sends it
// lines of text and gets lines and pictures back, and hears through one descriptor that there are some.
#define _GNU_SOURCE
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <libsoup/soup.h>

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

// Something a page wants to know. The program answers by its number.
typedef struct Question {
    int id;
    char kind;  // d a message, p permission, a a name and password, f files, o one of a list
    void *what;
    struct Question *next;
} Question;

typedef struct Page {
    int id;
    Surface s;
    Question *open;
    WebKitInputMethodContext *typing;
    GTlsCertificate *cert;
    char *cert_host;
    WebKitHitTestResult *under;  // what is below the pointer
    int room_w, room_h;
    double scale;
    int set_w, set_h;            // the size the engine was last given
    double set_scale;
    guint fit;                   // waits for a picture in that size
    bool fitted;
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
static char *downloads;
static GHashTable *loads;  // number -> WebKitDownload
static int next_page = 1 << 20, next_question, next_load;

static void ring(void) { uint64_t one = 1; if (write(wake, &one, sizeof one) < 0) { /* already ringing */ } }

// Fields are separated by 0x1f. What comes from a page may contain anything, so it is taken out of them.
static void tell(const char *first, ...) G_GNUC_NULL_TERMINATED;
static void tell(const char *first, ...) {
    GString *line = g_string_new(first);
    va_list a;
    va_start(a, first);
    for (const char *f; (f = va_arg(a, const char *));) {
        g_string_append_c(line, '\x1f');
        for (const char *c = f; *c && c < f + 65536; c++) g_string_append_c(line, *c == '\x1f' ? ' ' : *c);
    }
    va_end(a);
    pthread_mutex_lock(&mu);
    g_queue_push_tail(&news, g_string_free(line, FALSE));
    pthread_mutex_unlock(&mu);
    ring();
}
#define NUM(n) g_strdup_printf("%d", (int)(n))
// The same about a page.
#define ABOUT(p, what, ...) do { g_autofree char *id_ = NUM((p)->id); tell(what, id_, __VA_ARGS__, NULL); } while (0)
static const char *or_none(const char *t) { return t ? t : ""; }

// WebKit leaves a hole in the page if its size changes while it draws. So the next size waits for a picture in
// the last one, or a while if there is nothing to draw: long for a page that has not drawn yet.
static gboolean on_fit(gpointer data);
static void fit(Page *p) {
    double scale = p->scale > 0 ? p->scale : 1;
    if (p->fit || p->room_w <= 0 || p->room_h <= 0 || (p->room_w == p->set_w && p->room_h == p->set_h && scale == p->set_scale)) return;
    p->set_w = p->room_w; p->set_h = p->room_h; p->set_scale = scale;
    p->fitted = false;
    p->fit = g_timeout_add(p->px ? 300 : 5000, on_fit, p);
    platform_size(&p->s, p->set_w, p->set_h, scale);
}
static gboolean on_fit(gpointer data) { Page *p = data; p->fit = 0; fit(p); return G_SOURCE_REMOVE; }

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
    if (p->fit && !p->fitted && ABS(w - p->set_w * p->set_scale) < 2 && ABS(h - p->set_h * p->set_scale) < 2) {
        g_source_remove(p->fit);
        p->fitted = true;
        p->fit = g_timeout_add(30, on_fit, p);
    }
}

static Page *find(int id) { for (Page *p = pages; p; p = p->next) if (p->id == id) return p; return NULL; }

// ---- What is typed with an input method. Letters of the keyboard come as keys.

typedef struct { WebKitInputMethodContext parent; Page *page; char *text; guint caret; } Typing;
typedef struct { WebKitInputMethodContextClass parent; } TypingClass;
GType typing_get_type(void);
G_DEFINE_TYPE(Typing, typing, WEBKIT_TYPE_INPUT_METHOD_CONTEXT)

static void typing_preedit(WebKitInputMethodContext *c, char **text, GList **lines, guint *caret) {
    Typing *t = (Typing *)c;
    const char *now = or_none(t->text);
    if (text) *text = g_strdup(now);
    if (lines) *lines = *now ? g_list_prepend(NULL, webkit_input_method_underline_new(0, (guint)g_utf8_strlen(now, -1))) : NULL;
    if (caret) *caret = t->caret;
}
static gboolean typing_key(WebKitInputMethodContext *c, gpointer e) { (void)c; (void)e; return FALSE; }
static void typing_in(WebKitInputMethodContext *c) { Page *p = ((Typing *)c)->page; if (p) ABOUT(p, "typing", "1"); }
static void typing_out(WebKitInputMethodContext *c) { Page *p = ((Typing *)c)->page; if (p) ABOUT(p, "typing", "0"); }
static void typing_area(WebKitInputMethodContext *c, int x, int y, int w, int h) {
    Page *p = ((Typing *)c)->page;
    if (!p) return;
    g_autofree char *a = NUM(x), *b = NUM(y), *d = NUM(w), *e = NUM(h);
    ABOUT(p, "caret", a, b, d, e);
}
static void typing_finalize(GObject *o) { g_free(((Typing *)o)->text); G_OBJECT_CLASS(typing_parent_class)->finalize(o); }
static void typing_class_init(TypingClass *k) {
    WebKitInputMethodContextClass *c = (WebKitInputMethodContextClass *)k;
    c->get_preedit = typing_preedit; c->filter_key_event = typing_key;
    c->notify_focus_in = typing_in; c->notify_focus_out = typing_out; c->notify_cursor_area = typing_area;
    G_OBJECT_CLASS(k)->finalize = typing_finalize;
}
static void typing_init(Typing *t) { (void)t; }

static void compose(Page *p, const char *text, int caret) {
    Typing *t = (Typing *)p->typing;
    bool was = t->text && *t->text, is = *text;
    if (!was && !is) return;
    g_free(t->text);
    t->text = g_strdup(text);
    t->caret = (guint)g_utf8_strlen(text, MAX(0, MIN(caret, (int)strlen(text))));
    if (!was) g_signal_emit_by_name(t, "preedit-started");
    g_signal_emit_by_name(t, "preedit-changed");
    if (!is) g_signal_emit_by_name(t, "preedit-finished");
}

// ---- Questions

static int ask(Page *p, char kind, void *what) {
    Question *q = g_new0(Question, 1);
    q->id = ++next_question; q->kind = kind; q->what = what; q->next = p->open;
    p->open = q;
    return q->id;
}

// What the program said, or NULL for a refusal.
static void settle(Question *q, char **said) {
    guint n = said ? g_strv_length(said) : 0;
    const char *one = n > 0 ? said[0] : "", *two = n > 1 ? said[1] : "";
    switch (q->kind) {
    case 'd': {
        WebKitScriptDialogType t = webkit_script_dialog_get_dialog_type(q->what);
        if (t == WEBKIT_SCRIPT_DIALOG_CONFIRM || t == WEBKIT_SCRIPT_DIALOG_BEFORE_UNLOAD_CONFIRM) webkit_script_dialog_confirm_set_confirmed(q->what, said != NULL);
        if (t == WEBKIT_SCRIPT_DIALOG_PROMPT && said) webkit_script_dialog_prompt_set_text(q->what, one);
        webkit_script_dialog_close(q->what);
        webkit_script_dialog_unref(q->what);
    } break;
    case 'p': if (said) webkit_permission_request_allow(q->what); else webkit_permission_request_deny(q->what); g_object_unref(q->what); break;
    case 'a':
        if (said) { WebKitCredential *c = webkit_credential_new(one, two, WEBKIT_CREDENTIAL_PERSISTENCE_FOR_SESSION); webkit_authentication_request_authenticate(q->what, c); webkit_credential_free(c); }
        else webkit_authentication_request_cancel(q->what);
        g_object_unref(q->what);
        break;
    case 'f': if (n) webkit_file_chooser_request_select_files(q->what, (const gchar *const *)said); else webkit_file_chooser_request_cancel(q->what); g_object_unref(q->what); break;
    case 'o':
        g_signal_handlers_disconnect_matched(q->what, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, q);
        if (said) webkit_option_menu_activate_item(q->what, (guint)atoi(one));
        webkit_option_menu_close(q->what);
        g_object_unref(q->what);
        break;
    }
    g_free(q);
}

static void answer(Page *p, int id, char **said) {
    for (Question **at = &p->open; *at; at = &(*at)->next) if ((*at)->id == id) { Question *q = *at; *at = q->next; settle(q, said); return; }
}

// A page that is gone or shows something else no longer waits. Returns whether anything was open.
static void drop(Page *p) { while (p->open) { Question *q = p->open; p->open = q->next; settle(q, NULL); } ABOUT(p, "unask", ""); }

static gboolean on_dialog(WebKitWebView *web, WebKitScriptDialog *d, Page *p) {
    WebKitScriptDialogType t = webkit_script_dialog_get_dialog_type(d);
    g_autofree char *id = NUM(ask(p, 'd', webkit_script_dialog_ref(d)));
    ABOUT(p, "ask", id, t == WEBKIT_SCRIPT_DIALOG_ALERT ? "alert" : t == WEBKIT_SCRIPT_DIALOG_CONFIRM ? "confirm" : t == WEBKIT_SCRIPT_DIALOG_PROMPT ? "prompt" : "leave",
        or_none(webkit_script_dialog_get_message(d)), t == WEBKIT_SCRIPT_DIALOG_PROMPT ? or_none(webkit_script_dialog_prompt_get_default_text(d)) : "");
    return TRUE;
}

static gboolean on_permission(WebKitWebView *web, WebKitPermissionRequest *r, Page *p) {
    const char *kind = NULL;
    const char *who = or_none(webkit_web_view_get_uri(web)), *more = "";
    if (WEBKIT_IS_USER_MEDIA_PERMISSION_REQUEST(r)) {
        WebKitUserMediaPermissionRequest *m = WEBKIT_USER_MEDIA_PERMISSION_REQUEST(r);
        bool seen = webkit_user_media_permission_is_for_video_device(m), heard = webkit_user_media_permission_is_for_audio_device(m);
        kind = webkit_user_media_permission_is_for_display_device(m) ? "screen" : seen && heard ? "both" : seen ? "camera" : "microphone";
    } else if (WEBKIT_IS_GEOLOCATION_PERMISSION_REQUEST(r)) kind = "place";
    else if (WEBKIT_IS_WEBSITE_DATA_ACCESS_PERMISSION_REQUEST(r)) { kind = "cookies"; more = or_none(webkit_website_data_access_permission_request_get_requesting_domain(WEBKIT_WEBSITE_DATA_ACCESS_PERMISSION_REQUEST(r))); }
    if (!kind) { webkit_permission_request_deny(r); return TRUE; }
    g_autofree char *id = NUM(ask(p, 'p', g_object_ref(r)));
    ABOUT(p, "ask", id, kind, who, more);
    return TRUE;
}

static gboolean on_sign_in(WebKitWebView *web, WebKitAuthenticationRequest *r, Page *p) {
    WebKitAuthenticationScheme s = webkit_authentication_request_get_scheme(r);
    if (s != WEBKIT_AUTHENTICATION_SCHEME_DEFAULT && s != WEBKIT_AUTHENTICATION_SCHEME_HTTP_BASIC && s != WEBKIT_AUTHENTICATION_SCHEME_HTTP_DIGEST && s != WEBKIT_AUTHENTICATION_SCHEME_NTLM) return FALSE;
    g_autofree char *id = NUM(ask(p, 'a', g_object_ref(r)));
    g_autofree char *host = g_strdup_printf("%s:%u", or_none(webkit_authentication_request_get_host(r)), webkit_authentication_request_get_port(r));
    ABOUT(p, "ask", id, webkit_authentication_request_is_retry(r) ? "again" : "name", host, or_none(webkit_authentication_request_get_realm(r)));
    return TRUE;
}

static gboolean on_files(WebKitWebView *web, WebKitFileChooserRequest *r, Page *p) {
    g_autofree char *id = NUM(ask(p, 'f', g_object_ref(r)));
    const gchar *const *kinds = webkit_file_chooser_request_get_mime_types(r);
    g_autofree char *all = kinds ? g_strjoinv(" ", (gchar **)kinds) : g_strdup("");
    ABOUT(p, "ask", id, webkit_file_chooser_request_get_select_multiple(r) ? "files" : "file", all, "");
    return TRUE;
}

static void on_options_shut(WebKitOptionMenu *menu, Question *q) {
    for (Page *p = pages; p; p = p->next) for (Question *x = p->open; x; x = x->next) if (x == q) { ABOUT(p, "unask", ""); answer(p, q->id, NULL); return; }
}

static gboolean on_options(WebKitWebView *web, WebKitOptionMenu *menu, WebKitRectangle *at, Page *p) {
    int number = ask(p, 'o', g_object_ref(menu));
    g_signal_connect(menu, "close", G_CALLBACK(on_options_shut), p->open);
    GString *all = g_string_new("");
    guint n = MIN(webkit_option_menu_get_n_items(menu), 2000);
    for (guint i = 0; i < n; i++) {
        WebKitOptionMenuItem *o = webkit_option_menu_get_item(menu, i);
        g_autofree char *label = g_strdelimit(g_strdup(or_none(webkit_option_menu_item_get_label(o))), "\n\x1e", ' ');
        // A heading, not to be chosen, chosen, or any other.
        g_string_append_printf(all, "%s%c%s", i ? "\n" : "", webkit_option_menu_item_is_group_label(o) ? 'h' : !webkit_option_menu_item_is_enabled(o) ? 'x' : webkit_option_menu_item_is_selected(o) ? '*' : '-', label);
    }
    g_autofree char *id = NUM(number), *room = g_strdup_printf("%d %d %d %d", at->x, at->y, at->width, at->height);
    ABOUT(p, "ask", id, "option", all->str, room);
    g_string_free(all, TRUE);
    return TRUE;
}

// ---- What a page says about itself

static void tell_way(Page *p) { ABOUT(p, "way", webkit_web_view_can_go_back(p->s.web) ? "1" : "0", webkit_web_view_can_go_forward(p->s.web) ? "1" : "0"); }

// The beginning of the page's text, for screen readers.
static void on_text(GObject *web, GAsyncResult *r, gpointer number) {
    JSCValue *v = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(web), r, NULL);
    Page *p = find(GPOINTER_TO_INT(number));
    if (v && p && jsc_value_is_string(v)) { g_autofree char *t = jsc_value_to_string(v); ABOUT(p, "text", t); }
    if (v) g_object_unref(v);
}
static void read_page(Page *p) { webkit_web_view_evaluate_javascript(p->s.web, "document.body ? document.body.innerText.slice(0, 6000) : ''", -1, "bloody", NULL, NULL, on_text, GINT_TO_POINTER(p->id)); }

static void on_load(WebKitWebView *web, WebKitLoadEvent e, Page *p) {
    if (e == WEBKIT_LOAD_STARTED) drop(p);
    if (e == WEBKIT_LOAD_COMMITTED) {
        GTlsCertificate *c = NULL;
        GTlsCertificateFlags bad = 0;
        bool safe = webkit_web_view_get_tls_info(web, &c, &bad);
        ABOUT(p, "safe", !safe ? "0" : bad ? "2" : "1");
    }
    ABOUT(p, "load", e == WEBKIT_LOAD_STARTED ? "start" : e == WEBKIT_LOAD_REDIRECTED ? "turn" : e == WEBKIT_LOAD_COMMITTED ? "here" : "end", or_none(webkit_web_view_get_uri(web)));
    tell_way(p);
    if (e == WEBKIT_LOAD_FINISHED) read_page(p);
}
static void on_title(WebKitWebView *web, GParamSpec *spec, Page *p) { ABOUT(p, "title", or_none(webkit_web_view_get_title(web))); }
static void on_uri(WebKitWebView *web, GParamSpec *spec, Page *p) { ABOUT(p, "at", or_none(webkit_web_view_get_uri(web))); tell_way(p); }
static void on_progress(WebKitWebView *web, GParamSpec *spec, Page *p) { g_autofree char *n = NUM(webkit_web_view_get_estimated_load_progress(web) * 100); ABOUT(p, "progress", n); }
static void on_sound(WebKitWebView *web, GParamSpec *spec, Page *p) { ABOUT(p, "sound", webkit_web_view_is_playing_audio(web) ? "1" : "0"); }
static void on_way(WebKitBackForwardList *l, WebKitBackForwardListItem *i, gpointer gone, Page *p) { tell_way(p); }
static gboolean on_crash(WebKitWebView *web, WebKitWebProcessTerminationReason why, Page *p) { drop(p); ABOUT(p, "gone", why == WEBKIT_WEB_PROCESS_EXCEEDED_MEMORY_LIMIT ? "memory" : ""); return TRUE; }
static void on_closed(WebKitWebView *web, Page *p) { ABOUT(p, "closed", ""); }
static gboolean on_full_in(WebKitWebView *web, Page *p) { ABOUT(p, "full", "1"); return FALSE; }
static gboolean on_full_out(WebKitWebView *web, Page *p) { ABOUT(p, "full", "0"); return FALSE; }

static gboolean on_failed(WebKitWebView *web, WebKitLoadEvent e, const char *uri, GError *why, Page *p) {
    // Stopped by the user, or turned into a download.
    if (g_error_matches(why, WEBKIT_NETWORK_ERROR, WEBKIT_NETWORK_ERROR_CANCELLED) || g_error_matches(why, WEBKIT_POLICY_ERROR, WEBKIT_POLICY_ERROR_FRAME_LOAD_INTERRUPTED_BY_POLICY_CHANGE)) { ABOUT(p, "stopped", or_none(webkit_web_view_get_uri(web))); return TRUE; }
    ABOUT(p, "failed", or_none(uri), or_none(why->message));
    return TRUE;
}

static gboolean on_bad_cert(WebKitWebView *web, const char *uri, GTlsCertificate *c, GTlsCertificateFlags bad, Page *p) {
    g_clear_object(&p->cert);
    g_free(p->cert_host);
    p->cert = g_object_ref(c);
    GUri *u = g_uri_parse(uri, G_URI_FLAGS_NONE, NULL);
    p->cert_host = g_strdup(u ? g_uri_get_host(u) : "");
    if (u) g_uri_unref(u);
    const char *why = bad & G_TLS_CERTIFICATE_BAD_IDENTITY ? "name" : bad & G_TLS_CERTIFICATE_EXPIRED ? "old" : bad & G_TLS_CERTIFICATE_NOT_ACTIVATED ? "early" : bad & G_TLS_CERTIFICATE_REVOKED ? "revoked" : bad & G_TLS_CERTIFICATE_UNKNOWN_CA ? "unknown" : "other";
    ABOUT(p, "cert", or_none(uri), why);
    return TRUE;
}

static void on_over(WebKitWebView *web, WebKitHitTestResult *hit, guint held, Page *p) {
    g_set_object(&p->under, hit);
    ABOUT(p, "over", or_none(webkit_hit_test_result_context_is_link(hit) ? webkit_hit_test_result_get_link_uri(hit) : ""), webkit_hit_test_result_context_is_editable(hit) ? "text" : webkit_hit_test_result_context_is_link(hit) ? "link" : "");
}

static void tell_menu(Page *p, WebKitHitTestResult *hit, bool some) {
    ABOUT(p, "menu", webkit_hit_test_result_context_is_link(hit) ? or_none(webkit_hit_test_result_get_link_uri(hit)) : "", webkit_hit_test_result_context_is_image(hit) ? or_none(webkit_hit_test_result_get_image_uri(hit)) : "",
        webkit_hit_test_result_context_is_editable(hit) ? "1" : "0", some || webkit_hit_test_result_context_is_selection(hit) ? "1" : "0", webkit_hit_test_result_context_is_media(hit) ? or_none(webkit_hit_test_result_get_media_uri(hit)) : "");
}
static gboolean on_menu(WebKitWebView *web, WebKitContextMenu *menu, WebKitHitTestResult *hit, Page *p) { tell_menu(p, hit, false); return TRUE; }

// Older engines have no menus, and take no clicks any more once a page wants one. So they never get to see the right button:
// the page is told about it by hand, and may show a menu of its own.
static void on_asked_page(GObject *web, GAsyncResult *r, gpointer number) {
    JSCValue *v = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(web), r, NULL);
    Page *p = find(GPOINTER_TO_INT(number));
    int said = v && jsc_value_is_number(v) ? jsc_value_to_int32(v) : 0;
    if (p && p->under && said >= 0) tell_menu(p, p->under, said == 1);
    if (v) g_object_unref(v);
}
static void right_button(Page *p, double x, double y) {
    char *js = g_strdup_printf("(() => { const k = innerWidth / %d, x = %d * k, y = %d * k; let d = document, e = d.elementFromPoint(x, y), l = x, t = y;"
        " while (e && e.tagName == 'IFRAME' && e.contentDocument) { const r = e.getBoundingClientRect(); l -= r.left; t -= r.top; d = e.contentDocument; e = d.elementFromPoint(l, t) }"
        " if (!e) return 0; const o = { bubbles: true, cancelable: true, composed: true, clientX: l, clientY: t, button: 2, buttons: 2, view: d.defaultView };"
        " e.dispatchEvent(new MouseEvent('mousedown', o)); const free = e.dispatchEvent(new MouseEvent('contextmenu', o)); e.dispatchEvent(new MouseEvent('mouseup', { ...o, buttons: 0 }));"
        " return !free ? -1 : String(d.getSelection()) ? 1 : 0 })()", MAX(p->room_w, 1), (int)x, (int)y);
    webkit_web_view_evaluate_javascript(p->s.web, js, -1, NULL, NULL, NULL, on_asked_page, GINT_TO_POINTER(p->id));
    g_free(js);
}

static bool ours(const char *uri) {
    g_autofree char *s = g_uri_parse_scheme(uri);
    static const char *all[] = {"http", "https", "about", "data", "blob", "file", "ws", "wss", "javascript"};
    for (size_t i = 0; s && i < G_N_ELEMENTS(all); i++) if (!strcmp(s, all[i])) return true;
    return false;
}

static gboolean on_policy(WebKitWebView *web, WebKitPolicyDecision *d, WebKitPolicyDecisionType type, Page *p) {
    if (type == WEBKIT_POLICY_DECISION_TYPE_RESPONSE) {
        WebKitResponsePolicyDecision *r = WEBKIT_RESPONSE_POLICY_DECISION(d);
        WebKitURIResponse *res = webkit_response_policy_decision_get_response(r);
        SoupMessageHeaders *heads = webkit_uri_response_get_http_headers(res);
        char *how = NULL;
        bool save = heads && soup_message_headers_get_content_disposition(heads, &how, NULL) && !g_ascii_strcasecmp(how, "attachment");
        g_free(how);
        if (!save && webkit_response_policy_decision_is_mime_type_supported(r)) return FALSE;
        webkit_policy_decision_download(d);
        return TRUE;
    }
    WebKitNavigationAction *a = webkit_navigation_policy_decision_get_navigation_action(WEBKIT_NAVIGATION_POLICY_DECISION(d));
    const char *uri = or_none(webkit_uri_request_get_uri(webkit_navigation_action_get_request(a)));
    if (!ours(uri)) {
        // For another program, if the user clicked on it.
        if (webkit_navigation_action_is_user_gesture(a)) ABOUT(p, "outside", uri);
        webkit_policy_decision_ignore(d);
        return TRUE;
    }
    bool click = webkit_navigation_action_get_navigation_type(a) == WEBKIT_NAVIGATION_TYPE_LINK_CLICKED;
    unsigned held = webkit_navigation_action_get_modifiers(a);
    if (click && (webkit_navigation_action_get_mouse_button(a) == 2 || held & 1)) {
        ABOUT(p, "tab", uri, held & 2 ? "1" : "0");
        webkit_policy_decision_ignore(d);
        return TRUE;
    }
    return FALSE;
}

static Page *make(int id, WebKitWebView *from);
static WebKitWebView *on_create(WebKitWebView *web, WebKitNavigationAction *a, Page *p) {
    const char *uri = or_none(webkit_uri_request_get_uri(webkit_navigation_action_get_request(a)));
    if (*uri && !ours(uri)) return NULL;
    Page *child = make(next_page++, web);
    child->scale = p->scale;
    if (p->room_w) { child->room_w = p->room_w; child->room_h = p->room_h; fit(child); }
    g_autofree char *id = NUM(child->id);
    ABOUT(p, "child", id, uri);
    // WebKit takes this reference over.
    return g_object_ref(child->s.web);
}

static void on_counted(WebKitFindController *f, guint n, Page *p) { g_autofree char *t = NUM(MIN(n, 100000)); ABOUT(p, "found", t); }
static void on_not_found(WebKitFindController *f, Page *p) { ABOUT(p, "found", "0"); }

static Page *make(int id, WebKitWebView *from) {
    Page *p = g_new0(Page, 1);
    p->id = id;
    p->scale = 1;
    p->s.drawn = on_drawn;
    p->s.data = p;
    WebKitUserContentManager *content = webkit_user_content_manager_new();
    platform_view(&p->s, session, settings, content, from);
    g_object_unref(content);
    WebKitWebView *w = p->s.web;
    Typing *t = g_object_new(typing_get_type(), NULL);
    t->page = p;
    p->typing = (WebKitInputMethodContext *)t;
    webkit_web_view_set_input_method_context(w, p->typing);
#define ON(what, fn) g_signal_connect(w, what, G_CALLBACK(fn), p)
    ON("load-changed", on_load); ON("load-failed", on_failed); ON("load-failed-with-tls-errors", on_bad_cert);
    ON("notify::title", on_title); ON("notify::uri", on_uri); ON("notify::estimated-load-progress", on_progress); ON("notify::is-playing-audio", on_sound);
    ON("web-process-terminated", on_crash); ON("close", on_closed); ON("create", on_create); ON("decide-policy", on_policy);
    ON("script-dialog", on_dialog); ON("permission-request", on_permission); ON("authenticate", on_sign_in); ON("run-file-chooser", on_files); ON("show-option-menu", on_options);
    ON("mouse-target-changed", on_over); ON("context-menu", on_menu); ON("enter-fullscreen", on_full_in); ON("leave-fullscreen", on_full_out);
    g_signal_connect(webkit_web_view_get_back_forward_list(w), "changed", G_CALLBACK(on_way), p);
    g_signal_connect(webkit_web_view_get_find_controller(w), "counted-matches", G_CALLBACK(on_counted), p);
    g_signal_connect(webkit_web_view_get_find_controller(w), "failed-to-find-text", G_CALLBACK(on_not_found), p);
    pthread_mutex_lock(&mu);
    p->next = pages;
    pages = p;
    pthread_mutex_unlock(&mu);
    return p;
}

static void do_close(Page *p) {
    if (p->fit) g_source_remove(p->fit);
    drop(p);
    pthread_mutex_lock(&mu);
    for (Page **at = &pages; *at; at = &(*at)->next) if (*at == p) { *at = p->next; break; }
    pthread_mutex_unlock(&mu);
    ((Typing *)p->typing)->page = NULL;
    g_signal_handlers_disconnect_by_data(webkit_web_view_get_back_forward_list(p->s.web), p);
    g_signal_handlers_disconnect_by_data(webkit_web_view_get_find_controller(p->s.web), p);
    g_signal_handlers_disconnect_by_data(p->s.web, p);
    g_object_unref(p->typing);
    g_object_unref(p->s.web);
    platform_free(&p->s);
    g_clear_object(&p->cert);
    g_clear_object(&p->under);
    g_free(p->cert_host);
    g_free(p->px);
    g_free(p);
}

// ---- Downloads

// A name for the folder of downloads that is not taken. What a server suggests must not lead out of it or hide.
static char *free_name(const char *wanted) {
    g_autofree char *name = g_path_get_basename(wanted && *wanted ? wanted : "download");
    for (char *c = name; *c; c++) if ((unsigned char)*c < 32 || *c == '/' || *c == 0x7f) *c = '_';
    while (*name == '.' || *name == ' ') memmove(name, name + 1, strlen(name));
    if (!*name || !g_utf8_validate(name, -1, NULL)) { g_free(name); name = g_strdup("download"); }
    if (strlen(name) > 200) { char *cut = name; while (strlen(cut) > 200) cut = g_utf8_next_char(cut); memmove(name, cut, strlen(cut) + 1); }
    const char *dot = strrchr(name, '.');
    if (dot == name) dot = NULL;
    if (dot && dot - name > 4 && !strncmp(dot - 4, ".tar", 4)) dot -= 4;
    int stem = (int)(dot ? dot - name : (long)strlen(name));
    for (int n = 1;; n++) {
        char *path = n == 1 ? g_strdup_printf("%s/%s", downloads, name) : g_strdup_printf("%s/%.*s (%d)%s", downloads, stem, name, n, or_none(dot));
        if (!g_file_test(path, G_FILE_TEST_EXISTS | G_FILE_TEST_IS_SYMLINK)) return path;
        g_free(path);
    }
}

static int number_of(WebKitDownload *d) { return GPOINTER_TO_INT(g_object_get_data(G_OBJECT(d), "number")); }
static gboolean on_where(WebKitDownload *d, const char *suggested, gpointer data) {
    g_mkdir_with_parents(downloads, 0755);
    g_autofree char *path = free_name(suggested), *id = NUM(number_of(d));
    webkit_download_set_destination(d, path);
    tell("load-to", id, path, or_none(webkit_uri_request_get_uri(webkit_download_get_request(d))), NULL);
    return TRUE;
}
static void on_data(WebKitDownload *d, guint64 n, gpointer data) {
    gint64 now = g_get_monotonic_time(), *last = g_object_get_data(G_OBJECT(d), "told");
    if (last && now - *last < 300000) return;
    if (!last) { last = g_new(gint64, 1); g_object_set_data_full(G_OBJECT(d), "told", last, g_free); }
    *last = now;
    WebKitURIResponse *r = webkit_download_get_response(d);
    g_autofree char *id = NUM(number_of(d)), *got = g_strdup_printf("%" G_GUINT64_FORMAT, webkit_download_get_received_data_length(d)), *all = g_strdup_printf("%" G_GUINT64_FORMAT, r ? webkit_uri_response_get_content_length(r) : 0);
    tell("load-got", id, got, all, NULL);
}
static void on_load_failed(WebKitDownload *d, GError *why, gpointer data) {
    g_object_set_data(G_OBJECT(d), "failed", d);
    g_autofree char *id = NUM(number_of(d));
    tell("load-failed", id, g_error_matches(why, WEBKIT_DOWNLOAD_ERROR, WEBKIT_DOWNLOAD_ERROR_CANCELLED_BY_USER) ? "" : why->message, NULL);
}
static void on_load_done(WebKitDownload *d, gpointer data) {
    g_autofree char *id = NUM(number_of(d)), *got = g_strdup_printf("%" G_GUINT64_FORMAT, webkit_download_get_received_data_length(d));
    if (!g_object_get_data(G_OBJECT(d), "failed")) tell("load-done", id, got, NULL);
    g_hash_table_remove(loads, GINT_TO_POINTER(number_of(d)));
}
static void on_download(WebKitNetworkSession *s, WebKitDownload *d, gpointer data) {
    int n = ++next_load;
    g_object_set_data(G_OBJECT(d), "number", GINT_TO_POINTER(n));
    g_hash_table_insert(loads, GINT_TO_POINTER(n), g_object_ref(d));
    g_signal_connect(d, "decide-destination", G_CALLBACK(on_where), NULL);
    g_signal_connect(d, "received-data", G_CALLBACK(on_data), NULL);
    g_signal_connect(d, "failed", G_CALLBACK(on_load_failed), NULL);
    g_signal_connect(d, "finished", G_CALLBACK(on_load_done), NULL);
}

// ---- Commands

static gboolean on_clipboard(gpointer data) {
    g_autofree char *t = platform_taken();
    if (t && *t) tell("clip", t, NULL);
    return G_SOURCE_CONTINUE;
}

// Without folders for its data nothing of it is kept.
static void begin(const char *data, const char *cache, const char *to, bool dark) {
    if (session) return;
    downloads = g_strdup(to);
    if (*data) {
        g_mkdir_with_parents(data, 0700);
        session = webkit_network_session_new(data, cache);
        WebKitCookieManager *c = webkit_network_session_get_cookie_manager(session);
        g_autofree char *file = g_build_filename(data, "cookies.sqlite", NULL);
        webkit_cookie_manager_set_persistent_storage(c, file, WEBKIT_COOKIE_PERSISTENT_STORAGE_SQLITE);
    } else session = webkit_network_session_new_ephemeral();
    webkit_cookie_manager_set_accept_policy(webkit_network_session_get_cookie_manager(session), WEBKIT_COOKIE_POLICY_ACCEPT_NO_THIRD_PARTY);
    webkit_network_session_set_itp_enabled(session, TRUE);
    webkit_network_session_set_persistent_credential_storage_enabled(session, FALSE);
    g_signal_connect(session, "download-started", G_CALLBACK(on_download), NULL);
    platform_dark(dark);
    g_timeout_add(300, on_clipboard, NULL);
}

static void on_forgot(GObject *m, GAsyncResult *r, gpointer data) { webkit_website_data_manager_clear_finish(WEBKIT_WEBSITE_DATA_MANAGER(m), r, NULL); tell("forgot", NULL); }

static void seek(Page *p, const char *text) {
    WebKitFindController *f = webkit_web_view_get_find_controller(p->s.web);
    guint how = WEBKIT_FIND_OPTIONS_CASE_INSENSITIVE | WEBKIT_FIND_OPTIONS_WRAP_AROUND;
    if (!*text) { webkit_find_controller_search_finish(f); return; }
    webkit_find_controller_count_matches(f, text, how, 10000);
    webkit_find_controller_search(f, text, how, 10000);
}

static gboolean on_command(gpointer data) {
    char **a = data;
    guint n = g_strv_length(a);
    int id = n > 1 ? atoi(a[1]) : 0;
#define D(i) (n > (i) ? g_ascii_strtod(a[i], NULL) : 0.0)
#define I(i) (n > (i) ? atoi(a[i]) : 0)
#define T(i) (n > (i) ? a[i] : "")
#define IS(t) else if (!strcmp(a[0], t))
    Page *p = find(id);
    if (!n) { }
    IS("begin") begin(T(1), T(2), T(3), I(4));
    else if (!session) { }
    IS("dark") platform_dark(id);
    IS("clip") platform_give(T(1));
    IS("forget") webkit_website_data_manager_clear(webkit_network_session_get_website_data_manager(session), WEBKIT_WEBSITE_DATA_ALL, 0, NULL, on_forgot, NULL);
    IS("load-stop") { WebKitDownload *d = g_hash_table_lookup(loads, GINT_TO_POINTER(id)); if (d) webkit_download_cancel(d); }
    IS("open") { if (!p) make(id, NULL); }
    else if (!p) { }
    IS("close") do_close(p);
    IS("go") webkit_web_view_load_uri(p->s.web, T(2));
    IS("back") webkit_web_view_go_back(p->s.web);
    IS("forward") webkit_web_view_go_forward(p->s.web);
    IS("reload") { if (I(2)) webkit_web_view_reload_bypass_cache(p->s.web); else webkit_web_view_reload(p->s.web); }
    IS("stop") webkit_web_view_stop_loading(p->s.web);
    IS("zoom") webkit_web_view_set_zoom_level(p->s.web, CLAMP(D(2), 0.2, 6));
    IS("mute") webkit_web_view_set_is_muted(p->s.web, I(2));
    IS("edit") webkit_web_view_execute_editing_command(p->s.web, T(2));
    IS("find") seek(p, T(2));
    IS("find-next") webkit_find_controller_search_next(webkit_web_view_get_find_controller(p->s.web));
    IS("find-back") webkit_find_controller_search_previous(webkit_web_view_get_find_controller(p->s.web));
    IS("save") { WebKitDownload *d = webkit_web_view_download_uri(p->s.web, T(2)); if (d) g_object_unref(d); }
    IS("yes") answer(p, I(2), n > 3 ? a + 3 : a + n);
    IS("no") answer(p, I(2), NULL);
    IS("trust") { if (p->cert && *p->cert_host) webkit_network_session_allow_tls_certificate_for_host(session, p->cert, p->cert_host); webkit_web_view_load_uri(p->s.web, T(2)); }
    IS("unfull") webkit_web_view_evaluate_javascript(p->s.web, "document.exitFullscreen && document.fullscreenElement && document.exitFullscreen()", -1, NULL, NULL, NULL, NULL, NULL);
    IS("read") read_page(p);
    IS("size") { p->room_w = I(2); p->room_h = I(3); p->scale = D(4); fit(p); }
    IS("focus") platform_focus(&p->s, I(2));
    IS("shown") {
        platform_shown(&p->s, I(2));
        // The last picture again: a page that does not move would not draw a new one.
        pthread_mutex_lock(&mu);
        bool again = I(2) && p->px && p->w;
        if (again) p->fresh = true;
        pthread_mutex_unlock(&mu);
        if (again) ring();
    }
    IS("move") platform_move(&p->s, D(2), D(3), I(4));
    IS("press") {
        if (!PLATFORM_MENUS && I(2) == 3) { if (I(3)) right_button(p, D(4), D(5)); }
        else platform_press(&p->s, I(2), I(3), D(4), D(5), I(6), I(7));
    }
    IS("wheel") platform_wheel(&p->s, D(2), D(3), D(4), D(5), I(6), I(7));
    IS("key") platform_key(&p->s, (uint32_t)strtoul(T(2), NULL, 10), (uint32_t)I(3), I(4), I(5));
    IS("write") { compose(p, "", 0); g_signal_emit_by_name(p->typing, "committed", T(2)); }
    IS("compose") compose(p, T(2), I(3));
    g_strfreev(a);
    return G_SOURCE_REMOVE;
}

static void *work(void *data) {
    char *why = NULL;
    if (!platform_start(&why)) { tell("broken", why, NULL); g_free(why); return NULL; }
    loads = g_hash_table_new_full(NULL, NULL, NULL, g_object_unref);
    settings = webkit_settings_new();
    webkit_settings_set_enable_smooth_scrolling(settings, TRUE);
    webkit_settings_set_enable_media_stream(settings, TRUE);
    g_autofree char *version = g_strdup_printf("%u.%u.%u", webkit_get_major_version(), webkit_get_minor_version(), webkit_get_micro_version());
    tell("ready", version, NULL);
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

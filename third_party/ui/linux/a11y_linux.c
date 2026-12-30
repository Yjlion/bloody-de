// AT-SPI2 accessibility adapter for Linux (pkg/ui/linux/a11y_linux.c).
// Mirrors every window's semantic tree and serves it to screen readers on the accessibility bus.
// A worker thread owns the bus so that answers never wait for the UI thread; it registers only
// while org.a11y.Status says assistive technology is running. Lock order: g.mu, then libdbus.
#define _GNU_SOURCE
#include "ui_linux.h"
#include <errno.h>

#if UI_LINUX_HAS_ATSPI
UI_LINUX_DEP_LIB("dbus-1");
#include <dbus/dbus.h>
#include "../ui_ime.h"
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <unistd.h>

#define IF_ACCESSIBLE  "org.a11y.atspi.Accessible"
#define IF_APPLICATION "org.a11y.atspi.Application"
#define IF_COMPONENT   "org.a11y.atspi.Component"
#define IF_ACTION      "org.a11y.atspi.Action"
#define IF_TEXT        "org.a11y.atspi.Text"
#define IF_SELECTION   "org.a11y.atspi.Selection"
#define IF_OBJECT_EV   "org.a11y.atspi.Event.Object"
#define IF_WINDOW_EV   "org.a11y.atspi.Event.Window"
#define IF_PROPS       "org.freedesktop.DBus.Properties"
#define PATH_BASE      "/org/a11y/atspi/accessible/"
#define PATH_ROOT      PATH_BASE "root"
#define PATH_NULL      "/org/a11y/atspi/null"
#define PATH_CAP       96u

enum {
    ST_ACTIVE = 1, ST_CHECKED = 4, ST_EDITABLE = 7, ST_ENABLED = 8, ST_EXPANDABLE = 9, ST_EXPANDED = 10,
    ST_FOCUSABLE = 11, ST_FOCUSED = 12, ST_MULTI_LINE = 17, ST_SELECTABLE = 22, ST_SELECTED = 23,
    ST_SENSITIVE = 24, ST_SHOWING = 25, ST_SINGLE_LINE = 26, ST_VISIBLE = 30, ST_INDETERMINATE = 32,
    ST_SELECTABLE_TEXT = 38, ST_CHECKABLE = 41, ST_READ_ONLY = 43
};

typedef struct {
    UiA11yNode n;
    char *label;
    char *value;
} Node;

struct UiLinuxA11y {
    uint64_t host;
    uint32_t serial;
    char     title[256];
    Node    *nodes;
    uint32_t len, cap;
    uint64_t focus;
    bool     active;
    bool     has_caret;
    uint32_t sel_start, sel_end; // byte offsets into the focused field's text
    struct UiLinuxA11y *next;
};

static struct {
    pthread_mutex_t mu;
    bool            started;
    int             wake;
    DBusConnection *bus;  // registered with the accessibility registry; NULL while dormant
    DBusConnection *keys; // used by the UI thread alone, for the screen reader's own shortcuts
    char           *parent_name, *parent_path;
    dbus_int32_t    app_id;
    uint32_t        serial;
    UiLinuxA11y    *wins; // newest first
} g = { .mu = PTHREAD_MUTEX_INITIALIZER, .wake = -1 };

// ---- text helpers ----

static char *dup_slice(const uint8_t *bytes, uint64_t total, uint32_t at, uint32_t len) {
    if (!bytes || len == 0u || at > total || len > total - at) return NULL;
    const uint8_t *p = bytes + at;
    const uint8_t *nul = memchr(p, 0, len);
    size_t raw = nul ? (size_t)(nul - p) : (size_t)len;
    size_t valid = ui_utf8_clamp(p, raw, raw);
    return valid ? strndup((const char *)p, valid) : NULL;
}

static const char *or_empty(const char *s) { return s ? s : ""; }

static int32_t chars_in(const char *s, size_t bytes) {
    int32_t n = 0;
    for (size_t i = 0; s[i] && i < bytes; i++) if (((uint8_t)s[i] & 0xC0u) != 0x80u) n++;
    return n;
}
static int32_t char_count(const char *s) { return chars_in(s, SIZE_MAX); }

static size_t byte_at(const char *s, int32_t chars) {
    size_t i = 0;
    for (; s[i] && chars > 0; chars--) { i++; while (((uint8_t)s[i] & 0xC0u) == 0x80u) i++; }
    return i;
}

static char *slice_chars(const char *s, int32_t from, int32_t to) {
    int32_t n = char_count(s);
    if (to < 0 || to > n) to = n;
    if (from < 0) from = 0;
    if (from > to) from = to;
    size_t a = byte_at(s, from), b = byte_at(s, to);
    return strndup(s + a, b - a);
}

// The character, word, or line around `at`, in characters.
static void unit_around(const char *s, int32_t at, char unit, int32_t *from, int32_t *to) {
    int32_t n = char_count(s);
    if (at < 0) at = 0;
    if (at > n) at = n;
    *from = at; *to = at;
    if (unit == 'c') { if (at < n) *to = at + 1; return; }
    size_t len = strlen(s), a = byte_at(s, at), b = a;
    const char *stop = unit == 'w' ? " \t\n" : "\n";
    if (unit == 'w') { while (b < len && strchr(stop, s[b])) b++; if (b > a) a = b; }
    while (a > 0 && !strchr(stop, s[a - 1])) a--;
    while (b < len && !strchr(stop, s[b])) b++;
    if (b < len) b++; // the separator belongs to the unit it ends
    *from = chars_in(s, a);
    *to = chars_in(s, b);
}

// ---- tree helpers (g.mu held) ----

static Node *node_find(const UiLinuxA11y *w, uint64_t id) {
    if (id != 0uLL) for (uint32_t i = 0; i < w->len; i++) if (w->nodes[i].n.id == id) return &w->nodes[i];
    return NULL;
}

static bool is_text(const Node *e) { return e->n.role == UI_A11Y_ROLE_TEXT_FIELD; }
static bool is_check(const Node *e) { return e->n.role == UI_A11Y_ROLE_SWITCH || e->n.role == UI_A11Y_ROLE_RADIO_BUTTON; }
static bool can_press(const Node *e) {
    return e->n.role == UI_A11Y_ROLE_BUTTON || is_check(e) || e->n.role == UI_A11Y_ROLE_LIST_ITEM;
}

static uint32_t role_of(const Node *e) {
    switch (e->n.role) {
        case UI_A11Y_ROLE_GRID:
        case UI_A11Y_ROLE_LIST:         return 31u;
        case UI_A11Y_ROLE_SCROLL_VIEW:  return 49u;
        case UI_A11Y_ROLE_LIST_ITEM:    return 32u;
        case UI_A11Y_ROLE_HEADING:      return 83u;
        case UI_A11Y_ROLE_LABEL:        return 29u;
        case UI_A11Y_ROLE_BUTTON:       return 43u;
        case UI_A11Y_ROLE_TEXT_FIELD:   return (e->n.flags & UI_A11Y_FLAG_SECRET) ? 40u : 79u;
        case UI_A11Y_ROLE_SWITCH:       return 7u;
        case UI_A11Y_ROLE_DIALOG:       return 16u;
        case UI_A11Y_ROLE_RADIO_BUTTON: return 44u;
        case UI_A11Y_ROLE_IMAGE:        return 27u;
        // A group that can be selected is an entry of a grid.
        default:                        return (e->n.flags & UI_A11Y_FLAG_SELECTABLE) ? 32u : 39u;
    }
}

static const char *role_name(uint32_t role) {
    switch (role) {
        case 7u: return "check box";
        case 16u: return "dialog";
        case 23u: return "frame";
        case 27u: return "image";
        case 29u: return "label";
        case 31u: return "list";
        case 32u: return "list item";
        case 40u: return "password text";
        case 43u: return "push button";
        case 44u: return "radio button";
        case 49u: return "scroll pane";
        case 75u: return "application";
        case 79u: return "entry";
        case 83u: return "heading";
        default: return "panel";
    }
}

static uint64_t state_of(const UiLinuxA11y *w, const Node *e) {
#define BIT(b) (1uLL << (b))
    uint64_t s = BIT(ST_VISIBLE) | BIT(ST_SHOWING);
    uint8_t f = e->n.flags;
    if (!(f & UI_A11Y_FLAG_DISABLED)) s |= BIT(ST_ENABLED) | BIT(ST_SENSITIVE);
    if (is_text(e) || can_press(e) || e->n.id == w->focus) s |= BIT(ST_FOCUSABLE);
    if (e->n.id == w->focus && w->active) s |= BIT(ST_FOCUSED);
    if (is_check(e)) s |= BIT(ST_CHECKABLE);
    if (f & UI_A11Y_FLAG_CHECKED) s |= BIT(ST_CHECKED);
    else if (is_check(e) && e->value && strcmp(e->value, "mixed") == 0) s |= BIT(ST_INDETERMINATE);
    if (f & UI_A11Y_FLAG_EXPANDED) s |= BIT(ST_EXPANDED) | BIT(ST_EXPANDABLE);
    if (f & (UI_A11Y_FLAG_SELECTABLE | UI_A11Y_FLAG_SELECTED)) s |= BIT(ST_SELECTABLE);
    if (f & UI_A11Y_FLAG_SELECTED) s |= BIT(ST_SELECTED);
    if (f & UI_A11Y_FLAG_READ_ONLY) s |= BIT(ST_READ_ONLY);
    if (is_text(e)) {
        s |= BIT(ST_SELECTABLE_TEXT) | BIT(strchr(or_empty(e->value), '\n') ? ST_MULTI_LINE : ST_SINGLE_LINE);
        if (!(f & UI_A11Y_FLAG_READ_ONLY)) s |= BIT(ST_EDITABLE);
    }
    return s;
}

static uint64_t win_state(const UiLinuxA11y *w) {
    return BIT(ST_ENABLED) | BIT(ST_SENSITIVE) | BIT(ST_SHOWING) | BIT(ST_VISIBLE) | (w->active ? BIT(ST_ACTIVE) : 0uLL);
}

static const char *state_name(int bit) {
    switch (bit) {
        case ST_ACTIVE: return "active";
        case ST_CHECKED: return "checked";
        case ST_EXPANDED: return "expanded";
        case ST_FOCUSED: return "focused";
        case ST_SELECTED: return "selected";
        case ST_ENABLED: return "enabled";
        case ST_SENSITIVE: return "sensitive";
        case ST_INDETERMINATE: return "indeterminate";
        case ST_READ_ONLY: return "read-only";
        default: return NULL;
    }
}

static bool before(const Node *a, const Node *b) {
    if (a->n.pos_in_set && b->n.pos_in_set) return a->n.pos_in_set < b->n.pos_in_set;
    float top = a->n.y > b->n.y ? a->n.y : b->n.y;
    float bot = a->n.y + a->n.h < b->n.y + b->n.h ? a->n.y + a->n.h : b->n.y + b->n.h;
    float low = a->n.h < b->n.h ? a->n.h : b->n.h;
    return bot - top > low * 0.5f ? a->n.x < b->n.x : a->n.y < b->n.y;
}

static uint64_t parent_of(const UiLinuxA11y *w, const Node *e) { return node_find(w, e->n.parent) ? e->n.parent : 0uLL; }

// The children of `parent` (0 for the window) in reading order. The caller frees the result.
static uint32_t *children(const UiLinuxA11y *w, uint64_t parent, uint32_t *count) {
    uint32_t *out = malloc((w->len + 1u) * sizeof(uint32_t)), n = 0;
    if (out) for (uint32_t i = 0; i < w->len; i++) {
        if (parent_of(w, &w->nodes[i]) != parent) continue;
        uint32_t at = n++;
        while (at > 0 && before(&w->nodes[i], &w->nodes[out[at - 1u]])) { out[at] = out[at - 1u]; at--; }
        out[at] = i;
    }
    *count = n;
    return out;
}

static int32_t index_in_parent(const UiLinuxA11y *w, const Node *e) {
    uint32_t n = 0;
    uint32_t *kids = children(w, parent_of(w, e), &n);
    int32_t at = -1;
    for (uint32_t i = 0; kids && i < n; i++) if (&w->nodes[kids[i]] == e) at = (int32_t)i;
    free(kids);
    return at;
}

static void bounds_of(const UiLinuxA11y *w, const Node *e, dbus_int32_t out[4]) {
    float x = e->n.x, y = e->n.y;
    const Node *p = node_find(w, e->n.parent);
    for (int depth = 0; p && depth < 64; depth++, p = node_find(w, p->n.parent)) { x += p->n.x; y += p->n.y; }
    out[0] = (dbus_int32_t)x; out[1] = (dbus_int32_t)y; out[2] = (dbus_int32_t)e->n.w; out[3] = (dbus_int32_t)e->n.h;
}

// ---- object paths ----

typedef struct { bool root; UiLinuxA11y *w; Node *e; } Object;

static void path_of(char out[PATH_CAP], const UiLinuxA11y *w, uint64_t id) {
    if (!w) snprintf(out, PATH_CAP, "%s", PATH_ROOT);
    else if (id == 0uLL) snprintf(out, PATH_CAP, PATH_BASE "w%u", w->serial);
    else snprintf(out, PATH_CAP, PATH_BASE "w%u_%llx", w->serial, (unsigned long long)id);
}

static bool resolve(const char *path, Object *out) {
    *out = (Object){ 0 };
    if (!path) return false;
    if (strcmp(path, PATH_ROOT) == 0) { out->root = true; return true; }
    unsigned serial = 0;
    unsigned long long id = 0;
    int got = sscanf(path, PATH_BASE "w%u_%llx", &serial, &id);
    if (got < 1) return false;
    for (UiLinuxA11y *w = g.wins; w; w = w->next) if (w->serial == serial) out->w = w;
    if (!out->w) return false;
    if (got == 1) return true;
    out->e = node_find(out->w, id);
    return out->e != NULL;
}

// ---- message building ----

static void put_ref(DBusMessageIter *it, const char *name, const char *path) {
    DBusMessageIter st;
    dbus_message_iter_open_container(it, DBUS_TYPE_STRUCT, NULL, &st);
    dbus_message_iter_append_basic(&st, DBUS_TYPE_STRING, &name);
    dbus_message_iter_append_basic(&st, DBUS_TYPE_OBJECT_PATH, &path);
    dbus_message_iter_close_container(it, &st);
}

static void put_obj(DBusMessageIter *it, const UiLinuxA11y *w, uint64_t id) {
    char path[PATH_CAP];
    path_of(path, w, id);
    put_ref(it, dbus_bus_get_unique_name(g.bus), path);
}

static void put_null(DBusMessageIter *it) { put_ref(it, "", PATH_NULL); }
static void put_str(DBusMessageIter *it, const char *s) { s = or_empty(s); dbus_message_iter_append_basic(it, DBUS_TYPE_STRING, &s); }
static void put_i32(DBusMessageIter *it, dbus_int32_t v) { dbus_message_iter_append_basic(it, DBUS_TYPE_INT32, &v); }
static void put_u32(DBusMessageIter *it, dbus_uint32_t v) { dbus_message_iter_append_basic(it, DBUS_TYPE_UINT32, &v); }
static void put_bool(DBusMessageIter *it, bool v) { dbus_bool_t b = v; dbus_message_iter_append_basic(it, DBUS_TYPE_BOOLEAN, &b); }

static void put_dict_entry(DBusMessageIter *arr, const char *k, const char *v) {
    DBusMessageIter e;
    dbus_message_iter_open_container(arr, DBUS_TYPE_DICT_ENTRY, NULL, &e);
    put_str(&e, k);
    put_str(&e, v);
    dbus_message_iter_close_container(arr, &e);
}

// Emits an event from window `w`'s node `id` (0: the window itself; w NULL: the application).
// `any` is the text payload; with `child` set, the payload is that object instead.
static void emit(const char *iface, const char *member, const UiLinuxA11y *w, uint64_t id, const char *detail,
                 dbus_int32_t d1, dbus_int32_t d2, const char *any, const UiLinuxA11y *child_w, uint64_t child) {
    if (!g.bus) return;
    char path[PATH_CAP];
    path_of(path, w, id);
    DBusMessage *m = dbus_message_new_signal(path, iface, member);
    if (!m) return;
    DBusMessageIter it, var, props;
    dbus_message_iter_init_append(m, &it);
    put_str(&it, detail);
    put_i32(&it, d1);
    put_i32(&it, d2);
    dbus_message_iter_open_container(&it, DBUS_TYPE_VARIANT, child_w ? "(so)" : "s", &var);
    if (child_w) put_obj(&var, child_w, child); else put_str(&var, any);
    dbus_message_iter_close_container(&it, &var);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &props);
    dbus_message_iter_close_container(&it, &props);
    dbus_connection_send(g.bus, m, NULL);
    dbus_message_unref(m);
}

static void wake(void) {
    uint64_t one = 1;
    if (g.wake >= 0) (void)!write(g.wake, &one, sizeof one);
}

static void emit_state(const UiLinuxA11y *w, uint64_t id, uint64_t was, uint64_t now) {
    for (int b = 0; b < 64; b++) {
        const char *name = ((was ^ now) & BIT(b)) ? state_name(b) : NULL;
        if (name) emit(IF_OBJECT_EV, "StateChanged", w, id, name, (now & BIT(b)) ? 1 : 0, 0, "", NULL, 0);
    }
}

static void emit_window(const UiLinuxA11y *w) {
    emit(IF_OBJECT_EV, "StateChanged", w, 0, "active", w->active, 0, "", NULL, 0);
    emit(IF_WINDOW_EV, w->active ? "Activate" : "Deactivate", w, 0, "", 0, 0, w->title, NULL, 0);
    if (w->focus && node_find(w, w->focus)) emit(IF_OBJECT_EV, "StateChanged", w, w->focus, "focused", w->active, 0, "", NULL, 0);
}

static int32_t caret_of(const UiLinuxA11y *w, const Node *e) {
    return w->has_caret && e->n.id == w->focus ? chars_in(or_empty(e->value), w->sel_end) : 0;
}

// ---- requests ----

static void put_text_range(DBusMessageIter *it, const char *s, int32_t from, int32_t to) {
    char *part = slice_chars(s, from, to);
    put_str(it, part);
    put_i32(it, from);
    put_i32(it, to);
    free(part);
}

static void put_interfaces(DBusMessageIter *it, const Object *o) {
    DBusMessageIter arr;
    dbus_message_iter_open_container(it, DBUS_TYPE_ARRAY, "s", &arr);
    put_str(&arr, IF_ACCESSIBLE);
    if (o->root) put_str(&arr, IF_APPLICATION); else put_str(&arr, IF_COMPONENT);
    if (o->e && can_press(o->e)) put_str(&arr, IF_ACTION);
    if (o->e && is_text(o->e)) put_str(&arr, IF_TEXT);
    if (o->e && role_of(o->e) == 31u) put_str(&arr, IF_SELECTION);
    dbus_message_iter_close_container(it, &arr);
}

static uint32_t object_role(const Object *o) { return o->root ? 75u : o->e ? role_of(o->e) : 23u; }

// Whether the value should be read out: the text of a field is served by the Text interface.
static const char *description_of(const Object *o) {
    return o->e && !is_text(o->e) && o->e->value && strcmp(o->e->value, "mixed") != 0 ? o->e->value : "";
}

static uint32_t child_count(const Object *o) {
    uint32_t n = 0;
    if (o->root) { for (UiLinuxA11y *w = g.wins; w; w = w->next) n++; return n; }
    free(children(o->w, o->e ? o->e->n.id : 0uLL, &n));
    return n;
}

static bool put_property(DBusMessageIter *out, const Object *o, const char *iface, const char *prop) {
    DBusMessageIter v;
#define VAR(sig, put) do { dbus_message_iter_open_container(out, DBUS_TYPE_VARIANT, sig, &v); put; \
                           dbus_message_iter_close_container(out, &v); return true; } while (0)
    if (strcmp(iface, IF_ACCESSIBLE) == 0) {
        if (strcmp(prop, "Name") == 0) VAR("s", put_str(&v, o->root ? program_invocation_short_name : o->e ? o->e->label : o->w->title));
        if (strcmp(prop, "Description") == 0) VAR("s", put_str(&v, description_of(o)));
        if (strcmp(prop, "ChildCount") == 0) VAR("i", put_i32(&v, (dbus_int32_t)child_count(o)));
        if (strcmp(prop, "Locale") == 0) VAR("s", put_str(&v, getenv("LANG")));
        if (strcmp(prop, "AccessibleId") == 0 || strcmp(prop, "HelpText") == 0) VAR("s", put_str(&v, ""));
        if (strcmp(prop, "Parent") == 0) {
            VAR("(so)", {
                if (o->root) put_ref(&v, or_empty(g.parent_name), g.parent_path ? g.parent_path : PATH_NULL);
                else put_obj(&v, o->e ? o->w : NULL, o->e ? parent_of(o->w, o->e) : 0uLL);
            });
        }
    } else if (strcmp(iface, IF_APPLICATION) == 0 && o->root) {
        if (strcmp(prop, "ToolkitName") == 0) VAR("s", put_str(&v, "blood-ui"));
        if (strcmp(prop, "Version") == 0 || strcmp(prop, "ToolkitVersion") == 0) VAR("s", put_str(&v, "1.0"));
        if (strcmp(prop, "AtspiVersion") == 0) VAR("s", put_str(&v, "2.1"));
        if (strcmp(prop, "Id") == 0) VAR("i", put_i32(&v, g.app_id));
    } else if (strcmp(iface, IF_ACTION) == 0 && o->e) {
        if (strcmp(prop, "NActions") == 0) VAR("i", put_i32(&v, can_press(o->e) ? 1 : 0));
    } else if (strcmp(iface, IF_TEXT) == 0 && o->e) {
        if (strcmp(prop, "CharacterCount") == 0) VAR("i", put_i32(&v, char_count(or_empty(o->e->value))));
        if (strcmp(prop, "CaretOffset") == 0) VAR("i", put_i32(&v, caret_of(o->w, o->e)));
    } else if (strcmp(iface, IF_SELECTION) == 0 && o->e) {
        if (strcmp(prop, "NSelectedChildren") == 0) {
            dbus_int32_t n = 0;
            for (uint32_t i = 0; i < o->w->len; i++) {
                const Node *k = &o->w->nodes[i];
                if (k->n.parent == o->e->n.id && (k->n.flags & UI_A11Y_FLAG_SELECTED)) n++;
            }
            VAR("i", put_i32(&v, n));
        }
    }
    return false;
}

static void put_all_properties(DBusMessageIter *out, const Object *o, const char *iface) {
    static const char *const names[] = {
        "Name", "Description", "ChildCount", "Locale", "AccessibleId", "HelpText", "Parent", "ToolkitName", "Version",
        "ToolkitVersion", "AtspiVersion", "Id", "NActions", "CharacterCount", "CaretOffset", "NSelectedChildren",
    };
    DBusMessageIter arr, e;
    dbus_message_iter_open_container(out, DBUS_TYPE_ARRAY, "{sv}", &arr);
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        dbus_message_iter_open_container(&arr, DBUS_TYPE_DICT_ENTRY, NULL, &e);
        put_str(&e, names[i]);
        if (put_property(&e, o, iface, names[i])) dbus_message_iter_close_container(&arr, &e);
        else dbus_message_iter_abandon_container(&arr, &e);
    }
    dbus_message_iter_close_container(out, &arr);
}

static bool answer_accessible(const Object *o, const char *member, DBusMessage *in, DBusMessageIter *out) {
    DBusMessageIter arr;
    if (strcmp(member, "GetChildAtIndex") == 0 || strcmp(member, "GetChildren") == 0) {
        bool all = member[8] == 'r'; // GetChildren
        dbus_int32_t want = -1, at = 0;
        if (!all && !dbus_message_get_args(in, NULL, DBUS_TYPE_INT32, &want, DBUS_TYPE_INVALID)) return false;
        if (all) dbus_message_iter_open_container(out, DBUS_TYPE_ARRAY, "(so)", &arr);
        bool found = false;
        if (o->root) {
            for (UiLinuxA11y *w = g.wins; w; w = w->next, at++) {
                if (all) put_obj(&arr, w, 0);
                else if (at == want) { put_obj(out, w, 0); found = true; }
            }
        } else {
            uint32_t n = 0;
            uint32_t *kids = children(o->w, o->e ? o->e->n.id : 0uLL, &n);
            for (uint32_t i = 0; kids && i < n; i++) {
                if (all) put_obj(&arr, o->w, o->w->nodes[kids[i]].n.id);
                else if ((dbus_int32_t)i == want) { put_obj(out, o->w, o->w->nodes[kids[i]].n.id); found = true; }
            }
            free(kids);
        }
        if (all) dbus_message_iter_close_container(out, &arr);
        else if (!found) put_null(out);
        return true;
    }
    if (strcmp(member, "GetIndexInParent") == 0) {
        dbus_int32_t at = -1;
        if (o->e) at = index_in_parent(o->w, o->e);
        else if (o->w) { at = 0; for (UiLinuxA11y *w = g.wins; w && w != o->w; w = w->next) at++; }
        put_i32(out, at);
        return true;
    }
    if (strcmp(member, "GetRole") == 0) { put_u32(out, object_role(o)); return true; }
    if (strcmp(member, "GetRoleName") == 0 || strcmp(member, "GetLocalizedRoleName") == 0) {
        put_str(out, role_name(object_role(o)));
        return true;
    }
    if (strcmp(member, "GetState") == 0) {
        uint64_t s = o->root ? BIT(ST_ENABLED) | BIT(ST_SENSITIVE) | BIT(ST_SHOWING) | BIT(ST_VISIBLE)
                   : o->e ? state_of(o->w, o->e) : win_state(o->w);
        dbus_message_iter_open_container(out, DBUS_TYPE_ARRAY, "u", &arr);
        put_u32(&arr, (dbus_uint32_t)(s & 0xFFFFFFFFu));
        put_u32(&arr, (dbus_uint32_t)(s >> 32));
        dbus_message_iter_close_container(out, &arr);
        return true;
    }
    if (strcmp(member, "GetAttributes") == 0) {
        dbus_message_iter_open_container(out, DBUS_TYPE_ARRAY, "{ss}", &arr);
        put_dict_entry(&arr, "toolkit", "blood-ui");
        if (o->e && o->e->n.set_size) {
            char num[16];
            snprintf(num, sizeof num, "%u", o->e->n.pos_in_set);
            put_dict_entry(&arr, "posinset", num);
            snprintf(num, sizeof num, "%u", o->e->n.set_size);
            put_dict_entry(&arr, "setsize", num);
        }
        dbus_message_iter_close_container(out, &arr);
        return true;
    }
    if (strcmp(member, "GetRelationSet") == 0) {
        dbus_message_iter_open_container(out, DBUS_TYPE_ARRAY, "(ua(so))", &arr);
        dbus_message_iter_close_container(out, &arr);
        return true;
    }
    if (strcmp(member, "GetApplication") == 0) { put_obj(out, NULL, 0); return true; }
    if (strcmp(member, "GetInterfaces") == 0) { put_interfaces(out, o); return true; }
    return false;
}

static bool act(const Object *o, uint32_t action) {
    if (!o->e || (o->e->n.flags & UI_A11Y_FLAG_DISABLED)) return false;
    uint64_t id = o->e->n.id;
    return blood_linux_post_event(o->w->host, UI_EV_A11Y_ACTION, action, (int64_t)(id & 0xFFFFFFFFu), (int64_t)(id >> 32)) != 0;
}

static bool answer_component(const Object *o, const char *member, DBusMessage *in, DBusMessageIter *out) {
    dbus_int32_t box[4] = { 0, 0, 0, 0 };
    if (o->e) bounds_of(o->w, o->e, box);
    else if (o->w) for (uint32_t i = 0; i < o->w->len; i++) {
        dbus_int32_t b[4];
        bounds_of(o->w, &o->w->nodes[i], b);
        if (b[0] + b[2] > box[2]) box[2] = b[0] + b[2];
        if (b[1] + b[3] > box[3]) box[3] = b[1] + b[3];
    }
    if (strcmp(member, "GetExtents") == 0) {
        DBusMessageIter st;
        dbus_message_iter_open_container(out, DBUS_TYPE_STRUCT, NULL, &st);
        for (int i = 0; i < 4; i++) put_i32(&st, box[i]);
        dbus_message_iter_close_container(out, &st);
        return true;
    }
    if (strcmp(member, "GetPosition") == 0) { put_i32(out, box[0]); put_i32(out, box[1]); return true; }
    if (strcmp(member, "GetSize") == 0) { put_i32(out, box[2]); put_i32(out, box[3]); return true; }
    if (strcmp(member, "GetLayer") == 0) { put_u32(out, o->e ? 3u : 7u); return true; }
    if (strcmp(member, "GetMDIZOrder") == 0) { dbus_int16_t z = 0; dbus_message_iter_append_basic(out, DBUS_TYPE_INT16, &z); return true; }
    if (strcmp(member, "GetAlpha") == 0) { double a = 1.0; dbus_message_iter_append_basic(out, DBUS_TYPE_DOUBLE, &a); return true; }
    if (strcmp(member, "GrabFocus") == 0) { put_bool(out, act(o, UI_A11Y_ACT_FOCUS)); return true; }
    if (strcmp(member, "ScrollTo") == 0) { put_bool(out, false); return true; }
    if (strcmp(member, "Contains") == 0 || strcmp(member, "GetAccessibleAtPoint") == 0) {
        dbus_int32_t x = 0, y = 0;
        dbus_uint32_t kind = 0;
        if (!dbus_message_get_args(in, NULL, DBUS_TYPE_INT32, &x, DBUS_TYPE_INT32, &y, DBUS_TYPE_UINT32, &kind, DBUS_TYPE_INVALID)) return false;
        if (member[0] == 'C') {
            put_bool(out, x >= box[0] && y >= box[1] && x < box[0] + box[2] && y < box[1] + box[3]);
            return true;
        }
        const Node *best = NULL;
        int64_t area = INT64_MAX;
        for (uint32_t i = 0; o->w && i < o->w->len; i++) {
            dbus_int32_t b[4];
            bounds_of(o->w, &o->w->nodes[i], b);
            int64_t a = (int64_t)b[2] * b[3];
            if (x >= b[0] && y >= b[1] && x < b[0] + b[2] && y < b[1] + b[3] && a <= area) { best = &o->w->nodes[i]; area = a; }
        }
        if (best) put_obj(out, o->w, best->n.id); else put_null(out);
        return true;
    }
    return false;
}

static bool answer_action(const Object *o, const char *member, DBusMessageIter *out) {
    if (!o->e || !can_press(o->e)) return false;
    if (strcmp(member, "DoAction") == 0) { put_bool(out, act(o, UI_A11Y_ACT_PRESS)); return true; }
    if (strcmp(member, "GetName") == 0 || strcmp(member, "GetLocalizedName") == 0) { put_str(out, "click"); return true; }
    if (strcmp(member, "GetDescription") == 0 || strcmp(member, "GetKeyBinding") == 0) { put_str(out, ""); return true; }
    if (strcmp(member, "GetActions") == 0) {
        DBusMessageIter arr, st;
        dbus_message_iter_open_container(out, DBUS_TYPE_ARRAY, "(sss)", &arr);
        dbus_message_iter_open_container(&arr, DBUS_TYPE_STRUCT, NULL, &st);
        put_str(&st, "click"); put_str(&st, ""); put_str(&st, "");
        dbus_message_iter_close_container(&arr, &st);
        dbus_message_iter_close_container(out, &arr);
        return true;
    }
    return false;
}

static bool answer_text(const Object *o, const char *member, DBusMessage *in, DBusMessageIter *out) {
    if (!o->e || !is_text(o->e)) return false;
    const char *s = or_empty(o->e->value);
    int32_t n = char_count(s);
    dbus_int32_t a = 0, b = 0;
    dbus_uint32_t kind = 0;
    DBusMessageIter arr;
    if (strcmp(member, "GetText") == 0) {
        if (!dbus_message_get_args(in, NULL, DBUS_TYPE_INT32, &a, DBUS_TYPE_INT32, &b, DBUS_TYPE_INVALID)) return false;
        char *part = slice_chars(s, a, b);
        put_str(out, part);
        free(part);
        return true;
    }
    bool string_at = strcmp(member, "GetStringAtOffset") == 0;
    if (string_at || strcmp(member, "GetTextAtOffset") == 0 || strcmp(member, "GetTextBeforeOffset") == 0
        || strcmp(member, "GetTextAfterOffset") == 0) {
        if (!dbus_message_get_args(in, NULL, DBUS_TYPE_INT32, &a, DBUS_TYPE_UINT32, &kind, DBUS_TYPE_INVALID)) return false;
        // Granularity: char, word, sentence, line, paragraph. Boundary: char, word ×2, sentence ×2, line ×2.
        char unit = kind == 0u ? 'c' : (string_at ? kind == 1u : kind <= 2u) ? 'w' : 'l';
        int32_t from, to;
        unit_around(s, a, unit, &from, &to);
        if (strcmp(member, "GetTextBeforeOffset") == 0) unit_around(s, from > 0 ? from - 1 : 0, unit, &from, &to);
        else if (strcmp(member, "GetTextAfterOffset") == 0) unit_around(s, to, unit, &from, &to);
        put_text_range(out, s, from, to);
        return true;
    }
    if (strcmp(member, "GetCharacterAtOffset") == 0) {
        if (!dbus_message_get_args(in, NULL, DBUS_TYPE_INT32, &a, DBUS_TYPE_INVALID)) return false;
        uint32_t cp = 0;
        if (a >= 0 && a < n) {
            const uint8_t *p = (const uint8_t *)s + byte_at(s, a);
            int extra = p[0] >= 0xF0u ? 3 : p[0] >= 0xE0u ? 2 : p[0] >= 0xC0u ? 1 : 0;
            cp = extra == 3 ? p[0] & 7u : extra == 2 ? p[0] & 15u : extra == 1 ? p[0] & 31u : p[0];
            for (int i = 1; i <= extra; i++) cp = (cp << 6) | (p[i] & 63u);
        }
        put_i32(out, (dbus_int32_t)cp);
        return true;
    }
    bool caret = o->w->has_caret && o->e->n.id == o->w->focus;
    bool selected = caret && o->w->sel_start != o->w->sel_end;
    if (strcmp(member, "GetNSelections") == 0) { put_i32(out, selected ? 1 : 0); return true; }
    if (strcmp(member, "GetSelection") == 0) {
        put_i32(out, selected ? chars_in(s, o->w->sel_start) : 0);
        put_i32(out, selected ? chars_in(s, o->w->sel_end) : 0);
        return true;
    }
    if (strcmp(member, "SetCaretOffset") == 0 || strcmp(member, "SetSelection") == 0 || strcmp(member, "AddSelection") == 0
        || strcmp(member, "RemoveSelection") == 0 || strcmp(member, "ScrollSubstringTo") == 0) { put_bool(out, false); return true; }
    if (strcmp(member, "GetAttributeRun") == 0 || strcmp(member, "GetAttributes") == 0) {
        dbus_message_iter_open_container(out, DBUS_TYPE_ARRAY, "{ss}", &arr);
        dbus_message_iter_close_container(out, &arr);
        put_i32(out, 0);
        put_i32(out, n);
        return true;
    }
    if (strcmp(member, "GetDefaultAttributes") == 0 || strcmp(member, "GetDefaultAttributeSet") == 0) {
        dbus_message_iter_open_container(out, DBUS_TYPE_ARRAY, "{ss}", &arr);
        dbus_message_iter_close_container(out, &arr);
        return true;
    }
    if (strcmp(member, "GetAttributeValue") == 0) { put_str(out, ""); return true; }
    if (strcmp(member, "GetCharacterExtents") == 0 || strcmp(member, "GetRangeExtents") == 0) {
        dbus_int32_t box[4];
        bounds_of(o->w, o->e, box);
        for (int i = 0; i < 4; i++) put_i32(out, box[i]);
        return true;
    }
    if (strcmp(member, "GetOffsetAtPoint") == 0) { put_i32(out, -1); return true; }
    return false;
}

static bool answer_selection(const Object *o, const char *member, DBusMessage *in, DBusMessageIter *out) {
    if (!o->e) return false;
    dbus_int32_t want = 0, at = 0;
    uint32_t n = 0;
    if (strcmp(member, "GetSelectedChild") == 0 || strcmp(member, "IsChildSelected") == 0) {
        if (!dbus_message_get_args(in, NULL, DBUS_TYPE_INT32, &want, DBUS_TYPE_INVALID)) return false;
        uint32_t *kids = children(o->w, o->e->n.id, &n);
        const Node *hit = NULL;
        bool is_selected = false;
        for (uint32_t i = 0; kids && i < n; i++) {
            const Node *k = &o->w->nodes[kids[i]];
            bool on = (k->n.flags & UI_A11Y_FLAG_SELECTED) != 0;
            if ((dbus_int32_t)i == want) is_selected = on;
            if (on && at++ == want) hit = k;
        }
        free(kids);
        if (member[0] == 'I') put_bool(out, is_selected);
        else if (hit) put_obj(out, o->w, hit->n.id);
        else put_null(out);
        return true;
    }
    if (strcmp(member, "SelectChild") == 0) {
        if (!dbus_message_get_args(in, NULL, DBUS_TYPE_INT32, &want, DBUS_TYPE_INVALID)) return false;
        uint32_t *kids = children(o->w, o->e->n.id, &n);
        Object k = { .w = o->w };
        if (kids && want >= 0 && (uint32_t)want < n) k.e = &o->w->nodes[kids[want]];
        free(kids);
        put_bool(out, act(&k, UI_A11Y_ACT_PRESS));
        return true;
    }
    if (strcmp(member, "SelectAll") == 0 || strcmp(member, "ClearSelection") == 0 || strcmp(member, "DeselectChild") == 0
        || strcmp(member, "DeselectSelectedChild") == 0) { put_bool(out, false); return true; }
    return false;
}

static void handle_call(DBusMessage *in) {
    const char *iface = or_empty(dbus_message_get_interface(in)), *member = or_empty(dbus_message_get_member(in));
    DBusMessage *reply = dbus_message_new_method_return(in);
    if (!reply) return;
    DBusMessageIter out;
    dbus_message_iter_init_append(reply, &out);
    pthread_mutex_lock(&g.mu);
    Object o;
    const char *error = NULL;
    if (strcmp(iface, "org.freedesktop.DBus.Peer") == 0) {
        if (strcmp(member, "Ping") != 0) error = DBUS_ERROR_UNKNOWN_METHOD;
    } else if (strcmp(iface, "org.a11y.atspi.Cache") == 0 && strcmp(member, "GetItems") == 0) {
        // Clients then ask about each object as they reach it, which is never out of date.
        DBusMessageIter arr;
        dbus_message_iter_open_container(&out, DBUS_TYPE_ARRAY, "((so)(so)(so)iiassusau)", &arr);
        dbus_message_iter_close_container(&out, &arr);
    } else if (!resolve(dbus_message_get_path(in), &o)) {
        error = DBUS_ERROR_UNKNOWN_OBJECT;
    } else if (strcmp(iface, IF_PROPS) == 0) {
        const char *of = NULL, *prop = NULL;
        if (strcmp(member, "Get") == 0) {
            if (!dbus_message_get_args(in, NULL, DBUS_TYPE_STRING, &of, DBUS_TYPE_STRING, &prop, DBUS_TYPE_INVALID)) error = DBUS_ERROR_INVALID_ARGS;
            else if (!put_property(&out, &o, of, prop)) error = DBUS_ERROR_UNKNOWN_PROPERTY;
        } else if (strcmp(member, "GetAll") == 0) {
            if (!dbus_message_get_args(in, NULL, DBUS_TYPE_STRING, &of, DBUS_TYPE_INVALID)) error = DBUS_ERROR_INVALID_ARGS;
            else put_all_properties(&out, &o, of);
        } else if (strcmp(member, "Set") == 0) { // only the registry's Application.Id is writable
            DBusMessageIter it, var;
            dbus_message_iter_init(in, &it);
            dbus_message_iter_next(&it);
            dbus_message_iter_next(&it);
            if (o.root && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_VARIANT) {
                dbus_message_iter_recurse(&it, &var);
                if (dbus_message_iter_get_arg_type(&var) == DBUS_TYPE_INT32) dbus_message_iter_get_basic(&var, &g.app_id);
            } else error = DBUS_ERROR_PROPERTY_READ_ONLY;
        } else error = DBUS_ERROR_UNKNOWN_METHOD;
    } else {
        bool ok = false;
        if (strcmp(iface, IF_ACCESSIBLE) == 0) ok = answer_accessible(&o, member, in, &out);
        else if (strcmp(iface, IF_COMPONENT) == 0 && !o.root) ok = answer_component(&o, member, in, &out);
        else if (strcmp(iface, IF_ACTION) == 0) ok = answer_action(&o, member, &out);
        else if (strcmp(iface, IF_TEXT) == 0) ok = answer_text(&o, member, in, &out);
        else if (strcmp(iface, IF_SELECTION) == 0) ok = answer_selection(&o, member, in, &out);
        else if (strcmp(iface, IF_APPLICATION) == 0 && strcmp(member, "GetLocale") == 0) { put_str(&out, getenv("LANG")); ok = true; }
        if (!ok) error = DBUS_ERROR_UNKNOWN_METHOD;
    }
    if (error) {
        dbus_message_unref(reply);
        reply = dbus_message_new_error(in, error, member);
    }
    if (reply && g.bus && !dbus_message_get_no_reply(in)) dbus_connection_send(g.bus, reply, NULL);
    pthread_mutex_unlock(&g.mu);
    if (reply) dbus_message_unref(reply);
}

// ---- worker ----

static DBusMessage *call(DBusConnection *c, DBusMessage *m, int timeout_ms) {
    if (!m) return NULL;
    DBusMessage *r = dbus_connection_send_with_reply_and_block(c, m, timeout_ms, NULL);
    dbus_message_unref(m);
    return r;
}

static bool status_flag(DBusConnection *session, const char *prop) {
    DBusMessage *m = dbus_message_new_method_call("org.a11y.Bus", "/org/a11y/bus", IF_PROPS, "Get");
    const char *iface = "org.a11y.Status";
    if (m) dbus_message_append_args(m, DBUS_TYPE_STRING, &iface, DBUS_TYPE_STRING, &prop, DBUS_TYPE_INVALID);
    DBusMessage *r = call(session, m, 5000);
    dbus_bool_t on = FALSE;
    DBusMessageIter it, var;
    if (r && dbus_message_iter_init(r, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_VARIANT) {
        dbus_message_iter_recurse(&it, &var);
        if (dbus_message_iter_get_arg_type(&var) == DBUS_TYPE_BOOLEAN) dbus_message_iter_get_basic(&var, &on);
    }
    if (r) dbus_message_unref(r);
    return on;
}

static void drop_connection(DBusConnection *c) {
    if (!c) return;
    dbus_connection_close(c);
    dbus_connection_unref(c);
}

static DBusConnection *open_bus(const char *address) {
    DBusConnection *c = dbus_connection_open_private(address, NULL);
    if (!c) return NULL;
    dbus_connection_set_exit_on_disconnect(c, FALSE);
    if (!dbus_bus_register(c, NULL)) { drop_connection(c); return NULL; }
    return c;
}

static void go_live(DBusConnection *session) {
    DBusMessage *r = call(session, dbus_message_new_method_call("org.a11y.Bus", "/org/a11y/bus", "org.a11y.Bus", "GetAddress"), 5000);
    const char *address = NULL;
    if (!r || !dbus_message_get_args(r, NULL, DBUS_TYPE_STRING, &address, DBUS_TYPE_INVALID)) {
        if (r) dbus_message_unref(r);
        return;
    }
    DBusConnection *bus = open_bus(address), *keys = bus ? open_bus(address) : NULL;
    dbus_message_unref(r);
    if (!bus || !keys) { drop_connection(bus); drop_connection(keys); return; }
    DBusMessage *m = dbus_message_new_method_call("org.a11y.atspi.Registry", PATH_ROOT, "org.a11y.atspi.Socket", "Embed");
    if (m) {
        DBusMessageIter it;
        dbus_message_iter_init_append(m, &it);
        put_ref(&it, dbus_bus_get_unique_name(bus), PATH_ROOT);
    }
    r = call(bus, m, 5000);
    if (!r) { drop_connection(bus); drop_connection(keys); return; }
    pthread_mutex_lock(&g.mu);
    DBusMessageIter it, st;
    if (dbus_message_iter_init(r, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_STRUCT) {
        const char *name = NULL, *path = NULL;
        dbus_message_iter_recurse(&it, &st);
        if (dbus_message_iter_get_arg_type(&st) == DBUS_TYPE_STRING) dbus_message_iter_get_basic(&st, &name);
        dbus_message_iter_next(&st);
        if (dbus_message_iter_get_arg_type(&st) == DBUS_TYPE_OBJECT_PATH) dbus_message_iter_get_basic(&st, &path);
        free(g.parent_name); free(g.parent_path);
        g.parent_name = name ? strdup(name) : NULL;
        g.parent_path = path ? strdup(path) : NULL;
    }
    g.bus = bus;
    g.keys = keys;
    for (UiLinuxA11y *w = g.wins; w; w = w->next) if (w->active) emit_window(w);
    pthread_mutex_unlock(&g.mu);
    dbus_message_unref(r);
}

static void go_quiet(void) {
    pthread_mutex_lock(&g.mu);
    DBusConnection *bus = g.bus, *keys = g.keys;
    g.bus = NULL;
    g.keys = NULL;
    pthread_mutex_unlock(&g.mu);
    drop_connection(bus);
    drop_connection(keys); // the UI thread holds its own reference while it is in a call
}

static void *worker(void *arg) {
    (void)arg;
    DBusConnection *session = dbus_bus_get_private(DBUS_BUS_SESSION, NULL);
    if (!session) return NULL;
    dbus_connection_set_exit_on_disconnect(session, FALSE);
    dbus_bus_add_match(session, "type='signal',path='/org/a11y/bus',interface='" IF_PROPS "'", NULL);
    dbus_connection_flush(session);
    bool ask = true;
    while (dbus_connection_get_is_connected(session)) {
        if (ask) {
            bool on = status_flag(session, "IsEnabled") || status_flag(session, "ScreenReaderEnabled");
            if (on && !g.bus) go_live(session);
            if (!on && g.bus) go_quiet();
            ask = false;
        }
        struct pollfd fds[3] = { { .fd = g.wake, .events = POLLIN }, { .fd = -1, .events = POLLIN }, { .fd = -1, .events = POLLIN } };
        dbus_connection_get_unix_fd(session, &fds[1].fd);
        if (g.bus) {
            dbus_connection_get_unix_fd(g.bus, &fds[2].fd);
            if (dbus_connection_has_messages_to_send(g.bus)) fds[2].events |= POLLOUT;
        }
        // Replies read during a blocking call are already queued, so look before sleeping.
        bool queued = dbus_connection_get_dispatch_status(session) == DBUS_DISPATCH_DATA_REMAINS
            || (g.bus && dbus_connection_get_dispatch_status(g.bus) == DBUS_DISPATCH_DATA_REMAINS);
        if (!queued && poll(fds, 3, -1) < 0 && errno != EINTR) break;
        uint64_t drained;
        if (fds[0].revents & POLLIN) (void)!read(g.wake, &drained, sizeof drained);
        DBusMessage *m;
        dbus_connection_read_write(session, 0);
        while ((m = dbus_connection_pop_message(session))) {
            if (dbus_message_is_signal(m, IF_PROPS, "PropertiesChanged")) ask = true;
            dbus_message_unref(m);
        }
        if (!g.bus) continue;
        dbus_connection_read_write(g.bus, 0);
        while ((m = dbus_connection_pop_message(g.bus))) {
            if (dbus_message_get_type(m) == DBUS_MESSAGE_TYPE_METHOD_CALL) handle_call(m);
            dbus_message_unref(m);
        }
        if (!dbus_connection_get_is_connected(g.bus)) go_quiet();
    }
    go_quiet();
    drop_connection(session);
    return NULL;
}

// ---- UI thread ----

UiLinuxA11y *ui_linux_a11y_create(uint64_t host, const char *title, bool active) {
    UiLinuxA11y *w = calloc(1, sizeof *w);
    if (!w) return NULL;
    w->host = host;
    w->active = active;
    snprintf(w->title, sizeof w->title, "%s", or_empty(title));
    pthread_mutex_lock(&g.mu);
    w->serial = ++g.serial;
    w->next = g.wins;
    g.wins = w;
    if (!g.started) {
        g.started = true;
        g.wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        dbus_threads_init_default();
        pthread_t t;
        if (g.wake >= 0 && pthread_create(&t, NULL, worker, NULL) == 0) pthread_detach(t);
    }
    emit(IF_OBJECT_EV, "ChildrenChanged", NULL, 0, "add", 0, 0, NULL, w, 0);
    emit(IF_WINDOW_EV, "Create", w, 0, "", 0, 0, w->title, NULL, 0);
    if (active) emit_window(w);
    wake();
    pthread_mutex_unlock(&g.mu);
    return w;
}

// Reports what changed between two versions of a field's text as one deletion and one insertion.
static void emit_edit(const UiLinuxA11y *w, uint64_t id, const char *was, const char *now) {
    size_t a = 0, x = strlen(was), y = strlen(now);
    while (a < x && a < y && was[a] == now[a]) a++;
    while (a > 0 && ((uint8_t)was[a] & 0xC0u) == 0x80u) a--;
    while (a > 0 && ((uint8_t)now[a] & 0xC0u) == 0x80u) a--;
    while (x > a && y > a && was[x - 1] == now[y - 1]) { x--; y--; }
    while ((((uint8_t)was[x] & 0xC0u) == 0x80u) || (((uint8_t)now[y] & 0xC0u) == 0x80u)) { x++; y++; }
    int32_t at = chars_in(was, a);
    if (x > a) {
        char *cut = strndup(was + a, x - a);
        emit(IF_OBJECT_EV, "TextChanged", w, id, "delete", at, char_count(or_empty(cut)), cut, NULL, 0);
        free(cut);
    }
    if (y > a) {
        char *add = strndup(now + a, y - a);
        emit(IF_OBJECT_EV, "TextChanged", w, id, "insert", at, char_count(or_empty(add)), add, NULL, 0);
        free(add);
    }
}

static bool same(const char *a, const char *b) { return strcmp(or_empty(a), or_empty(b)) == 0; }

bool ui_linux_a11y_update(
    UiLinuxA11y *w,
    const UiA11yNode *nodes, uint64_t node_count,
    const uint64_t *removed, uint64_t removed_count,
    const uint8_t *text_bytes, uint64_t text_len,
    uint64_t focus_id, bool focus_changed
) {
    if (!w || (node_count > 0 && !nodes) || (removed_count > 0 && !removed)) return false;
    pthread_mutex_lock(&g.mu);
    for (uint64_t i = 0; i < removed_count; i++) {
        Node *e = node_find(w, removed[i]);
        if (!e) continue;
        emit(IF_OBJECT_EV, "ChildrenChanged", w, parent_of(w, e), "remove", index_in_parent(w, e), 0, NULL, w, e->n.id);
        free(e->label);
        free(e->value);
        *e = w->nodes[--w->len];
        if (w->focus == removed[i]) { w->focus = 0uLL; w->has_caret = false; }
    }
    bool ok = true;
    bool *fresh = g.bus && node_count ? calloc(node_count, sizeof(bool)) : NULL;
    for (uint64_t i = 0; i < node_count; i++) {
        if (nodes[i].id == 0uLL) continue;
        Node *e = node_find(w, nodes[i].id);
        bool added = !e;
        if (added) {
            if (w->len == w->cap) {
                uint32_t cap = w->cap ? w->cap * 2u : 32u;
                Node *grown = realloc(w->nodes, cap * sizeof(Node));
                if (!grown) { ok = false; break; }
                w->nodes = grown;
                w->cap = cap;
            }
            e = &w->nodes[w->len++];
            *e = (Node){ 0 };
            if (fresh) fresh[i] = true;
        }
        uint64_t was = added ? 0uLL : state_of(w, e);
        char *label = dup_slice(text_bytes, text_len, nodes[i].label_at, nodes[i].label_len);
        char *value = dup_slice(text_bytes, text_len, nodes[i].value_at, nodes[i].value_len);
        char *old_label = e->label, *old_value = e->value;
        e->n = nodes[i];
        e->label = label;
        e->value = value;
        if (!added && g.bus) {
            if (!same(old_label, label)) emit(IF_OBJECT_EV, "PropertyChange", w, e->n.id, "accessible-name", 0, 0, label, NULL, 0);
            if (!same(old_value, value)) {
                if (is_text(e)) emit_edit(w, e->n.id, or_empty(old_value), or_empty(value));
                else emit(IF_OBJECT_EV, "PropertyChange", w, e->n.id, "accessible-description", 0, 0, value, NULL, 0);
            }
            uint64_t now = state_of(w, e);
            emit_state(w, e->n.id, was, now);
            // A focused list reports the row that selection moved to.
            uint64_t up = e->n.parent;
            for (int d = 0; d < 8 && up && (now & ~was & BIT(ST_SELECTED)); d++) {
                const Node *p = node_find(w, up);
                if (up == w->focus) { emit(IF_OBJECT_EV, "ActiveDescendantChanged", w, up, "", 0, 0, NULL, w, e->n.id); break; }
                up = p ? p->n.parent : 0uLL;
            }
        }
        free(old_label);
        free(old_value);
    }
    // Announced once the whole update is in, so an index already counts every new sibling. A new
    // subtree is announced by its top node alone.
    for (uint64_t i = 0; fresh && i < node_count; i++) {
        const Node *e = fresh[i] ? node_find(w, nodes[i].id) : NULL;
        if (!e) continue;
        uint64_t up = parent_of(w, e);
        bool inside = false;
        for (uint64_t k = 0; up && k < node_count && !inside; k++) inside = fresh[k] && nodes[k].id == up;
        if (!inside) emit(IF_OBJECT_EV, "ChildrenChanged", w, up, "add", index_in_parent(w, e), 0, NULL, w, e->n.id);
    }
    free(fresh);
    if (focus_changed && w->focus != focus_id) {
        uint64_t old = w->focus;
        w->focus = focus_id;
        w->has_caret = false;
        if (old && node_find(w, old)) emit(IF_OBJECT_EV, "StateChanged", w, old, "focused", 0, 0, "", NULL, 0);
        if (w->active && node_find(w, focus_id)) emit(IF_OBJECT_EV, "StateChanged", w, focus_id, "focused", 1, 0, "", NULL, 0);
    }
    wake();
    pthread_mutex_unlock(&g.mu);
    return ok;
}

void ui_linux_a11y_title(UiLinuxA11y *w, const char *title) {
    if (!w) return;
    pthread_mutex_lock(&g.mu);
    snprintf(w->title, sizeof w->title, "%s", or_empty(title));
    emit(IF_OBJECT_EV, "PropertyChange", w, 0, "accessible-name", 0, 0, w->title, NULL, 0);
    wake();
    pthread_mutex_unlock(&g.mu);
}

void ui_linux_a11y_active(UiLinuxA11y *w, bool active) {
    if (!w) return;
    pthread_mutex_lock(&g.mu);
    if (w->active != active) { w->active = active; emit_window(w); }
    wake();
    pthread_mutex_unlock(&g.mu);
}

void ui_linux_a11y_caret(UiLinuxA11y *w, bool present, uint32_t sel_start, uint32_t sel_end) {
    if (!w) return;
    pthread_mutex_lock(&g.mu);
    const Node *e = node_find(w, w->focus);
    present = present && e && is_text(e);
    if (present != w->has_caret || (present && (sel_start != w->sel_start || sel_end != w->sel_end))) {
        bool had = w->has_caret && w->sel_start != w->sel_end;
        w->has_caret = present;
        w->sel_start = sel_start;
        w->sel_end = sel_end;
        if (present) {
            emit(IF_OBJECT_EV, "TextCaretMoved", w, e->n.id, "", caret_of(w, e), 0, "", NULL, 0);
            if (had || sel_start != sel_end) emit(IF_OBJECT_EV, "TextSelectionChanged", w, e->n.id, "", 0, 0, "", NULL, 0);
        }
        wake();
    }
    pthread_mutex_unlock(&g.mu);
}

bool ui_linux_a11y_key(uint32_t keysym, uint32_t code, uint32_t mods, bool down, const char *text) {
    pthread_mutex_lock(&g.mu);
    DBusConnection *keys = g.keys ? dbus_connection_ref(g.keys) : NULL;
    pthread_mutex_unlock(&g.mu);
    if (!keys) return false;
    DBusMessage *m = dbus_message_new_method_call("org.a11y.atspi.Registry", "/org/a11y/atspi/registry/deviceeventcontroller",
                                                  "org.a11y.atspi.DeviceEventController", "NotifyListenersSync");
    if (m) {
        DBusMessageIter it, st;
        dbus_message_iter_init_append(m, &it);
        dbus_message_iter_open_container(&it, DBUS_TYPE_STRUCT, NULL, &st);
        put_u32(&st, down ? 0u : 1u);
        put_i32(&st, (dbus_int32_t)keysym);
        put_i32(&st, (dbus_int32_t)code);
        put_i32(&st, (dbus_int32_t)mods);
        put_i32(&st, 0);
        put_str(&st, text);
        put_bool(&st, text && text[0]);
        dbus_message_iter_close_container(&it, &st);
    }
    DBusMessage *r = call(keys, m, 300);
    dbus_bool_t taken = FALSE;
    if (r) {
        dbus_message_get_args(r, NULL, DBUS_TYPE_BOOLEAN, &taken, DBUS_TYPE_INVALID);
        dbus_message_unref(r);
    }
    while ((m = dbus_connection_pop_message(keys))) dbus_message_unref(m);
    dbus_connection_unref(keys);
    return taken;
}

bool ui_linux_a11y_announce(UiLinuxA11y *w, const uint8_t *text, uint64_t text_len, bool polite) {
    if (!w || !text || text_len == 0u) return false;
    uint32_t len = text_len > 4096uLL ? 4096u : (uint32_t)text_len;
    char *msg = dup_slice(text, text_len, 0u, len);
    if (!msg) return false;
    pthread_mutex_lock(&g.mu);
    bool sent = g.bus != NULL;
    emit(IF_OBJECT_EV, "Announcement", w, 0, "", polite ? 1 : 2, 0, msg, NULL, 0);
    wake();
    pthread_mutex_unlock(&g.mu);
    free(msg);
    return sent;
}

void ui_linux_a11y_destroy(UiLinuxA11y *w) {
    if (!w) return;
    pthread_mutex_lock(&g.mu);
    emit(IF_WINDOW_EV, "Destroy", w, 0, "", 0, 0, w->title, NULL, 0);
    emit(IF_OBJECT_EV, "ChildrenChanged", NULL, 0, "remove", 0, 0, NULL, w, 0);
    for (UiLinuxA11y **at = &g.wins; *at; at = &(*at)->next) if (*at == w) { *at = w->next; break; }
    wake();
    pthread_mutex_unlock(&g.mu);
    for (uint32_t i = 0; i < w->len; i++) { free(w->nodes[i].label); free(w->nodes[i].value); }
    free(w->nodes);
    free(w);
}
#endif

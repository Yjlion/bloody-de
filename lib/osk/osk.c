// Key labels and keymaps for the on-screen keyboard, from the system's own XKB data.
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <xkbcommon/xkbcommon.h>

static struct xkb_keymap *g_map;
static struct xkb_state *g_state;

static size_t cut(const char *text, uint8_t *out, size_t cap) {
    size_t n = strlen(text);
    if (n > cap) return 0;
    memcpy(out, text, n);
    return n;
}

// Loads a layout such as "de" or "de(neo)". Returns 1 on success.
int32_t bloody_osk_load(const uint8_t *name, size_t len) {
    char layout[64], *variant = "";
    if (len == 0 || len >= sizeof layout) return 0;
    memcpy(layout, name, len);
    layout[len] = 0;
    char *open = strchr(layout, '(');
    if (open) {
        *open = 0;
        variant = open + 1;
        variant[strcspn(variant, ")")] = 0;
    }
    struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!ctx) return 0;
    struct xkb_rule_names names = { .rules = "evdev", .model = "pc105", .layout = layout, .variant = variant, .options = "" };
    struct xkb_keymap *map = xkb_keymap_new_from_names(ctx, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    xkb_context_unref(ctx);
    if (!map) return 0;
    if (g_state) xkb_state_unref(g_state);
    if (g_map) xkb_keymap_unref(g_map);
    g_map = map;
    g_state = xkb_state_new(map);
    return g_state != NULL;
}

// The loaded keymap as text. Returns its length, or the length needed when `cap` is too small.
size_t bloody_osk_keymap(uint8_t *out, size_t cap) {
    if (!g_map) return 0;
    char *text = xkb_keymap_get_as_string(g_map, XKB_KEYMAP_FORMAT_TEXT_V1);
    if (!text) return 0;
    size_t n = strlen(text);
    if (n <= cap) memcpy(out, text, n);
    free(text);
    return n;
}

// What evdev key `code` types with the given modifiers. Dead keys give their accent.
// Returns the length in bytes, 0 for keys that type nothing.
size_t bloody_osk_label(uint32_t code, int32_t shift, int32_t caps, int32_t altgr, uint8_t *out, size_t cap) {
    if (!g_state) return 0;
    xkb_mod_mask_t held = 0, locked = 0;
    xkb_mod_index_t i = xkb_keymap_mod_get_index(g_map, XKB_MOD_NAME_SHIFT);
    if (shift && i != XKB_MOD_INVALID) held |= 1u << i;
    i = xkb_keymap_mod_get_index(g_map, "Mod5");
    if (altgr && i != XKB_MOD_INVALID) held |= 1u << i;
    i = xkb_keymap_mod_get_index(g_map, XKB_MOD_NAME_CAPS);
    if (caps && i != XKB_MOD_INVALID) locked |= 1u << i;
    xkb_state_update_mask(g_state, held, 0, locked, 0, 0, 0);
    xkb_keysym_t sym = xkb_state_key_get_one_sym(g_state, code + 8);
    static const struct { xkb_keysym_t sym; const char *text; } dead[] = {
        { XKB_KEY_dead_grave, "`" }, { XKB_KEY_dead_acute, "´" }, { XKB_KEY_dead_circumflex, "^" }, { XKB_KEY_dead_tilde, "~" },
        { XKB_KEY_dead_diaeresis, "¨" }, { XKB_KEY_dead_cedilla, "¸" }, { XKB_KEY_dead_caron, "ˇ" }, { XKB_KEY_dead_abovering, "°" },
        { XKB_KEY_dead_macron, "¯" }, { XKB_KEY_dead_breve, "˘" }, { XKB_KEY_dead_abovedot, "˙" }, { XKB_KEY_dead_doubleacute, "˝" },
        { XKB_KEY_dead_ogonek, "˛" }, { XKB_KEY_dead_belowdot, "." }, { XKB_KEY_dead_stroke, "/" }, { XKB_KEY_dead_greek, "µ" },
        { XKB_KEY_dead_hook, "?" }, { XKB_KEY_dead_horn, "+" },
    };
    for (size_t d = 0; d < sizeof dead / sizeof *dead; d++) if (dead[d].sym == sym) return cut(dead[d].text, out, cap);
    char text[16];
    int n = xkb_state_key_get_utf8(g_state, code + 8, text, sizeof text);
    if (n <= 0 || n >= (int)sizeof text || (uint8_t)text[0] < 0x20 || text[0] == 0x7f) return 0;
    return cut(text, out, cap);
}

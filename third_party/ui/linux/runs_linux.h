// Multilingual shaping shared by drawing (text_linux.c) and measuring (wgpu_linux.c): splits a line
// into runs of one direction, script and font, picks fallback fonts per character, and shapes the
// runs in visual order. The two callers must agree on every advance, so both use this file.
#ifndef BLOOD_UI_RUNS_LINUX_H
#define BLOOD_UI_RUNS_LINUX_H

#include <fribidi/fribidi.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <hb.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

#define UI_FALLBACK_MAX 48
#define UI_RUN_PRIMARY  (-1)

typedef struct { hb_font_t *hb; FT_Face ft; } UiRunFont;
typedef struct { char path[1024]; int index; } UiFallbackFile;

// The fallback file with a glyph for `cp` nearest system weight 0..3, or -1. Never shrinks, so an
// answer stays valid for the life of the process. Defined in text_linux.c.
int ui_fallback_for(uint32_t cp, uint32_t weight);
const UiFallbackFile *ui_fallback_file(int slot);

// Sizes fallback `slot` (or UI_RUN_PRIMARY) for the current line; false when it cannot be opened.
typedef bool (*UiRunFontAt)(void *ctx, int slot, UiRunFont *out);
typedef void (*UiRunGlyph)(void *ctx, int slot, uint32_t gid, uint32_t cluster, float adv, float dx, float dy);

typedef struct {
    uint32_t     cp, at;
    int          slot;
    hb_script_t  script;
    FriBidiLevel level;
} UiRunChar;

static inline uint32_t ui_runs_decode(const uint8_t *s, uint32_t len, uint32_t at, uint32_t *next) {
    uint32_t b = s[at], n = b < 0x80u ? 1u : (b >> 5) == 6u ? 2u : (b >> 4) == 14u ? 3u : (b >> 3) == 30u ? 4u : 0u;
    if (n == 0u || at + n > len) { *next = at + 1u; return 0xFFFDu; }
    uint32_t cp = n == 1u ? b : b & (0x7Fu >> n);
    for (uint32_t i = 1; i < n; i++) {
        if ((s[at + i] & 0xC0u) != 0x80u) { *next = at + 1u; return 0xFFFDu; }
        cp = (cp << 6) | (s[at + i] & 0x3Fu);
    }
    *next = at + n;
    return cp;
}

// Joiners, direction marks and variation selectors belong to the text around them, not to a font.
// Whether the first strong character reads right to left.
static inline bool ui_runs_base_rtl(const uint8_t *s, uint32_t len) {
    for (uint32_t at = 0; at < len;) {
        uint32_t next = at + 1u;
        FriBidiCharType ty = fribidi_get_bidi_type((FriBidiChar)ui_runs_decode(s, len, at, &next));
        if (FRIBIDI_IS_STRONG(ty)) return FRIBIDI_IS_RTL(ty) != 0;
        at = next > at ? next : at + 1u;
    }
    return false;
}

static inline bool ui_runs_invisible(uint32_t cp) {
    return cp < 0x20u || cp == 0x061Cu || (cp >= 0x200Bu && cp <= 0x200Fu) || (cp >= 0x202Au && cp <= 0x202Eu) ||
           (cp >= 0x2060u && cp <= 0x2069u) || (cp >= 0xFE00u && cp <= 0xFE0Fu) || cp == 0xFEFFu;
}

static inline void ui_runs_shape_one(hb_buffer_t *buf, const uint8_t *s, uint32_t len, uint32_t from, uint32_t to,
                                     const UiRunChar *c, const UiRunFont *font, void *ctx, UiRunGlyph glyph) {
    static const hb_feature_t fixed_features[2] = {
        { HB_TAG('l', 'i', 'g', 'a'), 0u, HB_FEATURE_GLOBAL_START, HB_FEATURE_GLOBAL_END },
        { HB_TAG('c', 'l', 'i', 'g'), 0u, HB_FEATURE_GLOBAL_START, HB_FEATURE_GLOBAL_END },
    };
    hb_buffer_clear_contents(buf);
    hb_buffer_set_cluster_level(buf, HB_BUFFER_CLUSTER_LEVEL_MONOTONE_CHARACTERS);
    // The whole line is context, so letters join across a font or direction change.
    hb_buffer_add_utf8(buf, (const char *)s, (int)len, from, (int)(to - from));
    hb_buffer_set_direction(buf, (c->level & 1) ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
    hb_buffer_set_script(buf, c->script);
    hb_buffer_set_language(buf, hb_language_get_default());
    bool fixed = font->ft && FT_IS_FIXED_WIDTH(font->ft);
    hb_shape(font->hb, buf, fixed ? fixed_features : NULL, fixed ? 2u : 0u);
    unsigned int n = 0;
    const hb_glyph_info_t *info = hb_buffer_get_glyph_infos(buf, &n);
    const hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(buf, &n);
    for (unsigned int i = 0; i < n; i++) {
        glyph(ctx, c->slot, info[i].codepoint, info[i].cluster, (float)pos[i].x_advance / 64.0f,
              (float)pos[i].x_offset / 64.0f, (float)pos[i].y_offset / 64.0f);
    }
}

// Shapes `s` and reports its glyphs from left to right. Clusters are byte offsets into `s`.
static inline void ui_runs_shape(hb_buffer_t *buf, const uint8_t *s, uint32_t len, uint32_t weight,
                                 void *ctx, UiRunFontAt font_at, UiRunGlyph glyph) {
    UiRunFont primary;
    if (len == 0u || len > 0x7FFFFFFu || !font_at(ctx, UI_RUN_PRIMARY, &primary)) return;
    bool ascii = true;
    for (uint32_t i = 0; i < len && ascii; i++) ascii = s[i] < 0x80u;
    UiRunChar latin = { .slot = UI_RUN_PRIMARY, .script = HB_SCRIPT_LATIN, .level = 0 };
    size_t each = sizeof(UiRunChar) + sizeof(FriBidiChar) + sizeof(FriBidiCharType) + sizeof(FriBidiBracketType) +
                  sizeof(FriBidiLevel) + 2u * sizeof(uint32_t);
    void *mem = ascii ? NULL : malloc((size_t)(len + 1u) * each);
    if (!mem) { ui_runs_shape_one(buf, s, len, 0u, len, &latin, &primary, ctx, glyph); return; }
    UiRunChar *c = mem;
    FriBidiChar *cps = (FriBidiChar *)(c + len + 1u);
    FriBidiCharType *types = (FriBidiCharType *)(cps + len + 1u);
    FriBidiBracketType *brackets = (FriBidiBracketType *)(types + len + 1u);
    uint32_t *runs = (uint32_t *)(brackets + len + 1u), *order = runs + len + 1u;
    FriBidiLevel *levels = (FriBidiLevel *)(order + len + 1u);

    uint32_t n = 0;
    for (uint32_t at = 0; at < len;) {
        uint32_t next;
        c[n].at = at;
        cps[n] = c[n].cp = ui_runs_decode(s, len, at, &next);
        at = next;
        n++;
    }
    c[n].at = len;

    fribidi_get_bidi_types(cps, (FriBidiStrIndex)n, types);
    fribidi_get_bracket_types(cps, (FriBidiStrIndex)n, types, brackets);
    FriBidiParType par = FRIBIDI_PAR_ON;
    bool leveled = fribidi_get_par_embedding_levels_ex(types, brackets, (FriBidiStrIndex)n, &par, levels) != 0;

    hb_unicode_funcs_t *uni = hb_unicode_funcs_get_default();
    hb_script_t script = HB_SCRIPT_LATIN;
    for (uint32_t i = 0; i < n; i++) {
        // Shared characters at the start take the script of the first letter after them.
        hb_script_t sc = hb_unicode_script(uni, c[i].cp);
        if (sc != HB_SCRIPT_COMMON && sc != HB_SCRIPT_INHERITED && sc != HB_SCRIPT_UNKNOWN) { script = sc; break; }
    }
    int slot = UI_RUN_PRIMARY;
    UiRunFont cur = primary;
    for (uint32_t i = 0; i < n; i++) {
        hb_script_t sc = hb_unicode_script(uni, c[i].cp);
        bool shared = sc == HB_SCRIPT_COMMON || sc == HB_SCRIPT_INHERITED || sc == HB_SCRIPT_UNKNOWN;
        if (!shared) script = sc;
        c[i].script = script;
        c[i].level = leveled ? levels[i] : 0;
        bool keep = ui_runs_invisible(c[i].cp) ||
                    (slot != UI_RUN_PRIMARY && sc == HB_SCRIPT_INHERITED && FT_Get_Char_Index(cur.ft, c[i].cp) != 0u);
        if (!keep) {
            if (FT_Get_Char_Index(primary.ft, c[i].cp) != 0u) {
                slot = UI_RUN_PRIMARY;
                cur = primary;
            } else if (slot == UI_RUN_PRIMARY || FT_Get_Char_Index(cur.ft, c[i].cp) == 0u) {
                int want = ui_fallback_for(c[i].cp, weight);
                UiRunFont got;
                if (want >= 0 && font_at(ctx, want, &got)) { slot = want; cur = got; }
                else { slot = UI_RUN_PRIMARY; cur = primary; }
            }
        }
        c[i].slot = slot;
    }

    uint32_t rn = 0;
    FriBidiLevel top = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (c[i].level > top) top = c[i].level;
        if (i == 0u || c[i].slot != c[i - 1u].slot || c[i].script != c[i - 1u].script || c[i].level != c[i - 1u].level) {
            order[rn] = rn;
            runs[rn++] = i;
        }
    }
    // Unicode rule L2: reverse every stretch at or above each level, from the highest down.
    for (FriBidiLevel lv = top; lv > 0; lv--) {
        for (uint32_t i = 0; i < rn;) {
            if (c[runs[order[i]]].level < lv) { i++; continue; }
            uint32_t j = i;
            while (j < rn && c[runs[order[j]]].level >= lv) j++;
            for (uint32_t a = i, b = j - 1u; a < b; a++, b--) { uint32_t t = order[a]; order[a] = order[b]; order[b] = t; }
            i = j;
        }
    }
    for (uint32_t i = 0; i < rn; i++) {
        uint32_t r = order[i], from = runs[r], to = r + 1u < rn ? runs[r + 1u] : n;
        UiRunFont font;
        if (!font_at(ctx, c[from].slot, &font)) continue;
        ui_runs_shape_one(buf, s, len, c[from].at, c[to].at, &c[from], &font, ctx, glyph);
    }
    free(mem);
}

#endif

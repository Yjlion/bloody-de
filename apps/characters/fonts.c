// Which fonts there are, which characters they have, and emoji in colour, which the toolkit cannot draw.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H

static int by_name(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }

// The names of all font families, one in each line. Returns how many bytes that takes, perhaps more than there was room for.
int64_t bloody_chars_families(uint8_t *out, uint64_t cap) {
    if (!FcInit()) return 0;
    FcPattern *all = FcPatternCreate();
    FcObjectSet *what = FcObjectSetBuild(FC_FAMILY, (char *)0);
    FcFontSet *set = all && what ? FcFontList(NULL, all, what) : NULL;
    uint64_t n = 0;
    char **names = set && set->nfont > 0 ? calloc((size_t)set->nfont, sizeof *names) : NULL;
    int count = 0;
    for (int i = 0; names && i < set->nfont; i++) {
        FcChar8 *name = NULL;
        // A name that starts with a dot is a font for the system only.
        if (FcPatternGetString(set->fonts[i], FC_FAMILY, 0, &name) == FcResultMatch && name[0] != '.') names[count++] = (char *)name;
    }
    if (names) qsort(names, (size_t)count, sizeof *names, by_name);
    for (int i = 0; i < count; i++) {
        if (i && strcmp(names[i], names[i - 1]) == 0) continue;
        uint64_t len = strlen(names[i]);
        if (n + len + 1 <= cap) { memcpy(out + n, names[i], len); out[n + len] = '\n'; }
        n += len + 1;
    }
    free(names);
    if (set) FcFontSetDestroy(set);
    if (what) FcObjectSetDestroy(what);
    if (all) FcPatternDestroy(all);
    return (int64_t)n;
}

// Everything the fonts can show in one colour.
static FcCharSet *known;

static void look(void) {
    if (known) return;
    known = FcCharSetCreate();
    FcPattern *all = FcPatternCreate();
    FcObjectSet *what = FcObjectSetBuild(FC_CHARSET, FC_COLOR, (char *)0);
    FcFontSet *set = all && what ? FcFontList(NULL, all, what) : NULL;
    for (int i = 0; set && i < set->nfont; i++) {
        FcCharSet *cs = NULL;
        FcBool pictures = FcFalse;
        (void)FcPatternGetBool(set->fonts[i], FC_COLOR, 0, &pictures);
        if (!pictures && FcPatternGetCharSet(set->fonts[i], FC_CHARSET, 0, &cs) == FcResultMatch) (void)FcCharSetMerge(known, cs, NULL);
    }
    if (set) FcFontSetDestroy(set);
    if (what) FcObjectSetDestroy(what);
    if (all) FcPatternDestroy(all);
}

int32_t bloody_chars_can(uint32_t cp) {
    look();
    return known && FcCharSetHasChar(known, cp) ? 1 : 0;
}

static FT_Library lib;
static FT_Face face;
static bool tried;

// The first font with pictures of its own for emoji.
static void open_emoji(void) {
    if (tried) return;
    tried = true;
    FcPattern *want = FcPatternBuild(NULL, FC_COLOR, FcTypeBool, FcTrue, (char *)0);
    FcObjectSet *what = FcObjectSetBuild(FC_FILE, FC_INDEX, FC_CHARSET, (char *)0);
    FcFontSet *set = want && what ? FcFontList(NULL, want, what) : NULL;
    for (int i = 0; set && !face && i < set->nfont; i++) {
        FcChar8 *file = NULL;
        int index = 0;
        FcCharSet *cs = NULL;
        if (FcPatternGetString(set->fonts[i], FC_FILE, 0, &file) != FcResultMatch) continue;
        (void)FcPatternGetInteger(set->fonts[i], FC_INDEX, 0, &index);
        if (FcPatternGetCharSet(set->fonts[i], FC_CHARSET, 0, &cs) != FcResultMatch || !FcCharSetHasChar(cs, 0x1F600)) continue;
        if (!lib && FT_Init_FreeType(&lib)) break;
        if (FT_New_Face(lib, (const char *)file, index & 0xFFFF, &face)) { face = NULL; continue; }
        if (!FT_HAS_FIXED_SIZES(face) || FT_Select_Size(face, 0)) { FT_Done_Face(face); face = NULL; }
    }
    if (set) FcFontSetDestroy(set);
    if (what) FcObjectSetDestroy(what);
    if (want) FcPatternDestroy(want);
}

// Draws an emoji into `px` by `px` pixels of straight RGBA. Returns 1 if there is one.
int32_t bloody_chars_emoji(uint32_t cp, uint32_t px, uint8_t *out, uint64_t cap) {
    if (px == 0 || px > 1024 || cap < (uint64_t)px * px * 4u) return 0;
    open_emoji();
    if (!face) return 0;
    FT_UInt glyph = FT_Get_Char_Index(face, cp);
    if (!glyph || FT_Load_Glyph(face, glyph, FT_LOAD_COLOR | FT_LOAD_RENDER)) return 0;
    const FT_Bitmap *b = &face->glyph->bitmap;
    if (b->pixel_mode != FT_PIXEL_MODE_BGRA || b->width == 0 || b->rows == 0) return 0;
    double side = b->width > b->rows ? b->width : b->rows, k = side / px;
    double left = (side - b->width) / 2, top = (side - b->rows) / 2;
    for (uint32_t y = 0; y < px; y++) for (uint32_t x = 0; x < px; x++) {
        // The mean of all pixels this one covers.
        long x0 = (long)(x * k - left), x1 = (long)((x + 1) * k - left), y0 = (long)(y * k - top), y1 = (long)((y + 1) * k - top);
        if (x1 <= x0) x1 = x0 + 1;
        if (y1 <= y0) y1 = y0 + 1;
        uint64_t sum[4] = { 0 }, n = 0;
        for (long sy = y0; sy < y1; sy++) for (long sx = x0; sx < x1; sx++) {
            n++;
            if (sx < 0 || sy < 0 || sx >= (long)b->width || sy >= (long)b->rows) continue;
            const uint8_t *p = b->buffer + sy * b->pitch + sx * 4;
            for (int c = 0; c < 4; c++) sum[c] += p[c];
        }
        uint8_t *o = out + ((uint64_t)y * px + x) * 4u;
        uint64_t a = sum[3];
        // The font's colours are already multiplied with how opaque they are.
        for (int c = 0; c < 3; c++) { uint64_t v = a ? sum[2 - c] * 255u / a : 0; o[c] = (uint8_t)(v > 255 ? 255 : v); }
        o[3] = (uint8_t)(a / n);
    }
    return 1;
}

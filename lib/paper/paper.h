// What the kinds of documents have in common. Lengths are in points, and y goes down from the top of a page.
#pragma once
#define _GNU_SOURCE
#include <cairo.h>
#include <glib.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// Text, and where each of its characters is: left, top, right, bottom.
typedef struct { GString *text; GArray *boxes; } Layer;
typedef struct { double l, t, r, b; } Box;

typedef struct {
    int (*pages)(void);
    void (*size)(int page, double *w, double *h);
    void (*draw)(int page, cairo_t *c, bool paper);
    void (*layer)(int page, Layer *to);
    // Lines of "left top right bottom page y address", with 0x1f between them; page is -1 for an address outside.
    void (*links)(int page, GString *to);
    // Lines of "depth page y title".
    void (*contents)(GString *to);
} Kind;

// The files of a book or a comic.
GBytes *file_in(const char *name, size_t most);
extern GPtrArray *names_in;
// At most this much of one file is read: a book is no place for more, and a small archive can claim to hold anything.
#define MOST ((size_t)256 << 20)

int pdf_open(const char *path, const char *password, GString *title);
extern const Kind pdf_kind;

int book_open(GString *title, bool *from_right);
void book_layout(double font);
void book_picture(const char *name, int w, int h, const uint8_t *rgba);
void book_wants(int page, GString *names);
extern const Kind book_kind;

// Style sheets, as far as books need them.
typedef struct {
    int8_t bold, italic, under, hidden, before, pre;  // -1: not said.
    int8_t align;                                     // -1, or 0 start, 1 middle, 2 end, 3 both sides.
    double size;                                      // Times the size around it, 0 if not said.
    double indent;                                    // Of the first line in ems, below -900 if not said.
} Style;
typedef struct Css Css;
Css *css_new(void);
void css_add(Css *c, const char *text);
void css_free(Css *c);
void css_look(Css *c, const char *tag, const char *classes, const char *own, Style *out);

// What the two ways of drawing pages without a window have in common: platform_new.h and platform_old.h.
#pragma once
#include <glib-object.h>
#include <stdint.h>
#include <wpe/webkit.h>

// Called with every finished picture: BGRA rows, `stride` bytes apart.
typedef void (*DrawnFn)(void *data, const uint8_t *px, size_t len, int w, int h, int stride);

typedef struct {
    WebKitWebView *web;
    DrawnFn drawn;
    void *data;
    void *own;
} Surface;

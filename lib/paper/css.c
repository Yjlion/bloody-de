// The few things in a book's style sheets that matter for reading: a selector is one element, one class, or both.
#include "paper.h"

struct Css { GHashTable *rules; };

static void blank(Style *s) { *s = (Style){-1, -1, -1, -1, -1, -1, -1, 0, -1000}; }

Css *css_new(void) { Css *c = g_new0(Css, 1); c->rules = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free); return c; }
void css_free(Css *c) { if (c) { g_hash_table_unref(c->rules); g_free(c); } }

static double length(const char *v) {
    char *end;
    double n = g_ascii_strtod(v, &end);
    if (end == v) return -1000;
    if (g_str_has_prefix(end, "px")) return n / 16;
    if (g_str_has_prefix(end, "pt")) return n / 12;
    if (*end == '%') return n * 0.3;
    return n;
}

static void declare(Style *s, const char *text) {
    char **all = g_strsplit(text, ";", 200);
    for (char **d = all; *d; d++) {
        char *v = strchr(*d, ':');
        if (!v) continue;
        *v++ = 0;
        char *k = g_strstrip(*d);
        v = g_strstrip(v);
        for (char *x = k; *x; x++) *x = g_ascii_tolower(*x);
        if (!strcmp(k, "font-style")) s->italic = !strncmp(v, "italic", 6) || !strncmp(v, "oblique", 7);
        else if (!strcmp(k, "font-weight")) s->bold = !strncmp(v, "bold", 4) || atoi(v) >= 600;
        else if (!strncmp(k, "text-decoration", 15)) s->under = strstr(v, "underline") != NULL;
        else if (!strcmp(k, "display")) s->hidden = !strncmp(v, "none", 4);
        else if (!strcmp(k, "white-space")) s->pre = !strncmp(v, "pre", 3) && strncmp(v, "pre-line", 8);
        else if (!strcmp(k, "page-break-before") || !strcmp(k, "break-before")) s->before = !strncmp(v, "always", 6) || !strncmp(v, "page", 4);
        else if (!strcmp(k, "text-indent")) s->indent = CLAMP(length(v), -1000, 8);
        else if (!strcmp(k, "text-align")) s->align = !strncmp(v, "center", 6) ? 1 : !strncmp(v, "right", 5) || !strncmp(v, "end", 3) ? 2 : !strncmp(v, "justify", 7) ? 3 : 0;
        else if (!strcmp(k, "font-size")) {
            char *end;
            double n = g_ascii_strtod(v, &end);
            if (!strncmp(v, "small", 5)) s->size = 0.85; else if (!strncmp(v, "large", 5)) s->size = 1.2; else if (!strncmp(v, "x-large", 7)) s->size = 1.5;
            else if (end != v) s->size = *end == '%' ? n / 100 : g_str_has_prefix(end, "em") || g_str_has_prefix(end, "rem") ? n : g_str_has_prefix(end, "px") ? n / 16 : g_str_has_prefix(end, "pt") ? n / 12 : 0;
            if (s->size != 0) s->size = CLAMP(s->size, 0.5, 3.0);
        }
    }
    g_strfreev(all);
}

static void over(Style *to, const Style *s) {
    if (s->bold >= 0) to->bold = s->bold;
    if (s->italic >= 0) to->italic = s->italic;
    if (s->under >= 0) to->under = s->under;
    if (s->hidden >= 0) to->hidden = s->hidden;
    if (s->before >= 0) to->before = s->before;
    if (s->pre >= 0) to->pre = s->pre;
    if (s->align >= 0) to->align = s->align;
    if (s->size > 0) to->size = s->size;
    if (s->indent > -900) to->indent = s->indent;
}

void css_add(Css *c, const char *text) {
    GString *t = g_string_new("");
    for (const char *p = text; *p;) { if (p[0] == '/' && p[1] == '*') { const char *e = strstr(p + 2, "*/"); if (!e) break; p = e + 2; } else g_string_append_c(t, *p++); }
    char *p = t->str;
    while (*p) {
        char *open = strchr(p, '{');
        if (!open) break;
        *open = 0;
        // Rules for other media, fonts and the like are left out, with everything inside them.
        char *head = g_strstrip(p), *at = strrchr(head, '@'), *semi = strrchr(head, ';');
        if (semi && (!at || semi > at)) { head = g_strstrip(semi + 1); at = NULL; }
        char *close = open + 1;
        int depth = 1;
        while (*close) { if (*close == '{') depth++; else if (*close == '}' && --depth == 0) break; close++; }
        bool last = !*close;
        *close = 0;
        if (!at && g_hash_table_size(c->rules) < 20000) {
            char **all = g_strsplit(head, ",", 100);
            for (char **s = all; *s; s++) {
                char *name = g_strstrip(*s);
                if (!*name || strpbrk(name, " \t\n>+~:[#*()")) continue;
                char *dot = strchr(name, '.');
                if (dot && strchr(dot + 1, '.')) continue;
                for (char *x = name; *x && x != dot; x++) *x = g_ascii_tolower(*x);
                Style *r = g_hash_table_lookup(c->rules, name);
                if (!r) { r = g_new(Style, 1); blank(r); g_hash_table_insert(c->rules, g_strdup(name), r); }
                declare(r, open + 1);
            }
            g_strfreev(all);
        }
        if (last) break;
        p = close + 1;
    }
    g_string_free(t, TRUE);
}

void css_look(Css *c, const char *tag, const char *classes, const char *own, Style *out) {
    blank(out);
    const Style *r = g_hash_table_lookup(c->rules, tag);
    if (r) over(out, r);
    char **all = g_strsplit_set(classes ? classes : "", " \t\n", 20);
    for (int with = 0; with < 2; with++) for (char **k = all; *k; k++) {
        if (!**k) continue;
        char *name = g_strconcat(with ? tag : "", ".", *k, NULL);
        if ((r = g_hash_table_lookup(c->rules, name))) over(out, r);
        g_free(name);
    }
    g_strfreev(all);
    if (own) { Style s; blank(&s); declare(&s, own); over(out, &s); }
}

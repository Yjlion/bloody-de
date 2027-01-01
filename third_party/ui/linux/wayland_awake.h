// The part of idle-inhibit-unstable-v1 that keeps the screen on while a window is seen. Included by wayland_linux.c.
#ifndef UI_WAYLAND_AWAKE_H
#define UI_WAYLAND_AWAKE_H

static const struct wl_message wl_awake_messages[] = {{"destroy", "", NULL}};
static const struct wl_interface wl_awake_inhibitor = {"zwp_idle_inhibitor_v1", 1, 1, wl_awake_messages, 0, NULL};
static const struct wl_interface *wl_awake_types[] = {&wl_awake_inhibitor, &wl_surface_interface};
static const struct wl_message wl_awake_manager_messages[] = {{"destroy", "", NULL}, {"create_inhibitor", "no", wl_awake_types}};
static const struct wl_interface wl_awake_manager = {"zwp_idle_inhibit_manager_v1", 1, 2, wl_awake_manager_messages, 0, NULL};

static void wl_awake_end(struct wl_proxy **p) {
    if (*p) wl_proxy_marshal_flags(*p, 0, NULL, 1, WL_MARSHAL_FLAG_DESTROY);
    *p = NULL;
}

#endif

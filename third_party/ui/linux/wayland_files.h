// Lists of files on the clipboard and by drag and drop, part of wayland_linux.c.
// A list is text: one `file://` address a line. What a drag does is kept as a state, which the program
// reads when the descriptor from `blood_linux_drag_fd` says that something is new.

#define WL_MIME_URIS  "text/uri-list"
#define WL_MIME_GNOME "x-special/gnome-copied-files"
#define WL_MIME_KDE   "application/x-kde-cutselection"
#define WL_DRAG_SELF_PREFIX "application/x-blood-ui-drag-"
#define WL_DRAG_READ_MS 5000

// Another program's list, read by a thread so that a slow program does not hold up the window.
struct WlFilesRead {
    atomic_int refs;
    pthread_mutex_t mu;
    int fd, evfd;
    uint8_t *buf;
    size_t len;
    bool done;
};

// The list this process is dragging, for its own windows: waiting for it on a pipe would wait forever.
static uint8_t *g_drag_list;
static size_t g_drag_list_len;

static void wl_drag_marker(char out[WL_CLIP_SELF_CAP]) {
    (void)snprintf(out, WL_CLIP_SELF_CAP, WL_DRAG_SELF_PREFIX "%lx-%llx", (unsigned long)getpid(), (unsigned long long)wl_clip_process_nonce());
}

static uint32_t wl_files_kind(const char *mime) {
    if (strcmp(mime, WL_MIME_URIS) == 0) return WL_FILES_URIS;
    if (strcmp(mime, WL_MIME_GNOME) == 0) return WL_FILES_GNOME;
    if (strcmp(mime, WL_MIME_KDE) == 0) return WL_FILES_KDE;
    if (strncmp(mime, WL_DRAG_SELF_PREFIX, sizeof WL_DRAG_SELF_PREFIX - 1u) == 0) {
        char own[WL_CLIP_SELF_CAP];
        wl_drag_marker(own);
        if (strcmp(mime, own) == 0) return WL_FILES_OWN;
    }
    return 0u;
}

// The list as `mime` wants it, or NULL if that is none of ours. The caller frees it.
static uint8_t *wl_files_render(const char *mime, const uint8_t *list, size_t len, bool cut, size_t *out_len) {
    *out_len = 0u;
    uint32_t kind = mime ? wl_files_kind(mime) : 0u;
    if (!list || !kind) return NULL;
    uint8_t *out = malloc(len * 2u + 8u);
    if (!out) return NULL;
    size_t n = 0u;
    if (kind == WL_FILES_KDE) {
        out[n++] = cut ? '1' : '0';
    } else if (kind == WL_FILES_GNOME) {
        memcpy(out, cut ? "cut" : "copy", cut ? 3u : 4u);
        n = cut ? 3u : 4u;
        // No line end after the last address: Nautilus would take it for one more file.
        for (size_t i = 0u; i < len; i++) {
            if (i == 0u) out[n++] = '\n';
            if (list[i] == '\n' && i + 1u == len) break;
            out[n++] = list[i];
        }
    } else if (kind == WL_FILES_URIS) {
        for (size_t i = 0u; i < len; i++) {
            if (list[i] == '\n') out[n++] = '\r';
            out[n++] = list[i];
        }
    }
    *out_len = n;
    return out;
}

static void wl_files_forget(WlClipState *cs) {
    free(cs->files);
    cs->files = NULL;
    cs->files_len = 0u;
}

static void wl_drag_tell(WlClipState *cs) {
    uint64_t one = 1u;
    if (cs->drag.has_fd && write(cs->drag.fd, &one, sizeof one) < 0) { /* It is already waiting to be read. */ }
}

static void wl_files_unref(WlFilesRead *r) {
    if (!r || atomic_fetch_sub(&r->refs, 1) != 1) return;
    if (r->fd >= 0) close(r->fd);
    if (r->evfd >= 0) close(r->evfd);
    pthread_mutex_destroy(&r->mu);
    free(r->buf);
    free(r);
}

static void *wl_files_reader(void *arg) {
    WlFilesRead *r = arg;
    uint8_t *buf = NULL;
    size_t len = 0u, cap = 0u;
    bool ok = false;
    uint64_t end = wl_clip_add_ns(mono_ns(), WL_DRAG_READ_MS * 1000000uLL);
    while (len < WL_CLIP_MAX) {
        // Nobody else waits for it any more.
        if (atomic_load(&r->refs) == 1) break;
        short ready = 0;
        uint64_t slice = wl_clip_add_ns(mono_ns(), 200000000uLL);
        int pr = wl_clip_poll_fd(r->fd, POLLIN, slice < end ? slice : end, &ready);
        if (pr < 0 || (pr == 0 && mono_ns() >= end)) break;
        if (pr == 0) continue;
        if (cap - len < 4096u) {
            uint8_t *more = realloc(buf, cap + 65536u);
            if (!more) break;
            buf = more;
            cap += 65536u;
        }
        ssize_t n = read(r->fd, buf + len, cap - len);
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (n < 0) break;
        if (n == 0) { ok = true; break; }
        len += (size_t)n;
    }
    pthread_mutex_lock(&r->mu);
    if (ok) { r->buf = buf; r->len = len; buf = NULL; }
    r->done = true;
    pthread_mutex_unlock(&r->mu);
    free(buf);
    uint64_t one = 1u;
    if (write(r->evfd, &one, sizeof one) < 0) { /* It is already waiting to be read. */ }
    wl_files_unref(r);
    return NULL;
}

// Starts reading the list of the drag over this window.
static void wl_drag_read(WlClipState *cs) {
    WlFilesRead *r = calloc(1u, sizeof *r);
    if (!r) return;
    atomic_init(&r->refs, 1);
    pthread_mutex_init(&r->mu, NULL);
    r->fd = -1;
    r->evfd = -1;
    if (cs->drag.kinds & WL_FILES_OWN) {
        pthread_mutex_lock(&g_wl_clip_mu);
        if (g_drag_list && (r->buf = malloc(g_drag_list_len))) {
            memcpy(r->buf, g_drag_list, g_drag_list_len);
            r->len = g_drag_list_len;
        }
        pthread_mutex_unlock(&g_wl_clip_mu);
        r->done = true;
        cs->drag.read = r;
        return;
    }
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0) { wl_files_unref(r); return; }
    (void)fcntl(fds[0], F_SETFL, O_NONBLOCK);
    r->fd = fds[0];
    r->evfd = fcntl(cs->drag.fd, F_DUPFD_CLOEXEC, 3);
    wl_data_offer_receive(cs->dnd_offer, WL_MIME_URIS, fds[1]);
    close(fds[1]);
    pthread_t t;
    atomic_store(&r->refs, 2);
    if (r->evfd < 0 || pthread_create(&t, NULL, wl_files_reader, r) != 0) {
        atomic_store(&r->refs, 1);
        wl_files_unref(r);
        return;
    }
    (void)pthread_detach(t);
    cs->drag.read = r;
}

// Forgets the drag over this window. `finish` says that its files were taken.
static void wl_drag_over(WlClipState *cs, bool finish) {
    if (cs->dnd_offer) {
        if (finish && cs->drag.phase == WL_DRAG_DROPPED && cs->drag.action != 0u && cs->mgr_ver >= 3u) wl_data_offer_finish(cs->dnd_offer);
        wl_data_offer_destroy(cs->dnd_offer);
        cs->dnd_offer = NULL;
    }
    wl_files_unref(cs->drag.read);
    cs->drag.read = NULL;
    cs->drag.phase = WL_DRAG_NONE;
    cs->drag.kinds = 0u;
    cs->drag.action = 0u;
    cs->drag.want = 0u;
}

static void wl_drag_point(WlClipState *cs, wl_fixed_t x, wl_fixed_t y) {
    double us = (double)ui_scale_of(cs->owner);
    cs->drag.x = wl_fixed_to_double(x) / us;
    cs->drag.y = wl_fixed_to_double(y) / us;
}

// ---- Dragging files out of a window.

static void wl_drag_source_gone(WlClipState *cs, uint32_t how) {
    if (cs->drag.src) { wl_data_source_destroy(cs->drag.src); cs->drag.src = NULL; }
    if (cs->drag.icon) { wl_surface_destroy(cs->drag.icon); cs->drag.icon = NULL; }
    if (cs->drag.icon_buf) { wl_buffer_destroy(cs->drag.icon_buf); cs->drag.icon_buf = NULL; }
    pthread_mutex_lock(&g_wl_clip_mu);
    free(g_drag_list);
    g_drag_list = NULL;
    g_drag_list_len = 0u;
    pthread_mutex_unlock(&g_wl_clip_mu);
    cs->drag.source = how;
}

static void wl_drag_src_target(void *d, struct wl_data_source *src, const char *mime) { (void)d; (void)src; (void)mime; }
static void wl_drag_src_send(void *d, struct wl_data_source *src, const char *mime, int32_t fd) {
    (void)d; (void)src;
    size_t n = 0u;
    uint8_t *out = NULL;
    pthread_mutex_lock(&g_wl_clip_mu);
    if (mime && wl_clip_mime_rank(mime) > 0 && g_drag_list) {
        if ((out = malloc(g_drag_list_len))) { memcpy(out, g_drag_list, g_drag_list_len); n = g_drag_list_len; }
    } else {
        out = wl_files_render(mime, g_drag_list, g_drag_list_len, false, &n);
    }
    pthread_mutex_unlock(&g_wl_clip_mu);
    if (out) wl_clip_write_fd(fd, out, n);
    free(out);
    close(fd);
}
static void wl_drag_src_cancelled(void *d, struct wl_data_source *src) {
    WlClipState *cs = d;
    if (cs->drag.src == src) { wl_drag_source_gone(cs, WL_DRAG_SRC_CANCELLED); wl_drag_tell(cs); }
}
static void wl_drag_src_dropped(void *d, struct wl_data_source *src) { (void)d; (void)src; }
static void wl_drag_src_finished(void *d, struct wl_data_source *src) {
    WlClipState *cs = d;
    if (cs->drag.src == src) { wl_drag_source_gone(cs, WL_DRAG_SRC_DONE); wl_drag_tell(cs); }
}
static void wl_drag_src_action(void *d, struct wl_data_source *src, uint32_t a) { (void)d; (void)src; (void)a; }
static const struct wl_data_source_listener wl_drag_src_l = {
    .target = wl_drag_src_target,
    .send = wl_drag_src_send,
    .cancelled = wl_drag_src_cancelled,
    .dnd_drop_performed = wl_drag_src_dropped,
    .dnd_finished = wl_drag_src_finished,
    .action = wl_drag_src_action,
};

// Straight RGBA into a shared buffer of premultiplied ARGB.
static struct wl_buffer *wl_drag_picture(WlClipState *cs, const uint8_t *rgba, uint32_t w, uint32_t h) {
    size_t size = (size_t)w * h * 4u;
    int fd = memfd_create("drag", MFD_CLOEXEC);
    if (fd < 0) return NULL;
    uint32_t *px = MAP_FAILED;
    if (ftruncate(fd, (off_t)size) == 0) px = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (px == MAP_FAILED) { close(fd); return NULL; }
    for (size_t i = 0u; i < (size_t)w * h; i++) {
        uint32_t a = rgba[i * 4u + 3u];
        px[i] = a << 24 | (rgba[i * 4u] * a + 127u) / 255u << 16 | (rgba[i * 4u + 1u] * a + 127u) / 255u << 8 | (rgba[i * 4u + 2u] * a + 127u) / 255u;
    }
    munmap(px, size);
    struct wl_shm_pool *pool = wl_shm_create_pool(cs->shm, fd, (int32_t)size);
    close(fd);
    if (!pool) return NULL;
    struct wl_buffer *buf = wl_shm_pool_create_buffer(pool, 0, (int32_t)w, (int32_t)h, (int32_t)w * 4, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    return buf;
}

static WlClipState *wl_files_state(LinuxShell *s) {
    if (!s || s->dead || s->kind != UI_SURFACE_WAYLAND || !s->wl_dpy) return NULL;
    return wl_clip_find(s);
}

static void wl_files_drop_state(WlClipState *cs) {
    wl_drag_over(cs, false);
    if (cs->drag.src) wl_drag_source_gone(cs, WL_DRAG_SRC_CANCELLED);
    if (cs->drag.has_fd) close(cs->drag.fd);
    wl_awake_end(&cs->awake);
    wl_awake_end(&cs->awake_mgr);
    if (cs->shm) { wl_shm_destroy(cs->shm); cs->shm = NULL; }
    memset(&cs->drag, 0, sizeof cs->drag);
    wl_files_forget(cs);
}

// Keeps the screen on and unlocked while the window can be seen, or no longer.
uint64_t blood_linux_awake(uint64_t handle, uint32_t on) {
    BORROW_SHELL(s, handle);
    WlClipState *cs = wl_files_state(s);
    if (!cs || !cs->awake_mgr || !s->wl_surf) return 0u;
    if (!on) wl_awake_end(&cs->awake);
    else if (!cs->awake) cs->awake = wl_proxy_marshal_flags(cs->awake_mgr, 1, &wl_awake_inhibitor, 1, 0, NULL, s->wl_surf);
    wl_display_flush(s->wl_dpy);
    return cs->awake || !on ? 1u : 0u;
}

// Readable when the state of a drag is another one. Asking for it makes the window take files.
int32_t blood_linux_drag_fd(uint64_t handle) {
    BORROW_SHELL(s, handle);
    WlClipState *cs = wl_files_state(s);
    if (!cs) return -1;
    if (!cs->drag.has_fd) {
        cs->drag.fd = eventfd(0u, EFD_CLOEXEC | EFD_NONBLOCK);
        cs->drag.has_fd = cs->drag.fd >= 0;
    }
    return cs->drag.has_fd ? cs->drag.fd : -1;
}

// Starts dragging the files of `list` from under the pressed button. `actions`: 1 copy, 2 move.
// The picture's top left corner goes `dx`, `dy` from the pointer, in points like its `scale`.
uint64_t blood_linux_drag_begin(uint64_t handle, const uint8_t *list, uint64_t len, const uint8_t *rgba, uint64_t rgba_len,
                                uint32_t w, uint32_t h, uint32_t scale, int32_t dx, int32_t dy, uint32_t actions) {
    BORROW_SHELL(s, handle);
    WlClipState *cs = wl_files_state(s);
    if (!cs || !cs->mgr || !cs->dev || !s->wl_surf || !cs->has_press || cs->drag.src || !list || len == 0u || len > WL_CLIP_MAX) return 0u;
    WaylandRegistry *reg = wayland_registry(s);
    bool finger = reg && reg->touch_active;
    if (!finger && !(s->ptr_buttons & (1u << UI_BUTTON_LEFT))) return 0u;
    uint8_t *own = malloc((size_t)len);
    if (!own) return 0u;
    memcpy(own, list, (size_t)len);
    struct wl_data_source *src = wl_data_device_manager_create_data_source(cs->mgr);
    if (!src) { free(own); return 0u; }
    pthread_mutex_lock(&g_wl_clip_mu);
    free(g_drag_list);
    g_drag_list = own;
    g_drag_list_len = (size_t)len;
    pthread_mutex_unlock(&g_wl_clip_mu);
    wl_data_source_add_listener(src, &wl_drag_src_l, cs);
    char marker[WL_CLIP_SELF_CAP];
    wl_drag_marker(marker);
    wl_data_source_offer(src, WL_MIME_URIS);
    wl_data_source_offer(src, "text/plain;charset=utf-8");
    wl_data_source_offer(src, marker);
    if (cs->mgr_ver >= 3u) {
        uint32_t may = ((actions & 1u) ? WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY : 0u) | ((actions & 2u) ? WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE : 0u);
        wl_data_source_set_actions(src, may);
    }
    if (scale == 0u) scale = 1u;
    // The size of a buffer has to divide by its scale.
    if (cs->shm && s->wl_comp && rgba && w > 0u && h > 0u && w <= 1024u && h <= 1024u && w % scale == 0u && h % scale == 0u && rgba_len == (uint64_t)w * h * 4u) {
        cs->drag.icon_buf = wl_drag_picture(cs, rgba, w, h);
        if (cs->drag.icon_buf) cs->drag.icon = wl_compositor_create_surface(s->wl_comp);
    }
    wl_data_device_start_drag(cs->dev, src, s->wl_surf, cs->drag.icon, cs->press_serial);
    if (cs->drag.icon) {
        if (scale > 1u && s->wl_comp_ver >= 3u) wl_surface_set_buffer_scale(cs->drag.icon, (int32_t)scale);
        wl_surface_attach(cs->drag.icon, cs->drag.icon_buf, dx, dy);
        wl_surface_damage(cs->drag.icon, 0, 0, INT32_MAX, INT32_MAX);
        wl_surface_commit(cs->drag.icon);
    }
    cs->drag.src = src;
    cs->drag.source = WL_DRAG_SRC_ACTIVE;
    cs->has_press = false;
    // The compositor keeps the release to itself: let go outside the window, so that nothing is clicked.
    s->ptr_buttons = 0u;
    if (finger) reg->touch_active = false;
    push_point(s, EV_UP, xkb_mods(s->xkb_st) | (UI_BUTTON_LEFT << UI_BUTTON_SHIFT), -1.0, -1.0);
    push_point(s, EV_MOVE, xkb_mods(s->xkb_st), -1.0, -1.0);
    if (wl_display_flush(s->wl_dpy) < 0 && errno != EAGAIN) { shell_die(s); return 0u; }
    return 1u;
}

// out: phase (0 none, 1 over the window, 2 dropped), x and y in 65536ths of a point, the action agreed on
// (1 copy, 2 move), whether the list is there, whether it comes from this process, how this window's own
// drag stands (0 none, 1 going on, 2 done, 3 cancelled), and the modifiers held.
uint64_t blood_linux_drag_state(uint64_t handle, int64_t *out, uint64_t cap) {
    BORROW_SHELL(s, handle);
    WlClipState *cs = wl_files_state(s);
    if (!cs || !out || cap < 8u) return 0u;
    uint64_t seen;
    if (cs->drag.has_fd && read(cs->drag.fd, &seen, sizeof seen) < 0) { /* Nothing was waiting. */ }
    bool there = false;
    if (cs->drag.read) {
        pthread_mutex_lock(&cs->drag.read->mu);
        there = cs->drag.read->done;
        pthread_mutex_unlock(&cs->drag.read->mu);
    }
    out[0] = cs->drag.phase;
    out[1] = (int64_t)(cs->drag.x * 65536.0);
    out[2] = (int64_t)(cs->drag.y * 65536.0);
    out[3] = cs->mgr_ver >= 3u ? cs->drag.action : cs->drag.want;
    out[4] = there;
    out[5] = (cs->drag.kinds & WL_FILES_OWN) != 0u;
    out[6] = cs->drag.source;
    out[7] = (int64_t)xkb_mods(s->xkb_st);
    if (cs->drag.source > WL_DRAG_SRC_ACTIVE) cs->drag.source = WL_DRAG_SRC_NONE;
    return 1u;
}

// Copies the list of the drag over this window; without room it only returns the length.
uint64_t blood_linux_drag_list(uint64_t handle, uint8_t *out, uint64_t cap) {
    BORROW_SHELL(s, handle);
    WlClipState *cs = wl_files_state(s);
    if (!cs || !cs->drag.read) return 0u;
    pthread_mutex_lock(&cs->drag.read->mu);
    uint64_t n = cs->drag.read->done ? wl_clip_copy_out(cs->drag.read->buf, cs->drag.read->len, out, cap) : 0u;
    pthread_mutex_unlock(&cs->drag.read->mu);
    return n;
}

// Says what would happen to the files here: 0 nothing, 1 copy, 2 move.
uint64_t blood_linux_drag_reply(uint64_t handle, uint32_t want) {
    BORROW_SHELL(s, handle);
    WlClipState *cs = wl_files_state(s);
    if (!cs || !cs->dnd_offer || cs->drag.phase != WL_DRAG_OVER || want > 2u) return 0u;
    if (cs->drag.replied && cs->drag.want == want) return 1u;
    cs->drag.replied = true;
    cs->drag.want = want;
    wl_data_offer_accept(cs->dnd_offer, cs->drag.serial, want ? WL_MIME_URIS : NULL);
    if (cs->mgr_ver >= 3u) {
        // Both are allowed, so that the keys a compositor watches can change it.
        wl_data_offer_set_actions(cs->dnd_offer, want ? WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY | WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE : 0u,
                                  want == 1u ? WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY : want == 2u ? WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE : 0u);
    }
    if (wl_display_flush(s->wl_dpy) < 0 && errno != EAGAIN) shell_die(s);
    return 1u;
}

// The dropped files were taken, or not.
uint64_t blood_linux_drag_end(uint64_t handle, uint32_t taken) {
    BORROW_SHELL(s, handle);
    WlClipState *cs = wl_files_state(s);
    if (!cs || cs->drag.phase != WL_DRAG_DROPPED) return 0u;
    wl_drag_over(cs, taken != 0u);
    if (wl_display_flush(s->wl_dpy) < 0 && errno != EAGAIN) shell_die(s);
    return 1u;
}

// Puts files on the clipboard; programs that only know text get `text`.
uint64_t blood_linux_files_write(uint64_t handle, const uint8_t *list, uint64_t len, const uint8_t *text, uint64_t text_len, uint32_t cut) {
    BORROW_SHELL(s, handle);
    if (!wl_files_state(s) || !list || len == 0u || len > WL_CLIP_MAX || !text || text_len == 0u) return 0u;
    return wl_clip_write(s, text, (size_t)text_len, list, (size_t)len, cut != 0u);
}

static uint8_t *wl_files_receive(LinuxShell *s, WlClipState *cs, const char *mime, size_t *len) {
    *len = 0u;
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0) return NULL;
    (void)fcntl(fds[0], F_SETFL, O_NONBLOCK);
    wl_data_offer_receive(cs->sel_offer, mime, fds[1]);
    close(fds[1]);
    if (!wl_clip_flush_receive(s, fds[0])) return NULL;
    uint8_t *got = wl_clip_read_fd(fds[0], len);
    close(fds[0]);
    return got;
}

// Reads files from the clipboard: `copy` or `cut`, then one address a line. 0 if it holds none or `cap` is too small.
uint64_t blood_linux_files_read(uint64_t handle, uint8_t *out, uint64_t cap) {
    BORROW_SHELL(s, handle);
    WlClipState *cs = wl_files_state(s);
    if (!cs || !out) return 0u;
    if (!wl_clip_dispatch_src_pending(s) || wl_display_dispatch_pending(s->wl_dpy) < 0 || !wayland_wait(s, 0, 0) ||
        !wl_clip_dispatch_src_pending(s) || wl_display_dispatch_pending(s->wl_dpy) < 0) {
        shell_die(s);
        return 0u;
    }
    uint64_t ret = 0u;
    size_t n = 0u;
    pthread_mutex_lock(&g_wl_clip_mu);
    bool mine = cs->owns_sel || cs->has_local;
    uint8_t *got = mine ? wl_files_render(WL_MIME_GNOME, cs->files, cs->files_len, cs->files_cut, &n) : NULL;
    pthread_mutex_unlock(&g_wl_clip_mu);
    if (!mine && cs->sel_offer) {
        if (cs->sel_kinds & WL_FILES_GNOME) {
            got = wl_files_receive(s, cs, WL_MIME_GNOME, &n);
        } else if (cs->sel_kinds & WL_FILES_URIS) {
            size_t mark = 0u, body = 0u;
            uint8_t *kde = (cs->sel_kinds & WL_FILES_KDE) ? wl_files_receive(s, cs, WL_MIME_KDE, &mark) : NULL;
            bool cut = kde && mark > 0u && kde[0] == '1';
            free(kde);
            uint8_t *list = cs->sel_offer ? wl_files_receive(s, cs, WL_MIME_URIS, &body) : NULL;
            if (list && (got = malloc(body + 5u))) {
                n = cut ? 4u : 5u;
                memcpy(got, cut ? "cut\n" : "copy\n", n);
                memcpy(got + n, list, body);
                n += body;
            }
            free(list);
        }
    }
    if (got) ret = wl_clip_copy_out(got, n, out, cap);
    free(got);
    return ret;
}

// Plays one thing at a time. The pipeline and its messages live on one thread; the program sends it lines of
// text and gets lines and pictures back, and hears through one descriptor that there are some.
#define _GNU_SOURCE
#include <pthread.h>
#include <stdbool.h>
#include <string.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <gst/app/gstappsink.h>
#include <gst/audio/streamvolume.h>
#include <gst/gst.h>
#include <gst/pbutils/missing-plugins.h>
#include <gst/tag/tag.h>
#include <gst/video/video.h>

// The flags of playbin3, which no header has.
enum { WITH_VIDEO = 1, WITH_AUDIO = 2, WITH_TEXT = 4, SOFT_VOLUME = 16, DEINTERLACE = 512 };

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static GQueue news = G_QUEUE_INIT;
static int wake = -1;
// Guarded by `mu`: the newest picture, RGBA without gaps, and the one on the cover.
static uint8_t *px;
static size_t px_cap;
static int px_w, px_h;
static bool px_fresh;
static GBytes *cover;
// What is asked for, and where it is. -1 if it is not known.
static int64_t at = -1;

// Only used on the engine's thread.
static GstElement *play, *room;
static GstStreamCollection *streams;
static GstState aim = GST_STATE_NULL;
static bool settled, seeking, live, buffering, again;
static int64_t start_at = -1, next_seek = -1, end_at = -1;
static bool next_exact;
static double rate = 1.0;
static char *chosen[3];

static void ring(void) { uint64_t one = 1; if (write(wake, &one, sizeof one) < 0) { /* already ringing */ } }

// Fields are separated by 0x1f. Texts from files may hold one, so they go through `clean`.
static void tell(const char *format, ...) G_GNUC_PRINTF(1, 2);
static void tell(const char *format, ...) {
    va_list a;
    va_start(a, format);
    char *line = g_strdup_vprintf(format, a);
    va_end(a);
    pthread_mutex_lock(&mu);
    g_queue_push_tail(&news, line);
    pthread_mutex_unlock(&mu);
    ring();
}

static char *clean(const char *s) {
    char *out = g_utf8_make_valid(s ? s : "", -1);
    for (char *c = out; *c; c++) if ((unsigned char)*c < 0x20) *c = ' ';
    return out;
}

// ---- Pictures

static void take(GstSample *sample) {
    GstVideoInfo info;
    GstVideoFrame f;
    GstCaps *caps = sample ? gst_sample_get_caps(sample) : NULL;
    GstBuffer *buf = sample ? gst_sample_get_buffer(sample) : NULL;
    if (!caps || !buf || !gst_video_info_from_caps(&info, caps) || !gst_video_frame_map(&f, &info, buf, GST_MAP_READ)) return;
    int w = GST_VIDEO_FRAME_WIDTH(&f), h = GST_VIDEO_FRAME_HEIGHT(&f), stride = GST_VIDEO_FRAME_PLANE_STRIDE(&f, 0);
    size_t need = (size_t)w * (size_t)h * 4;
    bool first = false;
    pthread_mutex_lock(&mu);
    if (need > px_cap) { px = g_realloc(px, need); px_cap = need; }
    for (int y = 0; y < h; y++) memcpy(px + (size_t)y * (size_t)w * 4, (uint8_t *)GST_VIDEO_FRAME_PLANE_DATA(&f, 0) + (ptrdiff_t)y * stride, (size_t)w * 4);
    px_w = w; px_h = h;
    first = !px_fresh;
    px_fresh = true;
    pthread_mutex_unlock(&mu);
    gst_video_frame_unmap(&f);
    if (first) ring();
}

// On a thread of the pipeline.
static GstFlowReturn on_sample(GstAppSink *sink, gpointer data) {
    GstSample *s = gst_app_sink_pull_sample(sink);
    take(s);
    if (s) gst_sample_unref(s);
    return GST_FLOW_OK;
}
static GstFlowReturn on_preroll(GstAppSink *sink, gpointer data) {
    GstSample *s = gst_app_sink_pull_preroll(sink);
    take(s);
    if (s) gst_sample_unref(s);
    return GST_FLOW_OK;
}

static void set_room(int w, int h) {
    // Larger pictures than the window shows would only cost time.
    GstCaps *c = gst_caps_new_simple("video/x-raw", "format", G_TYPE_STRING, "RGBA", "width", GST_TYPE_INT_RANGE, 1, CLAMP(w, 16, 8192),
        "height", GST_TYPE_INT_RANGE, 1, CLAMP(h, 16, 8192), "pixel-aspect-ratio", GST_TYPE_FRACTION, 1, 1, NULL);
    g_object_set(room, "caps", c, NULL);
    gst_caps_unref(c);
}

// ---- What there is to play

static const char *kind_of(GstStream *s) {
    GstStreamType t = gst_stream_get_stream_type(s);
    return t & GST_STREAM_TYPE_VIDEO ? "video" : t & GST_STREAM_TYPE_AUDIO ? "audio" : t & GST_STREAM_TYPE_TEXT ? "text" : NULL;
}

static int place_of(const char *kind) { return !strcmp(kind, "video") ? 0 : !strcmp(kind, "audio") ? 1 : 2; }

static void tell_streams(void) {
    if (!streams) return;
    tell("tracks");
    for (guint i = 0; i < gst_stream_collection_get_size(streams); i++) {
        GstStream *s = gst_stream_collection_get_stream(streams, i);
        const char *kind = kind_of(s), *id = gst_stream_get_stream_id(s);
        if (!kind || !id) continue;
        GstTagList *tags = gst_stream_get_tags(s);
        char *code = NULL, *title = NULL;
        if (tags) { gst_tag_list_get_string(tags, GST_TAG_LANGUAGE_CODE, &code); gst_tag_list_get_string(tags, GST_TAG_TITLE, &title); gst_tag_list_unref(tags); }
        const char *name = code ? gst_tag_get_language_name(code) : NULL;
        char *a = clean(name ? name : code), *b = clean(title);
        tell("track\x1f%s\x1f%s\x1f%s\x1f%s\x1f%d", kind, id, a, b, chosen[place_of(kind)] && !strcmp(chosen[place_of(kind)], id));
        g_free(a); g_free(b); g_free(code); g_free(title);
    }
}

static void choose(const char *kind, const char *id) {
    int k = place_of(kind);
    g_free(chosen[k]);
    chosen[k] = id && *id ? g_strdup(id) : NULL;
    GList *l = NULL;
    for (int i = 0; i < 3; i++) if (chosen[i]) l = g_list_append(l, chosen[i]);
    if (l) gst_element_send_event(play, gst_event_new_select_streams(l));
    g_list_free(l);
    tell_streams();
}

static void forget(void) {
    gst_clear_object(&streams);
    for (int i = 0; i < 3; i++) g_clear_pointer(&chosen[i], g_free);
    settled = seeking = live = buffering = again = false;
    next_seek = start_at = end_at = -1;
    rate = 1.0;
    pthread_mutex_lock(&mu);
    px_fresh = false;
    at = -1;
    g_clear_pointer(&cover, g_bytes_unref);
    pthread_mutex_unlock(&mu);
}

// ---- Moving around

static bool do_seek(int64_t to, bool exact) {
    GstSeekFlags flags = GST_SEEK_FLAG_FLUSH | (exact ? GST_SEEK_FLAG_ACCURATE : GST_SEEK_FLAG_KEY_UNIT);
    seeking = gst_element_seek(play, rate, GST_FORMAT_TIME, flags, GST_SEEK_TYPE_SET, MAX(to, 0), GST_SEEK_TYPE_NONE, 0);
    return seeking;
}

static void seek(int64_t to, bool exact) {
    if (end_at > 0 && to > end_at) to = end_at;
    // One at a time; of those that come meanwhile only the last counts.
    if (!settled) { start_at = to; return; }
    if (seeking) { next_seek = to; next_exact = exact; return; }
    do_seek(to, exact);
}

static void stay(void) {
    gint64 now = 0;
    if (gst_element_query_position(play, GST_FORMAT_TIME, &now)) seek(now, true);
}

static gboolean on_tick(gpointer data) {
    gint64 now = -1, len = -1;
    if (!settled) return G_SOURCE_CONTINUE;
    if (gst_element_query_duration(play, GST_FORMAT_TIME, &len) && len != end_at) {
        GstQuery *q = gst_query_new_seeking(GST_FORMAT_TIME);
        gboolean can = FALSE;
        if (gst_element_query(play, q)) gst_query_parse_seeking(q, NULL, &can, NULL, NULL);
        gst_query_unref(q);
        end_at = len;
        tell("length\x1f%" G_GINT64_FORMAT "\x1f%d", len, can);
    }
    if (seeking || !gst_element_query_position(play, GST_FORMAT_TIME, &now)) return G_SOURCE_CONTINUE;
    pthread_mutex_lock(&mu);
    bool moved = at != now;
    at = now;
    pthread_mutex_unlock(&mu);
    if (moved) ring();
    return G_SOURCE_CONTINUE;
}

static void tell_state(void) { tell("state\x1f%s", aim == GST_STATE_PLAYING ? "playing" : aim == GST_STATE_PAUSED ? "paused" : "stopped"); }

static void go(GstState to) {
    aim = to;
    // While it waits for the network it stays paused.
    if (gst_element_set_state(play, buffering && to == GST_STATE_PLAYING ? GST_STATE_PAUSED : to) == GST_STATE_CHANGE_NO_PREROLL) live = true;
    tell_state();
}

static void stop(void) { gst_element_set_state(play, GST_STATE_NULL); forget(); aim = GST_STATE_NULL; }

// ---- News from the pipeline

static void on_tags(GstTagList *tags) {
    static const struct { const char *tag, *name; } all[] = {{GST_TAG_TITLE, "title"}, {GST_TAG_ARTIST, "artist"}, {GST_TAG_ALBUM, "album"}};
    for (guint i = 0; i < G_N_ELEMENTS(all); i++) {
        char *v = NULL;
        if (gst_tag_list_get_string(tags, all[i].tag, &v)) { char *c = clean(v); tell("tag\x1f%s\x1f%s", all[i].name, c); g_free(c); }
        g_free(v);
    }
    GstSample *s = NULL;
    if (!gst_tag_list_get_sample(tags, GST_TAG_IMAGE, &s) && !gst_tag_list_get_sample(tags, GST_TAG_PREVIEW_IMAGE, &s)) return;
    GstBuffer *b = gst_sample_get_buffer(s);
    GstMapInfo m;
    if (b && gst_buffer_map(b, &m, GST_MAP_READ)) {
        bool first = false;
        pthread_mutex_lock(&mu);
        if (!cover && m.size < 32u << 20) { cover = g_bytes_new(m.data, m.size); first = true; }
        pthread_mutex_unlock(&mu);
        gst_buffer_unmap(b, &m);
        if (first) tell("cover");
    }
    gst_sample_unref(s);
}

static gboolean on_message(GstBus *bus, GstMessage *m, gpointer data) {
    switch (GST_MESSAGE_TYPE(m)) {
    case GST_MESSAGE_ASYNC_DONE:
        if (aim == GST_STATE_NULL) break;
        seeking = false;
        if (!settled) {
            settled = true;
            tell("open");
            if (start_at > 0) { int64_t to = start_at; start_at = -1; if (do_seek(to, true)) break; }
        }
        if (next_seek >= 0) { int64_t to = next_seek; next_seek = -1; do_seek(to, next_exact); break; }
        on_tick(NULL);
        break;
    case GST_MESSAGE_EOS:
        // The end of something that was just stopped is of no interest.
        if (aim != GST_STATE_NULL) { on_tick(NULL); tell("end"); }
        break;
    case GST_MESSAGE_ERROR: {
        GError *e = NULL;
        char *more = NULL;
        gst_message_parse_error(m, &e, &more);
        char *c = clean(e ? e->message : "");
        if (aim != GST_STATE_NULL) { stop(); tell("broken\x1f%s", c); }
        g_free(c); g_free(more); g_clear_error(&e);
        break;
    }
    case GST_MESSAGE_ELEMENT:
        if (gst_is_missing_plugin_message(m)) { char *d = gst_missing_plugin_message_get_description(m), *c = clean(d); tell("missing\x1f%s", c); g_free(c); g_free(d); }
        break;
    case GST_MESSAGE_BUFFERING: {
        int n = 0;
        gst_message_parse_buffering(m, &n);
        if (live || aim == GST_STATE_NULL) break;
        bool wait = n < 100;
        if (wait != buffering) { buffering = wait; if (aim == GST_STATE_PLAYING) gst_element_set_state(play, wait ? GST_STATE_PAUSED : GST_STATE_PLAYING); }
        tell("filled\x1f%d", n);
        break;
    }
    case GST_MESSAGE_CLOCK_LOST:
        if (aim == GST_STATE_PLAYING) { gst_element_set_state(play, GST_STATE_PAUSED); gst_element_set_state(play, GST_STATE_PLAYING); }
        break;
    case GST_MESSAGE_LATENCY: gst_bin_recalculate_latency(GST_BIN(play)); break;
    case GST_MESSAGE_TAG: { GstTagList *t = NULL; gst_message_parse_tag(m, &t); if (aim != GST_STATE_NULL) on_tags(t); gst_tag_list_unref(t); break; }
    case GST_MESSAGE_STREAM_COLLECTION: {
        GstStreamCollection *c = NULL;
        gst_message_parse_stream_collection(m, &c);
        // Each part of the pipeline tells its own; the whole is the one that counts.
        if (c && aim != GST_STATE_NULL) { gst_object_replace((GstObject **)&streams, GST_OBJECT(c)); tell_streams(); }
        if (c) gst_object_unref(c);
        break;
    }
    case GST_MESSAGE_STREAMS_SELECTED: {
        GstStreamCollection *c = NULL;
        gst_message_parse_streams_selected(m, &c);
        if (c && aim != GST_STATE_NULL) {
            gst_object_replace((GstObject **)&streams, GST_OBJECT(c));
            for (int i = 0; i < 3; i++) g_clear_pointer(&chosen[i], g_free);
            for (guint i = 0; i < gst_message_streams_selected_get_size(m); i++) {
                GstStream *s = gst_message_streams_selected_get_stream(m, i);
                const char *kind = s ? kind_of(s) : NULL;
                if (kind) { int k = place_of(kind); g_free(chosen[k]); chosen[k] = g_strdup(gst_stream_get_stream_id(s)); }
                if (s) gst_object_unref(s);
            }
            tell_streams();
        }
        if (c) gst_object_unref(c);
        break;
    }
    default: break;
    }
    return G_SOURCE_CONTINUE;
}

// What is open, and the tracks to open it with if somebody chose them. They only change while nothing plays.
static char *now_uri, *now_sub, *want[3];
static bool wanted;

// Chooses the tracks before they start, on a thread of the pipeline. Subtitles that nobody asked for and that the
// file does not want shown from the start stay away.
static GstBusSyncReply on_sync(GstBus *bus, GstMessage *m, gpointer data) {
    if (GST_MESSAGE_TYPE(m) != GST_MESSAGE_STREAM_COLLECTION) return GST_BUS_PASS;
    GstStreamCollection *c = NULL;
    gst_message_parse_stream_collection(m, &c);
    if (!c) return GST_BUS_PASS;
    const char *pick[3] = {NULL, NULL, NULL};
    bool words = false, sure[3] = {false, false, false};
    for (guint i = 0; i < gst_stream_collection_get_size(c); i++) {
        GstStream *s = gst_stream_collection_get_stream(c, i);
        const char *kind = kind_of(s), *id = gst_stream_get_stream_id(s);
        if (!kind || !id) continue;
        int k = place_of(kind);
        bool first = gst_stream_get_stream_flags(s) & GST_STREAM_FLAG_SELECT;
        if (wanted) { if (want[k] && !strcmp(want[k], id)) pick[k] = id; continue; }
        if (!strcmp(kind, "text")) { words = true; if (!first) continue; }
        if (!pick[k] || (first && !sure[k])) { pick[k] = id; sure[k] = first; }
    }
    if (wanted || (words && !(now_sub && *now_sub))) {
        GList *l = NULL;
        for (int i = 0; i < 3; i++) if (pick[i]) l = g_list_append(l, (char *)pick[i]);
        if (l) gst_element_send_event(play, gst_event_new_select_streams(l));
        g_list_free(l);
    }
    gst_object_unref(c);
    return GST_BUS_PASS;
}

static void want_nothing(void) {
    wanted = false;
    for (int i = 0; i < 3; i++) g_clear_pointer(&want[i], g_free);
}

static void do_open(const char *uri, const char *sub, int64_t from, bool run) {
    stop();
    if (uri != now_uri) { g_free(now_uri); g_free(now_sub); now_uri = g_strdup(uri); now_sub = g_strdup(sub); }
    g_object_set(play, "uri", uri, "suburi", sub && *sub ? sub : NULL, NULL);
    start_at = from;
    buffering = false;
    go(run ? GST_STATE_PLAYING : GST_STATE_PAUSED);
}

static void pick_track(const char *kind, const char *id) {
    gint64 now = 0;
    if (aim != GST_STATE_PAUSED || !settled || live || !gst_element_query_position(play, GST_FORMAT_TIME, &now)) { choose(kind, id); return; }
    // While it is paused nothing flows and the change would get stuck: it opens once more, where it is.
    char *keep[3];
    double speed = rate;
    for (int i = 0; i < 3; i++) keep[i] = g_strdup(i == place_of(kind) ? (*id ? id : NULL) : chosen[i]);
    stop();
    want_nothing();
    wanted = true;
    memcpy(want, keep, sizeof want);
    do_open(now_uri, now_sub, now, false);
    rate = speed;
}

static gboolean on_command(gpointer data) {
    char **a = data;
    guint n = g_strv_length(a);
#define D(i) (n > (i) ? g_ascii_strtod(a[i], NULL) : 0.0)
#define N(i) (n > (i) ? g_ascii_strtoll(a[i], NULL, 10) : 0)
    if (!strcmp(a[0], "open") && n > 4) { stop(); want_nothing(); do_open(a[1], a[2], N(3), N(4)); }
    else if (!strcmp(a[0], "room")) set_room((int)N(1), (int)N(2));
    else if (!strcmp(a[0], "volume")) gst_stream_volume_set_volume(GST_STREAM_VOLUME(play), GST_STREAM_VOLUME_FORMAT_CUBIC, CLAMP(D(1), 0.0, 1.0));
    else if (!strcmp(a[0], "mute")) gst_stream_volume_set_mute(GST_STREAM_VOLUME(play), N(1) != 0);
    else if (!strcmp(a[0], "stop")) { stop(); tell_state(); }
    else if (aim == GST_STATE_NULL) { /* nothing is open */ }
    else if (!strcmp(a[0], "play")) go(GST_STATE_PLAYING);
    else if (!strcmp(a[0], "pause")) go(GST_STATE_PAUSED);
    else if (!strcmp(a[0], "seek")) seek(N(1), N(2));
    else if (!strcmp(a[0], "rate")) { rate = CLAMP(D(1), 0.25, 4.0); stay(); }
    else if (!strcmp(a[0], "track") && n > 2) pick_track(a[1], a[2]);
    g_strfreev(a);
    return G_SOURCE_REMOVE;
}

static void *work(void *data) {
    GError *e = NULL;
    if (!gst_init_check(NULL, NULL, &e)) { tell("dead\x1f%s", e ? e->message : ""); g_clear_error(&e); return NULL; }
    play = gst_element_factory_make("playbin3", NULL);
    // Only plain pictures at the front, or subtitles would come beside them instead of in them.
    GstElement *bin = gst_parse_bin_from_description("capsfilter caps=video/x-raw ! videoconvertscale name=first add-borders=false ! capsfilter name=room ! appsink name=sink max-buffers=2 drop=true enable-last-sample=false", TRUE, &e);
    if (!play || !bin) { tell("dead\x1f%s", e ? e->message : "playbin3"); g_clear_error(&e); return NULL; }
    room = gst_bin_get_by_name(GST_BIN(bin), "room");
    set_room(1920, 1080);
    GstElement *sink = gst_bin_get_by_name(GST_BIN(bin), "sink");
    GstAppSinkCallbacks calls = {.new_preroll = on_preroll, .new_sample = on_sample};
    gst_app_sink_set_callbacks(GST_APP_SINK(sink), &calls, NULL, NULL);
    gst_object_unref(sink);
    // Keeps voices as high as they are at another speed.
    GstElement *tempo = gst_element_factory_make("scaletempo", NULL);
    g_object_set(play, "video-sink", bin, "flags", WITH_VIDEO | WITH_AUDIO | WITH_TEXT | SOFT_VOLUME | DEINTERLACE, "subtitle-font-desc", "Sans 18", "buffer-duration", (gint64)(5 * GST_SECOND), NULL);
    if (tempo) g_object_set(play, "audio-filter", tempo, NULL);
    GstBus *bus = gst_element_get_bus(play);
    gst_bus_set_sync_handler(bus, on_sync, NULL, NULL);
    gst_bus_add_watch(bus, on_message, NULL);
    gst_object_unref(bus);
    g_timeout_add(200, on_tick, NULL);
    char *v = gst_version_string();
    tell("ready\x1f%s", v);
    g_free(v);
    g_main_loop_run(g_main_loop_new(NULL, FALSE));
    return NULL;
}

int32_t bloody_media_start(void) {
    if (wake >= 0) return wake;
    wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    pthread_t t;
    if (wake < 0 || pthread_create(&t, NULL, work, NULL)) return -1;
    pthread_detach(t);
    return wake;
}

void bloody_media_send(const uint8_t *text, uint64_t len) {
    char *line = g_strndup((const char *)text, len);
    if (g_str_has_prefix(line, "open")) { pthread_mutex_lock(&mu); at = -1; px_fresh = false; pthread_mutex_unlock(&mu); }
    // Not g_main_context_invoke: before the thread runs its loop, that would call us right here.
    GSource *s = g_idle_source_new();
    g_source_set_priority(s, G_PRIORITY_DEFAULT);
    g_source_set_callback(s, on_command, g_strsplit(line, "\x1f", -1), NULL);
    g_source_attach(s, NULL);
    g_source_unref(s);
    g_free(line);
}

// Copies the next message. 0 if there is none; the size needed, negative, if it does not fit.
int64_t bloody_media_next(uint8_t *out, uint64_t cap) {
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

int64_t bloody_media_at(void) {
    pthread_mutex_lock(&mu);
    int64_t r = at;
    pthread_mutex_unlock(&mu);
    return r;
}

// Copies the newest picture if it was not fetched before. Without room, only tells its size.
int64_t bloody_media_frame(uint8_t *out, uint64_t cap, int32_t *w, int32_t *h) {
    int64_t r = 0;
    pthread_mutex_lock(&mu);
    if (px_fresh) {
        size_t need = (size_t)px_w * (size_t)px_h * 4;
        *w = px_w; *h = px_h;
        if (need <= cap) { memcpy(out, px, need); px_fresh = false; }
        r = (int64_t)need;
    }
    pthread_mutex_unlock(&mu);
    return r;
}

// The same for the picture on the cover, a file in some format.
int64_t bloody_media_cover(uint8_t *out, uint64_t cap) {
    pthread_mutex_lock(&mu);
    size_t n = 0;
    const void *d = cover ? g_bytes_get_data(cover, &n) : NULL;
    if (d && n <= cap) memcpy(out, d, n);
    pthread_mutex_unlock(&mu);
    return (int64_t)n;
}

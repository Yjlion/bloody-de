// The program that does the work on an archive, so that the window never waits and can stop it at any time.
// It reads a password and a list from its input, each ended by a zero byte and the list by an empty item, and
// answers in lines whose first letter says what they are; 0x1f is between their parts:
//   K encrypted              what the archive is, once it has been looked through
//   E number kind size time path    an entry: `d` folder, `f` file, `l` link
//   B path                   an entry that would lead out of the folder, and is left out
//   P done total name        how far it is
//   M path                   could not be read or written
//   X why text               it failed: password, encrypted, unknown, damaged, space, denied, missing, name
//   D path                   it is done
#define _GNU_SOURCE
#include <archive.h>
#include <archive_entry.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <fts.h>
#include <ftw.h>
#include <iconv.h>
#include <limits.h>
#include <locale.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MAX_WORDS 16

static char part[PATH_MAX];      // What is being made, and goes away again if the work stops.
static bool part_is_dir;
static char *password = "";
static char **items;
static size_t item_count;

static int drop_one(const char *path, const struct stat *st, int kind, struct FTW *at) { (void)st; (void)kind; (void)at; return remove(path); }

static _Noreturn void leave(int code) {
    if (part[0] && part_is_dir) { if (chdir("/")) {} nftw(part, drop_one, 32, FTW_DEPTH | FTW_PHYS); }
    else if (part[0]) unlink(part);
    _exit(code);
}

// Everything that was said but not sent yet. Nobody listening any more means to stop.
static char said[65536];
static size_t said_len;

static void flush(void) {
    for (size_t at = 0; at < said_len;) {
        ssize_t n = write(1, said + at, said_len - at);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) leave(1);
        at += (size_t)n;
    }
    said_len = 0;
}

static void put(const char *s, size_t n) {
    while (n > 0) {
        if (said_len == sizeof said) flush();
        size_t k = sizeof said - said_len < n ? sizeof said - said_len : n;
        memcpy(said + said_len, s, k);
        said_len += k; s += k; n -= k;
    }
}

// The last part is a name, in which control characters would break the line.
static void say(char kind, const char *name, const char *format, ...) {
    char head[256];
    va_list v;
    va_start(v, format);
    int n = vsnprintf(head, sizeof head, format, v);
    va_end(v);
    put(&kind, 1);
    put("\x1f", 1);
    put(head, n < 0 ? 0 : (size_t)n < sizeof head ? (size_t)n : sizeof head - 1);
    for (const char *c = name; *c; c++) { char x = (unsigned char)*c < 32 || *c == 127 ? '?' : *c; put(&x, 1); }
    put("\n", 1);
}

static _Noreturn void fail(const char *why, const char *text) { say('X', text ? text : "", "%s\x1f", why); flush(); leave(1); }

static const char *why_errno(int e) {
    return e == ENOSPC || e == EDQUOT || e == EFBIG ? "space" : e == EACCES || e == EPERM || e == EROFS ? "denied" : e == ENOENT || e == ENOTDIR ? "missing" : NULL;
}

static _Noreturn void fail_archive(struct archive *a) {
    const char *t = archive_error_string(a);
    if (!t) t = "";
    if (strcasestr(t, "passphrase")) fail("password", password[0] ? "wrong" : "");
    if (strcasestr(t, "encrypt") || strcasestr(t, "crypto")) fail("encrypted", t);
    if (strcasestr(t, "unrecognized")) fail("unknown", t);
    const char *why = why_errno(archive_errno(a));
    fail(why ? why : "damaged", t);
}

static void progress(uint64_t done, uint64_t total, const char *name) {
    static struct timespec last;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    if (last.tv_sec && (now.tv_sec - last.tv_sec) * 1000 + (now.tv_nsec - last.tv_nsec) / 1000000 < 120) return;
    last = now;
    say('P', name, "%llu\x1f%llu\x1f", (unsigned long long)done, (unsigned long long)total);
    flush();
}

static bool is_utf8(const char *s) {
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        int more = *p < 0x80 ? 0 : *p >= 0xC2 && *p < 0xE0 ? 1 : *p >= 0xE0 && *p < 0xF0 ? 2 : *p >= 0xF0 && *p < 0xF5 ? 3 : -1;
        if (more < 0) return false;
        for (p++; more > 0; more--, p++) if ((*p & 0xC0) != 0x80) return false;
    }
    return true;
}

// Old zip files hold names in the letters of DOS.
static char *readable(const char *raw) {
    if (!raw) return NULL;
    if (is_utf8(raw)) return strdup(raw);
    size_t in = strlen(raw), out = in * 4, room = out;
    char *buf = calloc(out + 1, 1), *to = buf, *from = (char *)(uintptr_t)raw;
    iconv_t c = iconv_open("UTF-8", "CP437");
    if (!buf) return NULL;
    if (c == (iconv_t)-1 || iconv(c, &from, &in, &to, &room) == (size_t)-1) { free(buf); buf = strdup(raw); }
    if (c != (iconv_t)-1) iconv_close(c);
    return buf;
}

// Without `/` and `./` at the start and `/` at the end. NULL if it would lead out of the folder.
static char *inside(char *p) {
    if (!p) return NULL;
    for (;;) {
        if (p[0] == '/') p++;
        else if (p[0] == '.' && p[1] == '/') p += 2;
        else break;
    }
    size_t n = strlen(p);
    while (n > 0 && (p[n - 1] == '/' || (p[n - 1] == '.' && n > 1 && p[n - 2] == '/'))) p[--n] = 0;
    for (char *w = p; *w;) {
        size_t k = strcspn(w, "/");
        if (k == 2 && w[0] == '.' && w[1] == '.') return NULL;
        w += k;
        while (*w == '/') w++;
    }
    return p;
}

static bool ends(const char *s, const char *tail) { size_t a = strlen(s), b = strlen(tail); return a > b && strcasecmp(s + a - b, tail) == 0; }

static const char *base(const char *path) { const char *c = strrchr(path, '/'); return c ? c + 1 : path; }

static const char *const PACKED[] = { ".gz", ".bz2", ".xz", ".lzma", ".zst", ".lz4", ".lz", ".Z" };

// The name without what says it is an archive.
static void stem(char *out, size_t cap, const char *path) {
    snprintf(out, cap, "%s", base(path));
    for (size_t i = 0; i < sizeof PACKED / sizeof *PACKED; i++) if (ends(out, PACKED[i])) { out[strlen(out) - strlen(PACKED[i])] = 0; if (ends(out, ".tar")) out[strlen(out) - 4] = 0; return; }
    char *dot = strrchr(out, '.');
    if (dot && dot != out) *dot = 0;
}

static struct archive *open_it(const char *path, struct archive **keep) {
    struct archive *a = archive_read_new();
    if (!a) fail("space", "");
    // Not every filter and format there is: some start other programs or read other files.
    archive_read_support_filter_gzip(a); archive_read_support_filter_bzip2(a); archive_read_support_filter_xz(a); archive_read_support_filter_lzma(a);
    archive_read_support_filter_lzip(a); archive_read_support_filter_zstd(a); archive_read_support_filter_lz4(a); archive_read_support_filter_compress(a); archive_read_support_filter_rpm(a);
    archive_read_support_format_zip(a); archive_read_support_format_tar(a); archive_read_support_format_gnutar(a); archive_read_support_format_7zip(a); archive_read_support_format_rar(a); archive_read_support_format_rar5(a);
    archive_read_support_format_cab(a); archive_read_support_format_iso9660(a); archive_read_support_format_cpio(a); archive_read_support_format_ar(a); archive_read_support_format_xar(a); archive_read_support_format_lha(a);
    // One packed file holds no names.
    for (size_t i = 0; i < sizeof PACKED / sizeof *PACKED; i++) if (ends(path, PACKED[i])) { char rest[PATH_MAX]; snprintf(rest, sizeof rest, "%s", path); rest[strlen(rest) - strlen(PACKED[i])] = 0; if (!ends(rest, ".tar")) archive_read_support_format_raw(a); }
    if (password[0]) archive_read_add_passphrase(a, password);
    *keep = a;
    if (archive_read_open_filename(a, path, 65536) != ARCHIVE_OK) fail_archive(a);
    return a;
}

// The next entry and its name, NULL at the end. `*name` is NULL if it leads out of the folder; free `*hold`.
static struct archive_entry *next(struct archive *a, const char *path, char **hold, char **name) {
    struct archive_entry *e;
    int r;
    while ((r = archive_read_next_header(a, &e)) == ARCHIVE_RETRY) {}
    if (r == ARCHIVE_EOF) return NULL;
    if (r < ARCHIVE_WARN) fail_archive(a);
    if (archive_format(a) == ARCHIVE_FORMAT_RAW) {
        // Without any packing this would be just any file.
        if (archive_filter_count(a) < 2) fail("unknown", "");
        char s[PATH_MAX];
        stem(s, sizeof s, path);
        *hold = strdup(s);
    } else {
        const char *raw = archive_entry_pathname(e);
        *hold = readable(raw ? raw : archive_entry_pathname_utf8(e));
    }
    *name = inside(*hold);
    return e;
}

static uint64_t size_of(const char *path) { struct stat st; return stat(path, &st) ? 0 : (uint64_t)st.st_size; }

static void list(const char *path) {
    struct archive *a;
    open_it(path, &a);
    uint64_t total = size_of(path), i = 0;
    bool locked = false;
    char *hold, *name;
    struct archive_entry *e;
    for (; (e = next(a, path, &hold, &name)); i++) {
        locked |= archive_entry_is_encrypted(e) != 0;
        if (!name) say('B', hold ? hold : "?", "%s", "");
        else if (name[0] && strcmp(name, ".")) {
            char kind = archive_entry_filetype(e) == AE_IFDIR ? 'd' : archive_entry_filetype(e) == AE_IFLNK ? 'l' : 'f';
            say('E', name, "%llu\x1f%c\x1f%lld\x1f%lld\x1f", (unsigned long long)i, kind, (long long)(archive_entry_size_is_set(e) ? archive_entry_size(e) : 0), (long long)(archive_entry_mtime_is_set(e) ? archive_entry_mtime(e) : 0));
        }
        progress((uint64_t)archive_filter_bytes(a, -1), total, name ? name : "");
        free(hold);
    }
    if (archive_read_has_encrypted_entries(a) > 0) locked = true;
    say('K', "", "%d", locked);
    archive_read_free(a);
}

static bool wanted(uint64_t i) {
    if (item_count == 0) return true;
    // The numbers come in order, and so do the entries.
    static size_t at;
    while (at < item_count && strtoull(items[at], NULL, 10) < i) at++;
    return at < item_count && strtoull(items[at], NULL, 10) == i;
}

// Reads what is in an entry, and writes it if there is somewhere to. False if only this entry is lost.
static bool pass(struct archive *a, struct archive *out, uint64_t total, const char *name) {
    const void *b;
    size_t n;
    la_int64_t at;
    bool good = true;
    for (;;) {
        int r = archive_read_data_block(a, &b, &n, &at);
        if (r == ARCHIVE_EOF) return good;
        if (r == ARCHIVE_RETRY) continue;
        if (r < ARCHIVE_WARN) fail_archive(a);
        if (out && good && archive_write_data_block(out, b, n, at) < ARCHIVE_WARN) {
            if (why_errno(archive_errno(out))) fail_archive(out);
            good = false;
        }
        progress((uint64_t)archive_filter_bytes(a, -1), total, name);
    }
}

static void test(const char *path) {
    struct archive *a;
    open_it(path, &a);
    char *hold, *name;
    while (next(a, path, &hold, &name)) { pass(a, NULL, size_of(path), name ? name : ""); free(hold); }
    archive_read_free(a);
    say('D', "", "%s", "");
}

// Gives `from` the name `name` in `dir`, or the next free one. What is there already stays.
static void settle(const char *from, const char *dir, const char *name, char *to, size_t cap) {
    const char *dot = strrchr(name, '.');
    struct stat own;
    if (dot == name || (lstat(from, &own) == 0 && S_ISDIR(own.st_mode))) dot = NULL;
    if (dot && dot - name > 4 && !strncasecmp(dot - 4, ".tar", 4)) dot -= 4;
    for (int n = 1; n < 10000; n++) {
        if (n == 1) snprintf(to, cap, "%s/%s", dir, name);
        else if (dot) snprintf(to, cap, "%s/%.*s (%d)%s", dir, (int)(dot - name), name, n, dot);
        else snprintf(to, cap, "%s/%s (%d)", dir, name, n);
        if (renameat2(AT_FDCWD, from, AT_FDCWD, to, RENAME_NOREPLACE) == 0) return;
        if (errno == EINVAL || errno == ENOSYS) {
            // Some servers and old disks cannot do both at once.
            struct stat st;
            if (lstat(to, &st) == 0) continue;
            if (rename(from, to) == 0) return;
        }
        if (errno != EEXIST && errno != ENOTEMPTY) { const char *why = why_errno(errno); fail(why ? why : "denied", strerror(errno)); }
    }
    fail("name", name);
}

static mode_t mask(void) { mode_t m = umask(0); umask(m); return m; }

static void extract(const char *path, const char *dir, const char *strip) {
    struct archive *a, *out = archive_write_disk_new();
    if (!out) fail("space", "");
    open_it(path, &a);
    uint64_t total = size_of(path), i = 0;
    size_t cut = strlen(strip);
    if ((size_t)snprintf(part, sizeof part, "%s/.bloody-extract-XXXXXX", dir) >= sizeof part) { part[0] = 0; fail("name", dir); }
    if (!mkdtemp(part)) { int e = errno; part[0] = 0; const char *why = why_errno(e); fail(why ? why : "denied", strerror(e)); }
    part_is_dir = true;
    if (chdir(part)) fail("denied", strerror(errno));
    // Names are checked here as well, and nothing is written through a link.
    archive_write_disk_set_options(out, ARCHIVE_EXTRACT_TIME | ARCHIVE_EXTRACT_SECURE_NODOTDOT | ARCHIVE_EXTRACT_SECURE_SYMLINKS | ARCHIVE_EXTRACT_SECURE_NOABSOLUTEPATHS);
    char *hold, *name;
    struct archive_entry *e;
    for (; (e = next(a, path, &hold, &name)); i++, free(hold)) {
        if (!wanted(i)) { progress((uint64_t)archive_filter_bytes(a, -1), total, ""); continue; }
        if (!name) { say('B', hold ? hold : "?", "%s", ""); continue; }
        if (!name[0] || !strcmp(name, ".")) continue;
        char *to = name;
        if (cut) { if (strncmp(name, strip, cut) || name[cut] != '/') continue; to = name + cut + 1; }
        const char *link = archive_entry_hardlink(e);
        char *link_hold = NULL;
        if (link) {
            link_hold = readable(link);
            char *l = inside(link_hold);
            if (l && cut) l = strncmp(l, strip, cut) || l[cut] != '/' ? NULL : l + cut + 1;
            if (!l || !l[0]) { say(l ? 'M' : 'B', name, "%s", ""); free(link_hold); continue; }
            archive_entry_set_hardlink(e, l);
        }
        free(link_hold);
        // Devices and the like have no place in somebody's folder.
        unsigned type = archive_entry_filetype(e);
        if (archive_format(a) == ARCHIVE_FORMAT_RAW) { type = AE_IFREG; archive_entry_set_filetype(e, type); archive_entry_set_perm(e, 0666); }
        if (type != AE_IFREG && type != AE_IFDIR && type != AE_IFLNK && !link) { say('B', name, "%s", ""); continue; }
        archive_entry_set_pathname(e, to);
        // Nobody gets a folder they cannot delete, nor a program that runs as somebody else.
        // A starter has to be made executable by hand before it runs anything.
        mode_t perm = (archive_entry_perm(e) & 0777) | (type == AE_IFDIR ? 0700 : 0600);
        archive_entry_set_perm(e, type != AE_IFDIR && ends(to, ".desktop") ? perm & ~0111u : perm);
        int r = archive_write_header(out, e);
        if (r < ARCHIVE_WARN) {
            const char *t = archive_error_string(out);
            if (t && (strstr(t, "symlink") || strstr(t, "Path contains"))) { say('B', name, "%s", ""); continue; }
            if (r == ARCHIVE_FATAL || (why_errno(archive_errno(out)) && strcmp(why_errno(archive_errno(out)), "space") == 0)) fail_archive(out);
            say('M', name, "%s", "");
            continue;
        }
        if (type == AE_IFREG && !pass(a, out, total, name)) say('M', name, "%s", "");
        if (archive_write_finish_entry(out) < ARCHIVE_WARN) { if (archive_errno(out) == ENOSPC) fail_archive(out); say('M', name, "%s", ""); }
        progress((uint64_t)archive_filter_bytes(a, -1), total, name);
    }
    archive_read_free(a);
    if (archive_write_close(out) < ARCHIVE_WARN) fail_archive(out);
    archive_write_free(out);

    // One file or folder stands for itself; several get a folder with the archive's name.
    DIR *d = opendir(part);
    char only[NAME_MAX + 1] = "", to[PATH_MAX], from[PATH_MAX + NAME_MAX + 2];
    size_t n = 0;
    for (struct dirent *x; d && (x = readdir(d));) if (strcmp(x->d_name, ".") && strcmp(x->d_name, "..")) { snprintf(only, sizeof only, "%s", x->d_name); n++; }
    if (d) closedir(d);
    if (chdir("/")) {}
    if (n == 0) { say('D', "", "%s", ""); return; }
    if (n == 1) {
        snprintf(from, sizeof from, "%s/%s", part, only);
        settle(from, dir, only, to, sizeof to);
    } else {
        char s[PATH_MAX];
        stem(s, sizeof s, path);
        chmod(part, 0777 & ~mask());
        settle(part, dir, s, to, sizeof to);
        part[0] = 0;
    }
    say('D', to, "%s", "");
}

static int by_name(const FTSENT **a, const FTSENT **b) { return strcmp((*a)->fts_name, (*b)->fts_name); }

static void create(const char *path, const char *format, bool replace) {
    static const struct { const char *name; int (*format)(struct archive *); int (*filter)(struct archive *); } KINDS[] = {
        { "zip", archive_write_set_format_zip, NULL }, { "7z", archive_write_set_format_7zip, NULL }, { "tar", archive_write_set_format_pax_restricted, NULL },
        { "tar.gz", archive_write_set_format_pax_restricted, archive_write_add_filter_gzip }, { "tar.xz", archive_write_set_format_pax_restricted, archive_write_add_filter_xz },
        { "tar.zst", archive_write_set_format_pax_restricted, archive_write_add_filter_zstd }, { "tar.bz2", archive_write_set_format_pax_restricted, archive_write_add_filter_bzip2 } };
    struct archive *a = archive_write_new();
    if (!a) fail("space", "");
    bool known = false;
    for (size_t i = 0; i < sizeof KINDS / sizeof *KINDS; i++) if (!strcmp(KINDS[i].name, format)) { known = true; KINDS[i].format(a); if (KINDS[i].filter) KINDS[i].filter(a); }
    if (!known) fail("unknown", format);
    if (password[0]) {
        // Only zip files can have a password here. Nothing is packed openly by mistake.
        if (strcmp(format, "zip") || archive_write_set_options(a, "zip:encryption=aes256") != ARCHIVE_OK || archive_write_set_passphrase(a, password) != ARCHIVE_OK) fail("encrypted", "");
    }
    char dir[PATH_MAX], to[PATH_MAX];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (!slash) fail("missing", path);
    *slash = 0;
    if ((size_t)snprintf(part, sizeof part, "%s/.bloody-archive-XXXXXX", dir) >= sizeof part) { part[0] = 0; fail("name", path); }
    int fd = mkstemp(part);
    if (fd < 0) { int e = errno; part[0] = 0; const char *why = why_errno(e); fail(why ? why : "denied", strerror(e)); }
    struct stat own;
    fstat(fd, &own);
    // What everything takes, for showing how far it is.
    uint64_t total = 0, done = 0;
    FTSENT *f;
    FTS *t = fts_open(items, FTS_PHYSICAL | FTS_NOCHDIR, NULL);
    while (t && (f = fts_read(t))) if (f->fts_info == FTS_F) { total += (uint64_t)f->fts_statp->st_size; progress(0, 0, f->fts_name); }
    if (t) fts_close(t);
    if (archive_write_open_fd(a, fd) != ARCHIVE_OK) fail_archive(a);
    static char buf[131072];
    for (size_t k = 0; k < item_count; k++) {
        char *one[2] = { items[k], NULL };
        // Names in the archive begin at the folder the files are in.
        size_t lead = (size_t)(base(items[k]) - items[k]);
        t = fts_open(one, FTS_PHYSICAL | FTS_NOCHDIR, by_name);
        while (t && (f = fts_read(t))) {
            if (f->fts_info == FTS_DP) continue;
            if (f->fts_info == FTS_DNR || f->fts_info == FTS_ERR || f->fts_info == FTS_NS) { say('M', f->fts_path, "%s", ""); continue; }
            const struct stat *st = f->fts_statp;
            if (st->st_dev == own.st_dev && st->st_ino == own.st_ino) continue;
            if (!S_ISREG(st->st_mode) && !S_ISDIR(st->st_mode) && !S_ISLNK(st->st_mode)) { say('M', f->fts_path, "%s", ""); continue; }
            int in = -1;
            if (S_ISREG(st->st_mode) && (in = open(f->fts_path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC)) < 0) { say('M', f->fts_path, "%s", ""); continue; }
            struct archive_entry *e = archive_entry_new();
            // Without who it belongs to: that helps nobody elsewhere.
            archive_entry_set_pathname(e, f->fts_path + lead);
            archive_entry_set_filetype(e, st->st_mode & S_IFMT);
            archive_entry_set_perm(e, st->st_mode & 0777);
            archive_entry_set_mtime(e, st->st_mtim.tv_sec, 0);
            archive_entry_set_size(e, S_ISREG(st->st_mode) ? st->st_size : 0);
            if (S_ISLNK(st->st_mode)) {
                ssize_t n = readlink(f->fts_path, to, sizeof to - 1);
                to[n < 0 ? 0 : n] = 0;
                archive_entry_set_symlink(e, to);
            }
            int r = archive_write_header(a, e);
            if (r == ARCHIVE_FATAL) fail_archive(a);
            if (r < ARCHIVE_WARN) say('M', f->fts_path, "%s", "");
            else if (in >= 0) {
                off_t left = st->st_size;
                while (left > 0) {
                    ssize_t n = read(in, buf, left < (off_t)sizeof buf ? (size_t)left : sizeof buf);
                    // A file that got shorter meanwhile is filled up with zeros.
                    if (n <= 0) { say('M', f->fts_path, "%s", ""); break; }
                    if (archive_write_data(a, buf, (size_t)n) < 0) fail_archive(a);
                    left -= n;
                    done += (uint64_t)n;
                    progress(done, total, f->fts_path + lead);
                }
            }
            if (in >= 0) close(in);
            archive_entry_free(e);
        }
        if (t) fts_close(t);
    }
    if (archive_write_close(a) != ARCHIVE_OK) fail_archive(a);
    archive_write_free(a);
    fchmod(fd, 0666 & ~mask());
    if (fsync(fd) && why_errno(errno)) fail(why_errno(errno), strerror(errno));
    close(fd);
    if (replace) { if (rename(part, path)) { const char *why = why_errno(errno); fail(why ? why : "denied", strerror(errno)); } snprintf(to, sizeof to, "%s", path); }
    else settle(part, dir, base(path), to, sizeof to);
    part[0] = 0;
    say('D', to, "%s", "");
}

static void read_input(void) {
    size_t cap = 65536, n = 0;
    char *in = malloc(cap);
    for (;;) {
        if (!in) fail("space", "");
        // The password ends at the first zero, and the list at an empty item.
        char *first = memchr(in, 0, n);
        if (first && ((size_t)(first - in) + 1 < n) && (first[1] == 0 || memmem(first + 1, n - (size_t)(first - in) - 1, "\0", 2))) break;
        if (n == cap) in = realloc(in, cap *= 2);
        ssize_t r = in ? read(0, in + n, cap - n) : 0;
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) leave(1);
        n += (size_t)r;
    }
    password = in;
    char *p = in + strlen(in) + 1;
    size_t room = 16;
    items = malloc(room * sizeof *items);
    while (items && *p) {
        if (item_count + 2 > room) items = realloc(items, (room *= 2) * sizeof *items);
        if (items) items[item_count++] = p;
        p += strlen(p) + 1;
    }
    if (!items) fail("space", "");
    items[item_count] = NULL;
}

// `args` are zero-ended words: list ARCHIVE, test ARCHIVE, extract ARCHIVE FOLDER STRIP, create ARCHIVE FORMAT replace|keep.
int32_t bloody_archive_worker(const uint8_t *args, uint64_t len) {
    const char *w[MAX_WORDS] = { 0 };
    int n = 0;
    if (len == 0 || args[len - 1]) return 2;
    for (uint64_t at = 0; at < len && n < MAX_WORDS; at += strlen((const char *)args + at) + 1) w[n++] = (const char *)args + at;
    signal(SIGPIPE, SIG_IGN);
    // Names are UTF-8 whatever the language.
    if (!setlocale(LC_CTYPE, "C.UTF-8")) setlocale(LC_CTYPE, "");
    read_input();
    if (n == 2 && !strcmp(w[0], "list")) list(w[1]);
    else if (n == 2 && !strcmp(w[0], "test")) test(w[1]);
    else if (n == 4 && !strcmp(w[0], "extract")) extract(w[1], w[2], w[3]);
    else if (n == 4 && !strcmp(w[0], "create") && item_count > 0) create(w[1], w[2], !strcmp(w[3], "replace"));
    else return 2;
    flush();
    if (part[0]) leave(0);
    return 0;
}

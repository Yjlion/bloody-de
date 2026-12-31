// Unix sockets with descriptor passing, which Blood's std does not offer.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

// Gives a descriptor a number that was not in use lately. A window's loop goes by the numbers: when one is closed
// and the next gets its number at once, the loop takes both for the same and never hears of the new one.
static int fresh_number(int fd) {
    static atomic_uint turn;
    if (fd < 0) return fd;
    int moved = fcntl(fd, F_DUPFD_CLOEXEC, 64 + (int)(atomic_fetch_add(&turn, 1) % 896));
    if (moved < 0) return fd;
    close(fd);
    return moved;
}

// A path starting with '@' names an abstract socket. Returns the descriptor or -errno.
int32_t bloody_ipc_connect(const uint8_t *path, size_t len) {
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    if (len == 0 || len >= sizeof a.sun_path) return -ENAMETOOLONG;
    memcpy(a.sun_path, path, len);
    socklen_t size = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + len + 1);
    if (path[0] == '@') { a.sun_path[0] = 0; size--; }
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -errno;
    if (connect(fd, (struct sockaddr *)&a, size) < 0) { int e = errno; close(fd); return -e; }
    return fresh_number(fd);
}

// Sends all of `data`; `pass` (or -1) travels with the first byte. Returns 0 or -errno.
int32_t bloody_ipc_send(int32_t fd, const uint8_t *data, size_t len, int32_t pass) {
    size_t at = 0;
    while (at < len) {
        struct iovec iov = { (void *)(data + at), len - at };
        struct msghdr m = { .msg_iov = &iov, .msg_iovlen = 1 };
        union { struct cmsghdr h; char b[CMSG_SPACE(sizeof(int))]; } c;
        if (pass >= 0 && at == 0) {
            memset(&c, 0, sizeof c);
            m.msg_control = c.b;
            m.msg_controllen = sizeof c.b;
            struct cmsghdr *h = CMSG_FIRSTHDR(&m);
            h->cmsg_level = SOL_SOCKET;
            h->cmsg_type = SCM_RIGHTS;
            h->cmsg_len = CMSG_LEN(sizeof(int));
            memcpy(CMSG_DATA(h), &pass, sizeof(int));
        }
        ssize_t n = sendmsg(fd, &m, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno != EAGAIN) return -errno;
            struct pollfd p = { fd, POLLOUT, 0 };
            if (poll(&p, 1, 5000) == 0) return -ETIMEDOUT;
            continue;
        }
        at += (size_t)n;
    }
    return 0;
}

// Waits up to timeout_ms (-1: forever), then reads once. `passed` gets a received descriptor or -1.
// Returns the byte count, 0 at end of stream, or -errno (-ETIMEDOUT when nothing came).
int64_t bloody_ipc_recv(int32_t fd, uint8_t *out, size_t cap, int32_t timeout_ms, int32_t *passed) {
    *passed = -1;
    struct pollfd p = { fd, POLLIN, 0 };
    int r;
    do r = poll(&p, 1, timeout_ms); while (r < 0 && errno == EINTR);
    if (r < 0) return -errno;
    if (r == 0) return -ETIMEDOUT;
    struct iovec iov = { out, cap };
    union { struct cmsghdr h; char b[CMSG_SPACE(sizeof(int) * 8)]; } c;
    struct msghdr m = { .msg_iov = &iov, .msg_iovlen = 1, .msg_control = c.b, .msg_controllen = sizeof c.b };
    ssize_t n;
    do n = recvmsg(fd, &m, MSG_CMSG_CLOEXEC); while (n < 0 && errno == EINTR);
    if (n < 0) return -errno;
    for (struct cmsghdr *h = CMSG_FIRSTHDR(&m); h; h = CMSG_NXTHDR(&m, h)) {
        if (h->cmsg_level != SOL_SOCKET || h->cmsg_type != SCM_RIGHTS) continue;
        size_t k = (h->cmsg_len - CMSG_LEN(0)) / sizeof(int);
        for (size_t i = 0; i < k; i++) {
            int got;
            memcpy(&got, CMSG_DATA(h) + i * sizeof(int), sizeof got);
            if (*passed < 0) *passed = got; else close(got);
        }
    }
    return n;
}

// A sealed, NUL-terminated anonymous file holding `data`, as Wayland keymaps need.
int32_t bloody_ipc_memfd(const uint8_t *data, size_t len) {
    int fd = memfd_create("bloody", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (fd < 0) return -errno;
    size_t at = 0;
    while (at < len) {
        ssize_t n = write(fd, data + at, len - at);
        if (n < 0) { int e = errno; close(fd); return -e; }
        at += (size_t)n;
    }
    if (write(fd, "", 1) != 1) { close(fd); return -EIO; }
    fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE);
    return fd;
}

#define MAX_WORDS 64

// Points `words` at the NUL-terminated words in `argv`.
static int split(const uint8_t *argv, size_t len, char **words) {
    int n = 0;
    if (len == 0 || argv[len - 1] != 0) return -EINVAL;
    for (size_t at = 0; at < len; at += strlen((const char *)argv + at) + 1) {
        if (n == MAX_WORDS - 1) return -E2BIG;
        words[n++] = (char *)(uintptr_t)(argv + at);
    }
    words[n] = NULL;
    return 0;
}

// Undoes signal settings a new program should not inherit. Async-signal-safe.
static void fresh_signals(void) {
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
    signal(SIGPIPE, SIG_DFL);
}

// Starts a child with no input. Returns a pidfd, which becomes readable when the child ends, or -errno.
int32_t bloody_ipc_child(const uint8_t *argv, size_t len) {
    char *words[MAX_WORDS];
    int bad = split(argv, len, words);
    if (bad) return bad;
    pid_t p = fork();
    if (p < 0) return -errno;
    if (p == 0) {
        fresh_signals();
        int null = open("/dev/null", O_RDONLY);
        if (null >= 0) dup2(null, 0);
        execvp(words[0], words);
        _exit(127);
    }
    int fd = (int)syscall(SYS_pidfd_open, p, 0);
    return fd < 0 ? -errno : fresh_number(fd);
}

// Asks a program started with `bloody_ipc_child` to end.
void bloody_ipc_child_stop(int32_t fd) { (void)syscall(SYS_pidfd_send_signal, fd, SIGTERM, NULL, 0); }

// The exit status of a child that has ended (255 for a signal), or -1 while it runs.
int32_t bloody_ipc_reap(int32_t fd) {
    siginfo_t i = { 0 };
    if (waitid(P_PIDFD, (id_t)fd, &i, WEXITED | WNOHANG) < 0) return 255;
    if (i.si_pid == 0) return -1;
    return i.si_code == CLD_EXITED ? i.si_status : 255;
}

void bloody_ipc_poll(const int32_t *fds, size_t n, uint8_t *ready, size_t cap, int32_t timeout_ms) {
    struct pollfd p[64];
    if (n > 64) n = 64;
    if (n > cap) n = cap;
    for (size_t i = 0; i < n; i++) p[i] = (struct pollfd){ fds[i], POLLIN, 0 };
    if (poll(p, n, timeout_ms) <= 0) return;
    for (size_t i = 0; i < n; i++) ready[i] = p[i].revents != 0;
}

int32_t bloody_ipc_exec(const uint8_t *argv, size_t len) {
    char *words[MAX_WORDS];
    int bad = split(argv, len, words);
    if (bad) return bad;
    fresh_signals();
    execvp(words[0], words);
    return -errno;
}

// `pair` is NAME=value. The copy is never freed, as putenv keeps it.
void bloody_ipc_setenv(const uint8_t *pair, size_t len) {
    char *copy = strndup((const char *)pair, len);
    if (copy && strchr(copy, '=')) putenv(copy);
}

// Starts a program with both ends of its standard input and output on one socket. `argv` is a list of
// NUL-terminated words. Returns our end or -errno. The program is nobody's child, so it leaves no zombie.
int32_t bloody_ipc_spawn(const uint8_t *argv, size_t len) {
    char *words[MAX_WORDS];
    int sv[2], bad = split(argv, len, words);
    if (bad) return bad;
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) < 0) return -errno;
    pid_t p = fork();
    if (p == 0) {
        // Only async-signal-safe calls from here on: other threads may hold locks.
        if (fork() != 0) _exit(0);
        fresh_signals();
        dup2(sv[1], 0);
        dup2(sv[1], 1);
        execvp(words[0], words);
        _exit(127);
    }
    int e = errno;
    close(sv[1]);
    if (p < 0) { close(sv[0]); return -e; }
    while (waitpid(p, NULL, 0) < 0 && errno == EINTR) {}
    return fresh_number(sv[0]);
}

void bloody_ipc_close(int32_t fd) { if (fd >= 0) close(fd); }
uint32_t bloody_ipc_uid(void) { return getuid(); }

// Watches directories for files that change, appear or go away. Returns the descriptor or -errno.
int32_t bloody_ipc_watch_open(void) {
    int fd = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
    return fd < 0 ? -errno : fresh_number(fd);
}

int32_t bloody_ipc_watch_add(int32_t fd, const uint8_t *path, size_t len) {
    char p[4096];
    if (len >= sizeof p) return -ENAMETOOLONG;
    memcpy(p, path, len);
    p[len] = 0;
    int wd = inotify_add_watch(fd, p, IN_CLOSE_WRITE | IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_ATTRIB | IN_ONLYDIR);
    return wd < 0 ? -errno : wd;
}

void bloody_ipc_watch_remove(int32_t fd, int32_t wd) { inotify_rm_watch(fd, wd); }

// Discards queued events. Returns how many bytes of events there were.
int64_t bloody_ipc_watch_drain(int32_t fd) {
    _Alignas(struct inotify_event) char buf[4096];
    int64_t all = 0;
    for (ssize_t n; (n = read(fd, buf, sizeof buf)) > 0;) all += n;
    return all;
}

// Puts new contents in the place of a file, all at once, and keeps its permissions and owner. The caller
// resolves links first. Returns 0 or -errno; -EPERM means that the owner or group cannot be kept, or that
// the file has more than one name, and nothing was done.
int32_t bloody_ipc_replace(const uint8_t *path, size_t len, const uint8_t *data, size_t size) {
    char p[4096], tmp[4160];
    struct stat st;
    if (len >= sizeof p) return -ENAMETOOLONG;
    memcpy(p, path, len);
    p[len] = 0;
    if (lstat(p, &st) < 0) return -errno;
    if (!S_ISREG(st.st_mode) || st.st_nlink > 1) return -EPERM;
    char *slash = strrchr(p, '/');
    int dir_len = slash ? (int)(slash - p) + 1 : 0;
    snprintf(tmp, sizeof tmp, "%.*s.bloody-XXXXXX", dir_len, p);
    int fd = mkostemp(tmp, O_CLOEXEC);
    if (fd < 0) return -errno;
    int e = 0;
    if ((st.st_uid != geteuid() || st.st_gid != getegid()) && fchown(fd, st.st_uid, st.st_gid) < 0) e = EPERM;
    if (!e && fchmod(fd, st.st_mode & 07777) < 0) e = errno;
    for (size_t at = 0; !e && at < size;) {
        ssize_t n = write(fd, data + at, size - at);
        if (n < 0 && errno != EINTR) e = errno;
        if (n > 0) at += (size_t)n;
    }
    if (!e && fsync(fd) < 0) e = errno;
    if (close(fd) < 0 && !e) e = errno;
    if (!e && rename(tmp, p) < 0) e = errno;
    if (e) unlink(tmp);
    return -e;
}

// Writes a file where it is, so that its owner, its other names and its folder stay out of it; makes it if there
// is none. Room is set aside first: a full disk leaves the old text alone. Returns 0 or -errno.
int32_t bloody_ipc_overwrite(const uint8_t *path, size_t len, const uint8_t *data, size_t size) {
    char p[4096];
    struct stat st;
    if (len >= sizeof p) return -ENAMETOOLONG;
    memcpy(p, path, len);
    p[len] = 0;
    // Asking to create a file that is there fails for other people's files in /tmp.
    int made = 0, fd = open(p, O_WRONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0 && errno == ENOENT) { fd = open(p, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666); made = fd >= 0; }
    // A link that leads nowhere counts as being there.
    if (fd < 0 && errno == EEXIST) fd = open(p, O_WRONLY | O_CREAT | O_CLOEXEC, 0666);
    if (fd < 0) return -errno;
    int e = 0;
    if (fstat(fd, &st) < 0) e = errno;
    else if (!S_ISREG(st.st_mode)) e = EPERM;
    // Some file systems cannot do this; then the write itself has to show it.
    if (!e && size && fallocate(fd, FALLOC_FL_KEEP_SIZE, 0, (off_t)size) < 0 && errno != EOPNOTSUPP && errno != ENOSYS && errno != EINTR) e = errno;
    for (size_t at = 0; !e && at < size;) {
        ssize_t n = write(fd, data + at, size - at);
        if (n < 0 && errno != EINTR) e = errno;
        if (n > 0) at += (size_t)n;
    }
    if (!e && ftruncate(fd, (off_t)size) < 0) e = errno;
    if (!e && fsync(fd) < 0) e = errno;
    if (close(fd) < 0 && !e) e = errno;
    if (e && made) unlink(p);
    return -e;
}

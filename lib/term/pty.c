// Programs on a pseudo terminal, which Blood's std does not offer.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <termios.h>
#include <unistd.h>

#define MAX_WORDS 512

extern char **environ;

// Whether `entry` is NAME=... for a name that describes another terminal, or one that we set ourselves.
static int foreign(const char *entry) {
    static const char *const names[] = { "TERM=", "COLORTERM=", "TERM_PROGRAM=", "TERM_PROGRAM_VERSION=", "VTE_VERSION=", "WINDOWID=", "COLUMNS=", "LINES=", "TERMCAP=" };
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) if (strncmp(entry, names[i], strlen(names[i])) == 0) return 1;
    return 0;
}

// Starts a program on a new terminal. `argv` is a list of NUL-terminated words; without any, the user's shell
// starts. `dir` is where it starts, if that is possible. Returns our end of the terminal or -errno; `pid` gets the
// program's number and `watch` a descriptor that becomes readable when it ends.
int32_t bloody_term_open(const uint8_t *argv, size_t len, const uint8_t *dir, size_t dir_len, int32_t cols, int32_t rows, int32_t *pid, int32_t *watch) {
    // Everything that needs memory is made before the fork: other threads may hold locks.
    char *words[MAX_WORDS], *shell = NULL, *name = NULL, *where = NULL, **env = NULL;
    int n = 0, master = -1, slave = -1, e = 0;
    *pid = -1;
    *watch = -1;
    if (len > 0 && argv[len - 1] != 0) return -EINVAL;
    for (size_t at = 0; at < len; at += strlen((const char *)argv + at) + 1) {
        if (n == MAX_WORDS - 1) return -E2BIG;
        words[n++] = (char *)(uintptr_t)(argv + at);
    }
    if (n == 0) {
        const char *s = getenv("SHELL");
        if (!s || access(s, X_OK) != 0) { const struct passwd *p = getpwuid(getuid()); s = p && p->pw_shell && *p->pw_shell ? p->pw_shell : "/bin/sh"; }
        shell = strdup(s);
        if (!shell) return -ENOMEM;
        const char *slash = strrchr(shell, '/');
        name = strdup(slash ? slash + 1 : shell);
        words[n++] = name;
    }
    words[n] = NULL;
    size_t count = 0, k = 0;
    while (environ && environ[count]) count++;
    env = calloc(count + 3, sizeof *env);
    where = strndup((const char *)dir, dir_len);
    if (!env || !where || (shell && !name)) { e = ENOMEM; goto out; }
    for (size_t i = 0; i < count; i++) if (!foreign(environ[i])) env[k++] = environ[i];
    env[k++] = (char *)(uintptr_t)"TERM=xterm-256color";
    env[k++] = (char *)(uintptr_t)"COLORTERM=truecolor";

    master = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (master < 0 || grantpt(master) < 0 || unlockpt(master) < 0) { e = errno; goto out; }
    char path[128];
    if (ptsname_r(master, path, sizeof path) != 0) { e = errno; goto out; }
    slave = open(path, O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (slave < 0) { e = errno; goto out; }
    struct winsize size = { .ws_row = (unsigned short)rows, .ws_col = (unsigned short)cols };
    ioctl(slave, TIOCSWINSZ, &size);
    struct termios t;
    if (tcgetattr(slave, &t) == 0) { t.c_iflag |= IUTF8; t.c_cc[VERASE] = 0x7f; tcsetattr(slave, TCSANOW, &t); }

    pid_t p = fork();
    if (p < 0) { e = errno; goto out; }
    if (p == 0) {
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        for (int s = 1; s < 32; s++) signal(s, SIG_DFL);
        setsid();
        if (ioctl(slave, TIOCSCTTY, 0) < 0) _exit(126);
        dup2(slave, 0);
        dup2(slave, 1);
        dup2(slave, 2);
        if (*where && chdir(where) < 0 && chdir("/") < 0) _exit(126);
        if (shell) execve(shell, words, env); else execvpe(words[0], words, env);
        static const char sorry[] = "The program cannot be started.\r\n";
        (void)!write(2, sorry, sizeof sorry - 1);
        _exit(127);
    }
    *pid = p;
    *watch = (int)syscall(SYS_pidfd_open, p, 0);
    fcntl(master, F_SETFL, fcntl(master, F_GETFL) | O_NONBLOCK);
out:
    if (slave >= 0) close(slave);
    if (e && master >= 0) close(master);
    free(shell); free(name); free(where); free(env);
    return e ? -e : master;
}

// Reads what the program printed. Returns the number of bytes, 0 if there is nothing now, -1 if nothing will come any more.
int64_t bloody_term_read(int32_t fd, uint8_t *out, size_t cap) {
    ssize_t n;
    do n = read(fd, out, cap); while (n < 0 && errno == EINTR);
    if (n > 0) return n;
    return n < 0 && errno == EAGAIN ? 0 : -1;
}

// Writes as much as the terminal takes now. Returns the number of bytes, or -1 if it is closed.
int64_t bloody_term_write(int32_t fd, const uint8_t *data, size_t len) {
    ssize_t n;
    do n = write(fd, data, len); while (n < 0 && errno == EINTR);
    if (n >= 0) return n;
    return errno == EAGAIN ? 0 : -1;
}

void bloody_term_resize(int32_t fd, int32_t cols, int32_t rows, int32_t w, int32_t h) {
    struct winsize size = { .ws_row = (unsigned short)rows, .ws_col = (unsigned short)cols, .ws_xpixel = (unsigned short)w, .ws_ypixel = (unsigned short)h };
    ioctl(fd, TIOCSWINSZ, &size);
}

// The process group in the foreground, or -1.
int32_t bloody_term_front(int32_t fd) { return tcgetpgrp(fd); }

void bloody_term_close(int32_t fd) { if (fd >= 0) close(fd); }

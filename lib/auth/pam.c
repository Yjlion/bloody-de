// Checks the current user's password with PAM, one line per message on standard input and output. The
// lines are those of polkit's helper, so one client speaks to both.
#define _GNU_SOURCE
#include <pwd.h>
#include <security/pam_appl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <unistd.h>

static void say(const char *kind, const char *text) {
    printf("%s ", kind);
    for (; *text; text++) {
        if (*text == '\n') fputs("\\n", stdout);
        else if (*text == '\\') fputs("\\\\", stdout);
        else putchar(*text);
    }
    putchar('\n');
    fflush(stdout);
}

static char *answer(void) {
    char line[1024];
    if (!fgets(line, sizeof line, stdin)) return NULL;
    line[strcspn(line, "\n")] = 0;
    char *copy = strdup(line);
    explicit_bzero(line, sizeof line);
    return copy;
}

static int talk(int n, const struct pam_message **msg, struct pam_response **out, void *data) {
    (void)data;
    if (n <= 0 || n > PAM_MAX_NUM_MSG) return PAM_CONV_ERR;
    struct pam_response *r = calloc((size_t)n, sizeof *r);
    if (!r) return PAM_BUF_ERR;
    for (int i = 0; i < n; i++) {
        const char *text = msg[i]->msg ? msg[i]->msg : "";
        switch (msg[i]->msg_style) {
        case PAM_PROMPT_ECHO_OFF: say("PAM_PROMPT_ECHO_OFF", text); break;
        case PAM_PROMPT_ECHO_ON: say("PAM_PROMPT_ECHO_ON", text); break;
        case PAM_ERROR_MSG: say("PAM_ERROR_MSG", text); continue;
        case PAM_TEXT_INFO: say("PAM_TEXT_INFO", text); continue;
        default: continue;
        }
        if (!(r[i].resp = answer())) {
            for (int k = 0; k < i; k++) {
                if (r[k].resp) { explicit_bzero(r[k].resp, strlen(r[k].resp)); free(r[k].resp); }
            }
            free(r);
            return PAM_CONV_ERR;
        }
    }
    *out = r;
    return PAM_SUCCESS;
}

// Keeps passwords out of core dumps and away from other programs of the same user.
void bloody_auth_guard(void) {
    struct rlimit none = { 0, 0 };
    setrlimit(RLIMIT_CORE, &none);
    prctl(PR_SET_DUMPABLE, 0);
}

int32_t bloody_auth_check(const uint8_t *service, size_t len) {
    char name[64];
    if (len >= sizeof name) return 1;
    memcpy(name, service, len);
    name[len] = 0;
    bloody_auth_guard();
    setvbuf(stdin, NULL, _IONBF, 0);
    const struct passwd *who = getpwuid(getuid());
    struct pam_conv conv = { talk, NULL };
    pam_handle_t *h = NULL;
    int r = who ? pam_start(name, who->pw_name, &conv, &h) : PAM_USER_UNKNOWN;
    if (r == PAM_SUCCESS) {
        r = pam_authenticate(h, 0);
        // Renews tickets such as Kerberos ones. Failing to do so is no reason to stay locked.
        if (r == PAM_SUCCESS) pam_setcred(h, PAM_REFRESH_CRED);
        pam_end(h, r);
    }
    puts(r == PAM_SUCCESS ? "SUCCESS" : "FAILURE");
    fflush(stdout);
    return r == PAM_SUCCESS ? 0 : 1;
}

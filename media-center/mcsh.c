/* mcsh - restricted /bin/sh for the media-center sandbox.
 * The stock app and /sbin/hotplug run their mount/umount/mkdir... through system(). The sandbox must not let the
 * app run network or system commands (ifconfig, wpa_cli, killall, insmod, reboot...), so this shim is installed as
 * /bin/sh: it logs every command line to /tmp/sh.log and only executes it (via /bin/busybox sh -c) when EVERY
 * simple command in the line starts with an allowed program. Anything else is logged as DENIED and reports success.
 * Device mounts are rewritten to read-only (mount -r ...) and "remount ... rw" is refused, so nothing the app
 * does can modify the USB stick.
 * Allowed: mount umount mkdir rmdir rm echo cp touch ln cat sync ls test [ true sleep chmod mv
 */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <ctype.h>

static const char *ok[] = { "mount", "umount", "mkdir", "rmdir", "rm", "echo", "cp", "touch", "ln", "cat", "sync",
                            "ls", "test", "[", "true", "sleep", "chmod", "mv", 0 };

static int allowed_word(const char *w, int n)
{
    const char *b = w; int i;
    for (i = 0; i < n; i++) if (w[i] == '/') b = w + i + 1;       /* basename */
    n -= (int)(b - w);
    for (i = 0; ok[i]; i++) if ((int)strlen(ok[i]) == n && !strncmp(ok[i], b, n)) return 1;
    return 0;
}

static int allowed(const char *c)
{
    int start = 1;                                 /* at the start of a simple command */
    for (; *c; c++) {
        if (start) {
            while (*c == ' ' || *c == '\t' || *c == '\n') c++;
            if (!*c) break;
            const char *e = c; while (*e && !isspace((unsigned char)*e) && !strchr(";|&<>()`$", *e)) e++;
            if (e == c || !allowed_word(c, (int)(e - c))) return 0;
            c = e - 1; start = 0; continue;
        }
        if (*c == '`' || (*c == '$' && c[1] == '(')) return 0;      /* no command substitution */
        if (*c == ';' || *c == '|' || *c == '\n' || (*c == '&')) start = 1;
    }
    return 1;
}

int main(int argc, char **argv)
{
    char line[2200]; const char *cmd = 0; int fd, n, i;
    for (i = 1; i < argc; i++) if (!strcmp(argv[i], "-c") && i + 1 < argc) { cmd = argv[i + 1]; break; }
    int yes = cmd && allowed(cmd);
    /* Nothing but mount/umount may name kernel interfaces: no writes into /sys, /proc or device nodes. */
    if (yes) { const char *q = cmd; while (*q == ' ') q++;
        if (strncmp(q, "mount ", 6) && strncmp(q, "umount ", 7) && (strstr(q, "/sys/") || strstr(q, "/proc/") || strstr(q, "/dev/"))) yes = 0; }
    /* Protect the stick: every device mount is forced read-only, and remounting read-write is refused. */
    static char ro[2300];
    if (yes) { const char *q = cmd; while (*q == ' ') q++;
        if (!strncmp(q, "mount ", 6)) {
            if (strstr(q, "remount") && strstr(q, "rw")) yes = 0;
            else { snprintf(ro, sizeof ro, "mount -r %s", q + 6); cmd = ro; }
        } }
    n = snprintf(line, sizeof line, "%s [%d] %s\n", yes ? "RUN   " : "DENIED", (int)getppid(), cmd ? cmd : "(interactive / script - refused)");
    fd = open("/tmp/sh.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) { write(fd, line, n > (int)sizeof line ? (int)sizeof line : n); close(fd); }
    if (!yes) return 0;
    char *av[] = { "sh", "-c", (char *)cmd, 0 };
    execv("/bin/busybox", av);
    return 127;
}

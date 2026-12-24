/* mcrun - run the stock media-center app (DvdPlayer) inside a chroot sandbox.
 *
 *   mcrun <root> <workdir-inside-root> <program> [args...]
 *
 * The sandbox root has its own /dev with only the nodes the app legitimately needs (no NAND/MTD
 * nodes, no watchdog) and deliberately NO shell, so the app's system()/popen() helper scripts
 * (network reconfiguration, factory reset, firmware upgrade ...) cannot run. See MEDIA_CENTER.md.
 */
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

int main(int argc, char **argv)
{
    static char *envp[] = { "PATH=/usr/local/bin:/bin", "HOME=/tmp", "TERM=linux", "LIVEUPDATE_URL=", 0 };
    if (argc < 4) { fprintf(stderr, "usage: mcrun <root> <workdir> <program> [args...]\n"); return 2; }
    if (chroot(argv[1])) { perror("mcrun: chroot"); return 1; }
    if (chdir(argv[2])) { perror("mcrun: chdir"); return 1; }
    /* MCRUN_KEEPENV=1: pass the caller's environment through (used to run /sbin/hotplug with ACTION=... etc.) */
    extern char **environ;
    execve(argv[3], argv + 3, getenv("MCRUN_KEEPENV") ? environ : envp);
    fprintf(stderr, "mcrun: exec %s: %s\n", argv[3], strerror(errno));
    return 1;
}

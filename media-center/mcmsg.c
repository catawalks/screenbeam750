/* mcmsg - send a "system -> app" hot-plug message to the stock DvdPlayer the way /sbin/hotplug does
 * (RTK_SYS2AP_SendMsg): SysV message queue, key = ftok("/", 0x3b) evaluated INSIDE the app's root,
 * message = { long type; char text[] } with strlen+1 bytes of text.
 *   mcmsg <chroot dir> <type> "<text>"        e.g.  mcmsg /mnt/data/mc 4 "sda1 READY host0 USB sda1"
 * Types seen in the helper: 3 disc/cdrom "<dev> UP <node>" / "<dev> DOWN", 4 partition
 * "<part> READY|CLEAR <hostN> USB|SATA|CARD <port or part>" and "<part> DOWN", 6 USB port "<port> UP",
 * 8 "<part> <device node>" (signature check). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/ipc.h>
#include <sys/msg.h>
int main(int argc, char **argv)
{
    struct { long type; char text[1024]; } m;
    if (argc < 4) { fprintf(stderr, "usage: mcmsg <root> <type> <text>\n"); return 2; }
    if (chroot(argv[1]) || chdir("/")) { perror("chroot"); return 1; }
    key_t k = ftok("/", 0x3b);
    int q = msgget(k, 0);
    if (q < 0) { perror("msgget (queue not created by the app yet?)"); return 1; }
    m.type = atol(argv[2]); strncpy(m.text, argv[3], sizeof m.text - 1); m.text[sizeof m.text - 1] = 0;
    if (msgsnd(q, &m, strlen(m.text) + 1, IPC_NOWAIT) < 0) { perror("msgsnd"); return 1; }
    printf("mcmsg: key=%#x qid=%d type=%ld text=\"%s\"\n", (unsigned)k, q, m.type, m.text);
    return 0;
}

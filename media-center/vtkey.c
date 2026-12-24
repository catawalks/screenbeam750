/* vtkey - inspect / inject input on a virtual console (for feeding keys to the
 * stock DvdPlayer, whose USBKBD_MONITOR thread reads /dev/vc/0).
 *   vtkey <tty> mode            print keyboard mode + termios flags
 *   vtkey <tty> send <hex>...   push bytes into the tty input queue (TIOCSTI)
 *   vtkey <evdev> key <code>... press+release Linux keycodes (decimal) by writing input events to an
 *                               existing keyboard's /dev/input/eventN - goes through the kernel keymap, so
 *                               arrow keys arrive as one complete escape sequence (needs a USB keyboard attached)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <termios.h>
#include <sys/ioctl.h>
#ifndef KDGKBMODE
#define KDGKBMODE 0x4B44
#endif
int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: vtkey <tty> mode | send <hex>... ; vtkey <evdev> key <code>...\n"); return 2; }
    int fd = open(argv[1], O_RDWR | O_NOCTTY);
    if (fd < 0) { perror(argv[1]); return 1; }
    if (!strcmp(argv[2], "mode")) {
        long m = -1; struct termios t;
        if (ioctl(fd, KDGKBMODE, &m) < 0) perror("KDGKBMODE");
        printf("kbmode=%ld (0 raw,1 xlate,2 mediumraw,3 unicode)\n", m);
        if (!tcgetattr(fd, &t)) printf("iflag=%#x oflag=%#x cflag=%#x lflag=%#x vmin=%d vtime=%d\n",
            (unsigned)t.c_iflag, (unsigned)t.c_oflag, (unsigned)t.c_cflag, (unsigned)t.c_lflag, t.c_cc[VMIN], t.c_cc[VTIME]);
        return 0;
    }
    if (!strcmp(argv[2], "key")) {
        struct { unsigned int sec, usec; unsigned short type, code; int value; } ev;
        for (int i = 3; i < argc; i++) {
            for (int v = 1; v >= 0; v--) {
                memset(&ev, 0, sizeof ev); ev.type = 1; ev.code = (unsigned short)atoi(argv[i]); ev.value = v;
                if (write(fd, &ev, sizeof ev) != sizeof ev) { perror("write key"); return 1; }
                memset(&ev, 0, sizeof ev);                       /* EV_SYN */
                if (write(fd, &ev, sizeof ev) != sizeof ev) { perror("write syn"); return 1; }
                usleep(60000);
            }
        }
        return 0;
    }
    for (int i = 3; i < argc; i++) {
        char c = (char)strtoul(argv[i], 0, 16);
        if (ioctl(fd, TIOCSTI, &c) < 0) { perror("TIOCSTI"); return 1; }
    }
    return 0;
}

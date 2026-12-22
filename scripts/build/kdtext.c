/* kdtext - put the HDMI console (tty1) back into text mode.
 * The dashboard (sbfb) switches tty1 to KD_GRAPHICS; if it is killed without cleaning up, text written
 * to the console is not drawn. sbsetup calls this (when present) before it shows the setup screen. */
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/kd.h>
int main(int argc, char **argv) {
    int fd = open(argc > 1 ? argv[1] : "/dev/tty1", O_RDWR);
    if (fd < 0) return 1;
    return ioctl(fd, KDSETMODE, KD_TEXT) < 0 ? 2 : 0;
}

/*
 * sbi2cscan - list the addresses that answer on an I2C bus.
 *   sbi2cscan /dev/i2c-0
 * Reads one byte from every address 0x08..0x77 (a read never changes a
 * device's registers; a write "quick" probe could). Works on the vendor
 * 2.6.12 kernel and on mainline, so the two can be compared.
 */
#include <fcntl.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define I2C_SLAVE 0x0703

int main(int argc, char **argv)
{
	int fd, a, n = 0;
	unsigned char b;

	if (argc != 2) {
		fprintf(stderr, "usage: sbi2cscan /dev/i2c-N\n");
		return 2;
	}
	fd = open(argv[1], O_RDWR);
	if (fd < 0) {
		perror(argv[1]);
		return 1;
	}
	printf("%s:", argv[1]);
	for (a = 0x08; a <= 0x77; a++) {
		if (ioctl(fd, I2C_SLAVE, a) < 0)
			continue;
		if (read(fd, &b, 1) == 1) {
			printf(" 0x%02x", a);
			n++;
		}
	}
	printf(" (%d found)\n", n);
	return 0;
}

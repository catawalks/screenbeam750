#!/bin/bash
# check_kernel_initramfs.sh - look inside the initramfs of the kernel that was just built and make sure
# nothing personal ends up in it. Run in your build environment (see docs/BUILD.md).
# The kernel's cpio archive stores ABSOLUTE paths (/bin, /etc/passwd, ...). GNU cpio keeps them unless
# told otherwise, so extracting it as root without --no-absolute-filenames overwrites the distro's own
# /bin, /sbin, /lib and /etc (this happened on 2026-12-20). Never drop that option.
set -e
K=/root/sbrootfs/kernelsrc/linux-2.6.12
S=/root/sbrootfs/initramfs
W=$(mktemp -d /tmp/ckg.XXXXXX)
cd "$W"
zcat $K/usr/initramfs_data.cpio.gz | cpio -id --no-absolute-filenames --quiet
[ -f etc/passwd ] && [ -f etc/init.d/rcS ] || { echo "extraction did not land in $W"; exit 1; }
echo "etc: $(ls etc | tr '\n' ' ')"
echo "root/.ssh: $(ls root/.ssh 2>/dev/null | tr '\n' ' ')   etc/dropbear: $(ls etc/dropbear 2>/dev/null | tr '\n' ' ')"
echo "root password field: '$(awk -F: '$1=="root"{print $2}' etc/passwd)'   httpd.conf bytes: $(stat -c %s www/httpd.conf)   sbsetup bytes: $(stat -c %s usr/sbin/sbsetup 2>/dev/null)"
fail=0
for w in $(tr -s ' =\n' '\n' < $S/etc/wifi.conf | awk 'length($0)>=8' | grep -v -E '^(SSID|PSK)$') $(awk '{print $2}' $S/root/.ssh/authorized_keys) $(awk -F: '$1=="root"{print $2}' $S/etc/passwd); do
  [ ${#w} -ge 8 ] || continue
  if grep -r -q -F -- "$w" .; then echo "LEFTOVER OWNER DATA IN THE BUILT KERNEL"; fail=1; fi
done
[ -e etc/wifi.conf ] && { echo "etc/wifi.conf present"; fail=1; }
cd /; rm -rf "$W"
[ $fail = 0 ] && echo "CLEAN: no owner Wi-Fi, SSH key or password hash in the kernel's initramfs" || exit 1

#!/bin/bash
# make_initramfs.sh - build the CLEAN initramfs tree for the golden (shareable) kernel.
# Copies the working tree /root/sbrootfs/initramfs to /root/sbrootfs/initramfs-golden and removes
# everything that belongs to the owner: the baked Wi-Fi name+password, the SSH public key, the root
# password hash and the web login. Adds the first-boot setup (sbsetup) and the current web pages.
# The working tree is not changed. Build the kernel from it with:
#   SB_INITRAMFS=/root/sbrootfs/initramfs-golden bash src/restore/kernel-scripts/build_kernel.sh <N>
set -e
SRC=/root/sbrootfs/initramfs
G=/root/sbrootfs/initramfs-golden
D="${SB_REPO:?set SB_REPO to your full ScreenBeam build tree - see docs/BUILD.md}"
grep -q YAFFS-OPT $SRC/etc/init.d/rcS || { echo "working rcS is not the YAFFS one"; exit 1; }
rm -rf $G; cp -a $SRC $G

# --- owner data out ---
rm -f $G/etc/wifi.conf $G/root/.ssh/authorized_keys $G/etc/dropbear/* $G/etc/resolv.conf $G/etc/TZ
awk -F: 'BEGIN{OFS=":"} $1=="root"{$2="*"} {print}' $SRC/etc/passwd > $G/etc/passwd
: > $G/www/httpd.conf
# old copies kept in the working tree; they only cost space in the kernel image
rm -f $G/etc/init.d/rcS.bak.* $G/etc/init.d/rcS.pre-yaffs $G/usr/sbin/sbstore.pre-yaffs

# --- first-boot setup + current web pages ---
tr -d '\r' < $D/src/golden/sbsetup > $G/usr/sbin/sbsetup; chmod 755 $G/usr/sbin/sbsetup
for f in index.html; do tr -d '\r' < $D/src/www/$f > $G/www/$f; done
for f in shell.cgi wifi.cgi pkg.cgi photos.cgi; do tr -d '\r' < $D/src/www/$f > $G/www/cgi-bin/$f; chmod 755 $G/www/cgi-bin/$f; done
grep -q '^tty1::' $G/etc/inittab && sed -i 's#^tty1::respawn:.*#tty1::respawn:/usr/sbin/sbsetup auto#' $G/etc/inittab \
  || echo 'tty1::respawn:/usr/sbin/sbsetup auto' >> $G/etc/inittab
python3 $D/src/golden/patch_golden.py $G

# --- checks: nothing of the owner's may be left ---
fail=0
for f in etc/wifi.conf root/.ssh/authorized_keys; do [ -e $G/$f ] && { echo "STILL THERE: $f"; fail=1; }; done
[ -s $G/www/httpd.conf ] && { echo "web login still set"; fail=1; }
[ "$(awk -F: '$1=="root"{print $2}' $G/etc/passwd)" = "*" ] || { echo "root password still set"; fail=1; }
# every string that is in the owner-specific files of the working tree must be absent from the clean tree
for f in etc/wifi.conf root/.ssh/authorized_keys; do
  [ -f $SRC/$f ] || continue
  for w in $(tr -s ' =\n' '\n' < $SRC/$f | awk 'length($0)>=8' | grep -v -E '^(SSID|PSK|ssh-ed25519|ssh-rsa)$'); do
    if grep -r -q -F -- "$w" $G 2>/dev/null; then echo "LEFTOVER from $f found in clean tree"; fail=1; fi
  done
done
H=$(awk -F: '$1=="root"{print $2}' $SRC/etc/passwd); [ ${#H} -gt 4 ] && grep -r -q -F -- "$H" $G && { echo "root hash leftover"; fail=1; }
[ $fail = 0 ] || { echo "CLEAN TREE CHECK FAILED"; exit 1; }
sh -n $G/etc/init.d/rcS && sh -n $G/usr/sbin/sbsetup
echo "inittab:"; cat $G/etc/inittab
echo "clean tree OK: $(du -sk $G | cut -f1) KB (working tree $(du -sk $SRC | cut -f1) KB)"

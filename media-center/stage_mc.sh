#!/bin/bash
# Build the media-center sandbox tree in WSL -> /root/mc_stage.tar (run in WSL x96build).
# Inputs: /root/liverootfs (decrypted stock rootfs), /root/liveresource (decrypted squashfs3 =
# /usr/local/Resource), <repo>\fw750\extracted\etc2 (default /usr/local/etc).
set -e
export PATH=/root/msdk-4.3.6-mips-EL-2.6.12.6-0.9.30.3/bin:$PATH
R=/root/liverootfs; B=$R/usr/local/bin
S=/root/mc_stage; rm -rf $S; mkdir -p $S/mc
M=$S/mc
mkdir -p $M/usr/local/bin $M/usr/local/etc $M/etc $M/tmp $M/proc $M/sys $M/dev $M/var/run $M/mnt $M/bin
# the app + script-driven UI (IMS_Modules / IpodCGI / Facebook / solib left out for the first runs)
cp $B/DvdPlayer $M/usr/local/bin/
python3 <repo>/src/mc/patch_dvdplayer.py $M/usr/local/bin/DvdPlayer   # MC_NOPATCH=1 to keep stock
cp $B/strace $M/tmp/strace 2>/dev/null || { mkdir -p $M/tmp; cp $B/strace $M/tmp/strace; }
for d in home_menu setup_menu guide_menu menubar scripts DVD; do cp -a $B/$d $M/usr/local/bin/; done
[ -z "$MC_NORSS" ] && python3 <repo>/src/mc/patch_rss.py $M/usr/local/bin
cp $B/UTF8-*.map $B/directfbrc.default $M/usr/local/bin/ 2>/dev/null || true
cp $B/directfbrc.default $M/usr/local/bin/directfbrc
[ -n "$WITH_IMS" ] && cp -a $B/IMS_Modules $M/usr/local/bin/
# /usr/local/Resource (separate NAND partition on stock) and the ./Resource link the app uses
cp -a /root/liveresource $M/usr/local/Resource
# trim: the two large CJK fonts (14MB) are not needed for an English first run
[ -z "$FULL_FONTS" ] && rm -f $M/usr/local/Resource/font/NotoSansHans_Regular.ttf $M/usr/local/Resource/font/ipaexg_jp.ttf
ln -s ../Resource $M/usr/local/bin/Resource
# our own placeholder artwork for the ~410 images the vendor stripped (MC_NOIMAGES=1 to skip)
[ -z "$MC_NOIMAGES" ] && python3 <repo>/src/mc/mkimages.py $M/usr/local/bin/DvdPlayer /root/liveresource $M/usr/local/Resource
# default /usr/local/etc from the firmware package
cp -a <repo>/fw750/extracted/etc2/. $M/usr/local/etc/ 2>/dev/null || true
rm -f $M/usr/local/etc/hdd; mkdir -p $M/usr/local/etc/dvdplayer $M/tmp/hdd
# minimal /etc
for f in passwd group hosts services resolv.conf TZ host.conf nsswitch.conf system_svn_version wireless_svn_version; do [ -e $R/etc/$f ] && cp -a $R/etc/$f $M/etc/ ; done
cp -a $R/etc/dvdplayer $M/etc/ 2>/dev/null || true
chmod -R u+rwX,go+rX $M
# launcher (static, MSDK toolchain); source copied to native disk (32-bit gcc cannot stat 9p files)
mkdir -p $S/build; cp <repo>/src/mc/mcrun.c $S/build/
mipsel-linux-gcc -static -Os -o $S/mcrun $S/build/mcrun.c && mipsel-linux-strip $S/mcrun
# --- local storage support (2026-12-14): the stock hot-plug helper + its libs, and a RESTRICTED shell (mcsh) ---
# /sbin/hotplug mounts partitions, fills /tmp/ramfs/volumes and notifies the app; both it and the app use system().
# mcsh only lets mount-type commands through (see mcsh.c) and logs everything to /tmp/sh.log. MC_NOSHELL=1 to omit.
if [ -z "$MC_NOSHELL" ]; then
  mkdir -p $M/sbin $M/lib $M/bin
  cp $R/sbin/hotplug $M/sbin/
  for l in ld-uClibc.so.0 libc.so.0 libgcc_s.so.1; do cp -L $R/lib/$l $M/lib/; done
  cp <repo>/own-system/busybox-mipsel $M/bin/busybox; chmod 755 $M/bin/busybox
  for a in mount umount mkdir rmdir rm echo cp touch ln cat sync ls test true sleep chmod mv; do ln -sf busybox $M/bin/$a; done
  cp <repo>/src/mc/mcsh.c $S/build/
  /root/uclibcng/mips32el--uclibc--stable-2021.11-1/bin/mipsel-linux-gcc -std=gnu99 -Os -static -no-pie -o $M/bin/sh $S/build/mcsh.c && echo "mcsh installed as /bin/sh"
  ln -sf /proc/mounts $M/etc/mtab
fi
du -sh $M $M/usr/local/bin $M/usr/local/Resource; ls -la $S/mcrun
tar cf /root/mc_stage.tar -C $S mc mcrun
ls -la /root/mc_stage.tar

#!/bin/sh
# mcstart.sh start|stop|status  - launches the stock media-center app in a chroot.
#  Default: app tree from the USB stick (/mnt/data/mc), tools from /mnt/data/tools.
#  MC_NAND=1: app tree + tools from a read-only squashfs image on NAND (MC_BLK), loop-mounted
#  directly (no RAM copy) with tmpfs overlays for the writable spots (dev/var/tmp/usr-local-etc) -
#  so the media center runs with NO USB stick (freeing the port). Media then comes over the
#  network (SMB/DLNA) or from a stick if one is plugged for files only.
#  It stops the dashboard (owns tty1 + the framebuffer); "stop" or a reboot brings it back.
n() { [ -e "$1" ] || mknod "$1" $2 $3 $4; }

# --- NAND mode: mount the ext2 app image + build the writable overlay tree ---
# App image on NAND: an AES-ECB(gKIMG)-encrypted squashfs 3.0 (the kernel driver decrypts every block; a plain
# image does not mount). MC_BLK = first NAND block, MC_FS = squashfs|ext2. The image lives in the "mc" partition (blocks 256-447, table v4).
MC_BLK=${MC_BLK:-256}; MC_FS=${MC_FS:-squashfs}
SQ_OFF=$((MC_BLK * 131072)); RO=/mnt/mcro; MN=/mnt/mcn      # RO mount of the image; writable overlay root
nand_mount() {
  mkdir -p "$RO" "$MN"
  [ -b /dev/nand0 ] || mknod /dev/nand0 b 31 0        # raw NAND mtdblock - devfs doesn't auto-create it, and /dev is tmpfs (gone each boot)
  [ -b /dev/loop0 ] || mknod /dev/loop0 b 7 0
  losetup -d /dev/loop0 2>/dev/null                    # drop any stale assoc (don't status-query loop0: can block on this kernel)
  losetup -o $SQ_OFF -r /dev/loop0 /dev/nand0 || { echo "losetup failed"; return 1; }
  mount | grep -q " $RO " || mount -t $MC_FS -o ro /dev/loop0 "$RO" || { echo "$MC_FS mount failed (block $MC_BLK)"; return 1; }
  [ -x "$RO/mc/usr/local/bin/DvdPlayer" ] || { echo "no app in $MC_FS image at $RO/mc"; return 1; }
  mount | grep -q " $MN " || mount -t tmpfs tmpfs "$MN"
  # RO-bind every top-level dir of the app tree except the ones that need writes
  for d in $(ls -A "$RO/mc"); do
    mkdir -p "$MN/$d"
    case "$d" in dev|tmp|var|proc|sys) : ;; *) mount --bind "$RO/mc/$d" "$MN/$d" ;; esac
  done
  mount -t tmpfs tmpfs "$MN/dev"; mount -t tmpfs tmpfs "$MN/var"
  # usr/local/etc must be writable (app mkdir's aei/dvdplayer + may persist settings): tmpfs + copy the RO content in.
  # (A full tmpfs copy of /usr/local was tried 2026-12-15 to fix the green screen and is a DEAD END: /usr/local > 48MB
  #  so it fills the tmpfs, the ~25MB copy from NAND is slow, and it did not help. The 23-thread launch uses this ro tree.)
  mkdir -p "$MN/usr/local/etc"; mount -t tmpfs tmpfs "$MN/usr/local/etc"; cp -a "$RO/mc/usr/local/etc/." "$MN/usr/local/etc/" 2>/dev/null
  echo "nand app mounted: $RO (ro $MC_FS, block $MC_BLK) -> $MN (overlay)"
}
nand_umount() {
  mount | grep -q " $MN/usr/local/etc " && umount "$MN/usr/local/etc" 2>/dev/null
  for d in $(ls -A "$MN" 2>/dev/null); do mount | grep -q " $MN/$d " && umount "$MN/$d" 2>/dev/null; done
  mount | grep -q " $MN " && umount "$MN" 2>/dev/null
  mount | grep -q " $RO " && umount "$RO" 2>/dev/null
  losetup -d /dev/loop0 2>/dev/null
}
# pick the app tree + tools + chroot launcher (NAND overlay vs USB stick)
if [ -n "$MC_NAND" ]; then M=$MN; T=$RO/tools; MCRUN=$RO/mcrun; else M=/mnt/data/mc; T=/mnt/data/tools; MCRUN=/mnt/data/mcrun; fi
D=$M/dev

case "$1" in
start)
  [ -n "$MC_NAND" ] && { nand_mount || { echo "nand_mount failed"; exit 1; }; }
  [ -x $M/usr/local/bin/DvdPlayer ] || { echo "no app tree at $M"; exit 1; }
  ps | grep -q "[D]vdPlayer" && { echo "already running"; exit 1; }
  # dashboard off, nothing left reading tty1 (the app reads the console keyboard itself)
  [ -f /tmp/inittab.mcorig ] || cp /etc/inittab /tmp/inittab.mcorig
  sed -i '/^tty1::/d' /etc/inittab; kill -HUP 1; sleep 1
  for x in sbfb tgraph.sh dashd.sh; do for p in $(ps | grep "$x" | grep -v grep | awk '{print $1}'); do kill -9 $p 2>/dev/null; done; done
  # the photo-frame dashboard keeps 2x16MB contiguous blocks (sbmem.ko) for the 2D engine; the app's firmware heaps need them back
  sleep 1; grep -q '^sbmem ' /proc/modules && rmmod sbmem 2>/dev/null
  for p in $(ps | awk '$4 ~ /^-?\/?(bin\/)?sh$/ {print $1}'); do [ "$(readlink /proc/$p/fd/0 2>/dev/null)" = /dev/tty1 ] && kill -9 $p; done
  # sandbox: device nodes, proc, sys, a fresh tmpfs for /tmp
  mkdir -p $D/rpc $D/auth $D/fb $D/cec $D/i2c $D/misc $D/mcp $D/input $D/shm $D/vc $D/pts $D/fusion $M/proc $M/sys $M/tmp
  n $D/null c 1 3; n $D/zero c 1 5; n $D/random c 1 8; n $D/urandom c 1 9; n $D/mem c 1 1; n $D/kmsg c 1 11
  n $D/tty c 5 0; n $D/console c 5 1; n $D/ttyS0 c 4 64; n $D/vc/0 c 4 0; n $D/tty0 c 4 0
  n $D/fb0 c 29 0; n $D/fb/0 c 29 0
  for m in 0 1 2 3 4 5 6 7 100; do n $D/rpc/$m c 240 $m; done
  n $D/auth/0 c 8 0; n $D/se0 c 254 0; n $D/cec/0 c 247 0; n $D/cec0 c 247 0; n $D/i2c/0 c 89 0; n $D/i2c/1 c 89 1
  n $D/misc/venus_gpio c 10 63; n $D/venus_gpio c 10 63; n $D/misc/rtc c 10 135; n $D/rtc c 10 135; n $D/venus_irrp c 234 0
  n $D/mcp/core c 253 0; n $D/mcp/dgst c 252 0; n $D/mcp/cipher c 251 0; n $D/mcp/rsa c 250 0; n $D/mcp/tsd c 249 0
  for i in 0 1 2 3; do n $D/input/event$i c 13 $((64 + i)); done; n $D/input/mice c 13 63
  # Optional (MC_ROOTAPP=1): launch via the stock RootApp wrapper, which loads the A/V coprocessor firmware from
  # NAND, resets the RPC and sends the HDMI audio EDID before exec'ing DvdPlayer.
  if [ -n "$MC_ROOTAPP" ]; then
    mkdir -p $D/mtd $M/usr/local/etc/aei $M/usr/local/etc/dvdplayer
    n $D/mtd/0 c 90 0; n $D/mtd0 c 90 0
    n $D/watch c 1 3            # fake: /dev/null, NOT the real watchdog c 235 0
    rm -f $D/venus_irrp; n $D/venus_irrp c 1 3   # fake IR -> /dev/null (real c234 ENXIO: sensor absent, RootApp bails on it)
  fi
  chmod 666 $D/null $D/zero $D/tty
  mount | grep -q " $M/proc " || mount -t proc proc $M/proc
  mount | grep -q " $M/sys " || mount -t sysfs sysfs $M/sys
  mount | grep -q " $M/tmp " && umount $M/tmp
  mount -t tmpfs -o size=24m tmpfs $M/tmp
  # Local storage: directories and nodes the stock /sbin/hotplug + app expect ("mcstart.sh plug" runs the helper)
  mkdir -p $M/tmp/ramfs/volumes $M/tmp/ramfs/labels $M/tmp/usbmounts $M/tmp/satamounts
  # autoPTS: the app's built-in PTS-sync mode. MC_NOAUTOPTS=1 disables; MC_AUTOPTS=<ms> overrides.
  [ -n "$MC_NOAUTOPTS" ] || echo "${MC_AUTOPTS:-2}" > $M/tmp/autopts_on.txt
  L=$D/scsi/host0/bus0/target0/lun0; mkdir -p $L
  for x in "sda 0" "sda1 1" "sda2 2" "sda3 3"; do set -- $x; n $D/$1 b 8 $2; done
  n $L/disc b 8 0; for i in 1 2 3; do n $L/part$i b 8 $i; done
  rm -rf $M/var/lock; ln -sfn /tmp/lock $M/var/lock      # stock: /var/lock is the same place as /tmp/lock
  mkdir -p $M/tmp/hdd $M/tmp/lock/hotplug/mount_tmp $M/tmp/lock/hotplug/convert_tmp $M/tmp/lock/hotplug/rename_tmp $M/var/run
  : > $M/tmp/lock/hotplug/volume_lock; : > $M/tmp/lock/hotplug/config $M/var/lib $M/var/tmp
  grep -q fusion /proc/modules || insmod $T/fusion.ko
  FM=$(grep -i fusion /proc/devices | awk '{print $1}')
  for i in 0 1 2 3; do rm -f $D/fusion$i $D/fusion/$i; mknod $D/fusion$i c $FM $i; mknod $D/fusion/$i c $FM $i; done
  grep -q blkmap /proc/modules || insmod $T/blkmap.ko 2>/dev/null
  # directfbrc "quiet" line: edited out on the stick; pre-baked out of the NAND image (tree is read-only there)
  [ -n "$MC_QUIET" ] || [ -n "$MC_NAND" ] || sed -i -e '/^quiet/d' $M/usr/local/bin/directfbrc
  [ -n "$MC_SWAP" ] && { swapon /dev/sda3 && echo "swap on"; }
  echo "clean 16MB blocks: $(awk '$2==4096' /proc/blkmap | wc -l)"; grep DVR /proc/buddyinfo
  # hide the kernel framebuffer's graphics window so only what the app displays is visible
  [ -n "$MC_KEEPFB" ] || $T/vrpc_test osd hide 0x01000000 2>&1 | tail -1
  APP="./DvdPlayer"
  if [ -n "$MC_ROOTAPP" ]; then
    if [ -x $M/usr/local/bin/RootApp ]; then APP="./RootApp DvdPlayer"; echo "launch: RootApp DvdPlayer"
    else echo "MC_ROOTAPP set but no RootApp in tree - falling back to ./DvdPlayer"; fi
  fi
  # A/V sync helper (src/mc/mcsync.c): patches the audio firmware + gives each playback a realtime ref clock.
  for p in $(ps | grep "[t]ools/mcsync" | awk '{print $1}'); do kill $p 2>/dev/null; done
  [ -n "$MC_NOSYNC" ] || { [ -x $T/mcsync ] && $T/mcsync ${MC_SYNCV:+-v}; }
  cd /tmp; ( setsid $MCRUN $M /usr/local/bin $APP > /dev/console 2>&1 < /dev/null & )
  sleep ${MC_WAIT:-45}
  # First home-menu paint has no backdrop on our boot path; re-entering fixes it, so press HOME once.
  if [ -z "$MC_NOHOME" ]; then
    P=$(ps | grep "[U]SBKBD_MONITOR" | awk '{print $1}')
    [ -n "$P" ] && { kill -STOP $P; $T/vtkey $D/vc/0 send 1b 5b 52 4d 30 31 34 33; kill -CONT $P; sleep 4; }
  fi
  echo "threads: $(ps | grep -c "[D]vdPlayer")"
  ;;
stop)
  for p in $(ps | grep "[t]ools/mcsync" | awk '{print $1}'); do kill $p 2>/dev/null; done
  for p in $(ps | grep "[D]vdPlayer" | awk '{print $1}'); do kill -9 $p 2>/dev/null; done; sleep 2
  mount | grep -q " $M/tmp " && umount $M/tmp
  [ -n "$MC_NAND" ] && nand_umount
  [ -f /tmp/inittab.mcorig ] && { cp /tmp/inittab.mcorig /etc/inittab; kill -HUP 1; }
  echo "stopped (reboot for a fully clean state: the video coprocessor keeps its memory claims)"
  ;;
plug)
  P=${2:-sda1}; DSK=$(echo $P | sed 's/[0-9]*$//')
  PHYS=$(readlink /sys/block/$DSK/device 2>/dev/null | sed 's#^\(\.\./\)*#/#')
  [ -n "$PHYS" ] || PHYS=/devices/host0/target0:0:0/0:0:0:0
  echo "plug $P  PHYSDEVPATH=$PHYS"
  MCRUN_KEEPENV=1 ACTION=add DEVPATH=/block/$DSK/$P PHYSDEVPATH=$PHYS PATH=/bin:/sbin:/usr/local/bin HOME=/tmp $MCRUN $M / /sbin/hotplug block; echo "hotplug rc=$?"
  sleep 2; $T/mcmsg $M 4 "$P READY host0 USB 1"
  sleep 3; echo "--- sh.log"; tail -15 $M/tmp/sh.log 2>/dev/null; echo "--- volumes"; ls -la $M/tmp/ramfs/volumes $M/tmp/ramfs/labels 2>/dev/null; mount | grep usbmounts
  ;;
unplug)
  P=${2:-sda1}; DSK=$(echo $P | sed 's/[0-9]*$//')
  MCRUN_KEEPENV=1 ACTION=remove DEVPATH=/block/$DSK/$P PHYSDEVPATH=/devices/host0 PATH=/bin:/sbin HOME=/tmp $MCRUN $M / /sbin/hotplug block; echo "hotplug rc=$?"
  ;;
status)
  echo "threads: $(ps | grep -c "[D]vdPlayer")"; [ -r /proc/blkmap ] && sed -n '1p;7,17p' /proc/blkmap; free | sed -n 2p; cat /proc/swaps
  ;;
*) echo "usage: $0 start|stop|status|plug [sdXN]|unplug [sdXN]  (MC_NAND=1 to run from NAND)"; exit 2;;
esac

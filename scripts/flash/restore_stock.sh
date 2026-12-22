#!/bin/sh
# restore_stock.sh - run ON THE UNIT from the serial root shell of the golden system (kernel #123,
# partition table v5). Puts the unit's own stock backup back. Driven by restore_stock.ps1 on the PC,
# which sends the parts named in the plan; every part is checked in RAM before anything is written.
#   restore_stock.sh dry   receive and check everything, compare the untouched areas, write NOTHING
#   restore_stock.sh GO    the real thing
# Plan file /tmp/r/plan, one line each: <name> <first block> <blocks> <md5>
#   lines "keep*": areas that must already equal the backup (never written)
#   lines "b*": blocks 128-255, held in RAM and written LAST: until then a power cut leaves kernel #123
#   lines "p*": the rest of 256-1823;  line "all": the whole chip, checked at the end
MODE=$1; R=/tmp/r; cd $R || exit 1
C=$R/mtd0c; D=/dev/nand0
die() { echo "RS-FAIL $*"; exit 1; }
rd() { dd if=$C bs=131072 skip=$1 count=$2 2>/dev/null | md5sum | cut -d' ' -f1; }
# Large fast transfers made the Wi-Fi driver stop receiving (2026-12-21); reassociating was not enough,
# reloading the driver was. So: small paced parts, a stalled one is cut off after 40 s, Wi-Fi is restarted
# and the part is asked for again.
wifi() { killall wpa_supplicant udhcpc; sleep 1; ifconfig wlan0 down; rmmod 8192du; sleep 2
  insmod /lib/modules/2.6.12.6-VENUS/8192du.ko; sleep 3; ifconfig wlan0 up
  /usr/sbin/wpa_supplicant -B -Dwext -iwlan0 -c /etc/wpa_supplicant.conf; sleep 8
  /sbin/udhcpc -b -i wlan0 -s /usr/share/udhcpc/default.script; sleep 2; }
get() { try=0; while [ $try -lt 6 ]; do try=$((try+1)); rm -f $R/$1
    ( sleep 40; killall nc ) >/dev/null 2>&1 & w=$!
    echo "RS-WANT $1"; nc -l -p 9999 > $R/$1; kill $w 2>/dev/null
    [ "`md5sum < $R/$1 | cut -d' ' -f1`" = "$4" ] && { echo "RS-GOT $1"; return 0; }
    echo "RS-RETRY $1"; wifi >/dev/null 2>&1
  done; die "bad transfer $1"; }
put() { dd if=$R/$1 of=$D bs=131072 seek=$2 conv=notrunc 2>/dev/null || die "write $1"; sync
  [ "`rd $2 $3`" = "$4" ] || die "readback $1"; echo "RS-WROTE $1"; }
[ "$MODE" = dry -o "$MODE" = GO ] || die "say dry or GO"
grep -q '^mtd2: 01800000 .*"mc"' /proc/mtd && grep -q '^mtd3: 0ac00000 .*"data"' /proc/mtd || die "not partition table v5"
[ -b $D ] || die "no $D"
[ -c $C ] || mknod $C c 90 0
[ -c $R/m2 ] || mknod $R/m2 c 90 4
[ -c $R/m3 ] || mknod $R/m3 c 90 6
grep '^keep' plan > k; while read n s c m; do
  [ "`rd $s $c`" = "$m" ] || die "$n differs from the backup"; echo "RS-SAME $n"; done < k
grep '^b[0-9]' plan > b; exec 4< b; while read n s c m <&4; do get $n $s $c $m; done
if [ $MODE = GO ]; then
  grep -v -e sbfb -e sbdash /etc/inittab > it && cat it > /etc/inittab; kill -HUP 1; sleep 1
  killall sbfb sbtty sbbtproxy 2>/dev/null; sleep 1
  # only while /opt is a mount of its own: otherwise fuser -m would match the root filesystem and kill everything
  if grep -q ' /opt ' /proc/mounts; then fuser -k -m /opt >/dev/null 2>&1; sleep 1; umount /opt || die "/opt is busy"; fi
  # resuming after a stop: the erase is done already when the blank stretch is blank
  set -- `grep '^blank ' plan`
  if [ "`rd $2 $3`" = "$4" ]; then echo RS-RESUME; else
    flash_eraseall $R/m3 >/dev/null 2>&1 || die "erase data"
    flash_eraseall $R/m2 >/dev/null 2>&1 || die "erase mc"
    echo RS-ERASED
  fi
fi
grep '^p[0-9]' plan > p; exec 3< p
while read n s c m <&3; do
  [ $MODE = GO ] && [ "`rd $s $c`" = "$m" ] && { echo "RS-HAVE $n"; continue; }
  get $n $s $c $m; [ $MODE = GO ] && put $n $s $c $m; rm -f $R/$n; done
if [ $MODE = GO ]; then
  exec 4< b; while read n s c m <&4; do put $n $s $c $m; done
  set -- `grep '^all ' plan`; [ "`rd $2 $3`" = "$4" ] || die "whole chip differs"
  echo "RS-DONE whole chip equals the backup"
else rm -f b[0-9]*; echo "RS-DRY-OK nothing written"; fi

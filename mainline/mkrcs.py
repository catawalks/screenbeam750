#!/usr/bin/env python3
"""Make the mainline variant of the unit's rcS.

    mkrcs.py <real rcS> <output>

Three changes to the real /etc/init.d/rcS (the one inside kernel #122):
  1. /dev comes from devtmpfs (the vendor kernel uses a static /dev),
  2. the watchdog that the test launcher arms before the jump is switched off,
  3. /opt by layout marker (block 255): only with "SBLAYOUT7" (one UBI partition 'data' on
     blocks 256-1823, since image m23z) is the UBIFS volume "opt" mounted, after the driver's
     write window is opened for those blocks. Any other marker - "SBLAYOUT6" (UBI on 448-1823,
     images m20z-m22z), "SBLAYOUT5" (YAFFS2 of kernel #122) - leaves /opt empty: the partition
     in this image's device tree would not match. The original YAFFS2 mount block is skipped.
  4. a loop that makes wpa_supplicant try the next stored network when none connects.
     The same loop takes the interface down and up once when a scan returns no network.
The real rcS contains the owner's Wi-Fi fallback configuration, so neither it nor the output
is kept in git: both live in WSL only.
"""
import sys

src, dst = sys.argv[1], sys.argv[2]
s = open(src).read()

a = "OPTFS=sbstore\n"
assert a in s, "rcS: OPTFS line not found"
s = s.replace(a, r'''mount -t devtmpfs dev /dev 2>/dev/null; mkdir -p /dev/pts; mount -t devpts devpts /dev/pts 2>/dev/null
echo "SBML-WDOG $(devmem 0x1801b530 32 2>/dev/null)"
OPTFS=sbstore
if [ -x /bin/sbyaffs ]; then
  D=$(sed -n 's/^mtd\([0-9]*\):.*"data"$/\1/p' /proc/mtd 2>/dev/null)
  LAY=$(dd if=/dev/mtd0ro bs=131072 skip=255 count=1 2>/dev/null | head -c 9)
  echo "SBML-LAYOUT $LAY"
  if [ -n "$D" ] && [ "$LAY" = SBLAYOUT7 ] && ! grep -qw noubi /proc/cmdline; then
    NP=/sys/module/rtd1185_nand/parameters
    echo 256 > $NP/wr_first; echo 1823 > $NP/wr_last
    if ubiattach -m $D -d 0 /dev/ubi_ctrl && mount -t ubifs -o noatime ubi0:opt /opt; then
      OPTFS=ubifs
    else
      echo 0 > $NP/wr_last; echo 0 > $NP/wr_first
    fi
  fi
fi
if false; then
''', 1)

# the original YAFFS2 mount block follows; close the "if false" right before the sbstore fallback
b = 'if [ "$OPTFS" = sbstore ]; then'
assert b in s, "rcS: sbstore fallback not found"
s = s.replace(b, "fi\n" + b, 1)

# Wi-Fi: with more than one stored network the old wpa_supplicant (0.8, wext) can settle on one
# whose access point refuses the unit and never leave it (seen 2026-12-24: "denied authentication
# (status 37)" every 17 s, no network until a restart). Move on to the next network after 40 s
# without a connection.
w = "# --- end WIFI-BRINGUP ---"
assert w in s, "rcS: end of the Wi-Fi block not found"
s = s.replace(w, w + r'''
(
  n=$(grep -c '^network=' $WPA 2>/dev/null); n=${n:-0}
  i=0; bad=0
  while sleep 20; do
    st=$(wpa_cli -i$WIFACE status 2>/dev/null | sed -n 's/^wpa_state=//p')
    if [ "$st" = COMPLETED ]; then bad=0; continue; fi
    bad=$((bad+1)); [ $bad -lt 2 ] && continue
    # a radio that hears nothing (seen after kexec from a mainline kernel, 2026-12-26/27: scans
    # return no network at all until the interface is taken down and up once)
    if [ "$(wpa_cli -i$WIFACE scan_results 2>/dev/null | wc -l)" -le 1 ]; then
      echo "SBML-WIFI no scan results: interface down/up"
      ifconfig $WIFACE down; sleep 2; ifconfig $WIFACE up; bad=0; continue
    fi
    bad=0; [ "$n" -gt 1 ] || continue
    i=$(( (i+1) % n ))
    echo "SBML-WIFI no connection: trying network $i"
    wpa_cli -i$WIFACE select_network $i >/dev/null 2>&1
  done
) &
''', 1)

c = 'echo "=== rcS done; root serial shell follows ==="'
assert c in s, "rcS: end marker not found"
s = s.replace(c, c + '\necho "SBML-SHELL (full system, /opt from $OPTFS)"', 1)

open(dst, "w", newline="\n").write(s)

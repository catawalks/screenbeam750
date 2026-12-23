#!/usr/bin/env python3
# patch_rcs_yaffs.py - make the initramfs boot script mount /opt from the YAFFS2 "data" partition,
# falling back to the old sbstore blob restore.  Run in WSL x96build; idempotent; keeps a backup
# (rcS.pre-yaffs).  Also installs the current sbstore (sbstore-v2, since table v5 a no-op stub) and sbcfg
# (file-backed) into the initramfs, and adds the layout-marker guard.
#
# Boot logic written into rcS:
#   1. find the mtd index of the partition named "data" (partition table v3); none -> sbstore
#   2. mount -t yaffs2 -o noatime on /opt
#   3. accept it only if the marker /opt/.yaffs-opt exists (written by src/yaffs/y_migrate.sh
#      after a verified copy); otherwise unmount and restore the sbstore blob into RAM as before
#   4. a file /etc/noyaffs or the kernel argument "noyaffs" forces the sbstore path
import sys, shutil, os
R = "/root/sbrootfs/initramfs"
P = R + "/etc/init.d/rcS"
s = open(P).read()
if "YAFFS-OPT" in s:
    print("[rcS] already has the YAFFS2 /opt block")
else:
    old = "mkdir -p /opt/bin\n/usr/sbin/sbstore restore 2>/dev/null\n"
    assert old in s, "PKG restore anchor not found in rcS"
    new = '''# --- YAFFS-OPT: /opt lives on the YAFFS2 "data" NAND partition; sbstore blob = fallback ---
mkdir -p /opt
OPTFS=sbstore
YD=$(sed -n 's/^mtd\\([0-9]*\\):.*"data"$/\\1/p' /proc/mtd 2>/dev/null)
if [ -n "$YD" ] && [ ! -f /etc/noyaffs ] && ! grep -qw noyaffs /proc/cmdline; then
  [ -b /dev/optfs ] || mknod /dev/optfs b 31 "$YD" 2>/dev/null
  if mount -t yaffs2 -o noatime /dev/optfs /opt 2>/dev/null; then
    if [ -f /opt/.yaffs-opt ]; then OPTFS=yaffs2; else umount /opt 2>/dev/null; fi
  fi
fi
if [ "$OPTFS" = sbstore ]; then
  mkdir -p /opt/bin
  /usr/sbin/sbstore restore 2>/dev/null
fi
echo "=== /opt from $OPTFS ==="
# --- end YAFFS-OPT ---
'''
    if not os.path.exists(P + ".pre-yaffs"):
        shutil.copy2(P, P + ".pre-yaffs")
    open(P, "w").write(s.replace(old, new, 1))
    print("[rcS] YAFFS2 /opt block added (backup rcS.pre-yaffs)")
# --- layout marker (table v5, 2026-12-19): mount YAFFS2 only when block 255 says SBLAYOUT5
s = open(P).read()
cond = 'if [ -n "$YD" ] && [ ! -f /etc/noyaffs ] && ! grep -qw noyaffs /proc/cmdline; then\n'
if "SBLAYOUT5" in s:
    print("[rcS] layout-v5 guard already present")
elif "SBLAYOUT4" in s:
    s = s.replace("skip=449 count=1", "skip=255 count=1").replace("SBLAYOUT4", "SBLAYOUT5")
    s = s.replace('# layout marker: block 449 starts with SBLAYOUT5 once /opt has been built on the v4 "data" partition',
                  '# layout marker: block 255 starts with SBLAYOUT5 once /opt has been built on the v5 "data" partition')
    open(P, "w").write(s); print("[rcS] layout guard moved to block 255 / SBLAYOUT5")
else:
    assert cond in s, "YAFFS-OPT condition line not found"
    guard = ('# layout marker: block 255 starts with SBLAYOUT5 once /opt has been built on the v5 "data" partition\n'
             '[ -b /dev/nand0 ] || mknod /dev/nand0 b 31 0 2>/dev/null\n'
             'LAY=$(dd if=/dev/nand0 bs=131072 skip=255 count=1 2>/dev/null | head -c 9)\n'
             'if [ -n "$YD" ] && [ "$LAY" = SBLAYOUT5 ] && [ ! -f /etc/noyaffs ] && ! grep -qw noyaffs /proc/cmdline; then\n')
    open(P, "w").write(s.replace(cond, guard, 1)); print("[rcS] layout-v5 guard added")
# --- settings: sbcfg is a file on /opt now, so CONFIG-RESTORE has to run AFTER /opt is mounted
s = open(P).read()
a, b = "# --- CONFIG-RESTORE", "# --- end CONFIG-RESTORE ---\n"
i0 = s.index(a); i1 = s.index(b) + len(b)
blk = s[i0:i1]
end = "# --- end YAFFS-OPT ---\n"
if i0 < s.index(end):
    blk = blk.replace("persisted in NAND (sbcfg block 1024)", "persisted by sbcfg (a file in /opt/wifi since table v5)")
    s = s[:i0] + s[i1:]
    k = s.index(end) + len(end)
    s = s[:k] + blk + s[k:]
    open(P, "w").write(s); print("[rcS] CONFIG-RESTORE moved after the /opt mount")
else:
    print("[rcS] CONFIG-RESTORE already after the /opt mount")
# sbcfg and sbstore-v2: beside this script first, then $SB_REPO/src (the full working tree)
HERE = os.path.dirname(os.path.abspath(__file__))
def find(name):
    for d in (HERE, os.path.join(os.environ.get("SB_REPO", ""), "src")):
        if os.path.isfile(os.path.join(d, name)):
            return os.path.join(d, name)
    sys.exit("%s not found beside this script or in $SB_REPO/src" % name)
CF = R + "/usr/sbin/sbcfg"
data = open(find("sbcfg"), "rb").read().replace(b"\r\n", b"\n")
if open(CF, "rb").read() != data:
    open(CF, "wb").write(data); os.chmod(CF, 0o755); print("[rcS] initramfs sbcfg replaced with sbcfg (file-backed)")
else:
    print("[rcS] initramfs sbcfg already current")
src = find("sbstore-v2")
dst = R + "/usr/sbin/sbstore"
if open(src, "rb").read() != open(dst, "rb").read():
    if not os.path.exists(dst + ".pre-yaffs"):
        shutil.copy2(dst, dst + ".pre-yaffs")
    data = open(src, "rb").read().replace(b"\r\n", b"\n")
    open(dst, "wb").write(data); os.chmod(dst, 0o755)
    print("[rcS] initramfs sbstore replaced with sbstore-v2 (%d bytes)" % len(data))
else:
    print("[rcS] initramfs sbstore already current")

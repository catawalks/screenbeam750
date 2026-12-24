#!/bin/bash
# mc_sqsh_flash.sh [block] [nostage]  (WSL x96build) - 2026-12-19
# Writes /root/mcsq/mc.sqsh.aes to NAND at <block> (default 1040), reads it back through the char
# device, loop-mounts it and compares every file against /tmp/mcro.sha1 on the device (push
# /root/mcsq/dev.sha1 there first). It prints, but does NOT stop on, a non-blank target: check it.
# WSL: write the encrypted squashfs to NAND at block $1 (default 1040), verify, test-mount, compare every file
BLK=${1:-1040}
S="ssh -i /root/sb_root -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o LogLevel=ERROR -o ConnectTimeout=8 root@UNIT_IP"
W=/root/mcsq; IMG=$W/mc.sqsh.aes
SZ=$(stat -c %s $IMG); NB=$((SZ/131072)); SHA=$(sha1sum $IMG | cut -d' ' -f1)
echo "image $SZ bytes, $NB blocks, sha $SHA -> NAND blocks $BLK..$((BLK+NB-1))"
if [ "${2:-}" != "nostage" ]; then
  echo "== stage to /mnt/data"
  timeout 300 $S 'cat > /mnt/data/mc.sqsh.aes; sync' < $IMG
fi
timeout 120 $S "[ \"\$(sha1sum /mnt/data/mc.sqsh.aes | cut -d' ' -f1)\" = $SHA ] && echo STAGE-OK || echo STAGE-FAIL" | tee /tmp/mg2.st
grep -q STAGE-OK /tmp/mg2.st || exit 1
timeout 900 $S "BLK=$BLK NB=$NB SHA=$SHA sh -s" <<'EOF'
ps | grep -q "[D]vdPlayer" && { echo APP-RUNNING; exit 1; }
[ -c /tmp/mtd0c ] || mknod /tmp/mtd0c c 90 0
if [ -z "$FORCE" ]; then
  echo "== blank check of target blocks (char device)"
  NF=$(dd if=/tmp/mtd0c bs=131072 skip=$BLK count=$NB 2>/dev/null | tr -d '\377' | wc -c)
  echo "non-FF bytes in target: $NF"
fi
echo "== write"
t0=$(cut -d. -f1 /proc/uptime)
dd if=/mnt/data/mc.sqsh.aes of=/dev/nand0 bs=131072 seek=$BLK conv=notrunc 2>&1 | tail -1; sync
echo "write took $(( $(cut -d. -f1 /proc/uptime) - t0 )) s"
echo "== readback via char device"
RB=$(dd if=/tmp/mtd0c bs=131072 skip=$BLK count=$NB 2>/dev/null | sha1sum | cut -d' ' -f1)
[ "$RB" = "$SHA" ] && echo "READBACK-OK" || { echo "READBACK-FAIL $RB"; exit 1; }
echo "== mount from NAND and compare every file"
[ -b /dev/loop1 ] || mknod /dev/loop1 b 7 1
losetup -d /dev/loop1 2>/dev/null
losetup -o $((BLK*131072)) -r /dev/loop1 /dev/nand0 || { echo LOSETUP-FAIL; exit 1; }
mkdir -p /mnt/mcsq; mount -t squashfs -o ro /dev/loop1 /mnt/mcsq || { echo MOUNT-FAIL; dmesg | tail -3; losetup -d /dev/loop1; exit 1; }
ls -la /mnt/mcsq
t0=$(cut -d. -f1 /proc/uptime)
( cd /mnt/mcsq && find . -type f | sort | xargs sha1sum ) > /tmp/mcsq.sha1
echo "full read took $(( $(cut -d. -f1 /proc/uptime) - t0 )) s"
if cmp /tmp/mcsq.sha1 /tmp/mcro.sha1; then echo "ALL-FILES-MATCH $(wc -l < /tmp/mcsq.sha1)"; else echo FILES-DIFFER; diff /tmp/mcsq.sha1 /tmp/mcro.sha1 | head; fi
ls -la /mnt/mcsq/mc/dev 2>/dev/null | head -5
echo -n "exec test: "; /mnt/mcsq/tools/vrpc_test 2>&1 | head -1
umount /mnt/mcsq; losetup -d /dev/loop1 2>/dev/null; echo unmounted
EOF

#!/bin/bash
# mc_sqsh_build.sh [pull]  (WSL x96build) - 2026-12-19
# Mounts the media-center image that is on NAND, checks it for secret-looking files, and with "pull"
# copies the tree to /root/mcsq/tree, verifies it file-for-file and builds /root/mcsq/mc.sqsh.aes
# (squashfs 3.0 via the vendor mksquashfs, AES-128-ECB with gKIMG, padded to whole NAND blocks).
# NOTE: written when the NAND image was ext2 at block 256; for a squashfs source change the mount line.
# WSL: inspect the live NAND ext2 image for anything secret-looking, then pull the tree and build the squashfs
S="ssh -i /root/sb_root -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o LogLevel=ERROR -o ConnectTimeout=8 root@UNIT_IP"
MK3=/root/gpl_full/ScreenBeam_750_GPL_2.15.27.0/image_file_avhdd_jupiter_sbpro_release/components/bin/mksquashfs
KEY=d23e6278f4ed8d61be4418d34e078309
W=/root/mcsq; rm -rf $W; mkdir -p $W/tree
timeout 60 $S 'sh -s' <<'EOF'
ps | grep -q "[D]vdPlayer" && { echo APP-RUNNING; exit 1; }
[ -b /dev/loop0 ] || mknod /dev/loop0 b 7 0
losetup -d /dev/loop0 2>/dev/null
losetup -o 33554432 -r /dev/loop0 /dev/nand0 || exit 1
mkdir -p /mnt/mcro; mount -t ext2 -o ro /dev/loop0 /mnt/mcro || exit 1
ls -la /mnt/mcro; df -k /mnt/mcro | tail -1
echo "--- secret-looking files"
grep -rlE "psk=|passphrase|long_lived|BEGIN .*PRIVATE" /mnt/mcro 2>/dev/null | head -20
find /mnt/mcro -name "wpa*.conf" -o -name "*.pem" -o -name "*.key" -o -name "ha.conf" -o -name "unifi.conf" | head -20
echo "--- end"
EOF
[ "${1:-}" = "pull" ] || { echo "inspect only (run with 'pull' to continue)"; timeout 20 $S 'umount /mnt/mcro; losetup -d /dev/loop0'; exit 0; }
echo "== pull tree"
timeout 600 $S 'tar cf - -C /mnt/mcro .' > $W/tree.tar; echo "tar rc=$? size=$(stat -c %s $W/tree.tar)"
timeout 120 $S 'cd /mnt/mcro && find . -type f | sort | xargs sha1sum > /tmp/mcro.sha1; wc -l < /tmp/mcro.sha1; cat /tmp/mcro.sha1' > $W/dev.sha1.raw
timeout 20 $S 'umount /mnt/mcro; losetup -d /dev/loop0; echo unmounted'
tail -n +2 $W/dev.sha1.raw > $W/dev.sha1; head -1 $W/dev.sha1.raw
tar xpf $W/tree.tar -C $W/tree --numeric-owner; rm -f $W/tree.tar
rm -rf $W/tree/lost+found
( cd $W/tree && find . -type f | sort | xargs sha1sum ) > $W/wsl.sha1
cmp $W/dev.sha1 $W/wsl.sha1 && echo "TREE-COPY-MATCH $(wc -l < $W/wsl.sha1) files" || { echo TREE-COPY-DIFF; diff $W/dev.sha1 $W/wsl.sha1 | head; exit 1; }
du -sm $W/tree; ls -la $W/tree
$MK3 $W/tree $W/mc.sqsh -noappend 2>&1 | grep -E "Filesystem size|Number of (inodes|files|symbolic|device)"
SZ=$(stat -c %s $W/mc.sqsh); echo "plain size $SZ mod4096=$((SZ%4096)) blocks=$(( (SZ+131071)/131072 ))"
openssl enc -aes-128-ecb -e -K $KEY -nopad -in $W/mc.sqsh -out $W/mc.sqsh.aes
# pad to a whole NAND block with 0xff so the written area is well defined
NB=$(( (SZ+131071)/131072 )); PAD=$(( NB*131072 - SZ ))
head -c $PAD /dev/zero | tr '\0' '\377' >> $W/mc.sqsh.aes
ls -la $W/mc.sqsh $W/mc.sqsh.aes; sha1sum $W/mc.sqsh.aes; echo "NB=$NB"
unsquashfs -s $W/mc.sqsh | head -4

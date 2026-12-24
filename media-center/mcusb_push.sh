#!/bin/bash
# mcusb_push.sh [--tree] : put the launcher + tools on the stick (/mnt/data); with --tree also re-extract the staged app tree
# (/root/mc_stage.tar from stage_mc.sh). Run in WSL x96build.
K="-i /root/sb_root -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o ConnectTimeout=10 -o LogLevel=ERROR"
H=root@${SB_IP:-UNIT_IP}
timeout 30 ssh $K $H 'mount | grep -q " /mnt/data " || { echo "stick not mounted"; exit 1; }; mkdir -p /mnt/data/tools' || exit 1
put() { timeout 120 ssh $K $H "cat > $2 && chmod 755 $2" < $1; }
sed 's/\r$//' <repo>/src/mc/mcstart.sh > /root/mcstart.sh; put /root/mcstart.sh /mnt/data/mcstart.sh
put /root/fusion_build/fusion.ko /mnt/data/tools/fusion.ko
put /root/blkmap_build/blkmap.ko /mnt/data/tools/blkmap.ko
put /root/vtkey_build/vtkey /mnt/data/tools/vtkey
[ -f /root/mcsync_build/mcsync ] && put /root/mcsync_build/mcsync /mnt/data/tools/mcsync
put /root/vrpc_build/vrpc_test /mnt/data/tools/vrpc_test
put /root/liverootfs/usr/local/bin/strace /mnt/data/tools/strace
if [ "$1" = "--tree" ]; then
  timeout 900 ssh $K $H 'ps | grep -q "[D]vdPlayer" && { echo "app running - not replacing tree"; exit 1; }; mount | grep " /mnt/data/mc/" | awk "{print \$3}" | while read m; do umount $m; done; rm -rf /mnt/data/mc /mnt/data/mcrun; tar xf - -C /mnt/data; sync; du -sk /mnt/data/mc | cut -f1' < /root/mc_stage.tar
fi
timeout 30 ssh $K $H 'sync; ls -la /mnt/data /mnt/data/tools | cut -c1-80'

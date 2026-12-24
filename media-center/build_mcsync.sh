#!/bin/bash
# build mcsync (static mipsel) -> /root/mcsync_build/mcsync ; "push" also copies it to the stick's tools dir
set -e
mkdir -p /root/mcsync_build
/root/uclibcng/mips32el--uclibc--stable-2021.11-1/bin/mipsel-linux-gcc -std=gnu99 -Os -static -no-pie -o /root/mcsync_build/mcsync <repo>/src/mc/mcsync.c
ls -la /root/mcsync_build/mcsync
if [ "$1" = push ]; then
  S="ssh -i /root/sb_root -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o ConnectTimeout=10 -o LogLevel=ERROR root@UNIT_IP"
  cat /root/mcsync_build/mcsync | $S 'cat > /mnt/data/tools/mcsync.new && chmod +x /mnt/data/tools/mcsync.new && mv /mnt/data/tools/mcsync.new /mnt/data/tools/mcsync && sync && ls -la /mnt/data/tools/mcsync'
  cat <repo>/src/mc/mcstart.sh | $S 'cat > /mnt/data/mcstart.sh && sync && grep -c mcsync /mnt/data/mcstart.sh'
fi

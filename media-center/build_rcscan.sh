#!/bin/bash
# build rcscan (static mipsel) and copy it to the device's /tmp
set -e
cd <repo>/src/mc
/root/uclibcng/mips32el--uclibc--stable-2021.11-1/bin/mipsel-linux-gcc -std=gnu99 -Os -static -no-pie -o rcscan.bin rcscan.c
S="ssh -i /root/sb_root -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o ConnectTimeout=10 -o LogLevel=ERROR root@UNIT_IP"
cat rcscan.bin | $S 'cat > /tmp/rcscan; chmod +x /tmp/rcscan; /tmp/rcscan hex 0x01d957d0 8; /tmp/rcscan hex 0x01d96234 8'

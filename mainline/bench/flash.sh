#!/bin/bash
HERE=$(cd "$(dirname "$0")" && pwd)
# flash.sh <tag> [--reboot] - flash a packed mainline block set from the RUNNING MAINLINE system.
#   bash mainline/bench/flash.sh m22z
# Pushes own-system/nand-hdmi-ml-<tag>/{table,kernel}_block.bin to /tmp on the unit and runs
# /bin/sbflashk there (table to block 128, kernel to 129-180, every page read back, SHA-1 of the
# chip compared with the files). Any other block set works too: flash.sh -d nand-hdmi122 puts the
# vendor kernel #122 back. Kexec-test the image first (mltest.ps1); pack it with package.sh.
K="-i ${SB_KEY:?set SB_KEY to your SSH private key} -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o BatchMode=yes -o ConnectTimeout=10 -o LogLevel=ERROR"
H=root@${SB_IP:?set SB_IP to your unit}
if [ "$1" = -d ]; then D=$2; shift 2; else D=nand-hdmi-ml-$1; shift; fi
ND=${SB_SETS:-$HERE/../out}/$D
[ -f "$ND/table_block.bin" ] && [ -f "$ND/kernel_block.bin" ] || { echo "usage: $0 <tag> | -d <block-set dir> [--reboot]"; exit 1; }
[ "$(stat -c %s $ND/kernel_block.bin)" = 6815744 ] && [ "$(stat -c %s $ND/table_block.bin)" = 131072 ] || { echo "not a 1 + 52 block set - abort"; exit 1; }
timeout 30 ssh $K $H 'uname -r | grep -q "^6\." && [ -x /bin/sbflashk ]' || { echo "the unit is not on a mainline system with sbflashk (use src/restore/flash_kernel.sh on #122)"; exit 1; }
ET=$(sha1sum $ND/table_block.bin | cut -c1-40); EK=$(sha1sum $ND/kernel_block.bin | cut -c1-40)
echo "set $D: table $ET  kernel $EK"
timeout 60 ssh $K $H 'cat > /tmp/tflash.bin' < $ND/table_block.bin
timeout 240 ssh $K $H 'cat > /tmp/kflash.bin' < $ND/kernel_block.bin
timeout 300 ssh $K $H "[ \"\$(sha1sum < /tmp/tflash.bin | cut -c1-40)\" = $ET ] && [ \"\$(sha1sum < /tmp/kflash.bin | cut -c1-40)\" = $EK ] || { echo PUSH-BAD; exit 1; }; sbflashk /tmp/tflash.bin /tmp/kflash.bin; rc=\$?; rm -f /tmp/tflash.bin /tmp/kflash.bin; sync; exit \$rc" | tee /tmp/flash_ml.out
grep -q FLASH-VERIFIED-OK /tmp/flash_ml.out || { echo "NOT verified - do NOT restart; run it again"; exit 2; }
if [ "$1" = --reboot ]; then timeout 10 ssh $K $H 'reboot' 2>/dev/null; echo "restart requested"; fi

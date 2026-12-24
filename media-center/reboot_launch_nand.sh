#!/bin/bash
# reboot_launch_nand.sh [ENV...]   (Git Bash, from the project root)
# Clean reboot, then launch the media center from its NAND image and report.
# Extra env for mcstart.sh can be given, e.g.:  reboot_launch_nand.sh MC_BLK=256 MC_FS=ext2
# One launch per boot; do not run while something is playing (reboot hangs during playback).
cd "$(dirname "$0")/../.." || exit 1
S="ssh -i keys/sb_root -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o LogLevel=ERROR -o ConnectTimeout=6 root@UNIT_IP"
ENVS="MC_NAND=1 MC_ROOTAPP=1 MC_WAIT=40 $*"
timeout 15 $S 'reboot' 2>/dev/null; echo "reboot sent"; sleep 25
up=0; for i in $(seq 1 40); do timeout 10 $S 'true' 2>/dev/null && { up=1; echo "up after ~$((25+i*4)) s"; break; }; sleep 4; done
[ "$up" = 1 ] || { echo "NO-COMEBACK"; exit 1; }
sleep 20
U=$(timeout 15 $S 'cut -d. -f1 /proc/uptime'); [ "${U:-999}" -lt 120 ] || { echo "device did not reboot (uptime $U s)"; exit 1; }
timeout 15 $S 'uname -v; mount | grep " /opt "; /opt/bin/optcheck 2>&1 | tail -1'
timeout 15 $S "rm -f /tmp/mclaunch.log; $ENVS setsid sh /opt/mc/mcstart.sh start >/tmp/mclaunch.log 2>&1 </dev/null & echo launched"
sleep 70
timeout 20 $S 'tail -12 /tmp/mclaunch.log; echo "--- threads: $(ps | grep -c "[D]vdPlayer")"; mount | grep -E "mcro|loop0"; free | sed -n 2p'

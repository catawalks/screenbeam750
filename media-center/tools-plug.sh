#!/bin/bash
# tools-plug.sh [sdXN] : tell the running media-center app that the USB stick was plugged (default sda1).
# Picks the launcher that matches how the app was started: the NAND one (/opt/mc/mcstart.sh with
# MC_NAND=1, when /mnt/mcn is mounted) or the stick one (/mnt/data/mcstart.sh).   [NAND case added 2026-12-19]
# Do NOT plug while the app is on the home menu (it crashes) - open the File Browser first.
S="timeout 90 ssh -i /root/sb_root -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o ConnectTimeout=10 -o LogLevel=ERROR root@${SB_IP:-UNIT_IP}"
P=${1:-sda1}
$S "if grep -q ' /mnt/mcn ' /proc/mounts; then MC_NAND=1 sh /opt/mc/mcstart.sh plug $P; else sh /mnt/data/mcstart.sh plug $P; fi 2>&1 | grep -E 'hotplug rc|mcmsg|usbmounts/$P type'; ps | grep -c '[D]vdPlayer'"

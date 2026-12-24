#!/bin/bash
# after the stick is plugged into the running app: show /mnt/data/media2 (ext2) as <stick>/media/Sync in the File Browser
S="timeout 30 ssh -i /root/sb_root -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o ConnectTimeout=10 -o LogLevel=ERROR root@${SB_IP:-UNIT_IP}"
$S 'T=/mnt/data/mc/tmp/usbmounts/sda1/media/Sync; [ -d $T ] || { echo "no $T (stick not plugged in the app?)"; exit 1; }; mount | grep -q " $T " || mount -o bind /mnt/data/media2 $T; ls $T | tr "\n" " "'

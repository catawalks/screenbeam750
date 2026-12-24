#!/bin/bash
# tools-keys.sh <key>... : inject key presses into the running media-center app (launched by mcstart.sh).
# The app's USBKBD thread reads the console (/dev/vc/0, K_XLATE): single chars (0d=Enter, 1b=Return/back, 09=Tab,
# letters...) or a complete 3-byte arrow sequence. Player transport = remote codes ESC[RC01b0..b7: play pause ff fr next prev stop (2026-12-14). We queue bytes with TIOCSTI while that thread is SIGSTOPped,
# so a sequence is read in one piece. Keys: up down left right enter esc tab home (home = remote code ESC[RM0143 = cmd 3 = HOME via patches P11/P12; 'menu' = ESC[RM0124 = cmd 0x11), or hex bytes joined by '.' (e.g. 6d).
# GAP = seconds between keys (default 3). Works without a USB keyboard attached.
S="timeout 120 ssh -i /root/sb_root -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o ConnectTimeout=10 -o LogLevel=ERROR root@${SB_IP:-UNIT_IP}"
CMD='if grep -q " /mnt/mcn " /proc/mounts; then V=/mnt/mcro/tools/vtkey; TTY=/mnt/mcn/dev/vc/0; else V=/mnt/data/tools/vtkey; TTY=/mnt/data/mc/dev/vc/0; fi; P=$(ps | grep "[U]SBKBD_MONITOR" | awk "{print \$1}"); [ -n "$P" ] || { echo "app keyboard thread not running"; exit 1; }; '
for k in "$@"; do
  case $k in up) b="1b 5b 41";; down) b="1b 5b 42";; right) b="1b 5b 43";; left) b="1b 5b 44";; enter) b="0d";; esc) b="1b";; tab) b="09";; home) b="1b 5b 52 4d 30 31 34 33";; menu) b="1b 5b 52 4d 30 31 32 34";; play) b="1b 5b 52 43 30 31 62 30";; pause) b="1b 5b 52 43 30 31 62 31";; ff) b="1b 5b 52 43 30 31 62 33";; fr) b="1b 5b 52 43 30 31 62 34";; next) b="1b 5b 52 43 30 31 62 35";; prev) b="1b 5b 52 43 30 31 62 36";; stop) b="1b 5b 52 43 30 31 62 37";; *) b="${k//./ }";; esac
  CMD="$CMD kill -STOP \$P; \$V \$TTY send $b; kill -CONT \$P; sleep ${GAP:-3};"
done
$S "$CMD echo keys-sent; ps | grep -c '[D]vdPlayer'"

#!/bin/bash
# tools-opens.sh <seconds> <key>... : strace the media-center app's MAIN thread for file opens while injecting keys,
# then print the distinct paths it tried to open (and whether they existed). Shows which images a screen wants.
S="timeout 180 ssh -i /root/sb_root -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o ConnectTimeout=10 -o LogLevel=ERROR root@${SB_IP:-UNIT_IP}"
T=$1; shift
$S "P=\$(ps | grep '[M]AIN' | awk '{print \$1}'); [ -n \"\$P\" ] || { echo 'app not running'; exit 1; }; rm -f /tmp/st.txt; (/mnt/data/tools/strace -e trace=open -p \$P -o /tmp/st.txt & echo \$! > /tmp/st.pid); sleep 2"
bash <repo>/src/mc/tools-keys.sh "$@" | tail -1
$S "sleep $T; kill \$(cat /tmp/st.pid) 2>/dev/null; sleep 1; grep -o 'open(\"[^\"]*\"[^)]*) *= *[-0-9A-Z a-z()]*' /tmp/st.txt | sed 's/open(\"//; s/\", [A-Z_|0-9]*)//; s/, 0[0-9]*)//' | sort | uniq -c | sort -rn | grep -v -E '/proc/|/dev/|/tmp/' | head -60"

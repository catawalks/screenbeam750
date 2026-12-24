#!/bin/bash
# tools-fstrace.sh <seconds> <grep-pattern> <key>... : strace ALL file-related syscalls of the app's MAIN thread while
# injecting keys; print the lines matching the pattern (e.g. 'ramfs|usbmounts|media').
S="timeout 180 ssh -i /root/sb_root -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o ConnectTimeout=10 -o LogLevel=ERROR root@${SB_IP:-UNIT_IP}"
T=$1; PAT=$2; shift 2
$S "P=\$(ps | grep "${THREAD:-[M]AIN}" | awk '{print \$1}'); [ -n \"\$P\" ] || { echo 'app not running'; exit 1; }; rm -f /tmp/st.txt; (/mnt/data/tools/strace -e trace=file,getdents,getdents64 -p \$P -o /tmp/st.txt & echo \$! > /tmp/st.pid); sleep 2"
bash <repo>/src/mc/tools-keys.sh "$@" | tail -1
$S "sleep $T; kill \$(cat /tmp/st.pid) 2>/dev/null; sleep 1; wc -l < /tmp/st.txt; grep -E '$PAT' /tmp/st.txt | cut -c1-170 | uniq -c | head -${MAXL:-70}"

#!/bin/bash
# tools-rc.sh <rcscan args...> : run /tmp/rcscan on the device (see rcscan.c)
ssh -i /root/sb_root -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o ConnectTimeout=10 -o LogLevel=ERROR root@UNIT_IP "RC_N=$RC_N RC_MS=$RC_MS ${RC_SET116:+RC_SET116=$RC_SET116} /tmp/rcscan $*"

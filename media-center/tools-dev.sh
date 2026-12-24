#!/bin/bash
# tools-dev.sh <file-with-commands> : run a local command file on the device through ssh (avoids quoting trouble)
ssh -i /root/sb_root -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o ConnectTimeout=10 -o LogLevel=ERROR root@UNIT_IP sh -s < "$1"

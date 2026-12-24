#!/bin/bash
# tools-rcdump.sh <phys> : hexdump the 128-byte REFCLOCK at <phys> and print the decoded fields 4 times
A=$1
ssh -i /root/sb_root -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o ConnectTimeout=10 -o LogLevel=ERROR root@UNIT_IP "dd if=/dev/mem bs=4 skip=\$(( $A / 4 )) count=32 2>/dev/null | hexdump -C; /tmp/rcscan watch $A 4 500"

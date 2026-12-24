#!/bin/bash
# build mcsh (static mipsel restricted /bin/sh) -> /root/mcsh_build/mcsh
set -e
mkdir -p /root/mcsh_build
/root/uclibcng/mips32el--uclibc--stable-2021.11-1/bin/mipsel-linux-gcc -std=gnu99 -Os -static -no-pie -o /root/mcsh_build/mcsh <repo>/src/mc/mcsh.c
ls -la /root/mcsh_build/mcsh
file /root/mcsh_build/mcsh 2>/dev/null || true

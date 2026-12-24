#!/bin/bash
# build segvwatch (static mipsel) -> /root/segvwatch_build/segvwatch
set -e
mkdir -p /root/segvwatch_build
/root/uclibcng/mips32el--uclibc--stable-2021.11-1/bin/mipsel-linux-gcc -std=gnu99 -Os -static -no-pie -o /root/segvwatch_build/segvwatch <repo>/src/mc/segvwatch.c
ls -la /root/segvwatch_build/segvwatch
file /root/segvwatch_build/segvwatch 2>/dev/null || true

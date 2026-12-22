#!/bin/bash
# Build the tiny kdtext console helper for the first-boot setup screen (MIPS userland).
# Run in your build env (see docs/BUILD.md):  bash scripts/build/build_kdtext.sh
set -e
SB_REPO="${SB_REPO:-$(cd "$(dirname "$0")/../.." && pwd)}"
T=/root/uclibcng/mips32el--uclibc--stable-2021.11-1/bin
mkdir -p /root/golden_build $SB_REPO/build
$T/mipsel-linux-gcc -std=gnu99 -Os -Wall -static -no-pie -o /root/golden_build/kdtext $SB_REPO/scripts/build/kdtext.c
$T/mipsel-linux-strip /root/golden_build/kdtext
cp /root/golden_build/kdtext $SB_REPO/build/kdtext; ls -l /root/golden_build/kdtext

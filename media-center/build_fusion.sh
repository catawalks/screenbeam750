#!/bin/bash
# Build the DirectFB "fusion" kernel module (linux-fusion 8.2.1 from the GPL tree) for OUR kernel.
# DvdPlayer's DirectFB is the multi-application build and needs /dev/fusion0. Run in WSL x96build.
set -e
export PATH=/root/msdk-4.3.6-mips-EL-2.6.12.6-0.9.30.3/bin:$PATH
KT=/root/sbrootfs/kernelsrc/linux-2.6.12
G=/root/gpl_full/ScreenBeam_750_GPL_2.15.27.0/Actiontec_QA20120411_Jupiter_1185_AP431867_20120623_release
SRC=$G/system/branch_src_sharedMemory_integration/Platform_Lib/Graphics/DirectFB/linux-fusion-8.2.1/linux
B=/root/fusion_build; rm -rf $B; mkdir -p $B
cp $SRC/drivers/char/fusion/*.[ch] $B/
mkdir -p $B/include/linux; cp $SRC/include/linux/fusion.h $B/include/linux/
# 2.6.12 compatibility for symbols the 8.2.1 source expects from Realtek's newer trees
cat > $B/sb_compat.h <<'COMPAT'
#ifndef SB_FUSION_COMPAT_H
#define SB_FUSION_COMPAT_H
#define is_saturn_cpu() 0
#define task_pgrp(t) process_group(t)
#define kill_pgrp(pg, sig, priv) kill_pg((pg), (sig), (priv))
#endif
COMPAT
cat > $B/Makefile <<'MK'
obj-m := fusion.o
fusion-y := call.o entries.o fifo.o fusiondev.o fusionee.o list.o property.o reactor.o ref.o skirmish.o shmpool.o
EXTRA_CFLAGS += -I$(src)/include -DFUSION_CALL_INTERRUPTIBLE -include $(src)/sb_compat.h
MK
make -C $KT M=$B ARCH=mips CROSS_COMPILE=mipsel-linux- modules 2>&1 | grep -E 'error|Error|warning: impl|MODPOST|\.ko' | head -30
ls -la $B/fusion.ko && strings $B/fusion.ko | grep '^vermagic'
for s in $(mipsel-linux-nm -u $B/fusion.ko | awk '{print $2}'); do grep -q " $s\$" $KT/System.map || echo "MISSING in kernel: $s"; done
echo symcheck-done
mipsel-linux-strip --strip-debug $B/fusion.ko; ls -la $B/fusion.ko
cp $B/fusion.ko <repo>/src/mc/fusion.ko

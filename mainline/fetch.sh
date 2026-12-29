#!/bin/bash
# Fetch and unpack the mainline kernel source used for the RTD1185 port.
set -e
V=${1:-6.18.71}
SB_HOME=${SB_HOME:-$HOME/sb750-mainline}
mkdir -p $SB_HOME && cd $SB_HOME
[ -f linux-$V.tar.xz ] || curl -fL --retry 3 -o linux-$V.tar.xz https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-$V.tar.xz
curl -fsL -o sha256sums.asc https://cdn.kernel.org/pub/linux/kernel/v6.x/sha256sums.asc
want=$(grep " linux-$V.tar.xz\$" sha256sums.asc | cut -d' ' -f1)
have=$(sha256sum linux-$V.tar.xz | cut -d' ' -f1)
echo "sha256 want=$want have=$have"
[ "$want" = "$have" ] || { echo MISMATCH; exit 1; }
[ -d linux-$V ] || tar xf linux-$V.tar.xz
# firmware for the built-in RTL8192DU Wi-Fi (linux-firmware, redistributable)
mkdir -p firmware/rtlwifi
[ -s firmware/rtlwifi/rtl8192dufw.bin ] || curl -fL --retry 3 -o firmware/rtlwifi/rtl8192dufw.bin \
  https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/plain/rtlwifi/rtl8192dufw.bin
# firmware for Realtek USB Bluetooth adapters with the RTL8761BU chip (linux-firmware, redistributable)
mkdir -p firmware/rtl_bt
for f in rtl8761bu_fw.bin rtl8761bu_config.bin; do
  [ -s firmware/rtl_bt/$f ] || curl -fL --retry 3 -o firmware/rtl_bt/$f \
    https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/plain/rtl_bt/$f
done
sha256sum firmware/rtl_bt/*
ls -l firmware/rtlwifi/; sha256sum firmware/rtlwifi/rtl8192dufw.bin
ls linux-$V | head -5; echo FETCH-OK

#!/bin/sh
mount -t proc proc /proc 2>/dev/null
mount -t sysfs sysfs /sys 2>/dev/null
mount -t tmpfs tmpfs /tmp 2>/dev/null
mount -t tmpfs tmpfs /var/run 2>/dev/null
/bin/hostname -F /etc/hostname 2>/dev/null
/sbin/ifconfig lo 127.0.0.1 up 2>/dev/null
# --- PKG: restore the /opt app store from NAND + wire PATH + autostart apps ---
# --- YAFFS-OPT: /opt lives on the YAFFS2 "data" NAND partition; sbstore blob = fallback ---
mkdir -p /opt
OPTFS=sbstore
YD=$(sed -n 's/^mtd\([0-9]*\):.*"data"$/\1/p' /proc/mtd 2>/dev/null)
# layout marker: block 255 starts with SBLAYOUT5 once /opt has been built on the v5 "data" partition
[ -b /dev/nand0 ] || mknod /dev/nand0 b 31 0 2>/dev/null
LAY=$(dd if=/dev/nand0 bs=131072 skip=255 count=1 2>/dev/null | head -c 9)
if [ -n "$YD" ] && [ "$LAY" = SBLAYOUT5 ] && [ ! -f /etc/noyaffs ] && ! grep -qw noyaffs /proc/cmdline; then
  [ -b /dev/optfs ] || mknod /dev/optfs b 31 "$YD" 2>/dev/null
  if mount -t yaffs2 -o noatime /dev/optfs /opt 2>/dev/null; then
    if [ -f /opt/.yaffs-opt ]; then OPTFS=yaffs2; else umount /opt 2>/dev/null; fi
  fi
fi
if [ "$OPTFS" = sbstore ]; then
  mkdir -p /opt/bin
  /usr/sbin/sbstore restore 2>/dev/null
fi
echo "=== /opt from $OPTFS ==="
# --- end YAFFS-OPT ---
# --- CONFIG-RESTORE: apply user settings persisted by sbcfg (a file in /opt/wifi since table v5) ---
# The rootfs is an initramfs in RAM, so web login + Wi-Fi changes made via the web UI
# are restored here at boot. Absent/empty values fall back to the baked-in defaults.
if /usr/sbin/sbcfg valid 2>/dev/null; then
  WU=$(/usr/sbin/sbcfg get WEBUSER 2>/dev/null)
  WH=$(/usr/sbin/sbcfg get WEBHASH 2>/dev/null)
  [ -n "$WU" ] && [ -n "$WH" ] && printf '/:%s:%s\n' "$WU" "$WH" > /www/httpd.conf
  CS=$(/usr/sbin/sbcfg get SSID 2>/dev/null)
  CP=$(/usr/sbin/sbcfg get PSK 2>/dev/null)
  [ -n "$CS" ] && printf 'SSID=%s\nPSK=%s\n' "$CS" "$CP" > /etc/wifi.conf
fi
# --- end CONFIG-RESTORE ---
export PATH=/opt/bin:$PATH
for a in /opt/*/autostart.sh; do [ -f "$a" ] && ( cd "$(dirname "$a")" && sh autostart.sh ) & done
# --- end PKG ---
echo "=== custom rootfs: starting dropbear ==="
[ -f /etc/dropbear/hk_ed25519 ] || /usr/sbin/dropbearmulti dropbearkey -t ed25519 -f /etc/dropbear/hk_ed25519 2>/dev/null
/usr/sbin/dropbearmulti dropbear -p 22 -r /etc/dropbear/hk_ed25519 2>/dev/null &
[ -d /opt/www ] && cp -a /opt/www/. /www/ 2>/dev/null
/usr/sbin/httpd -h /www -p 80 -c /www/httpd.conf 2>/dev/null &
echo "=== rcS done; root serial shell follows ==="
# --- WIFI-BRINGUP: load built-in radio + join LAN from /etc/wifi.conf ---
MD=/lib/modules/2.6.12.6-VENUS
for m in aes arc4 michael_mic 8192du; do insmod $MD/$m.ko 2>/dev/null; done
sleep 2
WIFACE=$(ls /sys/class/net 2>/dev/null | grep -E '^wlan' | head -1)
[ -z "$WIFACE" ] && WIFACE=wlan0
WPA=/etc/wpa_supplicant.conf
printf 'ctrl_interface=/var/run/wpa_supplicant\nupdate_config=1\n' > $WPA
NANY=0
addnet(){
  [ -n "$1" ] || return
  SEC="$3"; [ -n "$SEC" ] || { [ -n "$2" ] && SEC=psk || SEC=open; }
  if [ "$SEC" = open ]; then
    printf 'network={\n  ssid="%s"\n  key_mgmt=NONE\n  scan_ssid=1\n}\n' "$1" >> $WPA
  else
    if [ ${#2} -eq 64 ] && [ -z "$(printf %s "$2" | tr -d 0-9a-fA-F)" ]; then PK="psk=$2"; else PK="psk=\"$2\""; fi
    printf 'network={\n  ssid="%s"\n  %s\n  scan_ssid=1\n}\n' "$1" "$PK" >> $WPA
  fi
  NANY=1
}
if [ -f /opt/wifi/networks ]; then
  OIFS=$IFS; IFS=$(printf '	')
  while read s k sec rest; do case "$s" in ''|\#*) continue;; esac; addnet "$s" "$k" "$sec"; done < /opt/wifi/networks
  IFS=$OIFS
fi
if [ "$NANY" = 0 ] && [ -f /etc/wifi.conf ]; then
  . /etc/wifi.conf; addnet "$SSID" "$PSK"
fi
if [ "$NANY" = 1 ]; then
  ifconfig $WIFACE up 2>/dev/null
  /usr/sbin/wpa_supplicant -B -Dwext -i$WIFACE -c $WPA 2>/dev/null
  /sbin/udhcpc -b -i $WIFACE -s /usr/share/udhcpc/default.script 2>/dev/null &
fi
# --- end WIFI-BRINGUP ---

#!/bin/bash
# make_opt.sh - build the clean /opt archive for the golden image from a reference unit you control (see docs/BUILD.md).
# Takes the programs from the live /opt and leaves out everything personal: settings, keys, tokens,
# photos, the dashboard's location, the owner's console-server config. The owner-specific files are
# excluded ON THE DEVICE and never reach this PC through this script. The result gets default
# settings, an empty photo folder and a fresh integrity manifest.
#   output: own-system/golden/opt-golden.tgz (+ .sha1, file list)
set -e
K="-i ${SB_KEY:?set SB_KEY to your SSH private key for the reference unit} -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o BatchMode=yes -o ConnectTimeout=10 -o LogLevel=ERROR"
H=root@${SB_IP:?set SB_IP to the address of a reference unit running the current /opt}
SB_REPO="${SB_REPO:?set SB_REPO to your full ScreenBeam build tree - see docs/BUILD.md}"
W=/root/golden_build; ST=$W/stage; OUT=$SB_REPO/own-system/golden
mkdir -p $W $OUT; rm -rf $ST; mkdir -p $ST

# 1. on the device: nothing of the owner's may also sit in a file we are about to ship.
#    Every word (8+ characters) of the owner-specific files is searched for in all other files under
#    200 KB (scripts, configs, text); the big program binaries are not searched.
cat > $W/scan.sh <<'SCAN'
cd /opt; : > /tmp/.gw
for f in ha/ha.conf unifi/unifi.conf wifi/networks wifi/sbcfg.conf wifi/authorized_keys sbdash/last_loc sbconsd/sbconsd.conf; do
  [ -f $f ] && grep -v '^[ \t]*#' $f | tr -s ' =:\t"\n' '\n' | awk 'length($0)>=8' >> /tmp/.gw   # comment lines are not owner data
done
sed -n 's/^\(LAT\|LON\|CITY\|HA_ENTITY\|HA_LABEL\)=//p' sbdash/sbdash.conf | tr -d '"' | awk 'length($0)>=4' >> /tmp/.gw
sort -u /tmp/.gw | grep -v -E '^(https?|nameserver|WEBUSER|WEBHASH|ssh-ed25519|ssh-rsa|UNIFI_URL|UNIFI_KEY|UNIFI_SITE|UNIFI_DEV|HA_TOKEN|HA_URL)$' > /tmp/.gw2
n=$(wc -l < /tmp/.gw2)
hits=$(find . -type f -size -200k | grep -v -E '^\./(ha/ha\.conf|unifi/unifi\.conf|wifi/|sbdash/sbdash\.conf|sbdash/last_|sbdash/photos/|sbconsd/|lost\+found|\.manifest)' | xargs grep -l -F -f /tmp/.gw2 2>/dev/null)
rm -f /tmp/.gw /tmp/.gw2
if [ -n "$hits" ]; then echo "OWNER DATA ALSO FOUND IN:"; echo "$hits"; exit 1; fi
echo "device-side scan: $n owner-specific words, none found in the files to be shipped"
SCAN
timeout 30 ssh $K $H 'cat > /tmp/.gscan.sh' < $W/scan.sh
timeout 900 ssh $K $H 'sh /tmp/.gscan.sh; rc=$?; rm -f /tmp/.gscan.sh; exit $rc' || { echo "scan failed or found owner data - not building"; exit 1; }

# 2. pull the programs, excluded files never leave the device
timeout 900 ssh $K $H 'printf "opt/ha/ha.conf\nopt/unifi/unifi.conf\nopt/wifi\nopt/sbdash/sbdash.conf\nopt/sbdash/last_loc\nopt/sbdash/last_tz\nopt/sbdash/photos\nopt/sbconsd\nopt/lost+found\nopt/.manifest\nopt/.yaffs-opt\n" > /tmp/.gx; tar czf - -C / -X /tmp/.gx opt; rm -f /tmp/.gx' > $W/opt-raw.tgz
tar tzf $W/opt-raw.tgz | grep -v '^opt/' && { echo "unexpected member names"; exit 1; }
tar tzf $W/opt-raw.tgz | grep -E '^opt/(ha/ha\.conf$|unifi/unifi\.conf$|wifi/.+|sbdash/sbdash\.conf$|sbdash/last_|sbdash/photos/.+|sbconsd/|lost\+found/.)' && { echo "EXCLUDED FILES PRESENT"; rm -f $W/opt-raw.tgz; exit 1; }
tar xzf $W/opt-raw.tgz -C $ST   # member names were checked above: all relative, all under opt/
# /opt/bin holds absolute links (/opt/...), which only resolve on the device: test the targets here
[ -L $ST/opt/bin/optcheck ] && [ -f $ST/opt/sbstore2/optcheck ] || { echo "staging failed"; exit 1; }

# 3. defaults
cd $ST/opt
mkdir -p wifi sbdash/photos; chmod 700 wifi
: > sbdash/photos/.sha1
[ -f sbdash/sbdash.conf.default ] && [ ! -e sbdash/sbdash.conf ] || { echo "sbdash.conf state unexpected"; exit 1; }
[ -x bin/kdtext ] || { echo "kdtext missing in /opt/bin"; exit 1; }
grep -q '/opt/unifi/unifi.conf' sbdash/bin/sbfb || { echo "the sbfb in your source tree is an older build that draws an empty WAN panel: use the current one"; exit 1; }
grep -q 'sbsetup needed' sbdash/bin/sbdash || { echo "sbdash has no setup guard"; exit 1; }

# 3b. the scripts the first boot uses to build /opt from this very archive (sbsetup install step)
mkdir -p sbstore2/install
for f in opt_rebuild.sh y_migrate.sh y_verify.sh; do tr -d '\r' < $SB_REPO/src/yaffs/$f > sbstore2/install/$f; chmod 755 sbstore2/install/$f; done

# 4. integrity manifest, same rules as optcheck update
SKIP='^\./lost\+found|^\./sbdash/photos/|^\./sbdash/last_|^\./sbdash/sbdash\.conf$|^\./wifi/|^\./ha/ha\.conf$|^\./unifi/unifi\.conf$'
find . -type f ! -name .manifest ! -name .yaffs-opt | grep -v -E "$SKIP" | LC_ALL=C sort | xargs sha1sum > /tmp/.manifest.golden
cp /tmp/.manifest.golden .manifest; rm -f /tmp/.manifest.golden

# 5. pack
cd $ST
tar czf $W/opt-golden.tgz --numeric-owner --owner=0 --group=0 opt
cp $W/opt-golden.tgz $OUT/opt-golden.tgz
( cd $OUT && sha1sum opt-golden.tgz > opt-golden.tgz.sha1 && tar tzvf opt-golden.tgz | awk '{print $1, $3, $6, $7, $8}' > opt-golden.files.txt )
rm -f $W/opt-raw.tgz

# 6. the archive as it is written to NAND block 256: a 2 KB header page, the .tar.gz, 0xFF padding
#    to whole 128 KB blocks ("SBGOLDENOPT1", byte count, sha1 - read by sbsetup on the first boot)
python3 - $OUT/opt-golden.tgz $OUT/opt_image.bin <<'PY'
import sys, hashlib
d = open(sys.argv[1], 'rb').read()
h = ("SBGOLDENOPT1\n%d\n%s\n" % (len(d), hashlib.sha1(d).hexdigest())).encode()
img = h + b'\xff' * (2048 - len(h)) + d
img += b'\xff' * ((-len(img)) % 131072)
open(sys.argv[2], 'wb').write(img)
print("opt_image.bin: %d bytes = %d blocks (the mc partition has 192)" % (len(img), len(img) // 131072))
PY
echo "files in manifest: $(wc -l < $ST/opt/.manifest)   archive: $(stat -c %s $OUT/opt-golden.tgz) bytes   unpacked: $(du -sk $ST/opt | cut -f1) KB"
echo "top level: $(ls -A $ST/opt | tr '\n' ' ')"
cat $OUT/opt-golden.tgz.sha1

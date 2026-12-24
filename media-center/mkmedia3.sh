#!/bin/bash
# mkmedia3.sh : more test clips -> the stick's EXT2 partition (/mnt/data/media2), NOT the FAT one (writing ~100 MB to
# FAT from the device wedges the kernel, see MEDIA_CENTER.md 2026-12-14). `src/mc/tools-bind2.sh` then bind-mounts that
# directory over <stick>/media/Sync inside the app's sandbox so the File Browser shows the clips. One file at a time,
# with a free-memory check between files (aborts below 25 MB free). Run with the device booted normally. 2026-12-15.
set -e
W=/root/mc_media3; mkdir -p $W
A="-f lavfi -i aevalsrc='if(lt(mod(t\,1)\,0.1)\,0.5*sin(2*PI*1000*t)\,0.05*sin(2*PI*220*t))':s=48000:c=stereo"
F="drawbox=enable='lt(mod(t\,1)\,0.1)':x=iw/2-200:y=ih/2-200:w=400:h=400:color=white:t=fill"
V="-c:v libx264 -preset veryfast -profile:v high -level 4.0 -pix_fmt yuv420p -g 48"
mk() { [ -f $W/$1 ] || eval ffmpeg -loglevel error -y -f lavfi -i testsrc2=size=1280x720:rate=$2 $A -t $3 -vf "\"$F\"" $4 $W/$1; }
mk t1_long_mp3vbr.mkv 30 300 "$V -b:v 1200k -c:a libmp3lame -q:a 4"
mk t2_mp2.mkv 30 30 "$V -b:v 1500k -c:a mp2 -b:a 192k"
mk t3_mpeg2_mp2.mpg 30 30 "-c:v mpeg2video -b:v 3000k -c:a mp2 -b:a 192k -f vob"
mk t4_h264_aac.ts 30 30 "$V -b:v 1500k -c:a aac -b:a 128k -f mpegts"
mk t5_h264_aac.flv 30 30 "$V -b:v 1500k -c:a aac -b:a 128k -ar 44100 -f flv"
mk t6_mp3_44k.mkv 30 30 "$V -b:v 1500k -c:a libmp3lame -b:a 128k -ar 44100"
ls -la $W
K="-i /root/sb_root -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o ConnectTimeout=10 -o LogLevel=ERROR"
H=root@${SB_IP:-UNIT_IP}
timeout 30 ssh $K $H 'ps | grep -q "[D]vdPlayer" && { echo "app running - abort"; exit 1; }; mount | grep -q " /mnt/data " || { echo "no /mnt/data"; exit 1; }; mkdir -p /mnt/data/media2; grep MemFree /proc/meminfo'
for f in $W/*; do
  n=$(basename $f); sz=$(stat -c %s $f)
  timeout 30 ssh $K $H "[ \"\$(stat -c %s /mnt/data/media2/$n 2>/dev/null)\" = $sz ] && echo present" | grep -q present && { echo "== $n present"; continue; }
  echo "== $n ($sz)"
  timeout 600 ssh $K $H "cat > /mnt/data/media2/$n && sync && awk '/MemFree/{print \$2}' /proc/meminfo" < $f > /tmp/mf.txt || { echo "copy failed"; exit 1; }
  mf=$(cat /tmp/mf.txt); echo "   MemFree after: $mf kB"; [ "$mf" -gt 25000 ] || { echo "low memory - stopping"; exit 1; }
done
timeout 30 ssh $K $H 'ls -la /mnt/data/media2 | cut -c1-90; df -k /mnt/data | tail -1'

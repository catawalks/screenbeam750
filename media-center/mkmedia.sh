#!/bin/bash
# mkmedia.sh : generate small test clips (our own synthetic content) and put them on the stick at /mnt/data/mc/media,
# which the sandbox exposes to the app's File Browser as a volume. Run in WSL x96build on a normally booted device.
set -e
W=/root/mc_media; rm -rf $W; mkdir -p $W/Video $W/Music $W/Photo
V="-f lavfi -i testsrc2=size=1280x720:rate=30 -f lavfi -i sine=frequency=440:sample_rate=48000"
# Findings 2026-12-14 on this firmware: AC3 audio is refused by the audio CPU ("Receive Unsupported Type"); .ts files
# hit an assertion in CMPEG2InputPin::PrivateInfo; an MP4 with moov at the end is "unknown" to the 32KB format probe.
X="-c:v libx264 -profile:v main -level 3.1 -pix_fmt yuv420p -g 30 -b:v 2500k"
ffmpeg -loglevel error -y $V -t 20 $X -c:a aac -b:a 128k -ac 2 -movflags +faststart $W/Video/a_h264_aac_faststart.mp4
ffmpeg -loglevel error -y $V -t 20 $X -c:a aac -b:a 128k -ac 2 $W/Video/b_h264_aac.mkv
ffmpeg -loglevel error -y $V -t 20 $X -c:a libmp3lame -b:a 128k -ac 2 $W/Video/c_h264_mp3.mkv
ffmpeg -loglevel error -y $V -t 20 $X -c:a pcm_s16le -ac 2 $W/Video/d_h264_pcm.mkv
ffmpeg -loglevel error -y $V -t 20 -c:v mpeg4 -vtag XVID -b:v 2500k -c:a libmp3lame -b:a 128k -ac 2 $W/Video/e_mpeg4_mp3.avi
# 60 fps variant: with REFCLOCK[116]=0xAF the video-out shows one picture per 60 Hz refresh, so 30 fps runs at 2x (2026-12-13)
ffmpeg -loglevel error -y -f lavfi -i testsrc2=size=1280x720:rate=60 -f lavfi -i sine=frequency=440:sample_rate=48000 -t 20 -c:v libx264 -profile:v main -level 3.2 -pix_fmt yuv420p -g 60 -b:v 3500k -c:a aac -b:a 128k -ac 2 $W/Video/f_h264_aac_60fps.mkv
ffmpeg -loglevel error -y -f lavfi -i sine=frequency=660:sample_rate=44100 -t 20 -c:a libmp3lame -b:a 128k $W/Music/test_tone.mp3
ffmpeg -loglevel error -y -f lavfi -i testsrc2=size=1280x720 -frames:v 1 $W/Photo/test_pattern.jpg
ls -la $W/*; du -sh $W
K="-i /root/sb_root -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o ConnectTimeout=10 -o LogLevel=ERROR"
H=root@${SB_IP:-UNIT_IP}
tar cf - -C $W . | timeout 600 ssh $K $H 'ps | grep -q "[D]vdPlayer" && { echo "app running - abort"; exit 1; }; rm -rf /mnt/data/media; mkdir -p /mnt/data/media; tar xf - -C /mnt/data/media; sync; ls -laR /mnt/data/media | head -30'

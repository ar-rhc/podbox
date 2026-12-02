#!/bin/sh
# Re-encode videos for PodBox's hardware player (iPod Classic 6G):
# H.264 Baseline level 3.0, at most 640x480 (fit to 320x240 here), AAC-LC.
# Usage: tools/ipod-video.sh input.mkv [output.mp4]
set -e
in="$1"; out="${2:-${1%.*}-ipod.mp4}"
[ -n "$in" ] || { echo "Usage: $0 input [output.mp4]"; exit 1; }
ffmpeg -i "$in" -map 0:v:0 -map 0:a:0 \
  -vf "scale=w=320:h=240:force_original_aspect_ratio=decrease:force_divisible_by=16,fps=fps=min(source_fps\,30)" \
  -c:v libx264 -profile:v baseline -level 3.0 -pix_fmt yuv420p -crf 22 -refs 1 \
  -c:a aac -profile:a aac_low -b:a 128k -ar 44100 -ac 2 \
  -movflags +faststart "$out"
echo "Wrote $out"

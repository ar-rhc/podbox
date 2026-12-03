#!/bin/sh
# Make the posters PodBox's Videos screen shows: one 160x120 BMP per clip,
# from a frame a tenth of the way in, in <folder>/.posters/<name>.bmp.
# Usage: tools/ipod-poster.sh /Volumes/IPOD/Videos
# Clips that already have a poster are left alone; delete the BMP to redo one.
set -e
dir="${1:?Usage: $0 videos-folder}"
mkdir -p "$dir/.posters"
for f in "$dir"/*.[mM][pP]4; do
  [ -f "$f" ] || continue
  base=$(basename "$f"); base="${base%.*}"
  out="$dir/.posters/$base.bmp"
  [ -f "$out" ] && continue
  len=$(ffprobe -v error -show_entries format=duration -of csv=p=0 "$f" 2>/dev/null || echo 0)
  at=$(awk -v l="${len:-0}" 'BEGIN{printf "%.2f", (l>0)?l/10:0}')
  ffmpeg -v error -y -ss "$at" -i "$f" -frames:v 1 \
    -vf "scale=160:120:force_original_aspect_ratio=decrease,pad=160:120:(ow-iw)/2:(oh-ih)/2" \
    -pix_fmt bgr24 "$out" && echo "poster: $base"
done

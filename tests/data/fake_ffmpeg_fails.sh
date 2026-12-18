#!/bin/sh
# Test stand-in for ffmpeg (Linux/macOS only): answers "-version" like a
# working FFmpeg, then fails as soon as an export starts, after creating a
# partial output file. motionc must report the failure and delete that file.
if [ "$1" = "-version" ]; then
    echo "ffmpeg version fake"
    exit 0
fi
for last; do :; done              # the last argument is the output file
echo "partial" > "$last"
echo "fake ffmpeg: Unknown encoder 'libx264'" >&2
exit 1

#!/usr/bin/env bash
#
# vibe-player
# tests/media/make_tone_mp3s.sh
#
# Makes tone1.mp3 and tone2.mp3 (needs ffmpeg with libmp3lame): two seconds of
# one tone cut in half, without the header that records the encoder's delay.
#
# Copyright (c) 2026 Rick Weyrauch
# SPDX-License-Identifier: MIT

set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
for part in 1 2; do
    ffmpeg -v error -y -f lavfi -i "sine=frequency=882:sample_rate=44100:duration=2,volume=4" \
        -af "atrim=start_sample=$(((part - 1) * 44100)):end_sample=$((part * 44100))" \
        -c:a libmp3lame -b:a 64k -write_xing 0 -id3v2_version 0 "tone$part.mp3"
done

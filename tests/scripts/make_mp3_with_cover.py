#!/usr/bin/env python3
#
# vibe-player
# tests/scripts/make_mp3_with_cover.py
#
# Usage: make_mp3_with_cover.py OUT.mp3 [IMAGE]
# Writes a silent 30-second MP3 with an image as its cover art: a small checkered PNG,
# or the given file. Its type is always said to be PNG, as wrong types are common.
#
# Copyright (c) 2026 Rick Weyrauch
# SPDX-License-Identifier: MIT

import struct
import sys
import zlib

SIZE = 64  # pixels, in squares of 8


def png_chunk(kind, data):
    checksum = zlib.crc32(kind + data)
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", checksum)


def checkered_png():
    rows = b""
    for y in range(SIZE):
        rows += b"\0"  # no filter
        for x in range(SIZE):
            rows += b"\xff\xc0\x20" if (x // 8 + y // 8) % 2 else b"\x20\x40\xa0"
    header = struct.pack(">IIBBBBB", SIZE, SIZE, 8, 2, 0, 0, 0)  # 8-bit RGB
    return (b"\x89PNG\r\n\x1a\n" + png_chunk(b"IHDR", header)
            + png_chunk(b"IDAT", zlib.compress(rows)) + png_chunk(b"IEND", b""))


def main():
    image = checkered_png()
    if len(sys.argv) > 2:
        with open(sys.argv[2], "rb") as given:
            image = given.read()
    picture = b"\0image/png\0\x03\0" + image  # 3: front cover
    frame = b"APIC" + struct.pack(">IH", len(picture), 0) + picture
    size = bytes((len(frame) >> shift) & 0x7F for shift in (21, 14, 7, 0))
    # An empty MPEG-1 Layer III frame (128 kbit/s, 44.1 kHz) plays as 26 ms of silence
    silence = b"\xff\xfb\x90\x00" + bytes(413)
    with open(sys.argv[1], "wb") as out:
        out.write(b"ID3\x03\0\0" + size + frame + silence * 1150)


if __name__ == "__main__":
    main()

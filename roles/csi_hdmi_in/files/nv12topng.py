#!/usr/bin/env python3
"""Convert a raw NV12 frame (BT.601 limited range) to PNG.
usage: nv12topng.py in.nv12 out.png [width height] [frame_index] [--fix]
width/height default to 1920x1080; frame_index selects a frame from a multi-frame file.
Output is the untouched capture (what /dev/video0 delivers). --fix subtracts the chroma cast that the
TC358743/749 clone on this adapter adds to neutral input (white -> Y 140, Cb 66, Cr 179; black stays 16/128/128)
and stretches luma back to full range -- a cosmetic plaster for previews only, it does not make the NV12 correct.

The cast is a nonlinear function of luma (CHROMA_CAST below, measured on a macOS white-on-black UI).
"""
import struct, sys, zlib

args = [a for a in sys.argv[1:] if a != '--fix']
FIX = '--fix' in sys.argv
src, dst = args[0], args[1]
w, h = (int(args[2]), int(args[3])) if len(args) > 3 else (1920, 1080)
idx = int(args[4]) if len(args) > 4 else 0
# luma -> (Cb, Cr) measured for neutral source pixels, piecewise-linear
CHROMA_CAST = [(16, 128, 128), (20, 122.4, 129.6), (25, 117.8, 132.6), (30, 115.8, 133.4), (35, 113.9, 135.3),
               (40, 112.8, 136.5), (45, 111.0, 137.7), (50, 109.8, 138.4), (55, 108.9, 139.0), (60, 107.5, 140.4),
               (65, 104.5, 143.7), (70, 101.9, 147.6), (75, 97.5, 151.8), (80, 95.0, 153.4), (85, 93.0, 157.0),
               (90, 92.6, 157.4), (95, 92.3, 157.7), (100, 91.2, 158.8), (105, 90.4, 159.5), (110, 88.6, 161.1),
               (115, 86.9, 162.8), (130, 74.0, 173.0), (235, 74.0, 173.0)]

def cast(y):
    for (y0, u0, v0), (y1, u1, v1) in zip(CHROMA_CAST, CHROMA_CAST[1:]):
        if y0 <= y <= y1:
            t = (y - y0) / (y1 - y0)
            return u0 + (u1 - u0) * t, v0 + (v1 - v0) * t
    return CHROMA_CAST[-1][1:]

need = w * h * 3 // 2
with open(src, 'rb') as f:
    f.seek(idx * need)
    d = f.read(need)
if len(d) < need:
    sys.exit(f"{src}: {len(d)} bytes, need {need} for {w}x{h} NV12")
y = d[:w * h]
uv = d[w * h:need]

rows = bytearray()
for j in range(h):
    row = bytearray([0])
    yo = j * w
    uo = (j // 2) * w
    for i in range(w):
        Y = y[yo + i]
        U = uv[uo + (i & ~1)] - 128
        V = uv[uo + (i & ~1) + 1] - 128
        if FIX:
            cu, cv = cast(Y)
            U -= int(round(cu)) - 128
            V -= int(round(cv)) - 128
            Y = 16 + int((Y - 16) * 219 / 114)
            if Y > 235: Y = 235
        c = 298 * (Y - 16)
        r = (c + 409 * V + 128) >> 8
        g = (c - 100 * U - 208 * V + 128) >> 8
        b = (c + 516 * U + 128) >> 8
        row += bytes((min(255, max(0, r)), min(255, max(0, g)), min(255, max(0, b))))
    rows += row

def chunk(t, data):
    c = struct.pack('>I', len(data)) + t + data
    return c + struct.pack('>I', zlib.crc32(t + data) & 0xffffffff)

png = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(bytes(rows), 6)) + chunk(b'IEND', b'')
open(dst, 'wb').write(png)

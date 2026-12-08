#!/usr/bin/env python3
"""Convert a raw NV12 frame (BT.601 limited range) to PNG.
usage: nv12topng.py in.nv12 out.png [width height] [frame_index]
width/height default to 1920x1080; frame_index selects a frame from a multi-frame file.
Output is the untouched capture (what /dev/video0 delivers). The former "--fix" chroma/luma plaster is gone:
the orange tint it papered over came from the source colour-managing into the garbage chromaticity of the old
EDID (fixed in make_edid.py on 2026-12-08), not from the bridge.
"""
import struct, sys, zlib

args = sys.argv[1:]
src, dst = args[0], args[1]
w, h = (int(args[2]), int(args[3])) if len(args) > 3 else (1920, 1080)
idx = int(args[4]) if len(args) > 4 else 0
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

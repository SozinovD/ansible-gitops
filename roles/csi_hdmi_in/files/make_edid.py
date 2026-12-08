#!/usr/bin/env python3
"""Minimal HDMI sink EDID (128B base + 128B CTA-861 with HDMI VSDB) for a TC358743 2-lane bridge.

DTD pixel clocks are in 10 kHz units.
usage: make_edid.py <out.bin> [vic,vic,...]
"""
import struct, sys

def dtd(pclk_10khz, hact, hbl, vact, vbl, flags, hfp, hsp, vfp, vsp):
    b = bytearray(18)
    b[0:2] = struct.pack('<H', pclk_10khz)
    b[2] = hact & 0xFF
    b[3] = hbl & 0xFF
    b[4] = ((hact >> 8) << 4) | (hbl >> 8)
    b[5] = vact & 0xFF
    b[6] = vbl & 0xFF
    b[7] = ((vact >> 8) << 4) | (vbl >> 8)
    b[8] = hfp & 0xFF
    b[9] = hsp & 0xFF
    b[10] = ((vfp & 0x0F) << 4) | (vsp & 0x0F)
    b[11] = (((hfp >> 8) & 3) << 6) | (((hsp >> 8) & 3) << 4) | (((vfp >> 4) & 3) << 2) | ((vsp >> 4) & 3)
    b[17] = flags
    return bytes(b)


def monitor_name(s):
    b = bytearray(18)
    b[3] = 0xFC
    name = s.encode()[:13]
    b[5:5 + len(name)] = name
    if len(name) < 13:
        b[5 + len(name)] = 0x0A
    return bytes(b)


def checksum(b):
    b[127] = 0
    b[127] = (0x100 - (sum(b) & 0xFF)) & 0xFF
    return bytes(b)


def base_block(dtds):
    b = bytearray(128)
    b[0:8] = bytes([0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00])
    b[8:10] = bytes([0x54, 0x63])              # 'TCS'
    b[10:12] = struct.pack('<H', 0x3587)       # product code
    b[12:16] = struct.pack('<I', 1)            # serial
    b[16] = 0x2A                               # week
    b[17] = 36                                 # year (1990 + 36 = 2026)
    b[18] = 1                                  # EDID 1.4
    b[19] = 4
    b[20] = 0xA2                               # digital (bit 7), 8 bpc, HDMI-a; 0x22 read as an analog input
    b[21:23] = bytes([0x43, 0x26])             # 670x380 mm max image size
    b[23] = 120                                # gamma 2.20
    b[24] = 0x00                               # features: RGB 4:4:4 display
    # Chromaticity: Rec.709/sRGB primaries + D65 white. The former bytes decoded to a garbage gamut (white point
    # 0.148,0.057, grey-blue "blue"); macOS builds the display profile from them and colour-manages the output, so
    # every grey came out deep orange (measured 2026-12-08, 98.9% neutral bright pixels after this change).
    b[25:35] = bytes([0xEE, 0x95, 0xA3, 0x54, 0x4C, 0x99, 0x26, 0x0F, 0x50, 0x54])
    b[35:38] = bytes([0x20, 0x00, 0x00])       # established: 640x480@60
    for i in range(8):                         # standard timings: unused
        b[38 + 2 * i] = 0x01
        b[39 + 2 * i] = 0x01
    for i, d in enumerate(dtds[:4]):
        b[54 + 18 * i:72 + 18 * i] = d
    b[126] = 1                                 # one extension block
    return checksum(b)


def cta_block(vics, dtds, audio=True):
    b = bytearray(128)
    b[0] = 0x02
    b[1] = 0x03
    pos = 4
    if vics:
        b[pos] = (2 << 5) | len(vics)              # SVD block
        for i, v in enumerate(vics):
            b[pos + 1 + i] = v
        pos += 1 + len(vics)
    if audio:
        b[pos] = (1 << 5) | 3                  # audio data block
        b[pos + 1] = (1 << 3) | 1              # LPCM, 2 channels
        b[pos + 2] = 0x07                      # 32/44.1/48 kHz
        b[pos + 3] = 0x00                      # 16 bit
        pos += 4
    # HDMI vendor specific data block (CTA-861): OUI 03-0c-00, CEC address 1.0.0.0, flags byte 0x80 = Supports_AI
    # only (no deep colour, no YCbCr deep-colour flags), no Max_TMDS_Clock byte (not indicated).
    # Without the VSDB a source treats the sink as DVI and sends no AVI infoframes.
    vsdb = bytes([0x66, 0x03, 0x0C, 0x00, 0x10, 0x00, 0x80])
    b[pos:pos + len(vsdb)] = vsdb
    pos += len(vsdb)
    dtd_off = pos
    for i, d in enumerate(dtds[:3]):
        b[pos + 18 * i:pos + 18 * (i + 1)] = d
        pos += 18
    # CTA-861 header: byte 2 = offset of the first DTD, byte 3 = flags (underscan, basic audio, YCbCr 4:4:4,
    # YCbCr 4:2:2, native DTD count). RGB only: sources (macOS via a DP->HDMI dock) may otherwise send YCbCr.
    # (v1 of this script had bytes 2 and 3 swapped, which advertised YCbCr 4:2:2 and a bogus DTD offset.)
    b[2] = dtd_off
    b[3] = 0x80 | (0x40 if audio else 0) | len(dtds[:3])
    return checksum(b)


if __name__ == '__main__':
    # --wide: 1080p30 with a 148.5 MHz pixel clock (2200x2250 total, 50 % blanking), same CSI load as CEA 1080p30.
    # Experimental only: the sources tested so far reject the wide-blanking DTD.
    wide = '--wide' in sys.argv
    pos = [a for a in sys.argv[1:] if not a.startswith('--')]
    vics = [int(x) for x in pos[1].split(',')] if len(pos) > 1 else [4] if wide else [34, 4]
    # 2-lane TC358743 tops out at ~594 Mbit/s per lane: no 1080p60 anywhere in this EDID.
    dtd_1080p30 = dtd(7425, 1920, 280, 1080, 45, 0x0E, 88, 44, 4, 5)       # VIC 34
    dtd_1080p30_wide = dtd(14850, 1920, 280, 1080, 1170, 0x0E, 88, 44, 4, 5)  # 148.5 MHz, 2200x2250, 30 Hz
    dtd_720p60 = dtd(7425, 1280, 370, 720, 30, 0x0E, 110, 40, 5, 5)        # VIC 4
    dtd_1024x768 = dtd(6500, 1024, 320, 768, 38, 0x0C, 24, 136, 3, 6)      # DMT, for text consoles
    pref = dtd_1080p30_wide if wide else dtd_1080p30
    edid = (base_block([pref, dtd_720p60, dtd_1024x768, monitor_name('RADXA HDMI-IN')])
            + cta_block(vics, [pref]))
    open(pos[0], 'wb').write(edid)
    print(f"wrote {pos[0]}: {len(edid)} bytes, VICs={vics}, preferred={'1080p30@148.5MHz' if wide else '1080p30'}")

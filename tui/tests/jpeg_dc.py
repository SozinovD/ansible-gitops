#!/usr/bin/env python3
"""Luma-only comparison of two baseline JPEG images without image libraries.

usage: jpeg_dc.py A.jpg B.jpg
Decodes the DC coefficient of every 8x8 block of the luma component (Huffman
only, no IDCT): a downscaled brightness map. Prints the mean brightness
difference (0..255) and the share of blocks changed by more than 12/255.
The AC coefficients are skipped up to the end of the block: its EOB symbol,
or the 64th coefficient, since a block where nothing is zero has no EOB.
"""
import sys


class JPEG:
    def __init__(self, data):
        self.data = data
        self.pos = 0
        self.tables = {}
        self.components = []
        self.width = self.height = 0
        self.read_markers()
        self.dc = self.decode()

    def byte(self):
        value = self.data[self.pos]
        self.pos += 1
        return value

    def word(self):
        return (self.byte() << 8) | self.byte()

    def read_markers(self):
        while self.pos < len(self.data):
            if self.byte() != 0xFF:
                continue
            marker = self.byte()
            if marker in (0xD8, 0x01) or 0xD0 <= marker <= 0xD7:
                continue
            length = self.word()
            if marker in (0xC0, 0xC1):
                self.byte()
                self.height, self.width = self.word(), self.word()
                for _ in range(self.byte()):
                    cid, sampling, _ = self.byte(), self.byte(), self.byte()
                    self.components.append((cid, sampling >> 4, sampling & 15))
            elif marker == 0xC4:
                end = self.pos + length - 2
                while self.pos < end:
                    table = self.byte()
                    counts = [self.byte() for _ in range(16)]
                    symbols = [self.byte() for _ in range(sum(counts))]
                    self.tables[table] = self.huffman(counts, symbols)
            elif marker == 0xDA:
                self.scan = [self.byte() for _ in range(length - 2)]
                return
            else:
                self.pos += length - 2

    @staticmethod
    def huffman(counts, symbols):
        table, code, index = {}, 0, 0
        for length, count in enumerate(counts, 1):
            for _ in range(count):
                table[(length, code)] = symbols[index]
                index += 1
                code += 1
            code <<= 1
        return table

    class Bits:
        def __init__(self, data, pos):
            self.data, self.pos, self.bit = data, pos, 0
            self.byte = 0

        def read(self, count):
            value = 0
            for _ in range(count):
                if self.bit == 0:
                    self.byte = self.data[self.pos]
                    if self.byte == 0xFF:
                        if 0xD0 <= self.data[self.pos + 1] <= 0xD7:
                            self.pos += 2
                            self.byte = self.data[self.pos]
                        elif self.data[self.pos + 1] == 0x00:
                            self.pos += 1
                    self.pos += 1
                value = (value << 1) | ((self.byte >> (7 - self.bit)) & 1)
                self.bit = (self.bit + 1) % 8
            return value

        def symbol(self, table):
            length, code = 0, 0
            while True:
                code = (code << 1) | self.read(1)
                length += 1
                if (length, code) in table:
                    return table[(length, code)]
                if length > 16:
                    raise ValueError("bad Huffman code")

    @staticmethod
    def extend(value, bits):
        return value - (1 << bits) + 1 if 0 < value < (1 << (bits - 1)) else value

    def decode(self):
        bits = self.Bits(self.data, self.pos)
        comps = []
        for index in range(self.scan[0]):
            cid = self.scan[1 + 2 * index]
            comps.append((next(c for c in self.components if c[0] == cid), self.tables[self.scan[2 + 2 * index] >> 4], self.tables[16 + (self.scan[2 + 2 * index] & 15)]))
        hmax = max(c[0][1] for c in comps)
        vmax = max(c[0][2] for c in comps)
        mcus_x = -(-self.width // (8 * hmax))
        mcus_y = -(-self.height // (8 * vmax))
        grid = [[0] * (mcus_x * comps[0][0][1]) for _ in range(mcus_y * comps[0][0][2])]
        pred = [0] * len(comps)
        for my in range(mcus_y):
            for mx in range(mcus_x):
                for index, (comp, dct, act) in enumerate(comps):
                    for block in range(comp[1] * comp[2]):
                        cat = bits.symbol(dct)
                        pred[index] += self.extend(bits.read(cat), cat)
                        left = 63
                        while left > 0:
                            rs = bits.symbol(act)
                            if rs == 0:
                                break
                            left -= 1 + (rs >> 4)
                            bits.read(rs & 15)
                        if index == 0:
                            grid[my * comp[2] + block // comp[1]][mx * comp[1] + block % comp[1]] = pred[index]
        return grid


def main(first, second):
    a, b = JPEG(open(first, "rb").read()), JPEG(open(second, "rb").read())
    if (len(a.dc), len(a.dc[0])) != (len(b.dc), len(b.dc[0])):
        raise SystemExit(f"different sizes: {a.width}x{a.height} and {b.width}x{b.height}")
    changed = total = count = 0
    for row_a, row_b in zip(a.dc, b.dc):
        for x, y in zip(row_a, row_b):
            total += abs(x - y)
            count += 1
            changed += abs(x - y) > 96
    print(f"mean_diff={total / max(count, 1) / 8:.1f} changed={changed / max(count, 1):.3f} blocks={count}")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])

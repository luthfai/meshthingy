"""Compose PBM screen captures into a labelled PNG contact sheet (pure Python)."""
import os
import struct
import sys
import zlib

src, out = sys.argv[1], sys.argv[2]
names = sys.argv[3:]
S = 3          # px per OLED pixel
GAP = 12

def dims(name):
    with open(os.path.join(src, name + ".pbm")) as f:
        f.readline()
        w, h = f.readline().split()
    return int(w), int(h)

# Cells fit the largest capture: 128 x 64, or 64 x 128 for portrait screens
PW = max(dims(n)[0] for n in names)
PH = max(dims(n)[1] for n in names)
COLS = 3 if PW > PH else 6
W1, H1 = PW * S, PH * S
LABEL = 14

# 3x5 digits/letters would be overkill; label with a bar code-free index instead:
# the order of `names` is printed to stdout.
rows = (len(names) + COLS - 1) // COLS
W = COLS * (W1 + GAP) + GAP
H = rows * (H1 + GAP) + GAP
img = [bytearray([40, 40, 50] * W) for _ in range(H)]

for k, name in enumerate(names):
    lines = open(os.path.join(src, name + ".pbm")).read().split("\n")[2:2 + dims(name)[1]]
    ox = GAP + (k % COLS) * (W1 + GAP)
    oy = GAP + (k // COLS) * (H1 + GAP)
    for y, line in enumerate(lines):
        for x, ch in enumerate(line):
            col = (150, 230, 255) if ch == "1" else (5, 5, 10)
            for dy in range(S):
                row = img[oy + y * S + dy]
                for dx in range(S):
                    i = (ox + x * S + dx) * 3
                    row[i:i + 3] = bytes(col)

raw = b"".join(b"\x00" + bytes(r) for r in img)
def chunk(t, d):
    return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0))
png += chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b"")
open(out, "wb").write(png)
for k, n in enumerate(names):
    print(k // COLS, k % COLS, n)

"""Convert the test driver's PPM screenshots to PNG: ppm2png.py OUTDIR FILE..."""
import os
import struct
import sys
import zlib

for path in sys.argv[2:]:
    with open(path, "rb") as f:
        f.readline()
        w, h = map(int, f.readline().split())
        f.readline()
        d = f.read()

    def chunk(kind, x):
        return struct.pack(">I", len(x)) + kind + x + struct.pack(">I", zlib.crc32(kind + x))
    raw = b"".join(b"\0" + d[y * w * 3:(y + 1) * w * 3] for y in range(h))
    out = os.path.join(sys.argv[1], os.path.basename(path)[:-4] + ".png")
    with open(out, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))

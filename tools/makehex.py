#!/usr/bin/env python3
"""Convert a raw binary to one 32-bit little-endian hex word per line."""
import sys

data = open(sys.argv[1], "rb").read()
max_words = int(sys.argv[2])
if len(data) % 4:
    data += b"\0" * (4 - len(data) % 4)
n = len(data) // 4
if n > max_words:
    sys.exit("firmware too large: %d words > %d" % (n, max_words))
for i in range(n):
    print("%08x" % int.from_bytes(data[4 * i:4 * i + 4], "little"))

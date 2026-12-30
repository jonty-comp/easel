#!/usr/bin/env python3
"""Set the "has bundle" flag in a MacBinary file, so that the Finder looks for its icon. Rez can't."""
import sys

HAS_BUNDLE = 0x20               # in the high byte of the Finder flags

path = sys.argv[1]
with open(path, "rb") as f:
    d = bytearray(f.read())
d[73] |= HAS_BUNDLE
crc = 0
for b in d[:124]:               # the header's checksum: CRC-16, polynomial 0x1021
    crc ^= b << 8
    for _ in range(8):
        crc = (crc << 1 ^ (0x1021 if crc & 0x8000 else 0)) & 0xFFFF
d[124:126] = crc.to_bytes(2, "big")
with open(path, "wb") as f:
    f.write(d)

#!/usr/bin/env python3
"""Add a file to a start4 ELF as one more LOAD segment, so the EEPROM
bootloader loads it together with our code over netboot (no slow serial
load). Used for start4-mon + Broadcom's start4.elf at 0xC8000000; the
monitor then starts it with "boot C8000000 <len>" (#170).
The result contains the other file: keep it local, never in a repo.
Usage: bundle.py IN.elf FILE ADDR OUT.elf"""
import struct, sys
src, blobf, addr, out = sys.argv[1], sys.argv[2], int(sys.argv[3], 16), sys.argv[4]
e = bytearray(open(src, 'rb').read())
blob = open(blobf, 'rb').read()
assert e[:4] == b'\x7fELF' and e[4] == 1 and e[5] == 1, 'not ELF32 LE'
phoff, = struct.unpack_from('<I', e, 28)
phentsize, phnum = struct.unpack_from('<HH', e, 42)
assert phentsize == 32
ph = bytes(e[phoff:phoff + 32 * phnum])
for i in range(phnum):
    t, o, va, pa, fs, ms = struct.unpack_from('<6I', ph, i * 32)
    if t == 1 and va < addr + len(blob) and addr < va + ms:
        sys.exit('overlaps segment %d' % i)
while len(e) % 64:
    e.append(0)
boff = len(e)
e += blob
while len(e) % 4:
    e.append(0)
nphoff = len(e)
e += ph + struct.pack('<8I', 1, boff, addr, addr, len(blob), len(blob), 4, 64)
struct.pack_into('<I', e, 28, nphoff)
struct.pack_into('<H', e, 44, phnum + 1)
open(out, 'wb').write(e)
print('%s: %s at 0x%08X, %d bytes (0x%x)' % (out, blobf, addr, len(blob), len(blob)))

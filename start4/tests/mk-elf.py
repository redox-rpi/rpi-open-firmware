#!/usr/bin/env python3
"""Write a tiny VideoCore ELF for the monitor's host test of elf/boot.
Usage: mk-elf.py OUT VADDR  (one LOAD segment: 0x20 bytes file, 0x40 mem,
a BSTA marker at +0x10 in section .text.bootloader_state)"""
import struct, sys
out, va = sys.argv[1], int(sys.argv[2], 16)
seg = bytes(range(0x10)) + struct.pack('<4I', 0x41545342, 0, 0, 0)
shstr = b'\0.text.bootloader_state\0.shstrtab\0'
phoff, segoff = 52, 52 + 32
stroff = segoff + len(seg)
shoff = (stroff + len(shstr) + 3) & ~3
eh = b'\x7fELF' + bytes([1, 1, 1]) + bytes(9)
eh += struct.pack('<HHIIIIIHHHHHH', 2, 137, 1, va, phoff, shoff, 0, 52, 32, 1, 40, 3, 2)
ph = struct.pack('<8I', 1, segoff, va, va, len(seg), 0x40, 7, 4)
sh = bytes(40)
sh += struct.pack('<10I', 1, 1, 6, va + 0x10, segoff + 0x10, 0x10, 0, 0, 16, 0)
sh += struct.pack('<10I', 24, 3, 0, 0, stroff, len(shstr), 0, 0, 1, 0)
body = eh + ph + seg + shstr
body += bytes(shoff - len(body)) + sh
open(out, 'wb').write(body)

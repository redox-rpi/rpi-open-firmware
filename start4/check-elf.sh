#!/bin/sh
# Host check of start4-hello.elf against the load rules we know
# (librerpi docs/start4.txt): ELF32, every LOAD segment above 32 MB,
# at most 12 MB, the two marker sections present with the right contents.
# usage: check-elf.sh file.elf [cross-prefix]
set -eu
f=$1; x=${2:-vc4-elf-}
fail() { echo "FAIL: $*"; exit 1; }
"${x}readelf" -h "$f" | grep -q 'ELF32' || fail "not ELF32"
entry=$("${x}readelf" -h "$f" | awk '/Entry point/ {print $4}')
echo "entry $entry"
"${x}readelf" -lW "$f" | awk '$1=="LOAD" {print $3, $6}' | while read va msz; do
	[ $((va & 0x3fffffff)) -ge $((32 << 20)) ] || fail "LOAD at $va below 32 MB"
	echo "LOAD $va memsz $msz"
done
size=$(wc -c < "$f")
[ "$size" -le $((12 << 20)) ] || fail "larger than 12 MB"
"${x}objdump" -s -j .text.firmware_rev "$f" | grep -q -E ' b3000000 ' || fail ".text.firmware_rev missing or wrong"
"${x}objdump" -s -j .text.bootloader_state "$f" | grep -q '42535441 00000000' || fail ".text.bootloader_state missing or wrong"
echo "OK: $f ($size bytes)"

#!/bin/sh
# Host test of the start4 monitor protocol: same replies as the Pi 3
# monitor, so bootcode/rbc-load.sh works on the Pi 400 too.
set -eu
cd "$(dirname "$0")"
b=$(mktemp -d)
trap 'rm -rf "$b"' EXIT
cc -std=c99 -Wall -Wextra -DHOST -I. -I.. -o "$b/mon" mon-host.c ../monitor.c
# a 4-byte file and its zlib CRC-32, as rbc-load.sh sends it
printf '\022\064\126\170' > "$b/f"
crc=$(python3 -I -c 'import sys,zlib;print("%08X"%zlib.crc32(open(sys.argv[1],"rb").read()))' "$b/f")
hexd=$(xxd -p "$b/f")
# After an err the monitor drops input until the line is quiet (as on the
# Pi 3), so each err case ends its own run.
run() { printf "$1" | "$b/mon" | tr -d '\r' >> "$b/out"; }
: > "$b/out"
run "\rw c1000000 deadbeef\rr c1000000\rs c1000004 f0\rc c1000004 30\rl c1000010 4 $crc\r$hexd\rcrc c1000010 4\rd c1000010 4\rotp 11\rotp 30\rled 1\rreset\r"
run "\rr c1000002\r"
run "\rotp 13\r"
run "\rr zz\r"
run "\rfoo\r"
run "\rl c1000020 4 12345678\r$hexd\r"
fail=0
want() {
	if grep -q -F -x -- "$1" "$b/out"; then :; else echo "FAIL: missing line: $1"; fail=1; fi
}
want 'ok monitor'
want 'ok C1000000 DEADBEEF'
want 'ok C1000004 000000F0'
want 'ok C1000004 000000C0'
want 'err address not 4-byte aligned'
want 'ok send 4 bytes as hex'
want "ok crc32 $crc"
want 'C1000010: 12 34 56 78'
want 'ok 00000011 00001011'
want 'err rows 19-26 are not read here'
want 'ok 00000030 00001030'
want 'err bad number zz'
want 'err unknown command or wrong argument count: foo'
want 'led 1'
want 'ok reset'
want 'monitor returned'
want 'err crc32 4A090E98 want 12345678'
if [ $fail = 0 ]; then echo "OK: monitor host test ($(grep -c '^ok' "$b/out") ok replies)"; else cat "$b/out"; exit 1; fi

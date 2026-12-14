#!/bin/bash
# Host test for lan78xx.c's receive path (lan78xx-host.c): bursts of
# several frames with each padding, a receive error, a bad length, a frame
# at the burst's very end.
# Needs gcc.
#   bootcode/tests/lan78xx-test.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
gcc -std=c11 -O1 -Wall -Wno-unused-function -Wno-maybe-uninitialized -D__VIDEOCORE4__ -I"$here/.." -isystem "$here/../.." \
	-isystem "$here/../../vc4_include" -o "$t/lan78xx-host" "$here/lan78xx-host.c"
"$t/lan78xx-host"

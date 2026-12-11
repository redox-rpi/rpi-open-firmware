#!/bin/bash
# Host test for rtl8152.c's receive path (rtl8152-host.c): bursts of
# several frames, runts, a bad length, a frame at the burst's very end.
# Needs gcc.
#   bootcode/tests/rtl8152-test.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
gcc -std=c11 -O1 -Wall -Wno-unused-function -D__VIDEOCORE4__ -I"$here/.." -isystem "$here/../.." \
	-isystem "$here/../../vc4_include" -o "$t/rtl8152-host" "$here/rtl8152-host.c"
"$t/rtl8152-host"

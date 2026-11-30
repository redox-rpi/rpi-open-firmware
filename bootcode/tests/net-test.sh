#!/bin/bash
# Host test for net.c's TFTP client against a simulated server
# (net-host.c): plain blocks, windows, IP fragments in and out of order, a
# lost fragment, 64 KB blocks and the 16-bit block counter's wrap; every
# loaded file must equal the original. Needs gcc.
#   bootcode/tests/net-test.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
gcc -std=c11 -O1 -Wall -Wno-unused-function -D__VIDEOCORE4__ -I"$here/.." -isystem "$here/../.." \
	-isystem "$here/../../vc4_include" -o "$t/net-host" "$here/net-host.c"
"$t/net-host" | grep -v '^tftp: '

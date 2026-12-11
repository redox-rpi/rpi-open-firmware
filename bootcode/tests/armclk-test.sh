#!/bin/bash
# Host test for armclk.h (#150): ARM clock -> PLLB settings -> the display
# sampler's clock word -> the clock again, for 600 to 1400 MHz.
#   bash bootcode/tests/armclk-test.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
cc -std=c11 -Wall -Wextra -Werror -O2 -o "$t/armclk" "$here/armclk-host.c"
"$t/armclk"

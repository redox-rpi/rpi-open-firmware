#!/bin/bash
# Host test for printf.c (rof #86): the quiet release console and the time
# stamps of the boot log, built as a release (BOOT=1). Needs gcc.
#   bootcode/tests/printf-test.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
mkdir "$t/inc"
cat > "$t/inc/hw.h" <<'H'
#pragma once
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
extern uint32_t g_now_us;
static inline uint32_t timer_us(void) { return g_now_us; }
void uart_putc(char c);
void con_buffer(void);
void con_loud(void);
void con_config(bool verbose);
int printf(const char *fmt, ...);
int vprintf(const char *fmt, va_list ap);
H
# printf.c's printf and vprintf would clash with the host's.
sed -e 's/\bvprintf\b/fw_vprintf/g' -e 's/\bprintf\b/fw_printf/g' "$here/../printf.c" > "$t/printf.c"
sed -i -e 's/\bvprintf\b/fw_vprintf/g' -e 's/\bprintf\b/fw_printf/g' "$t/inc/hw.h"
gcc -O1 -Wall -Wextra -fno-builtin -Wno-pointer-to-int-cast -DBOOT=1 -I"$t/inc" -o "$t/h" "$here/printf-host.c" "$t/printf.c"
"$t/h"

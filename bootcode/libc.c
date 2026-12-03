/*
 * redox-rpi bootcode: memset and memcpy, which GCC may emit for struct
 * and array initialisers even with -ffreestanding.
 *
 * New code. SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "hw.h"

void *memset(void *dst, int c, size_t n) {
	volatile uint8_t *d = dst;
	while (n--)
		*d++ = (uint8_t)c;
	return dst;
}

/* 32-bit words when both ends are aligned: four times fewer bus accesses,
 * which counts on uncached memory (network boot copies, #120) */
void *memcpy(void *dst, const void *src, size_t n) {
	volatile uint8_t *d = dst;
	const volatile uint8_t *s = src;
	if (!(((uintptr_t)d | (uintptr_t)s) & 3u)) {
		volatile uint32_t *dw = (volatile uint32_t *)d;
		const volatile uint32_t *sw = (const volatile uint32_t *)s;
		for (; n >= 4; n -= 4)
			*dw++ = *sw++;
		d = (volatile uint8_t *)dw;
		s = (const volatile uint8_t *)sw;
	}
	while (n--)
		*d++ = *s++;
	return dst;
}

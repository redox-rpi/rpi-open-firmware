/* host test only: monitor addresses 0xc1000000.. map to a host buffer */
#include <stdint.h>
#include <stdlib.h>
extern uint8_t host_ram[];
#define HOST_BASE 0xc1000000u
#define HOST_SIZE 0x10000u
static inline volatile uint8_t *host_p(uint32_t a) {
	if (a < HOST_BASE || a >= HOST_BASE + HOST_SIZE)
		abort();   /* a test touched an address outside the fake RAM */
	return &host_ram[a - HOST_BASE];
}
#define MEM8(a) (*host_p(a))
#define MEM32(a) (*(volatile uint32_t *)host_p(a))

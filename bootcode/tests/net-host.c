/*
 * net-host.c: net.c's TFTP client against a simulated server on the
 * host (rof #120): plain blocks, IP fragments in and out of order, a lost
 * fragment, block counter wrap; with NET_ZERO=1 through the RTL8152 calls
 * (Zero 2 W). Run: bootcode/tests/net-test.sh.
 *
 * With "--server NAME PORT FILE [REQUEST]": against a real TFTP server on 127.0.0.1:PORT
 * instead (tftpd-hpa as on the build host, or tests/tftp-server.py with
 * windowsize). The fake LAN7800 turns net.c's frames into UDP datagrams
 * on a socket and the server's datagrams into IP fragments again, as the
 * wire delivers them.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _POSIX_C_SOURCE 200809L /* clock_gettime, sockets for --server */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <time.h>
#include <poll.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

/* what net.c needs from the rest of the bootcode */
#include "../hw.h"
#include "../usb.h"
#include "../lan78xx.h"
static uint32_t fake_us;
static int g_real; /* --server: a real server, real time */
static uint32_t fake_timer_us(void) {
	if (g_real) {
		struct timespec ts;
		clock_gettime(CLOCK_MONOTONIC, &ts);
		return (uint32_t)(ts.tv_sec * 1000000u + ts.tv_nsec / 1000u);
	}
	return fake_us += 3;
}
#define timer_us fake_timer_us
uint32_t board_serial(void) { return 0x12345678u; }
uint32_t crc32(const volatile uint8_t *p, uint32_t n) {
	uint32_t c = 0xffffffffu;
	while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xedb88320u & -(c & 1)); }
	return ~c;
}
static struct usb_dev dummy;
bool usb_probe_root(void) { return true; }
const struct usb_dev *usb_find(uint16_t v, uint16_t p) { (void)v; (void)p; return &dummy; }
void usb_host_stop(void) {}
void usb_want(uint16_t v, uint16_t p) { (void)v; (void)p; }
bool lan78xx_start(const struct usb_dev *d, uint32_t l, uint32_t f) { (void)d; (void)l; (void)f; return true; }
static const uint8_t mac[6] = {0xb8, 0x27, 0xeb, 1, 2, 3};
const uint8_t *lan78xx_mac(void) { return mac; }
void lan78xx_stop(void) {}
uint32_t g_net_t[NT_N]; /* power.c */
/* NET_ZERO=1: the Zero 2 W, so net.c takes the RTL8152 calls; they reach the
 * same simulated wire as the LAN7800 ones */
#include "../rtl8152.h"
uint32_t board_revision(void) { return getenv("NET_ZERO") ? 0x902120u : 0xa020d3u; }
bool rtl8152_start(const struct usb_dev *d, uint32_t l) { (void)d; (void)l; return true; }
const uint8_t *rtl8152_mac(void) { return mac; }
void rtl8152_stop(void) {}
const char *rtl8152_link(void) { return "100 Mbit full"; }
uint32_t rtl8152_version(void) { return 0x4c10u; }
int rtl8152_send(const void *frame, uint32_t len) { return lan78xx_send(frame, len); }
int rtl8152_recv_ref(const uint8_t **frame) { return lan78xx_recv_ref(frame); }
#include "net.h"
#include "../net.c"

/* ---- the simulated server ---- */
#define SRV 0xC0A8B278u
#define ME 0xC0A8B201u
static const uint8_t smac[6] = {2, 0, 0, 0, 0, 1};
static uint8_t *file;
static uint32_t fsize, sblk, swin, nblocks, acked, sport = 4000, cport;
static int mode; /* 0 in order, 1 fragments reversed, 2 drop one fragment once */
static int dropped;
static uint16_t ipid;
static struct { uint8_t b[1600]; uint32_t n; } q[4096];
static uint32_t qh, qt;

static void push(const uint8_t *eth_ip, uint32_t n) {
	if (qt - qh >= 4096) { fprintf(stderr, "queue full\n"); exit(1); }
	memcpy(q[qt % 4096].b, eth_ip, n);
	q[qt % 4096].n = n;
	qt++;
}
static void put16h(uint8_t *p, uint32_t v) { p[0] = v >> 8; p[1] = v; }
static void put32h(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

/* one UDP datagram from the server, fragmented at 1480 bytes of IP payload */
static void send_udp(const uint8_t *payload, uint32_t plen) {
	static uint8_t dg[70000];
	put16h(dg, sport); put16h(dg + 2, cport); put16h(dg + 4, plen + 8); put16h(dg + 6, 0);
	memcpy(dg + 8, payload, plen);
	uint32_t total = plen + 8, nfrag = (total + 1479) / 1480;
	uint8_t fr[nfrag][1600];
	uint32_t fl[nfrag];
	ipid++;
	for (uint32_t i = 0; i < nfrag; i++) {
		uint32_t off = i * 1480, len = total - off < 1480 ? total - off : 1480;
		uint8_t *e = fr[i];
		memcpy(e, mac, 6); memcpy(e + 6, smac, 6); put16h(e + 12, 0x0800);
		uint8_t *ip = e + 14;
		memset(ip, 0, 20);
		ip[0] = 0x45; put16h(ip + 2, 20 + len); put16h(ip + 4, ipid);
		put16h(ip + 6, (off / 8) | (i + 1 < nfrag ? 0x2000 : 0));
		ip[8] = 64; ip[9] = 17; put32h(ip + 12, SRV); put32h(ip + 16, ME);
		memcpy(ip + 20, dg + off, len);
		fl[i] = 14 + 20 + len;
	}
	for (uint32_t k = 0; k < nfrag; k++) {
		uint32_t i = mode == 1 ? nfrag - 1 - k : k;
		if (mode == 2 && !dropped && nfrag > 1 && ipid == 7 && i == 1) { dropped = 1; continue; }
		push(fr[i], fl[i]);
	}
}
static void send_window(void) {
	uint32_t end = acked + swin < nblocks ? acked + swin : nblocks;
	static uint8_t pkt[70000];
	for (uint32_t b = acked + 1; b <= end; b++) {
		uint32_t off = (b - 1) * sblk, len = fsize - off < sblk ? fsize - off : sblk;
		put16h(pkt, 3); put16h(pkt + 2, b & 0xffff);
		memcpy(pkt + 4, file + off, len);
		send_udp(pkt, 4 + len);
	}
}
/* ---- the bridge to a real server (--server) ---- */
static int g_sock = -1;
static uint32_t g_srv_port;
static void real_send(const uint8_t *u) {
	uint32_t dport = u[2] << 8 | u[3], ulen = u[4] << 8 | u[5];
	cport = u[0] << 8 | u[1];
	struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
	a.sin_port = htons(dport == 69 ? g_srv_port : dport);
	if (sendto(g_sock, u + 8, ulen - 8, 0, (struct sockaddr *)&a, sizeof a) < 0)
		perror("sendto");
}
static void real_poll(void) {
	static uint8_t buf[70000];
	struct pollfd pf = {.fd = g_sock, .events = POLLIN};
	if (poll(&pf, 1, 1) <= 0)
		return;
	struct sockaddr_in a;
	socklen_t al = sizeof a;
	ssize_t n = recvfrom(g_sock, buf, sizeof buf, 0, (struct sockaddr *)&a, &al);
	if (n <= 0)
		return;
	sport = ntohs(a.sin_port); /* the server's transfer port */
	send_udp(buf, (uint32_t)n);
}

int lan78xx_send(const void *frame, uint32_t len) {
	const uint8_t *f = frame;
	uint32_t type = f[12] << 8 | f[13];
	if (type == 0x0806) { /* ARP request: answer */
		uint8_t r[42];
		memcpy(r, mac, 6); memcpy(r + 6, smac, 6); put16h(r + 12, 0x0806);
		memcpy(r + 14, f + 14, 8); put16h(r + 20, 2);
		memcpy(r + 22, smac, 6); put32h(r + 28, SRV); memcpy(r + 32, mac, 6); put32h(r + 38, ME);
		push(r, 42);
		return 0;
	}
	const uint8_t *u = f + 34, *t = u + 8;
	if (g_real) {
		real_send(u);
		return 0;
	}
	uint32_t dport = u[2] << 8 | u[3], op = t[0] << 8 | t[1];
	if (dport == 69 && op == 1) {
		cport = u[0] << 8 | u[1];
		sblk = 512; swin = 1;
		const char *s = (const char *)t + 2;
		s += strlen(s) + 1; s += strlen(s) + 1;
		uint8_t oack[100]; uint32_t ol = 2; put16h(oack, 6);
		const char *endp = (const char *)f + len;
		while (s < endp && *s) {
			const char *k = s, *v = s + strlen(s) + 1;
			s = v + strlen(v) + 1;
			char val[16];
			if (!strcmp(k, "blksize")) sblk = atoi(v), snprintf(val, 16, "%u", sblk);
			else if (!strcmp(k, "windowsize")) swin = atoi(v), snprintf(val, 16, "%u", swin);
			else if (!strcmp(k, "tsize")) snprintf(val, 16, "%u", fsize);
			else continue;
			strcpy((char *)oack + ol, k); ol += strlen(k) + 1;
			strcpy((char *)oack + ol, val); ol += strlen(val) + 1;
		}
		nblocks = fsize / sblk + 1;
		acked = 0;
		if (ol > 2)
			send_udp(oack, ol);
		else
			send_window(); /* no options: DATA 1 at once, as RFC 1350 */
		return 0;
	}
	if (op == 4) {
		uint32_t n = t[2] << 8 | t[3];
		for (uint32_t b = acked + swin; b + 1 > acked; b--)
			if ((b & 0xffff) == n) { acked = b; break; }
		if (acked < nblocks)
			send_window();
	}
	return 0;
}
int lan78xx_recv_ref(const uint8_t **frame) {
	static uint8_t dma[2048] __attribute__((aligned(4)));
	if (qh == qt && g_real)
		real_poll();
	if (qh == qt)
		return 0;
	memcpy(dma + 10, q[qh % 4096].b, q[qh % 4096].n);
	*frame = dma + 10;
	return (int)q[qh++ % 4096].n;
}

static int run(const char *name, uint32_t size, uint32_t blk, uint32_t win, int m) {
	static uint8_t out[1 << 26];
	file = malloc(size);
	for (uint32_t i = 0; i < size; i++) file[i] = (uint8_t)(rand() >> 7);
	fsize = size; mode = m; dropped = 0; ipid = 0; qh = qt = 0;
	memset(out, 0xEE, size + 64);
	g_ip = ME; g_mask = 0xffffff00u; g_up = true;
	int n = net_tftp(SRV, 69, "f", out, size + 16, blk, win);
	int ok = n == (int)size && !memcmp(out, file, size) && out[size] == 0xEE;
	printf("%s %s: size %u blk %u win %u mode %d -> %d\n", ok ? "ok  " : "FAIL", name, size, blk, win, m, n);
	free(file);
	return ok ? 0 : 1;
}

/* the file from a real server: what it loads must equal the file on disk */
static int run_real(const char *name, const char *path, const char *req, uint32_t blk, uint32_t win) {
	static uint8_t out[1 << 26];
	FILE *fp = fopen(path, "rb");
	if (!fp) { perror(path); return 1; }
	uint8_t *want = malloc(1 << 26);
	uint32_t size = (uint32_t)fread(want, 1, 1 << 26, fp);
	fclose(fp);
	memset(out, 0xEE, size + 64);
	mode = 0; ipid = 0; qh = qt = 0;
	g_ip = ME; g_mask = 0xffffff00u; g_up = true;
	uint32_t t0 = fake_timer_us();
	int n = net_tftp(SRV, 69, req, out, size + 16, blk, win);
	uint32_t ms = (fake_timer_us() - t0) / 1000u;
	int ok = n == (int)size && !memcmp(out, want, size) && out[size] == 0xEE;
	printf("%s %s: size %u blk %u win %u -> %d in %u ms\n", ok ? "ok  " : "FAIL", name, size, blk, win, n, ms);
	free(want);
	return ok ? 0 : 1;
}

static int real_main(const char *server, uint32_t port, const char *path, const char *req) {
	g_real = 1;
	g_srv_port = port;
	g_sock = socket(AF_INET, SOCK_DGRAM, 0);
	struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
	if (g_sock < 0 || bind(g_sock, (struct sockaddr *)&a, sizeof a) < 0) { perror("socket"); return 1; }
	int fail = 0;
	static const uint32_t cases[][2] = {
		{512, 1}, {1468, 1}, {8192, 1}, {11680, 1}, {16384, 1}, {65464, 1}, {1468, 16}, {8192, 4},
	};
	for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
		char name[64];
		snprintf(name, sizeof name, "%s", server);
		fail |= run_real(name, path, req, cases[i][0], cases[i][1]);
	}
	printf(fail ? "net-test %s: FAIL\n" : "net-test %s: all ok\n", server);
	return fail;
}

int main(int argc, char **argv) {
	/* --server NAME PORT FILE [REQUEST]: REQUEST is the name the server is
	 * asked for, FILE by default */
	if ((argc == 5 || argc == 6) && !strcmp(argv[1], "--server"))
		return real_main(argv[2], (uint32_t)atoi(argv[3]), argv[4], argc == 6 ? argv[5] : argv[4]);
	int fail = 0;
	fail |= run("plain 1468", 1000000, 1468, 1, 0);
	fail |= run("plain window 16", 1000000, 1468, 16, 0);
	fail |= run("frag 8192", 1000000, 8192, 1, 0);
	fail |= run("frag 8192 exact multiple", 8192 * 50, 8192, 1, 0);
	fail |= run("frag 8192 reversed", 1000000, 8192, 1, 1);
	fail |= run("frag 8192 lost fragment", 1000000, 8192, 1, 2);
	fail |= run("frag 16384 window 4", 3000000, 16384, 4, 0);
	fail |= run("frag 1500 tiny last fragment", 300000, 1500, 1, 0);
	fail |= run("frag 65464", 2000000, 65464, 1, 0);
	fail |= run("wrap 512", 512 * 70000 + 5, 512, 1, 0);
	printf(fail ? "net-test: FAIL\n" : "net-test: all ok\n");
	return fail;
}

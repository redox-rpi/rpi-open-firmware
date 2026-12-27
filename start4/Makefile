# start4-hello / start4-otp: tiny test programs that run as start4.elf on
# the Pi 400 (rpi-open-firmware #168).
#   make            -> build/start4-hello.elf and build/start4-otp.elf
#   make check      -> host check of the ELFs (check-elf.sh)
#   make test       -> host test of the monitor protocol
#   build/start4-mon.elf: test build with the serial monitor (#170), never a release
# OTP_KEY_SRC=file: a local extra source for a person-only build; it is
# never part of this repository.
CROSS_COMPILE ?= ../toolchains/prefix/bin/vc4-elf-
CC := $(CROSS_COMPILE)gcc
BUILD_ID ?= $(shell git describe --always --dirty 2>/dev/null || echo unknown)
CFLAGS := -Os -ffreestanding -nostdlib -Wall -Wextra -I. -DBUILD_ID='"$(BUILD_ID)"'
OTP_KEY_SRC ?=

all: build/start4-hello.elf build/start4-otp.elf build/start4-mon.elf build/blink-c1000000.bin

build/start4-hello.elf: start.S hello.c start4.h linker.ld
	mkdir -p build
	$(CC) $(CFLAGS) -T linker.ld -o $@ start.S hello.c -lgcc

build/start4-otp.elf: start.S hello.c otp.c start4.h linker.ld $(OTP_KEY_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) -DOTP=1 $(if $(OTP_KEY_SRC),-DOTP_KEY=1) -T linker.ld -o $@ start.S hello.c otp.c $(OTP_KEY_SRC) -lgcc

build/start4-mon.elf: start.S hello.c otp.c monitor.c elf.c start4.h linker.ld
	mkdir -p build
	$(CC) $(CFLAGS) -DMONITOR=1 -T linker.ld -o $@ start.S hello.c otp.c monitor.c elf.c -lgcc

# monitor test payload: raw binary for "l C1000000 N C" + "g C1000000 N"
build/blink-c1000000.bin: payload/blink.c payload/payload.ld
	mkdir -p build
	$(CC) -Os -ffreestanding -nostdlib -Wall -T payload/payload.ld -o build/blink.elf payload/blink.c -lgcc
	$(CROSS_COMPILE)objcopy -O binary build/blink.elf $@

# host test of the monitor's protocol (tests/mon-test.sh)
test:
	./tests/mon-test.sh

check: all
	./check-elf.sh build/start4-mon.elf $(CROSS_COMPILE)
	./check-elf.sh build/start4-hello.elf $(CROSS_COMPILE)
	./check-elf.sh build/start4-otp.elf $(CROSS_COMPILE)

clean:
	rm -rf build

.PHONY: all check clean test

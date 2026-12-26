# start4-hello / start4-otp: tiny test programs that run as start4.elf on
# the Pi 400 (rpi-open-firmware #168).
#   make            -> build/start4-hello.elf and build/start4-otp.elf
#   make check      -> host check of both ELFs (check-elf.sh)
# OTP_KEY_SRC=file: a local extra source for a person-only build; it is
# never part of this repository.
CROSS_COMPILE ?= ../toolchains/prefix/bin/vc4-elf-
CC := $(CROSS_COMPILE)gcc
BUILD_ID ?= $(shell git describe --always --dirty 2>/dev/null || echo unknown)
CFLAGS := -Os -ffreestanding -nostdlib -Wall -Wextra -I. -DBUILD_ID='"$(BUILD_ID)"'
OTP_KEY_SRC ?=

all: build/start4-hello.elf build/start4-otp.elf

build/start4-hello.elf: start.S hello.c start4.h linker.ld
	mkdir -p build
	$(CC) $(CFLAGS) -T linker.ld -o $@ start.S hello.c -lgcc

build/start4-otp.elf: start.S hello.c otp.c start4.h linker.ld $(OTP_KEY_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) -DOTP=1 $(if $(OTP_KEY_SRC),-DOTP_KEY=1) -T linker.ld -o $@ start.S hello.c otp.c $(OTP_KEY_SRC) -lgcc

check: all
	./check-elf.sh build/start4-hello.elf $(CROSS_COMPILE)
	./check-elf.sh build/start4-otp.elf $(CROSS_COMPILE)

clean:
	rm -rf build

.PHONY: all check clean

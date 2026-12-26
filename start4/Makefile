# start4-hello: tiny test program that runs as start4.elf on the Pi 400.
#   make            -> build/start4-hello.elf
#   make check      -> host check of the ELF (check-elf.sh)
CROSS_COMPILE ?= ../toolchains/prefix/bin/vc4-elf-
CC := $(CROSS_COMPILE)gcc
BUILD_ID ?= $(shell git describe --always --dirty 2>/dev/null || echo unknown)
CFLAGS := -Os -ffreestanding -nostdlib -Wall -Wextra -DBUILD_ID='"$(BUILD_ID)"'

build/start4-hello.elf: start.S hello.c linker.ld
	mkdir -p build
	$(CC) $(CFLAGS) -T linker.ld -o $@ start.S hello.c -lgcc

check: build/start4-hello.elf
	./check-elf.sh $< $(CROSS_COMPILE)

clean:
	rm -rf build

.PHONY: check clean

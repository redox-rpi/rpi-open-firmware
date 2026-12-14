# redox-rpi bootcode: build with the VC4 toolchain from ../redox-rpi/build-toolchain.sh
#   make            -> build/bootcode.bin
#   make CROSS_COMPILE=/path/to/vc4-elf-

CROSS_COMPILE ?= ../toolchains/prefix/bin/vc4-elf-
CC := $(CROSS_COMPILE)gcc
OBJCOPY := $(CROSS_COMPILE)objcopy
OBJDUMP := $(CROSS_COMPILE)objdump

BUILD_ID ?= $(shell git describe --always --dirty 2>/dev/null || echo unknown)
# MONITOR=1: serial monitor for test builds (monitor.c), never in a release
MONITOR ?= 0
# BOOT=1 (release, no monitor): boot from the SD card at once, as boot64 does
BOOT ?= 0
# MBOX_TRACE=1: log every mailbox request and an "alive" line every 10 s on
# the serial line. On in the monitor build; the release build prints only
# mailbox errors unless built with BOOT=1 MBOX_TRACE=1 (a debug release)
MBOX_TRACE ?= $(MONITOR)
# KERNEL=name: the file a release build (BOOT=1) starts whatever config.txt
# says (kernel= there, default kernel8.img); tests on the selector card,
# which has U-BOOT.BIN, set it
KERNEL ?=
# CONFIG=name: read that file instead of config.txt (Pi tests that must not
# touch the test card's config.txt)
CONFIG ?= config.txt
# HDMI=1: 1080p on HDMI (#442) and the boot screen (#430); on in test
# builds, off in the release build unless asked for (BOOT=1 HDMI=1)
HDMI ?= $(MONITOR)
# CHAIN_IMAGE=path (with MONITOR=1): build that bootcode.bin image in and
# chain it when nobody opens the monitor (boot selector, chain-image.S)
CHAIN_IMAGE ?=
# NETBOOT=1 (with BOOT=1): load config.txt, the kernel, the devicetree and
# the initramfs over TFTP (USB, LAN7800, DHCP), the SD card only if that
# fails; the card then needs only bootcode.bin (network boot N6, rof #121)
NETBOOT ?= 0
# TFTP_SERVER=IP (with NETBOOT=1): always that server, not the one DHCP
# names (a home router names itself as the next server)
TFTP_SERVER ?=
# VC_MEM_MB=n (test builds): the VideoCore's part of the SDRAM in MB, a
# multiple of 16, instead of 32; the ARM gets that much less. 48 gives the
# 3B+ room for two 1080p framebuffers (#134)
VC_MEM_MB ?=
# TFTP_DIR=dir (with NETBOOT=1): the files from that directory on the
# server, not from the one named after the board serial (tests)
TFTP_DIR ?=
# TFTP_PORT=n (with NETBOOT=1): the server's port, not 69 (test servers)
TFTP_PORT ?=
# TFTP_BLKSIZE=n, TFTP_WINDOW=n (with NETBOOT=1): other than 16384 and 1
TFTP_BLKSIZE ?=
TFTP_WINDOW ?=
# LAN78XX_BURST=0 (with NETBOOT=1, test): the LAN7800 path of one frame per
# bulk transfer, as before rof #120's burst receive
LAN78XX_BURST ?=
# LAN78XX_FLOW=1 (with NETBOOT=1, test): the LAN7800 sends PAUSE frames when
# its receive FIFO fills
LAN78XX_FLOW ?=
# NET_PHY_RESET=1 (with NETBOOT=1): reset the PHY and negotiate 100 Mbit
# again, instead of keeping the negotiation that started at power-on
NET_PHY_RESET ?= 0
# NET_NO_LRST=1 (with NETBOOT=1, test): keep the PHY and skip the LAN7800 lite reset
NET_NO_LRST ?= 0
# LOAD_CRC=1: the CRC-32 of every loaded file on the serial line (kernel,
# devicetree, armstub; it costs about 0.5 s for kernel8.img, #44), and of
# the initramfs (tests of the SD reads, #34; about 1 s per 10 MB on the VPU)
LOAD_CRC ?= 0
# FBCHECK=1: at the handover and at every Redox step, read back the ARM's
# framebuffer outside the panel and the HVS plane, one serial line each
# (#82; the lines need uart_2ndstage=1 in a release build)
FBCHECK ?= 0

# Broadcom's register headers (BSD) through upstream's glue, as system
# headers so their style does not trip our warnings
FW_DIR ?= ..
INCLUDES := -I. -isystem $(FW_DIR) -isystem $(FW_DIR)/vc4_include

CFLAGS := -std=c11 -Os -ffreestanding -fno-builtin -nostdlib \
	-Wall -Wextra -Werror -Wno-multichar \
	-D__VIDEOCORE4__ -DBUILD_ID='"$(BUILD_ID)"' -DMONITOR=$(MONITOR) \
	-DMBOX_TRACE=$(MBOX_TRACE) -DLOAD_CRC=$(LOAD_CRC) -DFBCHECK=$(FBCHECK) -DNETBOOT=$(NETBOOT) -DBOOT_CONFIG='"$(CONFIG)"' $(INCLUDES)
ASFLAGS := -x assembler-with-cpp -D__VIDEOCORE4__ $(INCLUDES)
LDFLAGS := -nostdlib -nostartfiles -Wl,--build-id=none -T linker.ld

SRCS := start.S main.c clock.c timer.c uart.c printf.c sdram.c libc.c
ifeq ($(MONITOR),1)
SRCS += monitor.c arm.c sd.c fat.c dt.c config.c mbox.c diag.c thermal.c rng.c power.c i2c.c usb.c lan78xx.c rtl8152.c net.c boot64.c
ifneq ($(CHAIN_IMAGE),)
SRCS += chain-image.S
CFLAGS += -DCHAIN_IMAGE=1
endif
endif
ifeq ($(BOOT),1)
ifeq ($(MONITOR),1)
$(error BOOT=1 is the release build, without the monitor)
endif
SRCS += arm.c sd.c fat.c dt.c config.c mbox.c diag.c thermal.c rng.c power.c i2c.c boot64.c
CFLAGS += -DBOOT=1
ifeq ($(NETBOOT),1)
SRCS += usb.c lan78xx.c rtl8152.c net.c
ifneq ($(TFTP_SERVER),)
CFLAGS += -DTFTP_SERVER='"$(TFTP_SERVER)"'
endif
ifneq ($(VC_MEM_MB),)
CFLAGS += -DVC_MEM_MB=$(VC_MEM_MB)u
endif
ifneq ($(LAN78XX_FLOW),)
CFLAGS += -DLAN78XX_FLOW=$(LAN78XX_FLOW)
endif
ifneq ($(LAN78XX_BURST),)
CFLAGS += -DLAN78XX_BURST=$(LAN78XX_BURST)
endif
ifneq ($(TFTP_DIR),)
CFLAGS += -DTFTP_DIR='"$(TFTP_DIR)"'
endif
ifneq ($(TFTP_PORT),)
CFLAGS += -DTFTP_PORT=$(TFTP_PORT)u
endif
ifneq ($(TFTP_BLKSIZE),)
CFLAGS += -DTFTP_BLKSIZE=$(TFTP_BLKSIZE)u
endif
ifneq ($(TFTP_WINDOW),)
CFLAGS += -DTFTP_WINDOW=$(TFTP_WINDOW)u
endif
CFLAGS += -DNET_PHY_RESET=$(NET_PHY_RESET) -DNET_NO_LRST=$(NET_NO_LRST)
endif
ifneq ($(KERNEL),)
CFLAGS += -DBOOT_KERNEL='"$(KERNEL)"'
endif
endif
ifeq ($(NETBOOT)$(BOOT),10)
$(error NETBOOT=1 needs BOOT=1)
endif
ifeq ($(HDMI),1)
ifeq ($(MONITOR)$(BOOT),00)
$(error HDMI=1 needs MONITOR=1 or BOOT=1)
endif
SRCS += hdmi.c hvs.c bootscreen.c
CFLAGS += -DHDMI=1
endif
OBJS := $(patsubst %,build/%.o,$(SRCS))

all: build/bootcode.bin

build/%.c.o: %.c hw.h
	@mkdir -p build
	$(CC) $(CFLAGS) -c $< -o $@

build/bootscreen.c.o: font8x16.h
build/boot64.c.o: armstub8-builtin.h

# the built-in armstub8 from ../armstub (needs the aarch64 toolchain there)
armstub-header:
	$(MAKE) -C ../armstub build/armstub8.bin
	tests/armstub-header.sh ../armstub/build/armstub8.bin > armstub8-builtin.h

build/%.S.o: %.S
	@mkdir -p build
	$(CC) $(ASFLAGS) -c $< -o $@

build/chain-image.S.o: chain-image.S $(CHAIN_IMAGE)
	@mkdir -p build
	$(CC) $(ASFLAGS) -DCHAIN_IMAGE_PATH='"$(abspath $(CHAIN_IMAGE))"' -c $< -o $@

build/bootcode.elf: $(OBJS) linker.ld
	$(CC) $(LDFLAGS) $(OBJS) -lgcc -o $@

build/bootcode.bin: build/bootcode.elf
	$(OBJCOPY) -O binary $< $@
	$(OBJDUMP) -d $< > build/bootcode.dis
	@ls -l $@

# payload for the monitor's g command (see go-test.S)
build/go-test.bin: go-test.S
	@mkdir -p build
	$(CC) $(ASFLAGS) -c $< -o build/go-test.o
	$(OBJCOPY) -O binary build/go-test.o $@

clean:
	rm -rf build

.PHONY: all clean

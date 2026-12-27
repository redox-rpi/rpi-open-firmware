# start4-hello (Pi 4 / Pi 400 test program)

A tiny VPU program that runs as `start4.elf` on the BCM2711, on top of the
official EEPROM bootloader. It answers one question from
[#168](https://github.com/redox-rpi/rpi-open-firmware/issues/168): does our
own VPU code run there, and what does the bootloader hand over?

What it does, on the PL011 UART (GPIO 14/15, 115200 8N1):

- a banner with the build ID;
- the entry registers `r0`..`r5` and the VPU id;
- the bootloader's state block: tag names and sizes, the bootloader
  version and the boot mode (network data such as MAC and IP is not
  printed);
- a few clock registers;
- then it blinks the power LED (GPIO 42, the Pi 400's only LED) for 40 s.

The watchdog is armed at entry and fed while it runs. After 40 s it is
not fed any more and resets the board within 15 s. If the program hangs,
the watchdog still resets the board, so a test needs no power switch.

It writes nothing to any EEPROM, card or OTP.

## Build and check

```
make CROSS_COMPILE=/path/to/vc4-elf-
make check CROSS_COMPILE=/path/to/vc4-elf-
```

`check` tests the ELF on the host against the load rules we know: every
segment above 32 MB, at most 12 MB, and the `.text.firmware_rev` and
`.text.bootloader_state` sections. These rules come from community notes
(librerpi `docs/start4.txt`), not from Raspberry Pi.

## Use

Put the ELF as `start4.elf` in the board's boot folder (TFTP or card),
with a `config.txt` that holds `boot_load_flags=1`. That setting turns
off the bootloader's compatibility check for custom firmware
([config.txt docs](https://www.raspberrypi.com/documentation/computers/config_txt.html#boot_load_flags)).
Put the old files back to go back.

## start4-otp

The same program with a read-only OTP report (`otp.c`), for the
secure-boot cross-check in #168. It sends only the OTP read command, and
there is no write path in the code. It prints:

- boot mode rows 17 and 18. Bit 15 means the ROM's development key is
  revoked, i.e. secure boot ([OTP bits](https://www.raspberrypi.com/documentation/computers/raspberry-pi.html#otp-register-and-bit-definitions)).
  Bit 14 is the "new signing scheme" from community notes;
- rows 47–54, the hash of a customer secure-boot key. They are all zero
  if no key was ever programmed;
- for the boot signing key rows (19–26), only how many are non-zero.
  The values are never printed.

## start4-mon (test build with the serial monitor, #170)

`build/start4-mon.elf`: the same start, then our serial monitor
(`monitor.c`) with the Pi 3 monitor's protocol. The host script
`bootcode/rbc-load.sh` works unchanged with
`TTY=<Pi 400 serial port> LOG=<its log>`. **Never in a release:**
anyone on the serial pins gets full control of the chip.

Commands: `r`, `w`, `s`, `c`, `d`, `l`, `crc`, `g` (as on the Pi 3), and:

- `bsta`: the bootloader's state block;
- `otp N`: one OTP row, read only; it refuses rows 19–26;
- `regs`: the clock registers;
- `led N`: GPIO 42;
- `reset` (`boot` with no arguments does the same);
- `elf A N`: checks the VPU ELF loaded at `A` (`N` bytes) and lists its
  segments;
- `boot A N [W]`: starts that ELF the way the EEPROM bootloader starts
  `start4.elf` (`elf.c`). It copies each segment to its address, zeroes
  the rest, and writes `0x40000` into word 1 of the `BSTA` marker. Then it
  jumps to the entry with `r0` = entry and `r1`..`r5` as the bootloader
  gave them to us. `W` is the watchdog after the jump: 15 s by default,
  0 = off (only with a person at the Pi). Segments below 32 MB, or ones
  that overlap the monitor or the loaded file, are refused.

It opens on Enter within 30 s, or on its own after that. The watchdog
stays armed: it is fed while the monitor waits, and after 10 minutes
with no input the monitor resets the board. Code started with `g` must
return within 15 s.

`build/blink-c1000000.bin` is a test payload: `l C1000000 N C`, then
`g C1000000 5` blinks the power LED 5 times and returns `00000105`.

To hand over to Broadcom's firmware without a file swap, add its
`start4.elf` to ours as one more segment. The EEPROM then loads both
over netboot in one go:

```
./bundle.py build/start4-mon.elf <Broadcom start4.elf> C8000000 start4.elf
```

The result contains Broadcom's file: keep it local, never in a repo. In
the monitor, `elf C8000000 <len>` lists its segments and
`boot C8000000 <len>` starts it. `<len>` is the size of Broadcom's file
in hex, which `bundle.py` prints.

Without a bundle, `bootcode/rbc-load.sh FILE 0xc8000000 elf` (or `boot`)
loads it over serial instead. At 115200 baud that takes about 7 min.

`make test` runs a host test of the monitor protocol
(`tests/mon-test.sh`).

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

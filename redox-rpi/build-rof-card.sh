#!/usr/bin/env bash
# The release card in one go (#84): our firmware plus Redox with quiet boot
# and the root file system on the card, one card for the Pi 3B+ and the
# Pi Zero 2 W (#56, #57). It is also the card for boot-time measurements
# (docs/boot-time.md). The Redox flags are fixed here, so a card never
# misses them:
#
#   scripts/build-image.sh --release-netboot (or --zero2w)
#       --experiment quiet-boot --no-test-experiments
#       [--experiment boot-no-errors] [--experiment rof-test-autologin]
#   scripts/make-sdcard.sh --direct --card-root
#
#   quiet-boot          HDMI shows the boot screen, then the console
#   boot-no-errors      no avoidable ERROR/WARN lines (#59, redox-rpi#556);
#                       only where it is still an experiment (on main
#                       since redox-rpi#832 it is the default)
#   rof-test-autologin  root logged in on the HDMI console, a test card
#                       only; used where the redox-rpi clone has it
#
# With --speed the card is the fast-boot card (#44): no autologin,
# experiment rpi-fb for the display driver choice, experiment boot-time
# (init clears /tmp itself and starts services in parallel; needs
# redox-rpi#1074 in the clone), and after step 3 the
# root on partition 2 is made minimal as redox-rpi's console-image.sh
# --minimal does (config/console-prune.txt and console-prune-minimal.txt,
# every ELF file stripped), without the services in speed-units.txt; the
# initramfs is the stripped initfs from console-image.sh --minimal. The
# data partition's mount (60_data) runs in the background, so the logins
# do not wait for it (redox-rpi#1126).
#
# With --minimal the card carries the minimal Redox of a release card (#56):
# the same pruned and stripped root and initfs as with --speed, so no
# network, desktop or developer tools, but nothing else of --speed: all
# other services stay and the display driver is the default one. The
# partitions have a fixed size: experiment no-growfs (redox-rpi#1262) leaves
# growfs out, so the first boot neither resizes nor restarts, and the rest
# of a larger card stays unused. The root has 128 MiB free, the data
# partition (/scheme/data) is 64 MiB. No service of the minimal Redox needs
# the data partition; make-sdcard.sh --card-root always makes one.
#
# The initramfs is the initfs alone, which since redox-rpi#642 holds only
# what mounting the root needs (about 10 MiB). The root file system is
# partition 2 of the card, found by the REDOXFS_UUID in cmdline.txt.
#
# Steps:
#   1. firmware: host tests, then the release build (make BOOT=1 HDMI=1);
#      the build ID is the version, with the firmware commit added when
#      the version does not name it
#   2. Redox, in the redox-rpi clone given with --redox (a clone of your
#      own: the build writes into its upstream/ and build/)
#   3. the card from make-sdcard.sh --direct --card-root (p1 FAT, p2 root,
#      p3 data, which grows to the end of the card on the first boot, but
#      not with --minimal); on
#      its FAT partition our bootcode.bin replaces Broadcom's bootcode.bin,
#      start*.elf and fixup*.dat, with our config.txt, cmdline.txt (quiet,
#      and the root's REDOXFS_UUID) and Broadcom's devicetrees with the
#      overlays merged for both boards (make-dtb.sh)
#   4. rof-card.txt on the card and next to the image: both commits, the
#      Redox build ID, the flags and the SHA-256 of every boot file
#   5. with --publish: the image server, swiftflash family redox-rpi-rof
#      or --family (redox-rpi's scripts/publish-sdcard.sh, also as
#      -latest, with the Redox build manifest)
#
# Both trees must be clean (no uncommitted changes to tracked files), so
# the commits named are the ones built.
#
# Usage:
#   redox-rpi/build-rof-card.sh --redox <redox-rpi clone> [--zero2w]
#                               [--version <v>] [--family <name>]
#                               [--out <dir>] [--publish] [--minimal]
#                               [--speed [--display <driver>] [--silent]]
#
#   --redox    the redox-rpi clone to build Redox in, at the commit you want
#   --zero2w   Redox from build-image.sh --zero2w (the Zero 2 W image)
#              instead of --release-netboot; for Zero 2 W measurements
#   --version  card version: v<major>.<minor>… (v0.1.0-rc4) or YYYYMMDD…;
#              default YYYYMMDD-<firmware commit>-<Redox commit>
#   --family   swiftflash family for --publish (default redox-rpi-rof)
#   --out      where the card and its files go (default build/rof-card in
#              this repository)
#   --publish  publish the card on the image server
#   --minimal  the minimal Redox, for a release card (see above)
#   --speed    the fast-boot card (see above)
#   --display  with --speed: rpi-fb (default), vc4d, or none (vc4d chosen
#              and its service removed: the firmware's framebuffer only)
#   --silent   with --speed: SILENT=1, nothing on the serial line until the
#              login prompt (needs redox-rpi#1065 in the clone)
#
# Environment: CROSS_COMPILE as for bootcode/Makefile.
# Needs: the redox-rpi build host (docs/build-host.md in redox-rpi), mtools,
# sfdisk, fdtoverlay, fdtget, fdtput, xz.

set -euo pipefail

HERE="$(cd "$(dirname "$0")/.." && pwd)"
family=redox-rpi-rof
flavor=release-netboot
redox=""
version=""
out="$HERE/build/rof-card"
publish=no
speed=no
minimal=no
display=""
silent=no

die() { echo "build-rof-card: $*" >&2; exit 1; }
while [ $# -gt 0 ]; do
	case "$1" in
	--redox) redox="$2"; shift 2 ;;
	--zero2w) flavor=zero2w; shift ;;
	--version) version="$2"; shift 2 ;;
	--family) family="$2"; shift 2 ;;
	--out) out="$2"; shift 2 ;;
	--publish) publish=yes; shift ;;
	--speed) speed=yes; shift ;;
	--minimal) minimal=yes; shift ;;
	--display) display="$2"; shift 2 ;;
	--silent) silent=yes; shift ;;
	-h | --help) sed -n '2,/^$/s/^# \{0,1\}//p' "$0"; exit 0 ;;
	*) die "unknown argument $1" ;;
	esac
done
[ -n "$redox" ] || die "--redox <redox-rpi clone> is needed"
redox="$(cd "$redox" && pwd)"
[ -x "$redox/scripts/build-image.sh" ] && [ -x "$redox/scripts/make-sdcard.sh" ] ||
	die "$redox is not a redox-rpi clone"
grep -q -- '--card-root' "$redox/scripts/make-sdcard.sh" || die "$redox has no make-sdcard.sh --card-root (too old?)"
grep -q -- '--no-test-experiments' "$redox/scripts/build-image.sh" || die "$redox has no build-image.sh --no-test-experiments (too old?)"
[ -d "$redox/patches/experiments/quiet-boot" ] || die "$redox has no experiment quiet-boot (too old?)"
[ "$speed" = yes ] || { [ -z "$display" ] && [ "$silent" = no ]; } || die "--display and --silent need --speed"
[ "$speed" = no ] || [ "$minimal" = no ] || die "--speed has the minimal Redox already, leave out --minimal"
prune=no
if [ "$speed" = yes ] || [ "$minimal" = yes ]; then
	prune=yes
	[ -x "$redox/scripts/console-image.sh" ] && grep -q -- '--minimal' "$redox/scripts/console-image.sh" ||
		die "$redox has no console-image.sh --minimal"
fi
EXPERIMENTS=(quiet-boot)
SIZES=()
if [ "$minimal" = yes ]; then
	[ -d "$redox/patches/experiments/no-growfs" ] || die "$redox has no experiment no-growfs (redox-rpi#1262, too old?)"
	EXPERIMENTS+=(no-growfs)
	SIZES=(--root-free 128 --data-size 64)
fi
OPTIONAL=(boot-no-errors rof-test-autologin)
if [ "$speed" = yes ]; then
	display="${display:-rpi-fb}"
	case "$display" in rpi-fb | vc4d | none) ;; *) die "--display $display: rpi-fb, vc4d or none" ;; esac
	[ -d "$redox/patches/experiments/rpi-fb" ] || die "$redox has no experiment rpi-fb"
	[ -f "$HERE/redox-rpi/speed-units.txt" ] || die "redox-rpi/speed-units.txt missing"
	[ "$silent" = no ] || grep -q 'SILENT' "$redox"/patches/experiments/quiet-boot/kernel/*.patch ||
		die "$redox has no SILENT in experiment quiet-boot (redox-rpi#1065)"
	[ -d "$redox/patches/experiments/boot-time" ] || die "$redox has no experiment boot-time"
	EXPERIMENTS+=(rpi-fb boot-time)
	OPTIONAL=(boot-no-errors)
fi
for e in "${OPTIONAL[@]}"; do
	[ -d "$redox/patches/experiments/$e" ] && EXPERIMENTS+=("$e")
done
REDOX_FLAGS=("--$flavor" --no-test-experiments)
for e in "${EXPERIMENTS[@]}"; do REDOX_FLAGS+=(--experiment "$e"); done
needs=(mcopy mdel mtype sfdisk fdtoverlay fdtget fdtput sha256sum)
[ "$prune" = no ] || needs+=(partx fusermount)
for need in "${needs[@]}"; do
	command -v "$need" >/dev/null || die "$need missing"
done

clean() { git -C "$1" diff --quiet HEAD -- || die "$1 has uncommitted changes"; }
clean "$HERE"
clean "$redox"
fw_commit=$(git -C "$HERE" rev-parse --short=7 HEAD)
rx_commit=$(git -C "$redox" rev-parse --short=8 HEAD)
[ -n "$version" ] || version="$(date -u +%Y%m%d)-$fw_commit-$rx_commit"
[[ "$version" =~ ^(v[0-9]+\.[0-9]+|[0-9]{8})[A-Za-z0-9.+_-]*$ ]] ||
	die "version $version must start with v<major>.<minor> or YYYYMMDD"
name="$family-$version"
mkdir -p "$out"
out="$(cd "$out" && pwd)"
work="$out/work"
rm -rf "$work"
mkdir -p "$work/fat/overlays"
echo "== $name: firmware $fw_commit, Redox $rx_commit ($flavor)"

# 1. Firmware
echo "== firmware: host tests and release build"
(cd "$HERE/bootcode" &&
	bash tests/fdt-test.sh >/dev/null &&
	bash tests/config-test.sh >/dev/null &&
	bash tests/fat-test.sh >/dev/null) || die "a firmware host test fails"
make -s -C "$HERE/bootcode" clean >/dev/null 2>&1 || true
build_id="$version"
[[ "$version" = *"$fw_commit"* ]] || build_id="$version-$fw_commit"
make -s -C "$HERE/bootcode" BOOT=1 HDMI=1 BUILD_ID="$build_id" >"$work/fw-build.log" 2>&1 ||
	{ tail -20 "$work/fw-build.log" >&2; die "firmware build failed"; }
! grep -qi warning "$work/fw-build.log" || { grep -i warning "$work/fw-build.log" >&2; die "the release build has warnings"; }
bootcode="$HERE/bootcode/build/bootcode.bin"
# grep reads to the end (no -m1): with pipefail, an early exit could kill strings with SIGPIPE
banner=$(strings "$bootcode" | grep "redox-rpi bootcode" | sed -n 1p)
[ -n "$banner" ] || die "no banner in $bootcode"
[[ "$banner" = *"release, boots from the SD card, boot screen on HDMI"* ]] ||
	die "not the HDMI release build: $banner"

# 2. Redox
echo "== Redox: build-image.sh ${REDOX_FLAGS[*]}"
"$redox/scripts/build-image.sh" "${REDOX_FLAGS[@]}" >"$work/redox-build.log" 2>&1 ||
	{ tail -20 "$work/redox-build.log" >&2; die "Redox build failed (log $work/redox-build.log)"; }
rx_build=$(grep -o 'build v[^,]*' "$work/redox-build.log" | tail -1 | cut -d' ' -f2)
rx_manifest="$redox/build/manifests/$flavor-$rx_build.toml"
[ -n "$rx_build" ] && [ -f "$rx_manifest" ] || die "no build manifest for build ${rx_build:-?} in $redox/build/manifests"
for e in "${EXPERIMENTS[@]}"; do
	grep -q "\"$e\"" "$rx_manifest" || die "the Redox build has no $e"
done

# 3. The card: make-sdcard.sh's direct card with the root on it, our firmware on its FAT
echo "== card: make-sdcard.sh --direct --card-root ($rx_build)"
img="$out/$name.img"
rm -f "$img" "$img.xz" "$img.manifest.toml"
"$redox/scripts/make-sdcard.sh" --direct "$redox/upstream/redox/build/aarch64/$flavor/harddrive.img" \
	--card-root "${SIZES[@]}" --out "$img" >"$work/sdcard.log" 2>&1 ||
	{ tail -20 "$work/sdcard.log" >&2; die "make-sdcard.sh failed (log $work/sdcard.log)"; }
rm -f "$img.xz" "$img.manifest.toml" # made again by publish-sdcard.sh
p1=$(sfdisk -d "$img" | sed -n 's/.*1 : start= *\([0-9]*\),.*/\1/p')
[ -n "$p1" ] || die "no partition 1 on $img"
fat="$img@@$((p1 * 512))"
root_words=$(mtype -i "$fat" ::/cmdline.txt | tr -d '\r\n')
[[ "$root_words" = REDOXFS_UUID=* ]] || die "cmdline.txt of the card has no REDOXFS_UUID: $root_words"
prune_info=""
if [ "$prune" = yes ]; then
	# The minimal root and the stripped initfs (--minimal, --speed)
	echo "== minimal: console-image.sh --minimal, minimal root on partition 2"
	"$redox/scripts/console-image.sh" --minimal --image "$redox/upstream/redox/build/aarch64/$flavor/harddrive.img" \
		--out "$work/console" --size 48 >"$work/console.log" 2>&1 ||
		{ tail -20 "$work/console.log" >&2; die "console-image.sh --minimal failed (log $work/console.log)"; }
	initfs_len=$(sed -n 's/^initfs \([0-9]*\)$/\1/p' "$work/console/manifest.txt")
	[ -n "$initfs_len" ] || die "no initfs size in $work/console/manifest.txt"
	head -c "$initfs_len" "$work/console/initramfs" >"$work/initfs"
	head -c 8 "$work/initfs" | grep -q RedoxFtw || die "the stripped initfs does not start with RedoxFtw"
	if [ "$minimal" = yes ] && grep -qa growfs "$work/initfs"; then die "growfs is still in the initfs"; fi
	read -r s2 n2 < <(partx -g -o START,SECTORS -n 2 "$img")
	dd if="$img" of="$work/root.fs" bs=512 skip="$s2" count="$n2" status=none
	mnt="$work/mnt"
	mkdir "$mnt"
	"$redox/upstream/redox/build/fstools/bin/redoxfs" "$work/root.fs" "$mnt" >"$work/redoxfs.log" 2>&1 &
	for _ in $(seq 1 50); do mountpoint -q "$mnt" && break; sleep 0.1; done
	mountpoint -q "$mnt" || { cat "$work/redoxfs.log" >&2; die "cannot mount the root of $img"; }
	units=""
	[ "$speed" = no ] || units=$(sed 's/#.*//' "$HERE/redox-rpi/speed-units.txt" | xargs)
	[ "$display" != none ] || units="$units 15_vc4d.service"
	strip="$redox/upstream/redox/prefix/aarch64-unknown-redox/clang-install/bin/llvm-strip"
	before=$(du -sk "$mnt" | cut -f1)
	(
		cd "$mnt"
		shopt -s nullglob
		while read -r pattern; do
			pattern="${pattern%%#*}"
			pattern="${pattern%"${pattern##*[![:space:]]}"}"
			[ -n "$pattern" ] || continue
			# shellcheck disable=SC2086
			rm -rf -- $pattern
		done < <(cat "$redox/config/console-prune.txt" "$redox/config/console-prune-minimal.txt")
		for u in $units; do rm -f "usr/lib/init.d/$u"; done
		# The data partition mounts in the background (redox-rpi#1126):
		# 60_data is a oneshot, so init waits for the mount, which takes
		# seconds on a card grown to its end, while the screen login is
		# still to come. Nothing before the login reads /scheme/data on
		# this card (no timesync). Not sed -i: it fails on the FUSE mount.
		data=usr/lib/init.d/60_data.service
		if [ "$speed" = yes ] && [ -f "$data" ]; then
			grep -q '^type = "oneshot"$' "$data" || { echo "$data: no oneshot type to change" >&2; exit 1; }
			unit=$(sed 's/^type = "oneshot"$/type = "oneshot_async"/' "$data")
			printf '%s\n' "$unit" >"$data"
		fi
		find . -type f -size +4k -exec sh -c 'head -c 4 "$1" | grep -q "ELF"' sh {} \; \
			-exec "$strip" --strip-unneeded {} \;
	) || { fusermount -u "$mnt"; die "pruning the root failed"; }
	after=$(du -sk "$mnt" | cut -f1)
	left=$(ls "$mnt/usr/lib/init.d" | xargs)
	fusermount -u "$mnt"
	wait
	dd if="$work/root.fs" of="$img" bs=512 seek="$s2" conv=notrunc status=none
	mcopy -o -i "$fat" "$work/initfs" ::/initramfs
	echo "root $before KiB -> $after KiB, initfs $((initfs_len >> 10)) KiB; services: $left"
	prune_info="minimal root=${before}KiB->${after}KiB services: $left"
	[ "$minimal" = no ] || prune_info="$prune_info
fixed size: the partitions do not grow, the rest of a larger card stays unused"
	[ "$speed" = no ] ||
		prune_info="speed display=$display silent=$silent root=${before}KiB->${after}KiB removed: $units; 60_data oneshot_async"
fi
mtype -i "$fat" ::/kernel8.img >"$work/fat/kernel8.img"
mtype -i "$fat" ::/initramfs >"$work/fat/initramfs"
for f in start.elf start_cd.elf start_x.elf start_db.elf fixup.dat fixup_cd.dat fixup_x.dat fixup_db.dat \
	armstub8.bin armstub8-redox.bin; do
	mdel -i "$fat" "::/$f" 2>/dev/null || true
done

# shellcheck source=/dev/null
. "$redox/scripts/rpi-firmware.sh"
fetch_firmware "$redox" >/dev/null
fwc="$firmware_cache"
for f in bcm2710-rpi-3-b-plus.dtb bcm2710-rpi-3-b.dtb bcm2710-rpi-zero-2-w.dtb LICENCE.broadcom \
	overlays/disable-bt.dtbo overlays/mmc.dtbo; do
	cp "$fwc/$f" "$work/fat/$f"
done
# direct boot (no U-Boot): initrd and bootargs placeholders on both boards
DIRECT=1 "$HERE/redox-rpi/make-dtb.sh" "$work/fat" "$work/fat/redox-3bp.dtb" 3bp >/dev/null
"$HERE/redox-rpi/make-dtb.sh" "$work/fat" "$work/fat/redox-zero2w.dtb" zero2w >/dev/null
cp "$bootcode" "$work/fat/bootcode.bin"
cat >"$work/fat/config.txt" <<EOF
# Open firmware release card ($name): Pi 3B+ and Pi Zero 2 W.
# Made by rpi-open-firmware redox-rpi/build-rof-card.sh.

# rpi-boot-stub with the Redox kernel, and the initfs; the root file
# system is partition 2 (REDOXFS_UUID in cmdline.txt).
arm_64bit=1
kernel=kernel8.img
initramfs initramfs followkernel

# Serial console on GPIO14/15 (pins 8/10) through the PL011 UART.
enable_uart=1
dtoverlay=disable-bt

# SD card on the Arasan controller.
dtoverlay=mmc

gpu_mem=16

# Boot screen title of the open firmware.
boot_title=Redox, open firmware $version
EOF
extra=""
[ "$silent" = no ] || extra="SILENT=1 "
[ "$speed" = no ] || extra="${extra}DISPLAY_DRIVER=$([ "$display" = none ] && echo vc4d || echo "$display") "
printf 'quiet %sRPI_FB=1280x720 %s\n' "$extra" "$root_words" >"$work/fat/cmdline.txt"

{
	echo "# $name"
	echo "made $(date -u +%Y-%m-%dT%H:%M:%SZ) by redox-rpi/build-rof-card.sh"
	echo "firmware rpi-open-firmware $fw_commit ($(git -C "$HERE" log -1 --format=%s | cut -c1-72))"
	echo "firmware_banner $banner"
	echo "redox redox-rpi $rx_commit ($(git -C "$redox" log -1 --format=%s | cut -c1-72))"
	echo "redox_build $rx_build"
	echo "redox_flags build-image.sh ${REDOX_FLAGS[*]}; make-sdcard.sh --direct --card-root${SIZES[*]:+ ${SIZES[*]}}"
	echo "broadcom_files $(basename "$fwc") (devicetrees and overlays only)"
	echo "root partition 2, $root_words"
	[ -z "$prune_info" ] || echo "$prune_info"
	(cd "$work/fat" && sha256sum bootcode.bin config.txt cmdline.txt kernel8.img initramfs \
		redox-3bp.dtb redox-zero2w.dtb | sed 's/^/sha256 /')
} >"$work/fat/rof-card.txt"

mcopy -o -i "$fat" "$work/fat/overlays/"* ::/overlays/
for f in bootcode.bin config.txt cmdline.txt rof-card.txt redox-3bp.dtb redox-zero2w.dtb \
	bcm2710-rpi-3-b-plus.dtb bcm2710-rpi-3-b.dtb bcm2710-rpi-zero-2-w.dtb LICENCE.broadcom; do
	mcopy -o -i "$fat" "$work/fat/$f" ::/
done
for f in bootcode.bin config.txt cmdline.txt kernel8.img initramfs rof-card.txt; do
	mtype -i "$fat" "::/$f" | cmp -s - "$work/fat/$f" || die "$f on the card differs"
done
! mdir -b -i "$fat" ::/ | grep -q -i -E '/(start|fixup)[a-z_]*\.(elf|dat)$' || die "Broadcom start/fixup files left on the card"
cp "$work/fat/rof-card.txt" "$out/$name.rof-card.txt"
echo "== $img"
cat "$work/fat/rof-card.txt"

# 5. Publish
if [ "$publish" = yes ]; then
	echo "== publish"
	args=(--family "$family" --version "$version" --owner open-firmware --commit "$fw_commit" --latest
		--manifest "$rx_manifest")
	"$redox/scripts/publish-sdcard.sh" "$img" "${args[@]}"
fi

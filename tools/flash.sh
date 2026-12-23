#!/bin/sh
# Copy a firmware file (.upga) onto the USB disk of the P200 bootloader. Linux, needs mtools.
#
#   sudo tools/flash.sh FILE            # wait for the disk, then copy FILE
#   sudo tools/flash.sh --check FILE    # only look for the disk, write nothing
#   --force                             # accept a disk whose contents look unusual
#
# Unplug everything, start this script, then plug in USB. Do not mount the disk first.
set -eu

PRISTINE=44db470e9459a3b0b2af4e2d6456270ecf43ef1f2380a06897c29e29dc0cad83
SRC=""
DRY=""
FORCE=""
WAIT=600

die() { echo "error: $*" >&2; exit 1; }

while [ $# -gt 0 ]; do
	case "$1" in
	--check) DRY=1 ;;
	--force) FORCE=1 ;;
	-h|--help) sed -n '2,8p' "$0"; exit 0 ;;
	-*) die "unknown option: $1" ;;
	*) SRC="$1" ;;
	esac
	shift
done

[ -n "$SRC" ] || die "which file? see --help"
[ -f "$SRC" ] || die "missing source: $SRC"
[ "$(head -c 8 "$SRC")" = "SWVVP200" ] || die "$SRC is not a P200 container"
[ "$(id -u)" = 0 ] || die "run as root (sudo)"
if ! command -v mcopy >/dev/null 2>&1; then
	for d in /nix/store/*-mtools-*/bin; do
		if [ -x "$d/mcopy" ]; then PATH="$d:$PATH"; break; fi
	done
fi
command -v mcopy >/dev/null 2>&1 || die "mtools not found"
export PATH MTOOLS_SKIP_CHECK=1

# Match the USB ID as well as the vendor string, so no other disk can be picked.
find_dev() {
	for b in /sys/block/sd*; do
		[ -e "$b" ] || continue
		case "$(cat "$b/device/vendor" 2>/dev/null)" in STM*) ;; *) continue ;; esac
		usb=$(readlink -f "$b/device/../../../..")
		if [ "$(cat "$usb/idVendor" 2>/dev/null):$(cat "$usb/idProduct" 2>/dev/null)" = "0483:572a" ]; then
			echo "/dev/${b##*/}"
			return 0
		fi
	done
	return 1
}

# If our firmware is running, ask it to restart into the bootloader.
ask_bootloader() {
	for t in /sys/class/tty/ttyACM*; do
		usb=$(readlink -f "$t/device/..") || continue
		[ "$(cat "$usb/idVendor" 2>/dev/null):$(cat "$usb/idProduct" 2>/dev/null)" = "1209:0001" ] || continue
		dev="/dev/${t##*/}"
		echo "restarting $dev into the bootloader"
		# shellcheck disable=SC2016
		timeout 3 sh -c 'stty -F "$1" raw -echo && printf "bootloader\n" >"$1"' sh "$dev" || true
		return 0
	done
}

echo "waiting for the bootloader disk; official firmware: remove all power, then plug in USB, repeat if needed"
n=0
while ! DEV=$(find_dev); do
	[ "$n" -lt "$WAIT" ] || die "no 0483:572a disk appeared"
	ask_bootloader
	sleep 3
	n=$((n + 3))
done
# sysfs sizes are always in 512-byte units
echo "found $DEV ($(($(cat "/sys/block/${DEV##*/}/size") / 2)) KiB)"

if grep -q "^$DEV " /proc/mounts; then
	die "$DEV is mounted; unmount it and replug before flashing"
fi
now=$(dd if="$DEV" bs=1024 count=20 iflag=direct status=none | sha256sum | cut -d' ' -f1)
if [ "$now" != "$PRISTINE" ] && [ -z "$FORCE" ]; then
	die "the disk is not in its known initial state. Unplug, replug and retry, or use --force. Nothing written."
fi
[ -z "$DRY" ] || { echo "dry run: nothing written"; exit 0; }

mcopy -i "$DEV" "$SRC" "::app.upg"
sync
mdir -i "$DEV" ::
echo "written; keeping the connection for 30 s"
sleep 30
echo "done: unplug USB, then switch on"
echo "if the screen stays black, flash again"

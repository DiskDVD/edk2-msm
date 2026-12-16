#!/sbin/sh
# Run from Android recovery shell (root). Writes the raw 32 KiB UEFI RAM log.
# The region is reserved by the ZB633KL UEFI memory map at 0x9CCF7000.
set -eu
OUT="${1:-/sdcard/uefi-ramlog.bin}"
BASE=0x9CCF7000
SIZE=32768
if [ ! -r /dev/mem ]; then
  echo "ERROR: /dev/mem is unavailable or unreadable in this recovery kernel." >&2
  echo "Use a recovery kernel that permits reading this reserved physical range." >&2
  exit 1
fi
mkdir -p "$(dirname "$OUT")"
# 0x9CCF7000 is 4 KiB aligned; block reads avoid slow byte-at-a-time dd.
dd if=/dev/mem of="$OUT" bs=4096 skip=$((BASE / 4096)) count=$((SIZE / 4096)) 2>/dev/null
if [ "$(wc -c < "$OUT" | tr -d ' ')" != "$SIZE" ]; then
  echo "ERROR: short read; expected $SIZE bytes." >&2
  exit 1
fi
echo "Raw UEFI RAM log saved to: $OUT"
echo "Copy this file to a PC and decode it with tools/decode-uefi-ramlog.py"

#!/usr/bin/env bash
# Compile and upload the Quad Rotary firmware to the QT Py M0.
#
# Uses `pio run -t upload` (bossac/sam-ba), which writes AND checksum-verifies
# the flash. The upload_port is pinned in platformio.ini so auto-detect can't
# grab a Bluetooth device. If the board's auto-reset into the bootloader is
# flaky, double-tap RESET first, then run this.
#
# Usage:
#   ./flash.sh        compile + upload (+ verify)
#   ./flash.sh -c     compile only (no upload)

set -euo pipefail
cd "$(dirname "$0")"

if command -v pio >/dev/null 2>&1; then
  PIO="$(command -v pio)"
elif [ -x "$HOME/.platformio/penv/bin/pio" ]; then
  PIO="$HOME/.platformio/penv/bin/pio"
else
  echo "error: PlatformIO CLI not found" >&2; exit 1
fi

UPLOAD=1
while getopts "c" opt; do
  case "$opt" in
    c) UPLOAD=0 ;;
    *) echo "usage: $0 [-c]" >&2; exit 2 ;;
  esac
done

if [ "$UPLOAD" -eq 0 ]; then
  echo ">> Compiling (no upload)..."
  "$PIO" run
  exit 0
fi

echo ">> Compiling and uploading (with verify)..."
# Retry once: the first attempt often triggers the bootloader, the retry lands.
if "$PIO" run -t upload || "$PIO" run -t upload; then
  echo ">> Upload verified."
else
  echo ""
  echo "!! Upload failed. Double-tap RESET (wait for the QTPY_BOOT drive),"
  echo "   then run ./flash.sh again."
  exit 1
fi

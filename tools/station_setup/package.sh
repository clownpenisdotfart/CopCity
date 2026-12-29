#!/bin/bash
# Builds env:node and packs it with the setup scripts:
#   tools/station_setup/package.sh OUTPUT.zip
set -e
out="$(realpath -m "$1")"
root="$(cd "$(dirname "$0")/../.." && pwd)"
if [ -e "$root/include/node_config.h" ]; then
  echo "include/node_config.h would be built into the firmware. Move it away first." >&2
  exit 1
fi
pio run -d "$root" -e node
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
dir="$tmp/drone-station"
mkdir "$dir"
cp "$root"/.pio/build/node/{bootloader,partitions,firmware}.bin "$dir"
cp ~/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin "$dir"
cp "$root"/tools/station_setup/{setup.sh,station_setup.py} "$dir"
rm -f "$out"
(cd "$tmp" && python3 -m zipfile -c "$out" drone-station)

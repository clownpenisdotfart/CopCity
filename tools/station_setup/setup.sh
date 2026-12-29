#!/bin/bash
# Flashes, sets up and tests drone-log stations (ESP32-S3-DevKitC-1).
#   bash setup.sh
set -e
cd "$(dirname "$0")"
VENV="$HOME/.drone-log-setup"

if ! python3 -c 'import venv, ensurepip' >/dev/null 2>&1; then
  echo "This needs Python 3, which isn't on this computer yet."
  if [ "$(uname)" = Darwin ]; then
    xcode-select --install >/dev/null 2>&1 || true
    echo "A Mac window should have opened offering to install the command line tools."
    echo "Click Install, wait for it to finish, then run this again."
  fi
  exit 1
fi
if ! "$VENV/bin/python" -c 'import esptool, serial' >/dev/null 2>&1; then
  echo "Getting the flashing tool (first time only)..."
  python3 -m venv "$VENV"
  "$VENV/bin/python" -m pip install -q --disable-pip-version-check esptool pyserial
fi
exec "$VENV/bin/python" station_setup.py "$@"

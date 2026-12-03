#!/bin/sh
# One command to the player over USB serial, for bars and scripts:
#   podcmd.sh now | toggle | next | prev | vol <steps>
# Prints the player's reply; prints nothing and exits 1 when it is not there.
cd "$(dirname "$0")/.." || exit 1
exec /opt/homebrew/bin/uv run --quiet --with pyserial python3 tools/podctl.py "$@" 2>/dev/null

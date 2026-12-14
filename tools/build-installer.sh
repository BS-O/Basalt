#!/usr/bin/env bash
# Build the installer ISO (M5.2).
#
# Runs a second, independent make with INSTALLER=1 so the live build tree is
# never disturbed. Output: build/installer/basalt-install.iso
set -euo pipefail
cd "$(dirname "$0")/.."

echo "== building installer variant =="
make INSTALLER=1 iso

ISO=build/installer/basalt-install.iso
if [ -f "$ISO" ]; then
    echo "== installer ISO: $ISO ($(stat -c %s "$ISO") bytes) =="
else
    echo "ERROR: $ISO was not produced" >&2
    exit 1
fi

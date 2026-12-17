#!/usr/bin/env bash
# Verify the M5 fixes: no duplicate make rule warning, marketplace regenerates fine.
set -uo pipefail
cd "$(dirname "$0")/.."

rm -f build/marketplace.c build/marketplace.json

echo "=== build (warnings/errors only) ==="
make 2>&1 | grep -iE 'warning|error' | head -20
echo "=== end (no lines above = clean) ==="

echo "=== marketplace.json ==="
make iso >/dev/null 2>&1
cat build/marketplace.json || echo "(missing)"

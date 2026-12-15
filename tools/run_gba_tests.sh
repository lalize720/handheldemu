#!/usr/bin/env bash
# Runs jsmolka's open-source GBA test ROMs through the headless runner.
# They report on screen, so the last frame is compared with the
# "All tests passed" screen. Test ROMs are not bundled; clone them first:
#   git clone https://github.com/jsmolka/gba-tests /tmp/gba-tests
#   tools/run_gba_tests.sh /tmp/gba-tests
set -euo pipefail
ROMS=${1:?path to gba-tests}
BIN=${BIN:-build/emu_headless}
PASS_MD5=e5a7feb6daccdd4f2b5e7e7a114aff8b
tmp=$(mktemp -d)
fail=0
for t in arm/arm thumb/thumb memory/memory nes/nes bios/bios save/none save/sram save/flash64 save/flash128 unsafe/unsafe; do
    "$BIN" "$ROMS/$t.gba" 120 "$tmp/out.ppm" >/dev/null 2>&1 || true
    if [ "$(md5sum < "$tmp/out.ppm" | cut -d' ' -f1)" = "$PASS_MD5" ]; then
        echo "PASS  $t"
    else
        echo "FAIL  $t (screenshot: $tmp/$(basename $t).ppm)"; cp "$tmp/out.ppm" "$tmp/$(basename $t).ppm"; fail=1
    fi
done
exit $fail

#!/usr/bin/env bash
# Runs the open-source Blargg test ROMs through the headless runner.
# Test ROMs are not bundled; clone them first, for example:
#   git clone https://github.com/retrio/gb-test-roms /tmp/gb-test-roms
#   tools/run_gb_tests.sh /tmp/gb-test-roms
set -euo pipefail
ROMS=${1:?path to gb-test-roms}
BIN=${BIN:-build/emu_headless}
fail=0
check() {
    local rom=$1 frames=$2
    if "$BIN" "$rom" "$frames" 2>/dev/null | grep -q "Passed"; then
        echo "PASS  ${rom#$ROMS/}"
    else
        echo "FAIL  ${rom#$ROMS/}"; fail=1
    fi
}
for r in "$ROMS"/cpu_instrs/individual/*.gb; do check "$r" 3000; done
check "$ROMS/instr_timing/instr_timing.gb" 600
check "$ROMS/mem_timing/mem_timing.gb" 600
exit $fail

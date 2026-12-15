#!/usr/bin/env bash
# Runs Blargg's dmg_sound and cgb_sound single ROMs (from github.com/retrio/gb-test-roms)
# and reads each result from cartridge RAM. Usage: tools/run_sound_tests.sh <gb-test-roms dir>
set -u
dir=${1:?usage: $0 <gb-test-roms dir>}
bin=$(dirname "$0")/../build/emu_headless
tmp=$(mktemp -d)
pass=0; total=0
for suite in dmg_sound cgb_sound; do
  for rom in "$dir/$suite/rom_singles/"*.gb; do
    # Some of these ROMs declare cartridge RAM without a battery; mark it battery-backed
    # so the headless runner can read the result from it.
    cp "$rom" "$tmp/t.gb"
    printf '\x03' | dd of="$tmp/t.gb" bs=1 seek=$((0x147)) conv=notrunc status=none
    out=$(timeout 120 "$bin" "$tmp/t.gb" 3600 2>/dev/null)
    total=$((total + 1))
    if grep -q "cart-ram status 0" <<<"$out"; then
      pass=$((pass + 1)); echo "PASS $suite/$(basename "$rom")"
    else
      echo "FAIL $suite/$(basename "$rom"): $(grep -v '^[0-9A-F ]*$' <<<"$out" | tr '\n' ' ' | cut -c1-120)"
    fi
  done
done
rm -rf "$tmp"
echo "$pass/$total passed"

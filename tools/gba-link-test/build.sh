#!/usr/bin/env bash
# Builds linktest.gba (original test program) with stock clang + lld.
set -euo pipefail
cd "$(dirname "$0")"
OUT=${1:-linktest.gba}
FLAGS="--target=armv4t-none-eabi -mcpu=arm7tdmi -mfloat-abi=soft -nostdlib -O2"
clang $FLAGS -c crt0.s -o /tmp/gba_link_crt0.o
clang $FLAGS -ffreestanding -fno-builtin -mthumb -c linktest.c -o /tmp/gba_link.o
ld.lld -T gba.ld /tmp/gba_link_crt0.o /tmp/gba_link.o -o /tmp/gba_link.elf
llvm-objcopy -O binary /tmp/gba_link.elf "$OUT"
echo "built $OUT ($(stat -c%s "$OUT") bytes)"

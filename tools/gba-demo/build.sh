#!/usr/bin/env bash
# Builds demo.gba, an original test program, with stock clang + lld (no devkitARM needed).
set -euo pipefail
cd "$(dirname "$0")"
OUT=${1:-demo.gba}
FLAGS="--target=armv4t-none-eabi -mcpu=arm7tdmi -mfloat-abi=soft -nostdlib -O2"
clang $FLAGS -c crt0.s -o /tmp/gba_crt0.o
clang $FLAGS -ffreestanding -fno-builtin -mthumb -c demo.c -o /tmp/gba_demo.o
ld.lld -T gba.ld /tmp/gba_crt0.o /tmp/gba_demo.o -o /tmp/gba_demo.elf
llvm-objcopy -O binary /tmp/gba_demo.elf "$OUT"
echo "built $OUT ($(stat -c%s "$OUT") bytes)"

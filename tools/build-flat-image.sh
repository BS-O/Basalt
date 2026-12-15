#!/usr/bin/env bash
# Build the self-booting flat disk image (M5.3).
#
# Produces build/flat/basalt-boot.img:
#   LBA 0        our own 512-byte boot sector
#   LBA 1..      the kernel linked at 1 MiB as a flat binary
#
# This image boots without Limine, which is what the installer writes to a
# target disk so it can start on its own afterwards.
set -euo pipefail
cd "$(dirname "$0")/.."

OUT=build/flat
mkdir -p "$OUT"

CROSS_CXX=g++
CROSS_CC=gcc
LD=ld
OBJCOPY=objcopy

KCFLAGS="-ffreestanding -fno-builtin -fno-pic -fno-pie -fno-stack-protector \
 -fno-asynchronous-unwind-tables -fno-plt -mno-red-zone -mno-mmx -mno-sse \
 -mno-80387 -mgeneral-regs-only -mcmodel=small -march=x86-64 -mtune=generic \
 -Ithird_party/limine -Ithird_party/terminus -Iarch/x86 -Ikernel -Ilib/kstd \
 -Wall -Wextra -Wno-unused-parameter -O2 -g -MMD -MP -DBASALT_FLAT=1"

echo "== compiling kernel objects for the flat image =="
OBJS=""
for src in \
    boot/limine/requests.c \
    arch/x86/console/serial.c \
    arch/x86/console/fb.c \
    arch/x86/io/kbd.c \
    arch/x86/block/ata.c \
    kernel/console/console.cpp \
    kernel/lib/kprintf.cpp \
    lib/kstd/string.c \
    kernel/mm/pmm.c \
    arch/x86/cpu/execmap.c \
    arch/x86/cpu/idt.c \
    arch/x86/cpu/isr.S \
    kernel/panic/panic.c \
    kernel/plugins/plugins_bridge.cpp \
    kernel/plugins/plugins.c \
    kernel/shell/shell.c \
    kernel/shell/shell_cxx.cpp \
    kernel/tui/tui.c \
    kernel/tui/tui_cxx.cpp \
    kernel/installer/installer.c \
    kernel/installer/installer_cxx.cpp \
    kernel/kmain.cpp
do
    obj="$OUT/$(echo "$src" | tr '/' '_').o"
    case "$src" in
        *.cpp) $CROSS_CXX $KCFLAGS -std=gnu++17 -fno-exceptions -fno-rtti -fno-use-cxa-atexit -c "$src" -o "$obj" ;;
        *.c)   $CROSS_CC  $KCFLAGS -std=gnu11 -c "$src" -o "$obj" ;;
        *.S)   $CROSS_CC  $KCFLAGS -c "$src" -o "$obj" ;;
    esac
    OBJS="$OBJS $obj"
done

# The flat entry stub replaces entry64.S.
$CROSS_CC $KCFLAGS -c boot/x86/entry32_flat.S -o "$OUT/entry32_flat.o"
OBJS="$OBJS $OUT/entry32_flat.o"

# The generated marketplace table is needed by shell.c.
[ -f build/marketplace.c ] || BASALT_BUILD_DIR=build python3 tools/marketplace.py
$CROSS_CC $KCFLAGS -std=gnu11 -c build/marketplace.c -o "$OUT/marketplace.o"
OBJS="$OBJS $OUT/marketplace.o"

echo "== linking at 1 MiB =="
$LD -nostdlib -z noexecstack -T linker/flat-kernel.ld -o "$OUT/kernel-flat.elf" $OBJS

echo "== objcopy to a flat binary =="
$OBJCOPY -O binary "$OUT/kernel-flat.elf" "$OUT/kernel.bin"

KB=$(stat -c %s "$OUT/kernel.bin")
SECTORS=$(( (KB + 511) / 512 ))
echo "kernel.bin: $KB bytes -> $SECTORS sectors"

echo "== assembling the boot sector =="
DWORDS=$(( SECTORS * 128 ))
$CROSS_CC -m32 -DKERNEL_SECTORS=$SECTORS -DKERNEL_DWORDS=$DWORDS -c boot/x86/bootsector.S -o "$OUT/bootsector.o"

$OBJCOPY -O binary -j .bootsector "$OUT/bootsector.o" "$OUT/bootsector.bin"
BS=$(stat -c %s "$OUT/bootsector.bin")
if [ "$BS" -ne 512 ]; then
    echo "ERROR: boot sector is $BS bytes, must be exactly 512" >&2
    exit 1
fi

echo "== assembling the disk image =="
{
    cat "$OUT/bootsector.bin"
    cat "$OUT/kernel.bin"
    # pad to a whole number of sectors
    rem=$(( KB % 512 ))
    if [ "$rem" -ne 0 ]; then
        head -c $(( 512 - rem )) /dev/zero
    fi
} > "$OUT/basalt-boot.img"

IMG=$(stat -c %s "$OUT/basalt-boot.img")
echo "== bootable image: $OUT/basalt-boot.img ($IMG bytes) =="

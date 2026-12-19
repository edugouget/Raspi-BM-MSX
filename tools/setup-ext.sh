#!/bin/sh
# MSXPi - baixa o openMSX e o circle-stdlib em ext/, nas versoes usadas pelo
# projeto, aplica os patches de port/patches/ext e compila o circle-stdlib.
# Precisa do toolchain Arm GNU 13.3 (aarch64-none-elf) ja extraido em toolchain/
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
P="$ROOT/port/patches/ext"
STDLIB="$ROOT/ext/circle-stdlib"
CIRCLE="$STDLIB/libs/circle"
OPENMSX_REV=6f9fe72500e32e75287c96ccb96491ef2c251038
STDLIB_REV=4fbab627a86f2bfba1697c1b4d3f310c48be27aa # v21

for d in "$ROOT"/toolchain/*/bin; do PATH="$d:$PATH"; done
export PATH
command -v aarch64-none-elf-gcc >/dev/null || { echo "Falta o toolchain em toolchain/"; exit 1; }
for d in openmsx circle-stdlib; do
	[ ! -e "$ROOT/ext/$d" ] || { echo "ext/$d ja existe: apague ou mova antes"; exit 1; }
done

mkdir -p "$ROOT/ext"
git clone https://github.com/openmsx/openmsx.git "$ROOT/ext/openmsx"
git -C "$ROOT/ext/openmsx" checkout -q $OPENMSX_REV
git clone https://github.com/smuehlst/circle-stdlib.git "$STDLIB"
git -C "$STDLIB" checkout -q $STDLIB_REV
git -C "$STDLIB" submodule update --init --recursive

git -C "$CIRCLE" apply "$P/circle.patch"
git -C "$CIRCLE/addon/wlan/hostap" apply "$P/hostap.patch"

cd "$STDLIB"
./configure -r 3 -p aarch64-none-elf- --kernel-max-size 96 -o USE_USB_FIQ=0
make
cd "$CIRCLE/addon/wlan"
./makeall --nosample
make -C "$CIRCLE/boot" firmware
echo "Pronto. Agora: make && make sdcard"

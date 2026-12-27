#!/bin/sh
# MSXPi - prepara a pasta sdcard/ com tudo que vai no cartao SD (FAT32)
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT="$ROOT/sdcard"
FW="$ROOT/ext/circle-stdlib/libs/circle/boot"
mkdir -p "$OUT"
cp "$ROOT/${1:-kernel8.img}" "$OUT/kernel8.img"
cp "$ROOT/boot/config.txt" "$ROOT/boot/cmdline.txt" "$OUT/"
cp "$ROOT"/boot/variants/config-*.txt "$OUT/"
missing=""
for f in bootcode.bin start.elf fixup.dat LICENCE.broadcom; do
	if [ -f "$FW/$f" ]; then cp "$FW/$f" "$OUT/"; else missing="$missing $f"; fi
done
# arquivos do emulador (/msxpi): o MSXPi os le do proprio cartao SD
sh "$ROOT/tools/make-pendrive.sh" >/dev/null
mkdir -p "$OUT/msxpi" "$OUT/tic80"
cp -r "$ROOT/pendrive/msxpi/." "$OUT/msxpi/"
echo "Cartao SD pronto em: $OUT  (copie todo o conteudo para a raiz do cartao FAT32)"
if [ -n "$missing" ]; then
	echo "ATENCAO: faltam os arquivos de firmware do Raspberry Pi:$missing"
	echo "  Baixe-os com:  make -C ext/circle-stdlib/libs/circle/boot firmware"
	echo "  (ou copie de https://github.com/raspberrypi/firmware/tree/master/boot)"
	echo "  e rode 'make sdcard' de novo."
fi

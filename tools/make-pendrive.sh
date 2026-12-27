#!/bin/sh
# MSXPi - monta pendrive/msxpi: a pasta "msxpi" vai na raiz do cartao SD (padrao;
# make sdcard ja a inclui) ou, se o cartao nao tiver essa pasta, de um pendrive exFAT/FAT32
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT="$ROOT/pendrive/msxpi"
SHARE="$ROOT/ext/openmsx/share"
mkdir -p "$OUT/share" "$OUT/user" "$OUT/roms" "$OUT/disks" "$OUT/hd" "$OUT/tapes" "$ROOT/pendrive/tic80"
# dados do openMSX necessarios ao nucleo (sem skins/shaders/icones/scripts da GUI)
for d in machines extensions unicodemaps software scripts; do
	rm -rf "$OUT/share/$d"; cp -r "$SHARE/$d" "$OUT/share/$d"
done
# C-BIOS: BIOS livre do MSX (licenca BSD, ver share/README.cbios), como o openMSX instala.
# Faz o MSX ligar mesmo sem as ROMs originais.
CB="$ROOT/ext/openmsx/Contrib"
cp "$CB"/cbios/* "$OUT/share/machines/"
mkdir -p "$OUT/share/extensions/C-BIOS_Disk"
cp "$CB/cbios-extensions/C-BIOS_Disk.xml" "$OUT/share/extensions/C-BIOS_Disk/hardwareconfig.xml"
cp "$CB/README.cbios" "$OUT/share/README.cbios"
# systemroms: nao apaga as ROMs que o usuario ja colocou
mkdir -p "$OUT/share/systemroms"; cp -r "$SHARE/systemroms/." "$OUT/share/systemroms/"
# correcoes do MSXPi sobre os dados do openMSX (ex.: ROMs alternativas aceitas)
cp -r "$ROOT/port/share-overlay/." "$OUT/share/"
cp "$SHARE/softwaredb.xml" "$SHARE/softwaredb1.dtd" "$SHARE/settings.xml" "$OUT/share/"
# firmware do Wi-Fi do Pi 3B+ (BCM43455), lido de /msxpi/firmware quando a rede Wi-Fi liga
mkdir -p "$OUT/firmware"; cp "$ROOT"/boot/wifi-firmware/* "$OUT/firmware/"
[ -f "$OUT/msxpi.ini" ] || cp "$ROOT/boot/msxpi.ini" "$OUT/msxpi.ini"
cat > "$OUT/share/systemroms/LEIA-ME.txt" <<'TXT'
Coloque aqui as ROMs de sistema (BIOS, BASIC, SubROM, Disk ROM, Kanji,
MSX-MUSIC, Sunrise IDE, Nextor...). O nome do arquivo nao importa: o openMSX
reconhece cada ROM pelo SHA1 listado nos arquivos de share/machines e
share/extensions. Na primeira inicializacao o MSXPi le todas para indexar
(pode demorar alguns segundos).
TXT
echo "Pendrive pronto em: $OUT  (copie as pastas 'msxpi' e 'tic80' para a raiz do pendrive)"

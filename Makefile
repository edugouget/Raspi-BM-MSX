# ---------------------------------------------------------------------------
# MSXPi - emulador MSX (openMSX) bare-metal para Raspberry Pi 3B+ (AArch64)
#
#   make            -> build/libopenmsx.a + kernel8.img
#   make sdcard     -> copia os arquivos de boot para sdcard/
#   make pendrive   -> monta a arvore pendrive/msxpi (dados do openMSX)
#   make clean      -> apaga objetos do kernel (nao o nucleo openMSX)
#   make distclean  -> apaga tudo que foi gerado
# ---------------------------------------------------------------------------

ROOT          := $(abspath .)
CIRCLESTDLIB  := $(ROOT)/ext/circle-stdlib
TOOLCHAIN_BIN := $(firstword $(wildcard $(ROOT)/toolchain/*/bin))
export PATH   := $(TOOLCHAIN_BIN):$(PATH)

include $(CIRCLESTDLIB)/Config.mk

OMSX_SRC  := $(ROOT)/build/omsx-src
OMSX_DIRS := . cassette commands config console cpu debugger events fdc file ide \
             input laserdisc memory network security serial settings sound \
             thread utils video video/ld video/scalers video/v9990 resource

OBJS = src/main.o src/kernel.o src/platform.o src/config.o src/emulator.o src/menu.o src/overlay.o src/console.o src/sdcache.o \
       src/textscreen.o src/editor.o src/filemanager.o src/dskimage.o src/network.o \
       src/http.o src/dns.o src/portal.o src/acervo.o src/zipfile.o src/launcher.o src/ticport.o port/mbedtls/cacert.o \
       port/sdlshim/sdlshim.o port/minitcl/minitcl.o port/minizlib/minizlib.o

OMSX_LIB  := $(ROOT)/build/libopenmsx.a
LVGL_LIB  := $(CIRCLEHOME)/addon/lvgl/liblvgl.a
FATFS_LIB := $(CIRCLEHOME)/addon/fatfs/libfatfs.a
TIC_LIB   := $(ROOT)/build/libtic80.a
TLS_LIB   := $(ROOT)/build/libmbedtls.a
NET_LIB   := $(CIRCLEHOME)/lib/net/libnet.a

# Circle: regras de compilacao/link (gera kernel8.img para RASPPI=3, AARCH=64)
include $(CIRCLEHOME)/Rules.mk

STANDARD  := -std=c++23
INCLUDE   := -I $(ROOT)/port/include -I $(ROOT)/port/generated \
             $(CIRCLE_STDLIB_INCLUDES) $(INCLUDE) \
             -I $(ROOT)/port/mbedtls -I $(CIRCLESTDLIB)/libs/mbedtls/include \
             -I $(CIRCLEHOME)/addon/lvgl $(addprefix -I $(OMSX_SRC)/,$(OMSX_DIRS))
DEFINE    += -DMSXPI=1 -DNDEBUG -DMBEDTLS_CONFIG_FILE='<msxpi_tls_config.h>'
CPPFLAGS  += -fsigned-char -Wno-psabi -Wno-deprecated-declarations
WLAN_LIBS := $(CIRCLEHOME)/addon/wlan/hostap/wpa_supplicant/libwpa_supplicant.a $(CIRCLEHOME)/addon/wlan/libwlan.a
LIBS      := $(OMSX_LIB) $(TIC_LIB) $(LVGL_LIB) $(WLAN_LIBS) $(TLS_LIB) $(FATFS_LIB) $(CIRCLEHOME)/lib/sound/libsound.a $(CIRCLE_STDLIB_LIBS)

# o nucleo openMSX precisa existir antes de compilar emulator.cpp (cabecalhos)
src/emulator.o: | $(OMSX_LIB)
# so o ticport.cpp ve os cabecalhos do TIC-80 (tem config.h, zip.h... proprios)
src/ticport.o src/ticport.d: INCLUDE += -I $(ROOT)/ext/tic80/include -I $(ROOT)/ext/tic80/src -I $(ROOT)/build/tic80/gen
src/ticport.o src/ticport.d: DEFINE += -DBUILD_EDITORS -DBUILD_SURF -DTIC_RUNTIME_STATIC -DTIC80_FFT_UNSUPPORTED=1
src/ticport.o: | $(TIC_LIB)
$(TARGET).img: $(TIC_LIB) $(OMSX_LIB) $(LVGL_LIB) $(FATFS_LIB) $(TLS_LIB) $(NET_LIB)
port/mbedtls/cacert.o: port/mbedtls/cacert.pem

.PHONY: omsx tic80 lvgl fatfs tls net sdcard pendrive distclean
$(OMSX_LIB): omsx
omsx:
	@$(MAKE) --no-print-directory -f mk/openmsx.mk omsx-lib

# FatFs do Circle: o diskio.cpp tem os ganchos do MSXPi (LED SD e cache de setores)
$(FATFS_LIB): fatfs
fatfs:
	@$(MAKE) --no-print-directory -C $(CIRCLEHOME)/addon/fatfs

# TIC-80 (estudio e linguagens)
$(TIC_LIB): tic80
tic80:
	@$(MAKE) --no-print-directory -f mk/tic80.mk

# HTTPS (navegador do acervo)
$(TLS_LIB): tls
tls:
	@$(MAKE) --no-print-directory -f mk/mbedtls.mk

# rede do Circle (janela TCP maior em tcpconnection.cpp: downloads mais rapidos)
$(NET_LIB): net
net:
	@$(MAKE) --no-print-directory -C $(CIRCLEHOME)/lib/net

$(LVGL_LIB): lvgl
lvgl:
	@$(MAKE) --no-print-directory -C $(CIRCLEHOME)/addon/lvgl

sdcard: $(TARGET).img
	@sh tools/make-sdcard.sh $(TARGET).img

pendrive:
	@sh tools/make-pendrive.sh

distclean: clean
	@$(MAKE) --no-print-directory -f mk/openmsx.mk omsx-clean
	rm -rf build/tic80 build/libtic80.a
	rm -rf sdcard pendrive

-include $(DEPS)

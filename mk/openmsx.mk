# ---------------------------------------------------------------------------
# MSXPi - compila o nucleo do openMSX como biblioteca estatica (libopenmsx.a)
#
# 1. copia ext/openmsx/src para build/omsx-src
# 2. sobrepoe os arquivos de port/overlay/ (substituicoes para bare-metal)
# 3. compila os .cc selecionados com newlib + libstdc++ (sem headers do Circle)
# ---------------------------------------------------------------------------

ROOT        := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
include $(ROOT)/ext/circle-stdlib/Config.mk

OMSX_UPSTREAM := $(ROOT)/ext/openmsx/src
OMSX_SRC      := $(ROOT)/build/omsx-src
OMSX_OBJ      := $(ROOT)/build/omsx-obj
OVERLAY       := $(ROOT)/port/overlay
OMSX_LIB      := $(ROOT)/build/libopenmsx.a

TOOLCHAIN_BIN ?= $(firstword $(wildcard $(ROOT)/toolchain/*/bin))
export PATH := $(TOOLCHAIN_BIN):$(PATH)
CXX_TGT := $(TOOLPREFIX)g++
AR      := $(TOOLPREFIX)ar

# diretorios de cabecalhos do openMSX (equivalente ao build original)
OMSX_DIRS := . cassette commands config console cpu debugger events fdc file ide \
             input laserdisc memory network security serial settings sound \
             thread utils video video/ld video/scalers video/v9990 resource
OMSX_INC  := $(addprefix -I$(OMSX_SRC)/,$(OMSX_DIRS))

OMSX_CXXFLAGS := $(ARCH) -O2 -g0 -std=c++23 -fsigned-char \
	$(CFLAGS) $(DEFINE) \
	-D__circle__ -DMSXPI=1 -DNDEBUG -DRASPPI=3 \
	-I$(ROOT)/port/include -I$(ROOT)/port/generated $(OMSX_INC) \
	-isystem $(ROOT)/ext/circle-stdlib/include -isystem $(ROOT)/ext/circle-stdlib/libs/circle/addon \
	-Wno-psabi -Wno-deprecated-declarations \
	-ffunction-sections -fdata-sections

# --- selecao de fontes ------------------------------------------------------
# Excluidos: GUI ImGui, OpenGL, OSD/TTF, laserdisc (ogg/theora), rede (sockets),
# testes, e arquivos substituidos por versoes proprias em port/overlay.
OMSX_EXCLUDE_RE := ^(unittest|3rdparty|imgui|laserdisc|video/ld|video/scalers)/|^console/(ConsoleLine|OSDGUILayer|OSDImageBasedWidget|OSDRectangle|OSDText|TTFFont)\.cc|^network/(EmulatedEsp32|SMXWiFi|UnapiNet)\.cc|^video/GL|^video/(OffScreenSurface|VisibleSurface|PNG|Icon)\.cc|^Plotter|^main\.cc|^events/(Cli(Connection|Server)|Socket)\.cc|^serial/(MidiIn(Reader|Windows|CoreMIDI|ALSA)|MidiOut(Windows|CoreMIDI)|MidiSessionALSA|RS232(Net|Raw|Tester))\.cc|^MSXPiDevice\.cc|^utils/(OpenSSL|SerialPort)\.cc

OMSX_ALL_CC = $(shell cd $(OMSX_SRC) 2>/dev/null && find . -name '*.cc' | sed 's|^\./||' | grep -Ev '$(OMSX_EXCLUDE_RE)' | sort)
OMSX_CC     = $(addprefix $(OMSX_SRC)/,$(OMSX_ALL_CC))
OMSX_OBJS   = $(patsubst $(OMSX_SRC)/%.cc,$(OMSX_OBJ)/%.o,$(OMSX_CC))

.PHONY: omsx-prepare omsx-lib omsx-clean

# copia a arvore e aplica o overlay (rsync so atualiza o que mudou)
# staging: upstream + overlay + patches; depois sincroniza so o que mudou
# (sem copiar as datas: senao os arquivos com patch seriam recompilados toda vez)
OMSX_STAGE := $(ROOT)/build/omsx-stage
omsx-prepare:
	@mkdir -p $(OMSX_STAGE) $(OMSX_SRC)
	@rsync -a --delete $(OMSX_UPSTREAM)/ $(OMSX_STAGE)/
	@rsync -a $(OVERLAY)/ $(OMSX_STAGE)/
	@python3 -I $(ROOT)/port/patches/apply.py $(OMSX_STAGE)
	@rsync -a --no-times --checksum --delete $(OMSX_STAGE)/ $(OMSX_SRC)/

omsx-lib: omsx-prepare
	@$(MAKE) --no-print-directory -f $(ROOT)/mk/openmsx.mk $(OMSX_LIB)

$(OMSX_LIB): $(OMSX_OBJS)
	@echo "  AR    $(notdir $@) ($(words $^) objetos)"
	@rm -f $@
	@$(AR) rcs $@ $^

$(OMSX_OBJ)/%.o: $(OMSX_SRC)/%.cc
	@mkdir -p $(dir $@)
	@echo "  CXX   $*.cc"
	@$(CXX_TGT) $(OMSX_CXXFLAGS) -MMD -MP -c -o $@ $<

-include $(OMSX_OBJS:.o=.d)

omsx-clean:
	rm -rf $(OMSX_OBJ) $(OMSX_SRC) $(OMSX_LIB)

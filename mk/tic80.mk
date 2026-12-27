# MSXPi - TIC-80 (ext/tic80) como biblioteca: estudio completo (console, editores
# e SURF) e as linguagens. Tudo vira um unico objeto com os simbolos internos
# escondidos (port/tic80/exports.txt), para o zlib, o libpng, o Lua etc. do TIC-80
# nao se misturarem com os do openMSX e do circle-stdlib.
ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
include $(ROOT)/ext/circle-stdlib/Config.mk
export PATH := $(firstword $(wildcard $(ROOT)/toolchain/*/bin)):$(PATH)

T   := $(ROOT)/ext/tic80
V   := $(T)/vendor
OBJ := $(ROOT)/build/tic80
GEN := $(OBJ)/gen
LIB := $(ROOT)/build/libtic80.a
EXP := $(ROOT)/port/tic80/exports.txt

VER := 1 4 1
VHASH := b3dbd59

s = $(addprefix $(1)/,$(2))
CORE   := $(call s,src,fftdata.c vqtdata.c core/core.c core/draw.c core/io.c core/sound.c tic.c cart.c \
          tools.c zip.c tilesheet.c script.c ext/fft.c ext/vqt.c ext/vqt_kernel.c ext/kiss_fft.c \
          ext/kiss_fftr.c ext/png.c ext/gif.c)
STUDIO := $(call s,src/studio,screens/run.c screens/menu.c screens/mainmenu.c screens/start.c screens/surf.c \
          screens/console.c studio.c boot.c embed.c sound.c ui.c keyboard.c mouse.c rom.c config.c fs.c \
          menubar.c studiomenu.c editors/code.c editors/sprite.c editors/map.c editors/world.c \
          editors/sfx.c editors/music.c) src/ext/md5.c src/ext/json.c src/ext/history.c
API    := $(call s,src/api,luaapi.c lua.c moonscript.c fennel.c js.c scheme.c squirrel.c wren.c wasm.c \
          janet.c python.c parse_note.c)
SMALL  := vendor/blip-buf/blip_buf.c vendor/blip-buf/wave_writer.c vendor/argparse/argparse.c vendor/zip/src/zip.c \
          $(call s,vendor/giflib,dgif_lib.c egif_lib.c gif_err.c gif_font.c gif_hash.c gifalloc.c openbsd-reallocarray.c)
PNG    := $(patsubst %,vendor/libpng/%.c,png pngerror pngget pngmem pngpread pngread pngrio pngrtran pngrutil \
          pngset pngtrans pngwio pngwrite pngwtran pngwutil)
ZLIB   := $(patsubst %,vendor/zlib/%.c,adler32 compress crc32 deflate infback inffast inflate inftrees trees uncompr zutil)
LUA    := $(patsubst %,vendor/lua/%.c,lapi lcode lctype ldebug ldo ldump lfunc lgc llex lmem lobject lopcodes \
          lparser lstate lstring ltable ltm lundump lvm lzio lauxlib lbaselib lcorolib ldblib liolib lmathlib \
          loslib lstrlib ltablib lutf8lib loadlib linit lbitlib)
LPEG   := $(patsubst %,vendor/lpeg/%.c,lpcap lpcode lpprint lptree lpvm lpcset)
JS     := $(patsubst %,vendor/quickjs/%.c,quickjs libregexp libunicode dtoa)
WREN   := $(patsubst %,vendor/wren/src/%.c,optional/wren_opt_meta optional/wren_opt_random vm/wren_compiler \
          vm/wren_core vm/wren_debug vm/wren_primitive vm/wren_utils vm/wren_value vm/wren_vm)
WASM   := $(patsubst %,vendor/wasm3/source/m3_%.c,bind code compile core parse env exec function info module)
SQ     := $(patsubst %,vendor/squirrel/squirrel/sq%.cpp,api baselib class compiler debug funcstate lexer mem object state table vm) \
          $(patsubst %,vendor/squirrel/sqstdlib/sqstd%.cpp,aux blob io math rex stream string system)
JANET  := vendor/janet/build/c/janet.c
S7     := vendor/s7/s7.c
PYDIRS := bindings common compiler debugger interpreter modules objects public
PY     := $(filter-out %/vmath.c.disabled,$(patsubst $(T)/%,%,$(foreach d,$(PYDIRS),$(wildcard $(V)/pocketpy/src/$(d)/*.c))))

SRCS := $(CORE) $(STUDIO) $(API) $(SMALL) $(PNG) $(ZLIB) $(LUA) $(LPEG) $(JS) $(WREN) $(WASM) $(SQ) $(JANET) $(S7) $(PY)
OBJS := $(patsubst %,$(OBJ)/%.o,$(SRCS))

LANGS := LUA MOON FENNEL JS SCHEME SQUIRREL WREN WASM JANET PYTHON
INC := -I$(GEN) -I$(T)/include -I$(T)/src -I$(T)/src/studio \
       $(addprefix -I$(V)/,lua moonscript fennel lpeg quickjs s7 squirrel/include squirrel/squirrel wren/src/include \
       wren/src/optional wren/src/vm wasm3/source janet/src/include pocketpy/include blip-buf giflib libpng zlib \
       argparse jsmn zip/src) -I$(T)/build/janet
DEF := -DTIC_RUNTIME_STATIC -DBUILD_EDITORS -DBUILD_SURF -DBUILD_DEPRECATED -DTIC80_FFT_UNSUPPORTED=1 \
       -DPNG_ARM_NEON_OPT=0 -DLUA_COMPAT_5_2 -DNDEBUG $(patsubst %,-DTIC_BUILD_WITH_%=1,$(LANGS))
FLAGS = $(ARCH) -O2 -g0 -w -ffunction-sections -fdata-sections -fsigned-char -D__circle__ $(DEF)

# sem captura de audio, mas o estudio ainda zera as tabelas da FFT
$(OBJ)/src/fftdata.c.o:   FLAGS += -UTIC80_FFT_UNSUPPORTED
$(OBJ)/vendor/quickjs/%: DEF += -D_GNU_SOURCE -funsigned-char -D__STDC_NO_ATOMICS__=1 -D_POSIX_TIMERS=1 -D_POSIX_MONOTONIC_CLOCK=200112L
$(OBJ)/src/studio/fs.c.o:  INC += -I$(ROOT)/ext/circle-stdlib/include -I$(ROOT)/ext/circle-stdlib/libs/circle/include -I$(ROOT)/ext/circle-stdlib/libs/circle/addon
$(OBJ)/vendor/wasm3/%:   DEF += -Dd_m3LogOutput=0
$(OBJ)/src/api/wasm.c.o: DEF += -Dd_m3LogOutput=0
$(OBJ)/vendor/zip/%:      DEF += -Dlstat=stat
$(OBJ)/vendor/s7/%:      DEF += -DS7_BAREMETALPI
$(OBJ)/vendor/pocketpy/%: DEF += -DPK_ENABLE_OS=0 -DPK_ENABLE_THREADS=0
$(OBJ)/src/api/python.c.o: DEF += -DPK_ENABLE_OS=0 -DPK_ENABLE_THREADS=0

# exit/abort voltam ao menu e a saida padrao (serial, lenta) e ignorada: src/ticport.cpp
RENAME := $(foreach f,exit abort printf puts putchar system _exit _Exit,--redefine-sym $(f)=msxpi_tic_$(f))

$(LIB): $(OBJS) $(EXP) $(ROOT)/mk/tic80.mk
	@echo "  LD    libtic80.a"
	@$(TOOLPREFIX)ld -r -o $(OBJ)/tic80-all.o $(OBJS)
	@$(TOOLPREFIX)objcopy --keep-global-symbols=$(EXP) $(RENAME) $(OBJ)/tic80-all.o $(OBJ)/tic80.o
	@rm -f $@ $(OBJ)/tic80-all.o; $(TOOLPREFIX)ar cr $@ $(OBJ)/tic80.o

GENS := $(GEN)/version.h $(GEN)/runtime_versions.h $(GEN)/pnglibconf.h

$(OBJ)/%.c.o: $(T)/%.c $(GENS)
	@mkdir -p $(@D); echo "  CC    tic80/$*.c"
	@$(TOOLPREFIX)gcc $(CFLAGS) $(FLAGS) -std=gnu11 $(INC) -MMD -c -o $@ $<
$(OBJ)/%.cpp.o: $(T)/%.cpp $(GENS)
	@mkdir -p $(@D); echo "  CPP   tic80/$*.cpp"
	@$(TOOLPREFIX)g++ $(CFLAGS) $(FLAGS) -std=gnu++17 -fno-exceptions -fno-rtti $(INC) -MMD -c -o $@ $<

# o Janet gera o proprio codigo-fonte com um programa que roda no PC
$(V)/janet/build/c/janet.c:
	@$(MAKE) --no-print-directory -C $(V)/janet build/c/janet.c >/dev/null

$(GEN)/pnglibconf.h: $(V)/libpng/scripts/pnglibconf.h.prebuilt
	@mkdir -p $(GEN); cp $< $@
$(GEN)/version.h: $(T)/version.h.in
	@mkdir -p $(GEN); sed -e 's/@VERSION_MAJOR@/$(word 1,$(VER))/' -e 's/@VERSION_MINOR@/$(word 2,$(VER))/' \
	  -e 's/@VERSION_REVISION@/$(word 3,$(VER))/' -e 's/@VERSION_STATUS@//' -e 's/@VERSION_IS_RELEASE_C@/1/' \
	  -e 's/@VERSION_DIR@/v$(word 1,$(VER)).$(word 2,$(VER)).$(word 3,$(VER))/' -e 's/@VERSION_BUILD@//' \
	  -e 's/@VERSION_YEAR@/2026/' -e 's/@VERSION_HASH@/$(VHASH)/' $< > $@
$(GEN)/runtime_versions.h: $(ROOT)/tools/tic80-versions.py
	@mkdir -p $(GEN); python3 $< $(T) > $@

-include $(OBJS:.o=.d)

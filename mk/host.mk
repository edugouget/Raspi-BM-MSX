# MSXPi - build de teste no PC (Linux): mesmo nucleo + shims, plataforma falsa
ROOT     := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
OMSX_SRC := $(ROOT)/build/omsx-src
HOBJ     := $(ROOT)/build/host-obj
HINC     := $(ROOT)/build/host-include
OMSX_DIRS := . cassette commands config console cpu debugger events fdc file ide \
             input laserdisc memory network security serial settings sound \
             thread utils video video/ld video/scalers video/v9990 resource
# mesma selecao de fontes do alvo
OMSX_EXCLUDE_RE := $(shell sed -n 's/^OMSX_EXCLUDE_RE := //p' $(ROOT)/mk/openmsx.mk)
OMSX_ALL_CC = $(shell cd $(OMSX_SRC) && find . -name '*.cc' | sed 's|^\./||' | grep -Ev '$(OMSX_EXCLUDE_RE)' | sort)
SRCS := $(addprefix $(OMSX_SRC)/,$(OMSX_ALL_CC)) \
        $(ROOT)/port/sdlshim/sdlshim.cpp $(ROOT)/port/minitcl/minitcl.cpp \
        $(ROOT)/port/minizlib/minizlib.cpp $(ROOT)/tools/hosttest/hostmain.cpp
OBJS := $(patsubst $(ROOT)/%,$(HOBJ)/%.o,$(SRCS))
CXXFLAGS := -O1 -g0 -std=c++23 -fsigned-char -DMSXPI=1 -DNDEBUG -w \
            -I$(HINC) -I$(ROOT)/port/generated $(addprefix -I$(OMSX_SRC)/,$(OMSX_DIRS))

$(ROOT)/build/hosttest: $(OBJS)
	@echo "  LD    hosttest"
	@g++ -o $@ $^ -lpthread

$(HOBJ)/%.o: $(ROOT)/% | $(HINC)
	@mkdir -p $(dir $@)
	@g++ $(CXXFLAGS) -MMD -MP -c -o $@ $<

# cabecalhos do port, menos os substitutos de <mutex>/<condition_variable>/sys/un.h
$(HINC):
	@mkdir -p $@
	@cd $(ROOT)/port/include && for f in *; do case $$f in mutex|condition_variable|sys) ;; *) ln -sf $(ROOT)/port/include/$$f $@/$$f;; esac; done

-include $(OBJS:.o=.d)

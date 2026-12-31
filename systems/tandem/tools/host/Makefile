# The whole system on a PC: `make` builds
#   build/tdsh   the kernel and shell alone, in this terminal
#   build/sim    both screens, in a window (X11) or driven by a script (./sim.sh help)
#   build/tests  the checks (`make check`)
IDF ?= $(HOME)/esp/esp-idf
M := $(IDF)/components/mbedtls/mbedtls
R := ../..
CXX := g++
CC := gcc
J := $(HOME)/esp/esp-idf/components/json/cJSON
INC := -I$(R)/os/kernel -I$(R)/os/ui -I$(R)/os/apps -I$(R)/os/net -I$(R)/shared -I$(M)/include -I$(J) -I$(R)/third_party/libssh2/include -I$(R)/third_party/libssh2/src -I.
MTH := -DMBEDTLS_THREADING_C -DMBEDTLS_THREADING_PTHREAD   # several programs use it at once
CXXFLAGS := -std=c++17 -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-format-truncation -fno-exceptions $(INC) -MMD -DTANDEM_HOST $(MTH) $(SAN)
B := build$(if $(SAN),-san)
KSRC := $(wildcard $(R)/os/kernel/*.cpp $(R)/os/kernel/shell/*.cpp $(R)/os/kernel/cmds/*.cpp $(R)/os/net/*.cpp $(R)/os/python/*.cpp $(R)/os/ssh/*.cpp)
USRC := $(wildcard $(R)/os/ui/*.cpp $(R)/os/apps/*.cpp)
SSRC := $(wildcard $(R)/shared/*.cpp)
GSRC := $(wildcard $(R)/shared/groove/*.cpp)
PSRC := port_host.cpp net_host.cpp fake_net.cpp
# two files with one name would silently share an object
DUP := $(shell ls $(KSRC) $(USRC) $(SSRC) $(GSRC) *.cpp | xargs -n1 basename | sort | uniq -d)
$(if $(DUP),$(error two source files are both called $(DUP)))
obj = $(patsubst %.cpp,$(B)/obj/%.o,$(notdir $(1)))
VPATH := $(R)/os/ssh $(R)/os/python $(R)/os/kernel $(R)/os/kernel/shell $(R)/os/kernel/cmds $(R)/os/net $(R)/os/ui $(R)/os/apps $(R)/shared $(R)/shared/groove .
P := $(R)/third_party/micropython
PYSRC := $(wildcard $(P)/py/*.c $(P)/extmod/*.c $(P)/shared/*/*.c $(P)/frozen_content.c) $(P)/lib/uzlib/crc32.c $(R)/os/python/modtandem.c
PYOBJ := $(patsubst %.c,$(B)/python/%.o,$(notdir $(PYSRC)))
vpath %.c $(sort $(dir $(PYSRC)))
MOBJ := $(patsubst $(M)/library/%.c,$(B)/mbedtls/%.o,$(wildcard $(M)/library/*.c))

all: $(B)/tdsh $(B)/sim $(B)/tests

$(B)/tdsh: $(call obj,$(KSRC) $(SSRC) $(PSRC) tdsh.cpp nogui.cpp) $(B)/libmbedtls_all.a $(B)/libpython.a $(B)/libssh2.a $(B)/libmbedtls_all.a
	$(CXX) $(SAN) -o $@ $^ -lpthread
$(B)/sim: $(call obj,$(KSRC) $(USRC) $(SSRC) $(PSRC) sim.cpp core1_host.cpp $(GSRC) groove_host.cpp) $(B)/cJSON.o $(B)/libmbedtls_all.a $(B)/libpython.a $(B)/libssh2.a $(B)/libmbedtls_all.a
	$(CXX) $(SAN) -o $@ $^ -lpthread -lX11
$(B)/tests: $(call obj,$(KSRC) $(USRC) $(SSRC) $(PSRC) tests.cpp core1_host.cpp $(GSRC) groove_host.cpp) $(B)/cJSON.o $(B)/libmbedtls_all.a $(B)/libpython.a $(B)/libssh2.a $(B)/libmbedtls_all.a
	$(CXX) $(SAN) -o $@ $^ -lpthread

$(B)/libmbedtls_all.a: $(MOBJ)
	ar rcs $@ $^
$(B)/cJSON.o: $(J)/cJSON.c
	@mkdir -p $(@D)
	$(CC) -O2 -g $(SAN) -c $< -o $@
$(B)/mbedtls/%.o: $(M)/library/%.c
	@mkdir -p $(@D)
	$(CC) -O2 -I$(M)/include $(MTH) -c $< -o $@
L := $(R)/third_party/libssh2
$(B)/libssh2.a: $(patsubst $(L)/src/%.c,$(B)/ssh2/%.o,$(wildcard $(L)/src/*.c))
	ar rcs $@ $^
$(B)/ssh2/%.o: $(L)/src/%.c
	@mkdir -p $(@D)
	$(CC) -O2 -g -Wall -DHAVE_CONFIG_H -I$(L)/src -I$(L)/include -I$(M)/include $(MTH) $(SAN) -MMD -c $< -o $@
$(B)/libpython.a: $(PYOBJ)
	ar rcs $@ $^
$(B)/python/%.o: %.c   # not looked over by the sanitizer: its collector reads the stack as it finds it
	@mkdir -p $(@D)
	$(CC) -std=gnu11 -O2 -g -Wall -Wno-clobbered -I$(P) -I$(R)/os/python -MMD -c $< -o $@
$(B)/obj/%.o: %.cpp
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) -c $< -o $@

check:
	./tests.sh
clean:
	rm -rf build build-san
.PHONY: all check clean
.SECONDARY:
-include $(wildcard $(B)/obj/*.d $(B)/python/*.d $(B)/ssh2/*.d)

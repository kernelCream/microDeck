# PC test build of the dark116 userland.
M := $(HOME)/esp/esp-idf/components/mbedtls/mbedtls
CXX := g++
CXXFLAGS := -std=c++17 -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -fno-exceptions -I../core -I$(M)/include -MMD
SRCS := $(wildcard ../core/*.cpp ../core/shell/*.cpp ../core/cmds/*.cpp) port_host.cpp main.cpp $(wildcard net_host.cpp)
OBJS := $(patsubst %.cpp,build/obj/%.o,$(notdir $(SRCS)))
VPATH := ../core ../core/shell ../core/cmds .

build/d116: $(OBJS) build/mbedtls/libmbedtls_all.a
	$(CXX) -o $@ $(OBJS) build/mbedtls/libmbedtls_all.a -lpthread

build/obj/%.o: %.cpp
	@mkdir -p build/obj
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	rm -rf build/obj build/d116

-include $(OBJS:.o=.d)

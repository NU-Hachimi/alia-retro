# alia-retro: the Alia Pad's libretro front end.
#   make                 PC build (x86-64, the PC's SDL3 and GLES), for trying it out
#   make BOARD=1 SYSROOT=<alia-devkit>/sysroot/out/aarch64
#                        cross-compile for the handheld against the devkit's sysroot
#                        (sysroot/fetch.sh in alia-devkit); only platform libraries
CXXFLAGS ?= -O2 -g
CXXFLAGS += -std=c++20 -Wall -Wextra -Wno-unused-parameter -Ithird_party -Isrc
LDLIBS += -ldl -lpthread

ifeq ($(BOARD),1)
ifeq ($(SYSROOT),)
$(error BOARD=1 needs SYSROOT=<alia-devkit>/sysroot/out/aarch64)
endif
CXX := clang++ --target=aarch64-linux-gnu --sysroot=$(SYSROOT)
LDFLAGS += -fuse-ld=lld
OUT := build/aarch64
else
OUT := build/host
endif

CORE := src/core.cpp src/core.h
all: $(OUT)/alia-retro $(OUT)/alia-retro-bench

$(OUT)/alia-retro: src/main.cpp src/video.cpp src/audio.cpp src/input.cpp src/sram.cpp src/state.cpp $(CORE) $(wildcard src/*.h)
	@mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ $(filter %.cpp,$^) -lSDL3 -lGLESv2 -lz $(LDLIBS)

$(OUT)/alia-retro-bench: src/bench.cpp src/hwctx.cpp $(CORE) src/hwctx.h
	@mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ $(filter %.cpp,$^) -lEGL $(LDLIBS)

clean:
	rm -rf build
.PHONY: all clean

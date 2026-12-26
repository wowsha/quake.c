# make            the game (needs SDL2)
# make headless   the windowless build used by the tests
# make SAN=1 ...  with address and undefined-behaviour sanitisers
CC ?= cc
CFLAGS ?= -O3
WARN = -std=c99 -Wall -Wextra -Wno-unused-parameter
SDL_CONFIG ?= sdl2-config
BUILD = build
ifdef SAN
CFLAGS = -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all
LDFLAGS += -fsanitize=address,undefined
BUILD = build-san
endif

# builds that aren't releases are named after their commit
COMMIT := $(shell git rev-parse --short=7 HEAD 2>/dev/null)
ifneq ($(COMMIT),)
WARN += -DENGINE_VERSION=\"$(COMMIT)\"
endif

SRC = $(wildcard src/*.c)
HDR = $(wildcard src/*.h)

# the Metal renderer, on macOS only
ifeq ($(shell uname -s),Darwin)
METAL = $(BUILD)/r_metal.o
METAL_LIBS = -framework Foundation -framework Metal -framework QuartzCore
endif

all: $(BUILD)/quake
headless: $(BUILD)/quake-headless

$(BUILD)/r_metal.o: src/r_metal.m src/gpu.h
	@mkdir -p $(BUILD)
	$(CC) -Wall -Wextra -Wno-unused-parameter $(CFLAGS) -fobjc-arc -Isrc -c -o $@ $<

$(BUILD)/quake: $(SRC) $(HDR) platform/sdl.c $(METAL)
	@mkdir -p $(BUILD)
	$(CC) $(WARN) $(CFLAGS) -Isrc $$($(SDL_CONFIG) --cflags) -o $@ $(SRC) platform/sdl.c $(METAL) $(LDFLAGS) $$($(SDL_CONFIG) --libs) $(METAL_LIBS) -lm

$(BUILD)/quake-headless: $(SRC) $(HDR) platform/headless.c $(METAL)
	@mkdir -p $(BUILD)
	$(CC) $(WARN) $(CFLAGS) -Isrc -o $@ $(SRC) platform/headless.c $(METAL) $(LDFLAGS) $(METAL_LIBS) -lm

# unit tests, then the engine against LibreQuake (downloaded once into testdata/)
check: $(BUILD)/quake-headless $(METAL)
	$(CC) $(WARN) $(CFLAGS) -DQUAKEC_NO_MAIN -Isrc -o $(BUILD)/quake-tests $(SRC) platform/headless.c tests/unit.c $(METAL) $(LDFLAGS) $(METAL_LIBS) -lm
	$(BUILD)/quake-tests
	python3 tests/get_data.py testdata
	python3 tests/run.py --exe $(BUILD)/quake-headless --data testdata

clean:
	rm -rf build build-san

.PHONY: all headless check clean

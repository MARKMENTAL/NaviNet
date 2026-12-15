# NaviNet - a small HTML 3.2 browser for the Miyoo Mini Plus (OnionOS).
#
# Default target: cross-compile with the Miyoo toolchain (GCC 8.3 / glibc 2.28).
# `make host` builds with the host compiler for fast syntax checks and for
# running the framebuffer test against a regular file instead of /dev/fb0.

VERSION       := 0.1.0-m1
ROOT          := $(CURDIR)
TOOLCHAIN     ?= $(ROOT)/.toolchain/miyoomini-toolchain
CROSS         ?= $(TOOLCHAIN)/usr/bin/arm-linux-gnueabihf-
ARM_CC        := $(CROSS)gcc
HOST_CC       ?= cc

COMMON_CFLAGS := -std=c11 -O2 -g \
                 -Wall -Wextra -Wshadow -Wpointer-arith -Wstrict-prototypes \
                 -Wmissing-prototypes -Wno-unused-parameter \
                 -Isrc -D_GNU_SOURCE \
                 -DNAVINET_VERSION=\"$(VERSION)\"
ARM_CFLAGS    := -march=armv7-a -mtune=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard
HOST_CFLAGS   :=

SRC           := $(sort $(wildcard src/*.c src/platform/*.c src/canvas/*.c \
                   src/text/*.c src/doc/*.c src/layout/*.c src/ui/*.c))
ARM_OBJ       := $(patsubst src/%.c,build/arm/obj/%.o,$(SRC))
HOST_OBJ      := $(patsubst src/%.c,build/host/obj/%.o,$(SRC))

ARM_LDFLAGS   := -Wl,--gc-sections
LDLIBS        :=

.PHONY: all arm host clean package deploy run shot dist icon fetch-toolchain \
        host-smoke test-host print-toolchain

all: arm

arm: build/arm/navinet

host: build/host/navinet

build/arm/obj/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(ARM_CC) $(COMMON_CFLAGS) $(ARM_CFLAGS) -ffunction-sections -fdata-sections -c $< -o $@

build/arm/navinet: $(ARM_OBJ)
	@mkdir -p $(dir $@)
	$(ARM_CC) $(ARM_CFLAGS) $(ARM_LDFLAGS) $^ -o $@ $(LDLIBS)

build/host/obj/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(COMMON_CFLAGS) $(HOST_CFLAGS) -c $< -o $@

build/host/navinet: $(HOST_OBJ)
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) $^ -o $@ $(LDLIBS)

HOST_LIB_OBJ := $(filter-out build/host/obj/main.o,$(HOST_OBJ))
HOST_TESTS   := build/host/test_text build/host/test_layout \
                build/host/test_browser build/host/test_input

build/host/test_%: tests/test_%.c $(HOST_LIB_OBJ)
	@mkdir -p $(dir $@)
	$(HOST_CC) $(COMMON_CFLAGS) $< $(HOST_LIB_OBJ) -o $@

test-host: build/host/navinet $(HOST_TESTS)
	./scripts/test-host.sh

# Run the test screen against a regular file so no framebuffer is required.
host-smoke: build/host/navinet
	@mkdir -p build/host
	@truncate -s $$((640*480*4)) build/host/fb.raw
	NAVINET_FB=build/host/fb.raw NAVINET_AUTOSHOT=1 \
		NAVINET_SHOT=build/host/screen.ppm \
		build/host/navinet
	@convert build/host/screen.ppm build/host/screen.png 2>/dev/null || true
	@ls -l build/host/screen.ppm build/host/screen.png 2>/dev/null || true

package: arm
	@cp build/arm/navinet app/navinet

deploy: package
	./scripts/deploy.sh

run: deploy
	./scripts/run.sh

shot: deploy
	./scripts/shot.sh

dist: package icon
	@rm -rf dist/NaviNet
	@mkdir -p dist/NaviNet
	@cp app/config.json app/launch.sh app/icon.png app/navinet dist/NaviNet/
	@cp -r app/licenses dist/NaviNet/
	@mkdir -p dist/NaviNet/data
	@cd dist && zip -q -r NaviNet.zip NaviNet
	@echo "dist/NaviNet.zip"

icon:
	@python3 scripts/make-icon.py app/icon.png

fetch-toolchain:
	./scripts/fetch-toolchain.sh

fonts:
	./scripts/fetch-fonts.sh

print-toolchain:
	@echo "$(ARM_CC)"
	@$(ARM_CC) --version | head -1

clean:
	rm -rf build dist app/navinet

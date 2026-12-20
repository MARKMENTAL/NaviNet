# NaviNet - a small HTML 3.2 browser for the Miyoo Mini Plus (OnionOS).
#
# Default target: cross-compile with the Miyoo toolchain (GCC 8.3 / glibc 2.28).
# `make host` builds with the host compiler for fast syntax checks and for
# running the framebuffer test against a regular file instead of /dev/fb0.

VERSION       := 0.2.1
ROOT          := $(CURDIR)
TOOLCHAIN     ?= $(ROOT)/.toolchain/miyoomini-toolchain
CROSS         ?= $(TOOLCHAIN)/usr/bin/arm-linux-gnueabihf-
ARM_CC        := $(CROSS)gcc
HOST_CC       ?= cc
MBEDTLS_DIR   ?= $(ROOT)/third_party/mbedtls
JPEG_DIR      ?= $(ROOT)/third_party/libjpeg-turbo
SPNG_DIR      ?= $(ROOT)/third_party/spng
ZLIB_DIR      ?= $(ROOT)/third_party/zlib

MBEDTLS_USER_CONFIG := -DMBEDTLS_USER_CONFIG_FILE=\"net/mbedtls_navinet_config.h\"
DMFM_DISABLED ?= 0
ifeq ($(DMFM_DISABLED),1)
DMFM_CFLAGS := -DDMFM_DISABLED
endif
COMMON_CFLAGS := -std=c11 -O2 -g -MMD -MP \
                 -Wall -Wextra -Wshadow -Wpointer-arith -Wstrict-prototypes \
                 -Wmissing-prototypes -Wno-unused-parameter \
                 -Isrc -I$(MBEDTLS_DIR)/include \
                 -I$(JPEG_DIR)/src -I$(SPNG_DIR) -I$(ZLIB_DIR) -D_GNU_SOURCE \
                 $(DMFM_CFLAGS) $(MBEDTLS_USER_CONFIG) -DNAVINET_VERSION=\"$(VERSION)\"
ARM_CFLAGS    := -march=armv7-a -mtune=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard
HOST_CFLAGS   :=

SRC           := $(sort $(wildcard src/*.c src/platform/*.c src/canvas/*.c \
                   src/text/*.c src/doc/*.c src/layout/*.c src/ui/*.c \
                   src/net/*.c src/html/*.c src/image/*.c src/form/*.c \
                   src/script/*.c))
ARM_OBJ       := $(patsubst src/%.c,build/arm/obj/%.o,$(SRC))
HOST_OBJ      := $(patsubst src/%.c,build/host/obj/%.o,$(SRC))
DESKTOP_CORE_SRC := $(filter-out src/main.c src/platform/fb.c src/platform/input.c src/ui/test_pattern.c,$(SRC))
DESKTOP_SRC   := $(sort $(wildcard src/desktop/*.c))
DESKTOP_OBJ   := $(patsubst src/%.c,build/desktop/obj/%.o,$(DESKTOP_CORE_SRC) $(DESKTOP_SRC))
MBEDTLS_SRC   := $(sort $(wildcard $(MBEDTLS_DIR)/library/*.c))
ARM_MBEDTLS_OBJ := $(patsubst $(MBEDTLS_DIR)/library/%.c,build/arm/obj/mbedtls/%.o,$(MBEDTLS_SRC))
HOST_MBEDTLS_OBJ := $(patsubst $(MBEDTLS_DIR)/library/%.c,build/host/obj/mbedtls/%.o,$(MBEDTLS_SRC))
JPEG_CORE     := jdapimin.c jdinput.c jdmarker.c jdmaster.c jdtrans.c jdhuff.c \
                 jdphuff.c jdarith.c jaricom.c jerror.c jcomapi.c jmemmgr.c \
                 jpeg_nbits.c jdatasrc.c jdlhuff.c jdicc.c
JPEG_SRC      := $(addprefix $(JPEG_DIR)/src/,$(JPEG_CORE)) \
                 $(sort $(wildcard $(JPEG_DIR)/src/wrapper/*.c))
ARM_JPEG_OBJ  := $(patsubst $(JPEG_DIR)/src/%.c,build/arm/obj/jpeg/%.o,$(JPEG_SRC))
HOST_JPEG_OBJ := $(patsubst $(JPEG_DIR)/src/%.c,build/host/obj/jpeg/%.o,$(JPEG_SRC))
SPNG_SRC      := $(SPNG_DIR)/spng.c
ARM_SPNG_OBJ  := build/arm/obj/spng/spng.o
HOST_SPNG_OBJ := build/host/obj/spng/spng.o
ZLIB_SRC      := adler32.c crc32.c inflate.c inffast.c inftrees.c zutil.c \
                 deflate.c trees.c compress.c
ARM_ZLIB_OBJ  := $(addprefix build/arm/obj/zlib/,$(ZLIB_SRC:.c=.o))
HOST_ZLIB_OBJ := $(addprefix build/host/obj/zlib/,$(ZLIB_SRC:.c=.o))

ARM_LDFLAGS   := -Wl,--gc-sections
LDLIBS        := -lm
MOTIF_LIBS    ?= -lXm -lXt -lX11 -lXext
STRIP         ?= $(CROSS)strip

.PHONY: all arm host desktop clean package deploy run shot dist release-notes icon \
        fetch-toolchain fetch-mbedtls fetch-jpeg fetch-spng \
        fetch-zlib host-smoke test-host desktop-smoke \
        print-toolchain themes nerd-fonts

all: arm

arm: build/arm/navinet

host: build/host/navinet

desktop: build/desktop/navinet build/desktop/res/cacert.pem

desktop-smoke: desktop
	@build/desktop/navinet --version

build/desktop/res/cacert.pem: app/res/cacert.pem Makefile
	@mkdir -p $(dir $@)
	@cp app/res/cacert.pem $@

build/arm/obj/%.o: src/%.c Makefile
	@mkdir -p $(dir $@)
	$(ARM_CC) $(COMMON_CFLAGS) $(ARM_CFLAGS) -ffunction-sections -fdata-sections -c $< -o $@

build/arm/obj/mbedtls/%.o: $(MBEDTLS_DIR)/library/%.c Makefile src/net/mbedtls_navinet_config.h
	@mkdir -p $(dir $@)
	$(ARM_CC) -O2 -g $(ARM_CFLAGS) -I$(MBEDTLS_DIR)/include -Isrc \
		$(MBEDTLS_USER_CONFIG) -ffunction-sections -fdata-sections -c $< -o $@

build/arm/obj/jpeg/%.o: $(JPEG_DIR)/src/%.c Makefile
	@mkdir -p $(dir $@)
	$(ARM_CC) -O2 -g $(ARM_CFLAGS) -D_GNU_SOURCE -I$(JPEG_DIR)/src -w \
		-ffunction-sections -fdata-sections -c $< -o $@

build/arm/obj/spng/%.o: $(SPNG_DIR)/%.c Makefile
	@mkdir -p $(dir $@)
	$(ARM_CC) -O2 -g $(ARM_CFLAGS) -D_GNU_SOURCE -I$(SPNG_DIR) -I$(ZLIB_DIR) -w \
		-ffunction-sections -fdata-sections -c $< -o $@

build/arm/obj/zlib/%.o: $(ZLIB_DIR)/%.c Makefile
	@mkdir -p $(dir $@)
	$(ARM_CC) -O2 -g $(ARM_CFLAGS) -I$(ZLIB_DIR) -w \
		-ffunction-sections -fdata-sections -c $< -o $@

build/arm/navinet: $(ARM_OBJ) $(ARM_MBEDTLS_OBJ) \
                  $(ARM_JPEG_OBJ) $(ARM_SPNG_OBJ) $(ARM_ZLIB_OBJ)
	@mkdir -p $(dir $@)
	$(ARM_CC) $(ARM_CFLAGS) $(ARM_LDFLAGS) $^ -o $@ $(LDLIBS)

build/host/obj/%.o: src/%.c Makefile
	@mkdir -p $(dir $@)
	$(HOST_CC) $(COMMON_CFLAGS) $(HOST_CFLAGS) -c $< -o $@

build/desktop/obj/%.o: src/%.c Makefile
	@mkdir -p $(dir $@)
	$(HOST_CC) $(COMMON_CFLAGS) $(HOST_CFLAGS) -c $< -o $@

build/host/obj/mbedtls/%.o: $(MBEDTLS_DIR)/library/%.c Makefile src/net/mbedtls_navinet_config.h
	@mkdir -p $(dir $@)
	$(HOST_CC) -O2 -g -I$(MBEDTLS_DIR)/include -Isrc $(MBEDTLS_USER_CONFIG) -c $< -o $@

build/host/obj/jpeg/%.o: $(JPEG_DIR)/src/%.c Makefile
	@mkdir -p $(dir $@)
	$(HOST_CC) -O2 -g -D_GNU_SOURCE -I$(JPEG_DIR)/src -w -c $< -o $@

build/host/obj/spng/%.o: $(SPNG_DIR)/%.c Makefile
	@mkdir -p $(dir $@)
	$(HOST_CC) -O2 -g -D_GNU_SOURCE -I$(SPNG_DIR) -I$(ZLIB_DIR) -w -c $< -o $@

build/host/obj/zlib/%.o: $(ZLIB_DIR)/%.c Makefile
	@mkdir -p $(dir $@)
	$(HOST_CC) -O2 -g -I$(ZLIB_DIR) -w -c $< -o $@

build/host/navinet: $(HOST_OBJ) $(HOST_MBEDTLS_OBJ) \
                    $(HOST_JPEG_OBJ) $(HOST_SPNG_OBJ) $(HOST_ZLIB_OBJ)
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) $^ -o $@ $(LDLIBS)

build/desktop/navinet: $(DESKTOP_OBJ) $(HOST_MBEDTLS_OBJ) \
                       $(HOST_JPEG_OBJ) $(HOST_SPNG_OBJ) $(HOST_ZLIB_OBJ)
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) $^ -o $@ $(LDLIBS) $(MOTIF_LIBS)

HOST_LIB_OBJ := $(filter-out build/host/obj/main.o,$(HOST_OBJ))
HOST_TESTS   := build/host/test_text build/host/test_layout \
                build/host/test_browser build/host/test_input \
                build/host/test_url build/host/test_charset build/host/test_html build/host/test_html_arena \
                build/host/test_async_load build/host/test_desktop build/host/test_foundation build/host/test_image \
                build/host/test_table build/host/test_form \
                build/host/test_bookmarks build/host/test_render \
                build/host/test_textsize build/host/test_theme \
                build/host/test_font build/host/test_find build/host/test_dmfm \
                build/host/test_crs build/host/test_crs2 build/host/test_crs3 \
                build/host/test_http build/host/test_image_view \
                build/host/test_offline_pages build/host/test_crs4 build/host/test_crs5 \
                build/host/test_stream_image

-include $(ARM_OBJ:.o=.d) $(HOST_OBJ:.o=.d) $(DESKTOP_OBJ:.o=.d) $(HOST_TESTS:=.d)

HOST_VENDOR_OBJ := $(HOST_MBEDTLS_OBJ) $(HOST_JPEG_OBJ) \
                   $(HOST_SPNG_OBJ) $(HOST_ZLIB_OBJ)

build/host/test_%: tests/test_%.c $(HOST_LIB_OBJ) $(HOST_VENDOR_OBJ) Makefile
	@mkdir -p $(dir $@)
	$(HOST_CC) $(COMMON_CFLAGS) $< $(HOST_LIB_OBJ) $(HOST_VENDOR_OBJ) -o $@ $(LDLIBS)

build/host/test_desktop: tests/test_desktop.c src/desktop/desktop_controller.c $(HOST_LIB_OBJ) $(HOST_VENDOR_OBJ) Makefile
	@mkdir -p $(dir $@)
	$(HOST_CC) $(COMMON_CFLAGS) tests/test_desktop.c src/desktop/desktop_controller.c $(HOST_LIB_OBJ) $(HOST_VENDOR_OBJ) -o $@ $(LDLIBS)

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
	@$(STRIP) app/navinet

deploy: package
	./scripts/deploy.sh

run: deploy
	./scripts/run.sh

shot: deploy
	./scripts/shot.sh

dist: package icon
	@rm -rf dist/NaviNet dist/NaviNet.zip dist/NaviNet-*.zip dist/NaviNet-v*.md dist/NaviNet-v*-SHA256SUMS.txt
	@mkdir -p dist/NaviNet
	@cp app/config.json app/launch.sh app/icon.png app/navinet dist/NaviNet/
	@cp -r app/licenses app/res dist/NaviNet/
	@cp LICENSE README.md THIRD_PARTY.md dist/NaviNet/
	@chmod 755 dist/NaviNet/launch.sh dist/NaviNet/navinet
	@mkdir -p dist/NaviNet/data
	@cd dist && zip -q -r "NaviNet-$(VERSION).zip" NaviNet
	@./scripts/release-notes.sh --version "$(VERSION)"
	@echo "dist/NaviNet-$(VERSION).zip ($(VERSION))"

release-notes:
	@./scripts/release-notes.sh --version "$(VERSION)"

icon:
	@python3 scripts/make-icon.py app/icon.png --chrome-header src/ui/chrome_logo_data.h --readme-logo docs/logo.png

fetch-toolchain:
	./scripts/fetch-toolchain.sh

fonts:
	./scripts/fetch-fonts.sh

nerd-fonts:
	python3 scripts/gen-nerd-fonts.py --root . --out src/text/nerd_fonts_data.c

themes:
	python3 scripts/gen-themes.py --toml themes.toml --out src/ui/themes_data.c

fetch-mbedtls:
	./scripts/fetch-mbedtls.sh

fetch-jpeg:
	./scripts/fetch-jpeg.sh

fetch-spng:
	./scripts/fetch-spng.sh

fetch-zlib:
	./scripts/fetch-zlib.sh

print-toolchain:
	@echo "$(ARM_CC)"
	@$(ARM_CC) --version | head -1

clean:
	rm -rf build dist app/navinet

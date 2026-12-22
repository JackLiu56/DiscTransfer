SDK_ROOT ?= /mnt/e/Documents/snowsky_disc_third_party_application
CROSS := $(SDK_ROOT)/toolchain/bin/mips-linux-gnu-
CC := $(CROSS)gcc
GO ?= go
TAG := $(shell sh tools/version.sh)
ifeq ($(TAG),)
$(error VERSION must contain a single numeric X.Y.Z version)
endif
THIRD := $(SDK_ROOT)/third_party
LV := $(THIRD)/lvgl
FT := $(THIRD)/freetype
DR := $(THIRD)/lv_drivers
CPPFLAGS := -I$(LV)/include -I$(LV)/include/lvgl/src -I$(FT)/include/freetype2 \
    -I$(DR) -I$(DR)/display -I$(DR)/indev -Isrc -DDISC_VERSION='"$(TAG)"' \
    -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -DLV_CONF_INCLUDE_SIMPLE -DLV_LVGL_H_INCLUDE_SIMPLE \
    -DMAKE_SCREEN_RESOLUTION=2 -DMAKE_FBIO_WAITFORVSYNC -DLV_MAKE_BY_MIPS
CFLAGS := -Os -Wall -Wextra -Werror -MMD -MP -ffunction-sections -fdata-sections
LDFLAGS := -no-pie -Wl,--dynamic-linker=/lib/ld-linux-mipsn8.so.1,--gc-sections,-z,relro,-z,now
LIBS := $(LV)/lib/liblvgl.a $(FT)/lib/libfreetype.a
OBJS := build/main.o build/home.o build/process.o build/wifi.o build/fbdev.o build/evdev.o
DEST := build/tfcard/apps/disctransfer
GOENV := CGO_ENABLED=0 GOOS=linux GOARCH=mipsle GOMIPS=softfloat

.PHONY: all ui server package test check clean
all: ui server
ui: build/disctransfer

build:
	mkdir -p $@
build/main.o build/home.o: VERSION Makefile
build/%.o: src/%.c | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@
build/fbdev.o: $(DR)/display/fbdev.c | build
	$(CC) $(CPPFLAGS) $(filter-out -Wextra -Werror,$(CFLAGS)) -c $< -o $@
build/evdev.o: $(DR)/indev/evdev.c | build
	$(CC) $(CPPFLAGS) $(filter-out -Wextra -Werror,$(CFLAGS)) -c $< -o $@
build/disctransfer: $(OBJS) $(LIBS) Makefile
	$(CC) $(LDFLAGS) $(OBJS) $(LIBS) -pthread -lm -ldl -o $@
	$(CROSS)strip --strip-unneeded $@

server: | build
	cd server && $(GOENV) $(GO) build -mod=vendor -buildvcs=false -trimpath -ldflags="-s -w -X main.version=$(TAG)" -o ../build/disc-sftp .

build/screens: tests/screens.c VERSION Makefile src/wifi.c src/home.c build/process.o $(LIBS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $< build/process.o $(LIBS) -pthread -lm -ldl -o $@
	$(CROSS)strip --strip-unneeded $@

check:
	sh -n wifi.sh
	@if LC_ALL=C grep -q "$$(printf '\r')" wifi.sh; then echo "wifi.sh must use LF"; exit 1; fi

test: check
	sh tests/wifi.sh
	cd server && $(GO) test -mod=vendor -count=1 -timeout=90s ./...

package: all check
	mkdir -p $(DEST)
	install -m 0755 build/disctransfer build/disc-sftp $(DEST)/
	install -m 0644 app.json icon.png wifi.sh $(DEST)/
	sed '1s/$$/ $(TAG)/' NOTICE.txt > $(DEST)/NOTICE.txt
	cp -R licenses $(DEST)/

clean:
	rm -rf build
-include $(OBJS:.o=.d)


# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

PREFIX ?= /usr/local
BUILD ?= build
VERSION ?= $(shell cat ../VERSION)
PKG_CONFIG ?= pkg-config
PACKAGES = sdl3 epoxy openxr fluidsynth libzstd zlib
ifneq (,$(findstring mingw,$(shell $(CC) -dumpmachine)))
EXE = .exe
SYSTEM_CFLAGS = -D__USE_MINGW_ANSI_STDIO=1 -D_FILE_OFFSET_BITS=64
SYSTEM_LIBS = -lopengl32
else
PACKAGES += x11
# Optional, for the proximity sensor of SteamVR
ifeq (0,$(shell $(PKG_CONFIG) --exists openvr; echo $$?))
SYSTEM_CFLAGS += -DHAVE_OPENVR $(patsubst -I%,-isystem %,$(shell $(PKG_CONFIG) --cflags openvr))
SYSTEM_LIBS += $(shell $(PKG_CONFIG) --libs openvr)
endif
endif
CFLAGS ?= -O2 -g
ALL_CFLAGS = -std=gnu17 -Wall -Wextra -MMD -MP $(SYSTEM_CFLAGS) $(shell $(PKG_CONFIG) --cflags $(PACKAGES)) $(CFLAGS)
LIBS = $(shell $(PKG_CONFIG) --libs $(PACKAGES)) $(SYSTEM_LIBS) -lm
OBJECTS = $(patsubst %.c,$(BUILD)/%.o,$(wildcard *.c))

$(BUILD)/terranova$(EXE): $(OBJECTS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)

$(BUILD)/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(CC) $(ALL_CFLAGS) -c -o $@ $<

$(BUILD)/main.o: ALL_CFLAGS += -DTERRANOVA_VERSION='"$(VERSION)"'

# GCC otherwise splits the switch over the opcodes into slow tests of ranges.
$(BUILD)/cpu.o: ALL_CFLAGS += -O3 -fno-bit-tests

$(BUILD)/controls $(BUILD)/nearby $(BUILD)/state $(BUILD)/cpu: $(BUILD)/%: $(BUILD)/tests/%.o $(filter-out $(BUILD)/main.o,$(OBJECTS))
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)

check: $(BUILD)/controls $(BUILD)/nearby $(BUILD)/state $(BUILD)/cpu
	$(BUILD)/nearby
	$(BUILD)/state
	$(BUILD)/controls
	$(BUILD)/cpu

install: $(BUILD)/terranova$(EXE)
	install -Dm755 $< $(PREFIX)/bin/terranova

clean:
	rm -rf $(BUILD)

.PHONY: check install clean
-include $(OBJECTS:.o=.d) $(BUILD)/tests/controls.d $(BUILD)/tests/nearby.d $(BUILD)/tests/state.d $(BUILD)/tests/cpu.d

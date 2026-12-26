# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>

PREFIX ?= /usr/local
BUILD ?= build
PACKAGES = sdl3 epoxy openxr x11 unicorn fluidsynth libzstd zlib
CFLAGS ?= -O2 -g
ALL_CFLAGS = -std=gnu17 -Wall -Wextra -MMD -MP $(shell pkg-config --cflags $(PACKAGES)) $(CFLAGS)
LIBS = $(shell pkg-config --libs $(PACKAGES)) -lm
OBJECTS = $(patsubst %.c,$(BUILD)/%.o,$(wildcard *.c))

$(BUILD)/terranova: $(OBJECTS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)

$(BUILD)/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(CC) $(ALL_CFLAGS) -c -o $@ $<

$(BUILD)/controls $(BUILD)/nearby $(BUILD)/state: $(BUILD)/%: $(BUILD)/tests/%.o $(filter-out $(BUILD)/main.o,$(OBJECTS))
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)

$(BUILD)/unicorn: $(BUILD)/tests/unicorn.o
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)

check: $(BUILD)/controls $(BUILD)/nearby $(BUILD)/state $(BUILD)/unicorn
	$(BUILD)/nearby
	$(BUILD)/state
	$(BUILD)/controls
	$(BUILD)/unicorn

install: $(BUILD)/terranova
	install -Dm755 $< $(PREFIX)/bin/terranova

clean:
	rm -rf $(BUILD)

.PHONY: check install clean
-include $(OBJECTS:.o=.d) $(BUILD)/tests/controls.d $(BUILD)/tests/nearby.d $(BUILD)/tests/state.d $(BUILD)/tests/unicorn.d

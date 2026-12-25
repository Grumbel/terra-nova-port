# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>

PREFIX ?= /usr/local
BUILD ?= build
PACKAGES = sdl3 epoxy openxr x11 unicorn fluidsynth
CFLAGS ?= -O2 -g
ALL_CFLAGS = -std=gnu17 -Wall -Wextra -MMD -MP $(shell pkg-config --cflags $(PACKAGES)) $(CFLAGS)
LIBS = $(shell pkg-config --libs $(PACKAGES)) -lm
OBJECTS = $(patsubst %.c,$(BUILD)/%.o,$(wildcard *.c))

$(BUILD)/terranova: $(OBJECTS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)

$(BUILD)/%.o: %.c Makefile
	@mkdir -p $(BUILD)
	$(CC) $(ALL_CFLAGS) -c -o $@ $<

install: $(BUILD)/terranova
	install -Dm755 $< $(PREFIX)/bin/terranova

clean:
	rm -rf $(BUILD)

.PHONY: install clean
-include $(OBJECTS:.o=.d)

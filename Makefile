CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra
SDL_CFLAGS := $(shell pkg-config --cflags sdl2)
SDL_LIBS := $(shell pkg-config --libs sdl2)
TTF_CFLAGS := $(shell pkg-config --cflags SDL2_ttf)
TTF_LIBS := $(shell pkg-config --libs SDL2_ttf)
LUA_CFLAGS := $(shell pkg-config --cflags lua5.4)
LUA_LIBS := $(shell pkg-config --libs lua5.4)

BUILD_DIR = build/
BUILD_FILES = planets.lua
TARGET = build/solar-sim

# Inconsolata font for the on-screen labels (SDL2_ttf). Looked up once at
# make time and bundled into $(BUILD_DIR) next to the executable, where the
# app finds it first (it falls back to the system font directories).
# NOTE: the shell pipeline must not contain any parentheses, because make
# counts them while scanning the $(shell ...) argument.
FONT_SRC := $(firstword \
	$(shell fc-match -f '%{file}' inconsolata 2>/dev/null | grep -i inconsolata | head -n1) \
	$(wildcard /usr/share/fonts/truetype/inconsolata/Inconsolata*.otf \
	            /usr/share/fonts/truetype/inconsolata/Inconsolata*.ttf \
	            /usr/share/fonts/opentype/inconsolata/Inconsolata*.otf \
	            /usr/local/share/fonts/truetype/inconsolata/Inconsolata*.otf \
	            $(HOME)/.local/share/fonts/Inconsolata*.otf \
	            $(HOME)/.fonts/Inconsolata*.otf))

$(TARGET): main.cpp
	$(CXX) $(CXXFLAGS) $(SDL_CFLAGS) $(TTF_CFLAGS) $(LUA_CFLAGS) -o $@ $< $(SDL_LIBS) $(TTF_LIBS) $(LUA_LIBS)
	@mkdir -p $(BUILD_DIR)
	@for u in $(BUILD_FILES); do echo $$u; cp -f $$u $(BUILD_DIR); done
	@if [ -n "$(FONT_SRC)" ]; then cp -f "$(FONT_SRC)" $(BUILD_DIR)/; echo "bundled font: $(FONT_SRC)"; \
	else echo "warning: Inconsolata font not found; on-screen text will be disabled" >&2; fi
run: $(TARGET)
	./$(TARGET)

clean:
	rm -f $(TARGET)

.PHONY: run clean

CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra
SDL_CFLAGS := $(shell pkg-config --cflags sdl2)
SDL_LIBS := $(shell pkg-config --libs sdl2)
LUA_CFLAGS := $(shell pkg-config --cflags lua5.4)
LUA_LIBS := $(shell pkg-config --libs lua5.4)

BUILD_DIR = build/
BUILD_FILES = planets.lua
TARGET = build/solar-sim

$(TARGET): main.cpp
	$(CXX) $(CXXFLAGS) $(SDL_CFLAGS) $(LUA_CFLAGS) -o $@ $< $(SDL_LIBS) $(LUA_LIBS)
	for u in $(BUILD_FILES); do echo $$u; cp -f $$u $(BUILD_DIR); done
run: $(TARGET)
	./$(TARGET)

clean:
	rm -f $(TARGET)

.PHONY: run clean

CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra
SDL_CFLAGS := $(shell pkg-config --cflags sdl2)
SDL_LIBS := $(shell pkg-config --libs sdl2)
LUA_CFLAGS := $(shell pkg-config --cflags lua5.4)
LUA_LIBS := $(shell pkg-config --libs lua5.4)

TARGET = solar-sim

$(TARGET): main.cpp
	$(CXX) $(CXXFLAGS) $(SDL_CFLAGS) $(LUA_CFLAGS) -o $@ $< $(SDL_LIBS) $(LUA_LIBS)

run: $(TARGET)
	./$(TARGET)

clean:
	rm -f $(TARGET)

.PHONY: run clean

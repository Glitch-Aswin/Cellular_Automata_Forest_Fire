# Forest Fire Simulator — build
#
# Requires: g++ (C++20) and SDL2 development headers.
#   Fedora:  sudo dnf install SDL2-devel
#   Debian:  sudo apt install libsdl2-dev
#
#   make            release build (-O3 -march=native -flto)
#   make debug      debug build with sanitizers
#   make run        build and run
#   make clean

CXX      ?= g++
SDL_CFLAGS := $(shell pkg-config --cflags sdl2)
SDL_LIBS   := $(shell pkg-config --libs sdl2)

WARN     := -Wall -Wextra -Wshadow
CXXFLAGS ?= -std=c++20 -O3 -march=native -flto $(WARN) -pthread $(SDL_CFLAGS)
LDFLAGS  ?= -O3 -flto -pthread

SRC := $(wildcard src/*.cpp)
OBJ := $(SRC:.cpp=.o)
HDR := $(wildcard src/*.hpp)
BIN := forestfire

all: $(BIN)

$(BIN): $(OBJ)
	$(CXX) $(OBJ) -o $@ $(LDFLAGS) $(SDL_LIBS)

# Rebuild every object when any header changes (small project, keeps it simple).
src/%.o: src/%.cpp $(HDR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

debug: CXXFLAGS := -std=c++20 -O1 -g $(WARN) -fsanitize=address,undefined -pthread $(SDL_CFLAGS)
debug: LDFLAGS  := -g -fsanitize=address,undefined -pthread
debug: clean $(BIN)

run: all
	./$(BIN)

clean:
	rm -f $(OBJ) $(BIN)

.PHONY: all debug run clean

CC = gcc
COMPILER_FLAGS = -g -std=c99 -Wall -Wextra
SDL_LIBS = -lmingw32 -lSDLmain -lSDL

ifeq ($(OS),Windows_NT)
	LINKER_FLAGS = -mwindows
endif

GAME_SOURCES = src/main.c src/gpc_cockpit.c src/gpc_objects.c src/gpc_physics.c src/gpc_render.c src/gpc_assets.c src/gpc_exe.c
ASSET_DEMO_SOURCES = src/gpc_assets_demo.c src/gpc_assets.c

.PHONY: all clean

all: bin/GrandPrix-SDL.exe bin/gpc_assets_demo.exe

bin/GrandPrix-SDL.exe: $(GAME_SOURCES) src/gpc_cockpit.h src/gpc_render.h src/gpc_physics.h src/gpc_assets.h src/gpc_exe.h
	$(CC) $(COMPILER_FLAGS) $(GAME_SOURCES) $(LINKER_FLAGS) $(SDL_LIBS) -lm -o $@

bin/gpc_assets_demo.exe: $(ASSET_DEMO_SOURCES) src/gpc_assets.h
	$(CC) $(COMPILER_FLAGS) $(ASSET_DEMO_SOURCES) $(LINKER_FLAGS) $(SDL_LIBS) -o $@

clean:
	$(RM) bin/GrandPrix-SDL.exe bin/gpc_assets_demo.exe

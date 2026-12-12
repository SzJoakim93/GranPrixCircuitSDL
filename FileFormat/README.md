# Grand Prix Circuit

This repository contains documentation on the file format of the Grand Prix game by Distinctive Software, released by Accolade in 1988. Information on the original game can be found on [wikipedia](https://en.wikipedia.org/wiki/Grand_Prix_Circuit_(video_game)).

It turns out to work more or less for [The Cycles](https://en.wikipedia.org/wiki/The_Cycles:_International_Grand_Prix_Racing) as well, released a year later from the same publisher.

# SDL driving prototype

The C SDL action base reads circuits from your original `GPEGA.EXE` and uses
`bin\Data\CAR1.PES` for the dashboard. Put `GPEGA.EXE` in `bin\Data`, build
with `mingw32-make`, then run `bin\GrandPrix-SDL.exe` from the project
directory. Alternatively, pass the original executable path as the first
argument; further optional arguments are the dashboard archive, a zero-based
starting circuit number (0-7), physics JSON, and the track-object archive.
Track JSON is not used by the game.

Use Up/Down to accelerate or brake and Left/Right to turn the car. Steering
controls the car's heading and direction; it no longer strafes or automatically
follows bends. Press 1-8 to change circuit, R to restart, and Esc to quit. The
window title shows the current speed and lap. The sprite inspection utility is
built as `bin\gpc_assets_demo.exe`.

`gpc_cockpit.c` decodes the original wheel/hand frames, wheel marker and damage
strip from `XTRACKA.PES`. Wheel animation advances one state per physics tick
(`585B`); marker coordinates (`58BF`, `DS:5DAE/5DEA`) and RPM needle endpoints
(`5957`, `DS:58A6`) are loaded from `GPEGA.EXE`. Speed uses the existing HUD speed
value; damage shows the lost fraction of health (`5A3A`). The tiny speed digits
are drawn in software rather than reproducing the DOS text blitter.

All eight circuit `.PES` archives are required beside the selected `CAR*.PES`.
Their `scen/sce2/sce3/sce4` strips form a wrapping panorama whose bottom sits at
the horizon; its horizontal offset follows absolute viewing direction.
Mirrors render a reversed copy of the road (including the wrapped track behind
the starting grid), kerbs, and track objects, with a horizontally reflected
image clipped to the original dashboard's mirror apertures. This mirror
viewport/panorama mapping is an approximation; hills and exact DOS scenery
selection/scanline rendering remain unimplemented.

Automatic transmission starts in first gear at idle, matching the original
race initialization (`1000:02C3`), rather than revving in neutral before launch.
Manual transmission starts in neutral; Space/X shifts up, Enter/Z shifts down,
and G toggles automatic transmission. Restart and respawn use the selected
transmission's starting gear. Physics still runs at the original 10 Hz, with
display interpolation between ticks.

The decoded lap includes every entry in the track index; position 20 is the
starting position, not the beginning of a shorter lap. The original advances
through the first padding position before wrapping and counts the lap 33 steps
later. At one step per tick, the first lap therefore takes index length + 14
steps and subsequent laps take index length + 1. The port follows this logic.
The road depth, width, steering pan, and curve offsets follow the original
executable's road-relative projection; fractional positions are interpolated.
The departing piece's curve contribution fades with its remaining length,
avoiding horizontal jumps at piece boundaries when driving through corners.
Roadside scenery placement has not been verified against DOS.
The shipped track indices, minimaps, and physics tables match the available
GPEGA.EXE; the per-tick physics port remains incomplete. In particular, the
renderer does not reproduce the original scanline drawing, curve, elevation, or
sprite algorithms, and other cars, collisions, and some game states are not
implemented.
The physics JSON angle lookup has 129 entries, including the original byte used
for the signed angle -128.

The standalone regressions can be built with the same C compiler used for the
game. The physics, original-track, and projection tests need a local copy of
the original executable. They cover first-gear launch acceleration, manual
neutral and respawn, lap timing, the original projection tables, and continuity
through left/right curve boundaries:

```text
gcc -std=c99 -Wall -Wextra tests\track_lap_test.c src\gpc_render.c src\gpc_exe.c src\gpc_assets.c -lm -o track_lap_test.exe
gcc -std=c99 -Wall -Wextra tests\physics_test.c src\gpc_physics.c src\gpc_exe.c src\gpc_assets.c -lm -o physics_test.exe
gcc -std=c99 -Wall -Wextra tests\original_track_test.c src\gpc_physics.c src\gpc_exe.c src\gpc_assets.c -lm -o original_track_test.exe
gcc -std=c99 -Wall -Wextra tests\original_projection_test.c src\gpc_render.c src\gpc_exe.c src\gpc_assets.c -lm -o original_projection_test.exe
track_lap_test.exe
physics_test.exe C:\path\to\GPEGA.EXE
original_track_test.exe C:\path\to\GPEGA.EXE
original_projection_test.exe C:\path\to\GPEGA.EXE
gcc -std=c99 -Wall -Wextra tests\cockpit_test.c src\gpc_cockpit.c src\gpc_render.c src\gpc_physics.c src\gpc_exe.c src\gpc_assets.c -lm -o cockpit_test.exe
cockpit_test.exe bin\Data\CAR1.PES bin\Data\XTRACKA.PES bin\Data\GPEGA.EXE
```

The cockpit regression checks all eight panoramas, steering pan and wrap,
mirror clipping/reflection, instruments, wheel animation and reversed track
geometry. Repeat it with `CAR2.PES` and `CAR3.PES` for the other dashboards.

# Proof of concept

An installation of python 3 is required to run the proof of concept. Create a subdirectory called `grandprix` and put the original game in this directory before running `extract-sprites.py`. All sprites from all PCS (4 colors CGA) and PES (16 colors EGA) files in the grandprix directory will be unpacked to a new directory called `sprites`.

## The Cycles

A quick test reveals the proof of concept works for The Cycles as well, but there are some caveats:

- Each file contains a sprite called PAT!, which does not actually contain sprite data. To be investigated.
- The PAT! sprite may not extract properly on Windows since ! is not an allowed character for filenames
- The uncompressed content size reported in the header does not match the actual size obtained after decompression. The proof of concept issues a warning but will continue unpacking. Converting the advertised value and the real value to hexadecimal sheds some light on this issue. For example both values in _Unpacked content size mismatch: expected 8584449 but is 33533_ convert to 82FD01 and 82FD respectively.

# Compression

The compression is basically a run length encoding.

Every file starts with a header:
| offset | length | description
| ------ | ------ | -----------
| 0x00 | 4 | unpacked content length
| 0x04 | 4 | packed content length (should be filesize - header size)
| 0x08 | 1 | high nibble: 8 means the first step of the decompression must be skipped, low nibble: amnt = amount of run length markers, usually 10
| 0x09 | amnt | run length markers, defining an array RLM[0..amnt-1]

This information allows for the decompression of the contents, which follows immediately after the header. The decompression has to be done in two steps:

1. The series of bytes between two RLM[1] bytes has to be repeated n times, where n is the byte to be found after the second RLM[1] byte
2. RLM[n] is replaced by n times the byte following RLM[n]. There are exceptions for RLM[0] and RLM[2], as it does not make sense to repeat a given byte 0 or 2 times.
    - For RLM[0] the next byte indicates the amount to be repeated
    - For RLM[2] the next two bytes indicate the amount to be repeated

# Sprites

The content starts with an index of the sprites, each identified by a string of max 4 characters.

## Sprite index

| offset | length | description
| ------ | ------ | -----------
| 0x00 | 4 | unpacked content length (same as in header)
| 0x04 | 2 | amnt = amount of sprites
| 0x06 | 4 x amnt | sprite names
| 0x06 + 4 x amnt | 4 x amnt | sprite offsets (0x00 is the first byte after the sprite index)

## Sprite data

After the sprite index follows the sprite data. Individual sprites can be found by their offset, the length of the data is not specified but can be calculated from the width, height and amount of colors.
Sprites are defined by a sprite header followed by the actual sprite data.

### Sprite header

| offset | length | description
| ------ | ------ | -----------
| 0x00 | 2 | width in bytes. Multiply by 4 for CGA or 8 for EGA (4 monochrome layers for RGB and intensity) to get the width in pixels
| 0x02 | 2 | height
| 0x04 | 4 | these 4 bytes have an unclear function, to be investigated
| 0x08 | 2 | position on screen x-coordinate
| 0x0A | 2 | position on screen y-coordinate
| 0x0C | 4 | layer info, see below

#### Sprite layer info

Pixels are not always added from left to right and from top to bottom, in stead the order is presumably chosen to achieve the highest compression rate.

##### CGA 4 colours

- 0x00000000: pixels are stored horizontally
- 0x00100000: pixels are stored vertically, in columns of 4 pixels (1 byte contains 4 pixels)
- 0x00200000: pixels are stored vertically, in columns of 4 pixels, but interlaced (this is how CGA graphic cards work, it may be chosen to achieve performance in stead of a high compression rate)
- 0x00300000: difficult to explain, combination of two half-images which are also interlaced. see the proof of concept implementation.

##### EGA 16 colours

EGA graphic adapters store the image on screen as 4 monochrome color planes: red, green, blue and intensity. This is reflected in the sprite data, but to minimize the file size there are three optimisations implemented:

- Color planes containing all zeroes are omitted
- Color planes containing all ones are omitted as well but defined as background color
- If two or more colors share the same color plane information it is stored only once

Each of the 8 nibbles in the 32-bit layer_info value contains information on how to reconstruct each color plane.

- layer_info & 0xf0000000: not used
- layer_info & 0x0f000000: color(s) on layer 3
- layer_info & 0x00f00000: color(s) to suppress (color planes containing all zeroes)
- layer_info & 0x000f0000: color(s) on layer 2
- layer_info & 0x0000f000: background color (color planes containing all ones)
- layer_info & 0x00000f00: color(s) on layer 1
- layer_info & 0x000000f0: layer(s) stored vertically, in columns of 8 pixels
- layer_info & 0x0000000f: color(s) on layer 0

### Layer data

The sprite layer(s) are following the sprite header. In case of CGA there will be exactly 1 layer, in case of EGA there can be up to 4 layers (there is usually at least 1 layer, but theoretically it is possible to have no layers at all when there is only 1 background color).
The size in bytes of a layer can be calculated as `width x height / pixels_per_byte`. In CGA mode there are 4 pixels per byte, in EGA there are 8 since each layer is monochrome.

# Music

There are two files with a .BIN extension which contain the music, one tune per file. There is also one file with a .SND extension which contains two sounds. All music and sound files are uncompressed, the header of the .SND file is the same as for the sprites:

| offset | length | description
| ------ | ------ | -----------
| 0x00 | 4 | content length
| 0x04 | 2 | amount of sounds
| 0x06 | 4 x amnt | sound names
| 0x06 + 4 x amnt | 4 x amnt | sound offsets (0x00 is the first byte after the data header)

## Music data

This is work in progress. Generally speaking:

- Each note is represented as three bytes
- A series of notes can be repeated several times, each time in a different octave
- The sound generated by the game is a block wave in stead of a sine wave


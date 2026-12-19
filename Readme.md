# Grand Prix Circuit SDL

**2026/11/11 — SzJoakim93**

Grand Prix Circuit SDL is an SDL port of **Grand Prix Circuit** by Accolade Inc using Ghidra and Github copilot.

## Status

* There is no public release yet.

* Asset loader works
* Track loader works
* Physics works

## ToDo
* AI opponents
* Menu implementation
* Sound effects
* Music
* Cycles-international-grand-prix-racing compatibility

## Usage

### Run the game

Before running the game, copy the following asset files from the original game into the `Data` folder:

* `GPEGA.EXE` (used to load track data)
* `*.STM` files
* `*.PCS` files
* `*.PES` files
* `BLOCKOUT.SET`
* `SCORES`
* `TURBO.PCK`
* `VOICES.BIN`

Then start the game:

* **Windows:** Run `GrandPrix-SDL.exe`
* **Linux:** Run `./GrandPrix-SDL`

Alternatively, pass the path to your original `GPEGA.EXE` as the first argument.
The game still uses `FileFormat/physics.json` for its physics tables.
Automatic transmission starts in first gear; manual transmission starts in
neutral. Press G to toggle transmission, Space/X to shift up, and Enter/Z to
shift down. Press R to restart a race with the selected transmission.

The timing panel shows the current lap, its elapsed time and the previous lap
time. The clock starts when the car moves and freezes after the final lap or
when the car is totaled. Driving fast on grass wears down the car. A barrier
impact, engine failure or a full damage meter totals the car. Press R to race
again when the damage graphic appears.

The cockpit now displays animated steering, speed, RPM and damage. Circuit
scenery sits above the horizon and pans with the viewing direction. Both mirrors
render the road and track objects behind the car. Keep `XTRACKA.PES` and all eight
circuit `.PES` archives beside the selected `CAR*.PES` archive; these are required
for the cockpit and scenery. The mirror projection is an SDL approximation, not
yet an exact reproduction of the DOS mirror renderer.

### Controls

The game supports both keyboard and gamepad input.

| Keyboard     | Gamepad            | Action                                                           |
| ------------ | ------------------ | ---------------------------------------------------------------- |
| Up           | RT                 | Accelarate                                                       |
| Left / Right | D-pad / left stick | Steering left / right                                            |
| Down         | LT                 | Braking                                                          |
| A            | D-pad up           | Gear level up                                                    |
| B            | D-pad down         | Gear level down                                                  |
| Escape       | Start              | Open the pause menu                                              |

> **Note:** Gamepad button names may vary depending on the device. See the SDL joystick mapping below for the exact button numbers.

## Building

### Windows

1. Clone the repository.
2. Download a 32-bit MinGW toolchain:

   * [WinLibs](https://winlibs.com/#download-release)
   * Choose the MSVCRT runtime.
   * For retro computers, use MinGW 4.7.1:
     [MinGW 4.7.1](https://sourceforge.net/projects/mingwbuilds/files/host-windows/releases/4.7.1/32-bit/threads-win32/dwarf/)

     This is the last version that supports Windows 95.
3. Extract MinGW.
4. Download the SDL 1.2 development package:
   [SDL 1.2.15 for Windows](https://libsdl.org/release/SDL-1.2.15-win32.zip)
5. Copy the `include/SDL` folder into `MinGW/include` (copy the entire `SDL` folder, not only its contents).
6. Copy the contents of the SDL `lib` directory into `MinGW/lib`.
7. Copy `bin/SDL.dll` into the bin directory of the repository.
8. Open a command prompt in the repository root.
9. Run:

```bash
mingw32-make
```

10. Start the game with:

```text
cd bin
GrandPrix-SDL.exe
```

### Linux

1. Clone the repository.
2. Install GCC if it is not already installed:

```bash
sudo apt-get update
sudo apt install gcc
```

3. Install make if it is not already installed:
```bash
sudo apt install make
```

4. Install the SDL 1.2 development libraries:

```bash
sudo apt install libsdl1.2-dev
```

5. Navigate to the repository root.
6. Build the game:

```bash
make
```

7. Run the game:

```bash
./bin/GrandPrix-SDL
```

## SDL Joystick Controls

The SDL 1.2 port uses the first connected joystick or gamepad.

The D-pad or left analog stick can be used to control movement. These inputs are mapped to the corresponding arrow-key controls.

Joystick buttons are mapped as follows:

| Button | Keyboard |
| ------ | -------- |
| 0      | Space    |
| 1      | Ctrl     |

Button numbering follows the SDL 1.2 joystick API and may vary depending on the device and driver.

## Original Game Assets

The original game assets are **not included** in this repository. You must provide them from your own copy of the original MS-DOS game.

Please do not redistribute copyrighted game assets with this project.
# CTR Memory Engine

Find the memory addresses a 3DS game keeps its progress in, without any other tools: a memory engine for the 3DS, like Dolphin Memory Engine is for GameCube and Wii games. It looks inside a game running in the [Azahar](https://azahar-emu.org/) emulator and shows its memory by the addresses the 3DS itself uses: the ones [3DS Achievements](https://github.com/LiamTrader43/3ds-Achievements) definitions are written with.

It only reads Azahar's memory. It never changes the game.

## What it does

- **Search memory:** look for a value you can see (lives, coins, a counter) and narrow it down scan by scan, or start from "unknown" and keep what changed or didn't, for things you can't see.
- **Compare saves:** while the tool runs, it keeps a copy of the game's save every time the game saves. Compare two copies to see which bytes and bits changed, then **Find in memory** gives the 3DS address of that byte in the game's RAM, which changes as you play.
- **Browse memory:** memory at any 3DS address, with recently changed bytes lit up, and the values and bits that start at the selected byte.
- **Watch list**, always at the bottom: addresses you keep an eye on, lit up when they change. The **{ }** button turns one into a line for a game's `definitions.txt`.

Watch lists are kept per game in `watch\`, and save copies in `history\`, next to the program.

## Using it

1. Start Azahar and your game (your own dump; see [3ds.hacks.guide](https://3ds.hacks.guide/) for dumping games).
2. Open `CTR-Memory-Engine.exe`. The top right shows when it's connected and which game is running.
3. The **Guide** walks through finding a number, a hidden flag, and a change in the save.

It works with Azahar, and should work with the emulators it comes from (Citra, Lime3DS). Windows 10 or 11.

## Building

Visual Studio 2026 with C++ and CMake:

```
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release
```

`build\Release\CTR-Memory-Engine.exe` is the app. `cmecheck.exe` runs the same code from a console (`cmecheck status`, `read`, `scan`, `saves`, `findsave`, `tables`), for testing.

## How it reads the game

Azahar keeps a page table for the running game: one pointer into its own memory for every 4 KB page of the 3DS's address space. The tool finds that table by its shape (nothing mapped below `0x00100000`, the game's code at `0x00100000`, its heap at `0x08000000`), so every 3DS address can be read directly. The running game's title ID comes from the settings file Azahar writes for it (`config\custom\<TitleID>.ini`), or from Azahar's log.

## Credits

[Dear ImGui](https://github.com/ocornut/imgui) by Omar Cornut (MIT, `third_party/imgui/LICENSE.txt`) for the interface.

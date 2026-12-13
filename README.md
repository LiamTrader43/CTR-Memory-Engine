# CTR Memory Engine

**Find where a 3DS game keeps its progress, with nothing else installed.**

CTR Memory Engine looks inside a game running in the [Azahar](https://azahar-emu.org/) emulator and shows its memory by the addresses the 3DS itself uses: the same addresses [3DS Achievements](https://github.com/LiamTrader43/3ds-Achievements) definitions are written with. Search for a value, compare two saves, browse memory, change values to see what they do, find pointers to values that move, and turn what you find into an achievement, all in one window. It's a memory engine for the 3DS, the way Dolphin Memory Engine is one for GameCube and Wii games.

It changes the game's memory only when you change a value yourself, and it never touches your save files.

<img src="assets/screenshots/search.png" alt="CTR Memory Engine connected to Ocarina of Time 3D: a first scan for the value 224 has left 1,328 addresses, listed with their value now, at the last scan and in hex, each with buttons to watch it or show it in memory; below, the watch list holds the game's max health, game mode and play state pointer" width="100%">

## Features

### Search memory

Look for a number the game keeps, like lives, coins or a timer. Search for its value, change it in the game, and search again until only a few addresses are left. For things you can't see, such as a flag or a boss beaten, start from **Unknown** and keep the addresses that **Changed** or stayed **Unchanged**. Every result shows its value live, and one click adds it to the watch list.

You choose what to search (code and static data, heap, linear memory, or everything), the value's size (1, 2 or 4 bytes, signed for numbers that can go below zero, or a float), and how to compare it: equals, changed, went up or down (by a given amount), bigger, smaller or between. For flags, which often share a byte with other flags, **A bit turned on** and **A bit turned off** keep the bytes where one did, and the results show which bits changed. **Undo** takes back the last scan if you changed the game at the wrong moment.

### Compare saves

<img src="assets/screenshots/compare-saves.png" alt="Compare saves for New Super Mario Bros. 2: Azahar's save folder for the game, the file BigRedSave.dat with two copies picked as Before and After, and a table of the 3 bytes that changed with their old and new values, which bits went on or off, and for the first one the 3DS address it was found at in memory" width="100%">

While CTR Memory Engine is open, it keeps a copy of the game's save every time the game saves. Do one thing in the game between two saves, then compare the copies: the bytes that changed, and which bits went on or off, show where the game records it. Games usually save exactly the things achievements are about.

**Find in memory** then finds the save's copy in the game's RAM and gives the 3DS address of that byte. That address changes as you play, so achievements don't wait for the game to save.

### Browse memory

<img src="assets/screenshots/browse-memory.png" alt="Browse memory at 0x00587990 in Ocarina of Time 3D: a hex view with column numbers and text, the byte at 0x0058799A selected, and a side panel with its value as 1, 2 and 4 bytes and as a float, each with a watch button, and its bits shown as eight boxes" width="100%">

See the memory at any 3DS address. Bytes light up when they change, and the panel on the side shows the values and bits that start at the selected byte, ready to watch or change.

**Find** looks through all of the game's memory for text, such as a player name or a save's magic word like `ZELDAZ`, in plain or UTF-16 text, or for hex bytes like `5A 45 4C`. It shows the first match outlined and steps through the rest.

### Change values

<img src="assets/screenshots/change-values.png" alt="Changing values in Ocarina of Time 3D: in the watch list, the Rupees value is open for editing with 500 typed in, and Time of day is frozen, its value and lock shown in blue; above, Browse memory at 0x005879A0 with the selected byte's values and bits, which can be changed too" width="100%">

The quickest way to be sure an address is the right one is to change it and watch the game. Click a value in the watch list, in the search results or in Browse memory's side panel, type a new one and press Enter: the game uses it straight away. In Browse memory, click a bit to turn it on or off, which is handy for flags.

Press the lock on a watched value to freeze it. CTR Memory Engine then writes it back whenever the game changes it, so you can keep a counter from running out, or hold a flag on and see what it opens. Press the lock again to let it go. Values you type are checked against their size first: 1 byte takes -128 to 255, for example, and -1 is stored as 255.

### Find pointers

<img src="assets/screenshots/find-pointers.png" alt="Find pointers in Mario Kart 7: the address 0x14137414 (Toad Circuit's best Time Trial time), 1 level, offsets up to 0x2000; 4 chains found, listed with where each leads now and the value there, and a row to narrow them down by a new address or a value; the watch list follows two chains, [0x006673C8] + 0x1E70 for the Toad Circuit time and [0x006673C8] + 0x1D64 for the save's SSDC magic" width="100%">

Things a game creates while it runs, like its save data or the current level, can be at another address every time it starts. A pointer chain from the game's static data, such as `[0x006673C8] + 0x1E70`, finds them again wherever they land.

Give Find pointers an address (the link button in the watch list sends one there) and it lists every chain that leads to it. You choose how many pointers a chain may go through and the largest offset to allow. Then restart the game, find the value again, and keep only the chains that still lead to it. Watched chains are followed live, and their definitions lines follow the pointers too (`rc:I:0xX006673c8_0xH001e70...`).

### Watch list and definitions lines

<img src="assets/screenshots/definitions-line.png" alt="The definitions-line maker for the watched max health address: ID HEART_OF_GOLD, name Heart of Gold, description Have 20 heart containers, 10 points, unlocks when it is at least 320; below it the finished line, HEART_OF_GOLD 0x0058799A 2 >=320 Heart of Gold | Have 20 heart containers. | 10, with a Copy button" width="100%">

The watch list stays at the bottom of the window, whatever you're doing. Values flash when they change, and you can rename entries to keep track of what they are. The **{ }** button turns a watched address or pointer chain into a ready-made line for the game's `definitions.txt`: give it a name, a description, points and the value that unlocks it, then copy it. For a flag, choose **has bit** and the bit's number: the line checks just that bit (`rc:0xP0058884a=1` for bit 3).

## Getting started

You need:

- Windows 10 or 11 (64-bit)
- [Azahar](https://azahar-emu.org/), with your own dump of the game ([3ds.hacks.guide](https://3ds.hacks.guide/) explains how to dump your games)

Then:

1. Download `CTR-Memory-Engine.exe` from the [Releases](https://github.com/LiamTrader43/CTR-Memory-Engine/releases) page. It's a single file with nothing to install. Put it in a folder of its own: it keeps its watch lists (`watch\`) and save copies (`history\`) next to itself.
2. Start Azahar and load your game.
3. Open CTR Memory Engine. The badge at the top right turns green and shows the game's name.

The built-in **Guide** walks through everything below.

## Finding an address

**A number you can see** (lives, coins, a counter)

1. In **Search memory**, choose **Equals**, type the number you see, and press **First scan**. Try 1 byte for small numbers, 2 or 4 bytes for bigger ones.
2. Change the number in the game, type the new value, and press **Next scan**. Repeat until a few addresses are left.
3. Watch them and check they follow the game. To be sure, change one: click its value and type another, and the right address changes what the game shows.

**Something you can't see** (a flag, a boss beaten, a door opened)

1. Start with **Find: Unknown (compare later)**, 1 byte.
2. Do the thing, then keep the ones that **Changed**. Wait, or do something unrelated, and keep the ones that are **Unchanged**. Repeat.
3. Or use the save file instead.

**From the save file**

1. Leave CTR Memory Engine open while you play, and save in the game.
2. Do the thing, then save again.
3. In **Compare saves**, pick the two copies and look at what changed.
4. **Find in memory** gives the live 3DS address of a changed byte.

**When the address moves**

1. Restart the game and check the watched address still holds the value. If it doesn't, the game puts it somewhere else each time, and you need a pointer.
2. Press the link button on the address in the watch list, then **Find pointer chains**.
3. Restart the game, find the value's new address the same way as before, and keep the chains that lead there. Repeat until a few are left.
4. Watch one of them: the watch list and its definitions line follow the pointers.

**Making it an achievement**

1. Press **{ }** on the address in the watch list and fill in the line.
2. Add the line to the game's `definitions.txt` and try it on your 3DS with 3DS Achievements.
3. Make sure it can't unlock by itself: on the title screen, with a new save, or after loading another save file. [Adding a game](https://github.com/LiamTrader43/3ds-Achievements/blob/main/docs/adding-a-game.md) and [Finding addresses](https://github.com/LiamTrader43/3ds-Achievements/blob/main/docs/finding-addresses.md) in the 3DS Achievements repository explain the format and the checks in full.

## Good to know

- **Some addresses move.** Things the game creates while it runs can land somewhere else every time it starts. Restart the game and check your address still holds the value, and if it doesn't, use **Find pointers**. Addresses in the game's static data (below `0x08000000`) never move.
- **Title screens can fool you.** Many games keep a placeholder save in memory before you pick a file, so an achievement can unlock on the title screen. Check there before sharing a line.
- **Changing values changes the game.** A save made afterwards keeps the change, so back up your save before experimenting, and a value the game doesn't expect can make it misbehave or crash. Changes to the game's code (rather than its data) may not take effect, since Azahar translates code before running it.
- **Aligned only** is on by default: values almost always sit at an address divisible by their size, and searching only those is faster.

## Troubleshooting

| The app says | What to do |
|---|---|
| Azahar isn't running | Start Azahar. CTR Memory Engine finds it by itself. |
| Start a game in Azahar | Load a game. The game's memory is found a moment after it starts. |
| Can't read Azahar | Windows refused access. Run both programs the same way: neither, or both, as administrator. |
| Values can't be changed | Windows only lets CTR Memory Engine read Azahar. Run both programs the same way: neither, or both, as administrator. |
| No save folder yet | Save once in the game. For a game that saves somewhere unusual, press **Change** and type the folder. |
| Not in memory (Compare saves) | The game keeps its save in another form in memory, or not at all. Use **Search memory** for that value instead. |
| No chains lead there (Find pointers) | Try 2 or 3 levels, or a larger offset. If the address is below `0x08000000`, it doesn't need a pointer. |

## How it works

Azahar keeps a page table for the running game: one pointer into its own memory for every 4 KB page of the 3DS's address space. CTR Memory Engine finds that table by its shape (nothing below `0x00100000`, the game's code at `0x00100000`, its heap at `0x08000000`) and reads every 3DS address through it, so the addresses you see are the ones the 3DS uses, not ones that change every time the emulator starts. The running game's title ID comes from the settings file Azahar writes when a game starts, and the save folder from Azahar's own folders.

Find pointers reads the game's memory once, lists every 4-byte value that points into it, and works backwards from your address: which places hold a value up to the largest offset below it, which hold one below those, and so on. A place in the game's static data ends a chain. Even a big game takes well under a second.

It should also work with the emulators Azahar comes from (Citra, Lime3DS); it's tested with Azahar.

## Building

Visual Studio 2026 with C++ and CMake:

```
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release
```

`build\Release\CTR-Memory-Engine.exe` is the app. `cmecheck.exe` runs the same code from a console (`cmecheck status`, `read`, `write`, `follow`, `scan`, `pointers`, `saves`, `findsave`, `tables`, and `selftest`, which checks the scanner against the running game), for testing against a running Azahar.

## Credits

- [Dear ImGui](https://github.com/ocornut/imgui) by Omar Cornut (MIT, see `third_party/imgui/LICENSE.txt`) for the interface
- [Dolphin Memory Engine](https://github.com/aldelaro5/dolphin-memory-engine), the GameCube and Wii tool this one is named after

## License

GPLv3; see [LICENSE](LICENSE). Dear ImGui, in `third_party/imgui`, keeps its own MIT license.

CTR Memory Engine is an unofficial fan project, not affiliated with Nintendo or the Azahar project. Nintendo 3DS is a trademark of Nintendo.

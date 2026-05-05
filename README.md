# R36U Native Games & Apps

A collection of native games and applications for the **R36 Ultra** handheld console running **ArkOS 4.4**, built with SDL2.

## Games & Apps

| Name | Description |
|------|-------------|
| snake | Classic snake game |
| pong | Pong |
| wordle | Wordle puzzle |
| sudoku | Sudoku puzzle |
| maze / mazing | Maze games |
| 15_puzzle / number_slide | Sliding number puzzles |
| dots&dashes | Dots and dashes game |
| memory_puzzles | Memory card game |
| water_sort | Water sort puzzle |
| calculator | Calculator app |
| terminal | Terminal app |
| video_player | Video player |
| control_mapper | Gamepad control mapper |
| devtty1 | TTY1 dev utility |

## Building

Each game is compiled on an ARM Linux machine (or cross-compiled) with SDL2:

```bash
g++ -O3 -std=c++17 game.cpp ark_engine.cpp -o game -lSDL2 -lSDL2_ttf -lSDL2_mixer -lm
```

See the `README.md` inside each game folder for its exact build command.

## Installation on R36U (ArkOS 4.4)

The R36U uses two SD cards. Games live on the **easyroms** partition (SD2).

### 1. Copy game files to the SD card

Place the compiled game binary and any assets (fonts, images, sounds) in a folder anywhere on the easyroms partition. A clean convention is:

```
easyroms/
└── roms/
    └── NativeGames/
        ├── snake/
        │   └── snake          ← compiled binary
        ├── pong/
        │   └── pong
        └── ...
```

You can use any folder name and location — the `.sh` launcher will point to wherever you put them.

### 2. Create a launcher `.sh` script in the Ports folder

For each game, create a shell script inside the **Ports** folder:

```
easyroms/
└── roms/
    └── ports/
        ├── Snake.sh
        ├── Pong.sh
        └── ...
```

**Template for `Snake.sh`:**

```bash
#!/bin/bash

# Full path to the folder containing the game binary
GAMEDIR="/roms/NativeGames/snake"

cd "$GAMEDIR"
./snake
```

> **Note:** Inside ArkOS, the easyroms partition is mounted at `/roms`. So `easyroms/roms/NativeGames/snake` becomes `/roms/NativeGames/snake` on the device.

### 3. Make the script executable

If editing on a Linux/Mac machine:

```bash
chmod +x Snake.sh
```

On the device itself via SSH or the terminal app:

```bash
chmod +x /roms/ports/Snake.sh
```

### 4. Launch from EmulationStation

Ports appear under the **Ports** section in EmulationStation. Scroll to the game and press A to launch.

## Tips

- Use `ark_engine` (included in this repo) as a helper library for input, audio, and display on ArkOS.
- The screen resolution on the R36U is **640×480**. Design your SDL2 window accordingly.
- If a game does not launch, SSH into the device and run the `.sh` script manually to see error output:
  ```bash
  bash /roms/ports/Snake.sh
  ```

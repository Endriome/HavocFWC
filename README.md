# Havoc Frame Window Counter

A Geode mod for Geometry Dash 2.2091 (Windows, Geode 6.2.1+) that counts the frame window of every click in an Eclipse `.gdr2` replay, in the style of NaN GD's videos.

## Getting the .geode file

1. Create a GitHub repository and upload everything in this folder, including `.github`.
2. Open the **Actions** tab, wait for **Build mod** to finish, and open the run.
3. Download **havoc-frame-window-counter** under Artifacts and unzip it.
4. Put the `.geode` file in `Geometry Dash/geode/mods` and restart the game.

With the Geode SDK installed, `geode build` does the same locally.

## How a window is measured

The mod plays the macro once and records the player's position on every tick. For each press and release it then loads a savestate from just before it, moves only that input earlier or later, and lets the game run on. If the player is alive when the next input of the same kind is due, that timing works. The window is the unbroken stretch of working timings around the original one.

- A press that fails alone is tried again with its release moved along with it. Other inputs in the way are pushed along too, so clicks close together don't limit each other.
- With Recovery Check on, a timing counts if the next click can still be made from there, up to 20 frames earlier or later than the macro has it. That goes for timings where doing nothing different would kill you, too.
- Inputs that never kill the player either way are not counted. Neither are windows over 30 frames.
- Every savestate is first checked against the recorded run. If the game doesn't repeat itself, which happens with random triggers, the input is reported as not counted instead of guessed.

| Row | Window in 240ths of a second |
| --- | --- |
| 0-1 | up to 1 |
| 1-2 | over 1, up to 2 |
| 2-3 | over 2, up to 3 |
| 3-4 | over 3, up to 4 |
| 5-7 | over 4, up to 7 |
| 8-10 | over 7, up to 10 |
| 11-18 | over 10, up to 18 |
| 19-23 | over 18, up to 23 |
| 24-30 | over 23, up to 30 |

## .fwc files

A `.fwc` file holds a macro's inputs and its measured windows, so it plays back without the original replay or a new scan. They live in the mod's save folder under `counters` (the **Folder** button opens it). The layout is in `src/fwc.cpp`.

## Video editor

`src/edit.cpp` holds the project and builds the FFmpeg commands, and the preview and the finished video come from the same ones. Text is drawn by the game with its own fonts and laid over the video as pictures. The project is saved as you go in `edit.txt` in the mod's save folder.

## FFmpeg

**Get FFmpeg** downloads the 7.1.1 essentials build from [gyan.dev's GitHub](https://github.com/GyanD/codexffmpeg/releases/tag/7.1.1), checks its SHA-256 and keeps only `ffmpeg.exe`.

## Swift clicks

Each `!` after a window is one more click in the same frame, meaning within 1/240 s of the first one at any TPS. Only presses of the jump button count. A window has its marks even if the other clicks in that frame were too wide to be counted.

## Precision

The bottom left shows the percent of the level's difficulty met so far, and under it the precision needed so far in σ/s. Precision is [NaN GD's model](https://nandl.pages.dev): the consistency at which the level would take 24 hours to beat on average, with 0.5 s added per attempt for respawning and without the optional nerve, fatigue and CPS modifiers. The percent weighs each click by -ln(chance of hitting it) at the level's final precision.

## Credits

Counter style after [NaN GD](https://www.youtube.com/@NaN_GD). Playback follows the frame numbering used by [Eclipse Menu](https://eclipse.menu).

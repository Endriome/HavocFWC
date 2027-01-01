# Havoc Frame Window Counter

Load an **Eclipse** replay and see how many frames you'd have for every click in it.

1. Open the level the replay was made for and press the Havoc button, on its page or in the pause menu (or **F7** while playing). It's on the home screen too.
2. Pick a replay from the dropdown and press **Scan**.
3. Press **Play** to watch it, or **Record** to save it as a video. Both let you choose the speed and whether the counter and hitboxes show.

During a replay the top right shows each counted click: its window, what Hz frame perfect that is, the time you had, and the precision it added. The bottom left shows how much of the difficulty you've been through, with the running precision score under it.

A **!** after a number means more than one click in the same frame: **1!** is two clicks, **1!!** is three.

The **Clicks** tab lists every click, and **Options** turns each part of the screen on or off.

TPS is read from the replay. Frames are always 240ths of a second, so a 2304 TPS macro can show windows like 0.5.

**Save .fwc** keeps a counter as a file with the replay and its results inside. It shows up under **Saved .fwc** in the dropdown, ready to play. Put .fwc files from other people in that folder to load them.

Each counted click rings a bell, higher for easier ones. 1-frame clicks and several clicks in one frame toll a heavier bell. **Bell sounds** in Options changes them.

The **Editor** tab joins and trims videos, adds text and sounds, and exports the result to your video folder.

Recording and editing need **FFmpeg**. Press **Get FFmpeg** in Options to download it, or choose your own ffmpeg.exe in the mod's settings. Recordings have the level's song and the bells, but not the level's sound effects.

Turn off Physics Bypass, speedhack and the replay bot in Eclipse while using this. Replays are always run in test mode, so they never count as completions.

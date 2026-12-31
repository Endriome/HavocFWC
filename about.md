# Havoc Frame Window Counter

Load an **Eclipse** replay and see how many frames you'd have for every click in it.

1. Open the level the replay was made for, then pause.
2. Press the ring button (or **F7** while playing).
3. Pick a replay and press **Scan**.
4. Press **Play** to watch it with the counter, or **Record** to save it as a video.

During a replay the top right shows each counted click: its window, what Hz frame perfect that is, the time you had, and the precision it added. The bottom left shows how much of the difficulty you've been through, with the running precision score under it.

The **Clicks** tab lists every click, and **Options** turns each part of the screen on or off.

TPS is read from the replay. Frames are always 240ths of a second, so a 2304 TPS macro can show windows like 0.5.

Recording needs **ffmpeg.exe**. Choose it in the mod's settings. Videos contain the level's song but not sound effects.

Turn off Physics Bypass, speedhack and the replay bot in Eclipse while using this. Replays are always run in test mode, so they never count as completions.

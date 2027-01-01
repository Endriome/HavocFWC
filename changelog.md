# v1.3.0
- Slow motion: watch or record a replay at 0.05x to 1x. **F8** and **F9** change the speed while you watch
- New click bells: easy clicks ring high and light, hard ones low, and 1-frame and swift clicks toll a reaper's bell. Pick other sounds or your own files with **Bell sounds** in Options
- Recordings now have the bells in them
- Play and Record ask how it should look: counter, hitboxes, bells, the level's own progress bar, song, speed, video size and FPS
- Replays can be watched or recorded without the counter, and then don't need a scan
- Video editor: join and trim clips, change their speed, add text and sounds, and export the result
- Open the mod from the home screen and from a level's page
- New logo: a blended color wheel around a frame-perfect ring, and the pause menu button is now in the row with the others

# v1.2.2
- Swift clicks: a click's number gets a **!** for every extra click in the same frame, so **1!** is two clicks in one frame and **1!!** is three. Shown on the rings, the click card and the Clicks tab, and works with scans and .fwc files you already have
- Numbers of clicks in the same frame are listed under each other instead of overlapping

# v1.2.1
- Replays are now a dropdown in the middle of the menu, and the menu fits every screen shape
- Save counters as **.fwc** files and play them back later without the original replay or a new scan
- Get FFmpeg button in Options that downloads it for you
- Less lag: lighter ring markers, no level drawing during a scan, and lighter playback of replays above 240 TPS
- Scans reuse results they already have and stop each test as soon as the outcome is clear
- Fewer clicks left out because the game didn't repeat itself
- Recovery check is no longer too strict above 240 TPS
- Older scans are measured again

# v1.2.0
- New menu with replay, clicks and options tabs, and a timeline of every click
- Precision counter, using NaN GD's published formula, with the percent of the difficulty so far above it
- Click card in the top right: window, Hz, time and precision for each counted click
- Click sounds that ring deeper for tighter windows
- Export results to a spreadsheet file
- Fixed spam clicks being counted as 1 frame just because their neighbours were close
- Recovery check: a timing only counts if the next click can still be made
- Fixed the percentage running fast on macros above 240 TPS

# v1.0.1
- Fixed the pause menu button not appearing

# v1.0.0
- First version

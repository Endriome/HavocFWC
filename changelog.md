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

**More than twice the FPS in one extremely object-heavy level, and an optional fix for GD 2.2's rounding errors on moving objects.**

## New

- **Much faster object-heavy levels:** the game now loads the next visible objects from memory early instead of waiting for each one, and the multi-core object moving does more of its work on the helper cores.
- **Precise moving and rotating objects** (off by default): GD 2.2 rounds the positions and angles of rotating and scaling objects on every physics step, so they slowly drift. This keeps them exact. **It is the only setting that changes gameplay slightly.** Macros can fail with it on, and please keep it off for leaderboard or demon list completions.
- **Faster startup** (off by default): unpacks GD's save files on several cores while the game starts. Saves are only read, never written.
- **Faster level loading** (off by default): less waiting while a level loads with VSync or an FPS cap.

Both loading features are new and only lightly tested. Try them if you like, and please report problems.

## Measured gains

| Level | FPS off | FPS on | Gain |
|---|---|---|---|
| WHAT | 435 | 926 | +113% |
| Golden Future II | 424 | 685 | +62% |
| Skeletal Shenanigans | 1,474 | 1,772 | +20.2% |
| Future Funk | 2,905 | 3,017 | +3.8% |

**Most levels gain much less than the first two:** 3-7% in the ordinary levels measured so far. One PC (Ryzen 5 5600X, RTX 5060), with Mega Hack installed. AMD and Intel graphics haven't been tested. How this was measured is in the [README](https://github.com/Lubama8185/turbo-dash#results).

## Good to know

- The mod now loads earlier while the game starts, which Faster startup needs. If GD doesn't start after updating, please remove the mod and open an issue.
- On Android nothing new was added. Android support is still experimental and hasn't been tested on a real phone.

## Install

Download `lubama8185.turbo-dash.geode` below and put it in `Geometry Dash\geode\mods` (on Android, add it in the [Geode Android launcher](https://github.com/geode-sdk/android-launcher)). Requires Geometry Dash 2.2091 and Geode 6.1.0. Geode installs the Async Load API dependency for you.

If something looks wrong, every feature has its own setting. Turn off the newest ones first, then please open an issue with your Geode log.

Made by Claude (Anthropic's AI model) with Lubama8185.

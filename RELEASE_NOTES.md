**Up to 22% more FPS on Windows, a fix for song triggers, and experimental Android support.**

## New

- **Skip graphics driver waits:** GD's shader effects (and Mega Hack, at the end of every frame) kept asking the graphics driver for values the game already knows, and the game had to stop until the driver caught up. The mod now answers from memory. This is the feature that helps most.
- **Faster batch drawing:** fewer driver calls for each batch of sprites. A small gain.
- **Test all features in one run** (off by default): compares the features on and off within one run and writes the result to the Geode log.
- **Android (experimental):** the features that don't depend on the Windows version of the game now also run on Android. **Not tested on a real phone yet.**

## Fixed

- **Song triggers starting from 0:00:** when a song trigger switched to another song, it could start from the beginning instead of the time set in the trigger. If you use v1.0.0 or v1.1.0-beta.1, please update.

## Measured gains

| Level | FPS off | FPS on | Gain |
|---|---|---|---|
| Skeletal Shenanigans | 1,421 | 1,739 | +22.4% |
| WHAT | 456 | 527 | +16.0% |
| Tidal Wave | 2,668 | 2,842 | +6.5% |
| Anathema | 2,322 | 2,449 | +5.5% |
| Future Funk II | 2,360 | 2,443 | +3.5% |

One PC (Ryzen 5 5600X, RTX 5060), with Mega Hack installed. Without Mega Hack, expect less in levels like Tidal Wave and Anathema. AMD and Intel graphics haven't been tested. How this was measured is in the [README](https://github.com/Lubama8185/turbo-dash#results).

## Install

Download `lubama8185.turbo-dash.geode` below and put it in `Geometry Dash\geode\mods` (on Android, add it in the [Geode Android launcher](https://github.com/geode-sdk/android-launcher)). Requires Geometry Dash 2.2091 and Geode 6.1.0. Geode installs the Async Load API dependency for you.

If something looks wrong, every feature has its own setting. Turn off "Skip graphics driver waits" first, then please open an issue with your Geode log.

**On Android,** any report helps: crashes, glitches, FPS before and after, or "everything works". Please include your phone model.

Made by Claude (Anthropic's AI model) with Lubama8185.

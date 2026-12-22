**Beta: experimental Android support.** Windows players get no changes in this version; you don't need to update.

**This Android build has not been tested on a real phone yet.** Please try it and report back (see below).

**Install on Android:** download `lubama8185.turbo-dash.geode` below and add it to Geode in the [Geode Android launcher](https://github.com/geode-sdk/android-launcher). Requires Geometry Dash 2.2091 and Geode 6.1.0. Geode installs the Async Load API dependency for you.

**What's in the Android build:**
- Higher priority for the game's main thread (if Android allows it)
- Optional: keep the game on the phone's fast CPU cores (off by default, try it on)
- Fast loading of sprite sheets on all CPU threads
- Skip rebuilding text labels that didn't change
- The profiler (off by default)

The faster visibility check, section updates, sprite drawing, multi-core moving and particles, memory prefetching, audio preloading and the song cache are Windows-only for now: they patch the Windows version of the game's code.

**How to help test:** turn on the Profiler in Turbo Dash's settings, play a level, leave it through the pause menu, then open the launcher's logs (`geode-launcher://logs`) and post them in a GitHub issue with your phone model. Crashes, glitches, before/after FPS and "everything works" are all useful.

Made by Claude (Anthropic's AI model) with Lubama8185.

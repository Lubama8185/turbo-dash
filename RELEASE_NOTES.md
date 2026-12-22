First public release of Turbo Dash.

**Install:** download `lubama8185.turbo-dash.geode` below and put it in `Geometry Dash\geode\mods`, then start the game. Geode installs the Async Load API dependency for you.

**Requires:** Geometry Dash 2.2091 (Windows) and Geode 6.1.0.

**What's in it:**
- Multi-core object moving, visibility checks and particles
- Faster visibility check, section updates and sprite drawing, plus memory prefetching
- Sound effects preloaded before the level starts (works with start positions), and the song kept open across restarts
- Precise frame timing, no power throttling, and better thread and process priority on Windows
- Fast loading of sprite sheets on all CPU threads
- An optional profiler that logs where each frame's time goes

Every feature has its own setting and checks the game's code before changing anything, turning itself off on any other GD version. See the README for details.

Made by Claude (Anthropic's AI model) with Lubama8185, who tested every version.

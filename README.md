# Turbo Dash

A [Geode](https://geode-sdk.org) mod that makes Geometry Dash run faster on Windows (and, as an experimental beta, Android), **without changing how the game looks or plays**. No textures, effects or physics are changed (one optional accuracy fix does change physics slightly; it is [off by default](#optional-accuracy-fix)). It makes the game's own work cheaper: it skips needless waits for the graphics driver, spreads heavy work across CPU cores, waits less on RAM and skips work whose result wouldn't change.

**How much it helps depends on the level:** more than twice the FPS in one extremely object-heavy level, 62% more in another and 20% in a shader-heavy one, but only 3-7% in most others we measured. See [Results](#results).

contact me for bugs and stuff: lucascao8185@gmail.com

my in-game name: gdlubama

> Turbo Dash was written by **Claude**, Anthropic's AI model, working with [Lubama8185](https://github.com/Lubama8185): Claude reverse-engineered the game's code, wrote the mod and its tests, and tuned each feature from profiler logs of real play sessions; Lubama8185 tested every version in game.

> **Only for Geometry Dash 2.2091.** Several features replace pieces of the game's code. Each one first checks that the game's code is byte-for-byte what it expects; if it isn't (another GD version, or another mod changed the same code), that feature turns itself off and the game runs its own code instead.

## Requirements

- Geometry Dash **2.2091** on Windows (Steam), or on Android for the beta (see below)
- Geode **6.1.0**
- [Async Load API](https://geode-sdk.org/mods/dankmeme.async-load-api) (installed automatically as a dependency)

## Install

Download `lubama8185.turbo-dash.geode` from the [latest release](../../releases/latest) and put it in:

```
Geometry Dash\geode\mods
```

Then start the game. All settings are in Geode's mod list: Turbo Dash → settings (gear icon).

## What it does

### Smoother frames

| Setting | Default | What it does |
|---|---|---|
| Precise frame timing | On | Asks Windows for a 1 ms timer so GD's frame limiter wakes up on time. Fixes uneven frame pacing. |
| Block power throttling | On | Stops Windows from putting GD into Efficiency Mode or slowing its timer when it isn't focused. |
| Game thread scheduling | On | Registers GD's main thread with the Windows multimedia scheduler, so background apps interrupt it less. |
| Above-normal process priority | On | Slightly more CPU priority than background programs (Above Normal, not High). |
| Use the fast GPU | Off | Laptops with two graphics chips only: runs GD on the dedicated GPU. |
| Low input delay frames (experimental) | Off | Makes the CPU wait for the GPU each frame when FPS is below about 500. Off by default: on a fast GPU it costs FPS without lowering delay. |

### Faster gameplay

| Setting | Default | What it does |
|---|---|---|
| Skip graphics driver waits | On | GD's shader effects (and Mega Hack, at the end of every frame) ask the graphics driver for values the game already knows, and the game stops until the driver has caught up. This answers from memory instead, and keeps checking some answers with the driver. The feature that helps most. New in v1.1.0. |
| Faster batch drawing | On | Draws a batch of sprites with about 4 driver calls instead of 9. Small gain. New in v1.1.0. |
| Faster visibility check | On | Replaces the game's "which objects are on screen" loop with an equivalent one that skips 4–5 function calls per object, and refreshes moved objects' on-screen boxes inline. |
| Multi-core visibility check | On | Splits that check across CPU cores when 4096+ objects are near the camera. Same result as one core. |
| Multi-core object moving | On | Moves big groups of objects (2048+, from move/rotate/follow triggers) on several cores at once. Since v1.2.0, the helper cores also find out which objects changed level section. |
| Multi-core particles | On | Updates particle systems on several cores when the level has 3000+ live particles. |
| Memory prefetching | On | While moving objects, checking visibility and restarting, asks the CPU to load the next objects from RAM early. Since v1.2.0 also while updating the visible objects, which helps most in object-heavy levels. Doesn't change what the game does, only when memory is read. |
| Skip unneeded section updates | On | Does the game's "did this object move into a new level section?" check inline and only calls the game when it really changed. |
| Faster sprite drawing | On | While one sprite is prepared for drawing, the next sprites' memory is already on its way. Same calls in the same order. |
| Skip unchanged text | On | Text labels (like the percentage) are only rebuilt when their text changes. |

### Loading and restarts

| Setting | Default | What it does |
|---|---|---|
| Fast loading | On | Loads all sprite sheets on every CPU thread at once, so the game starts faster. Turns itself off if Blaze is installed. |
| Faster startup | Off | Unpacks GD's two save files at the same time on other CPU cores while the game starts, and skips short waits on the loading screen. Saves roughly 0.3 seconds on our test PC with 76 MB of saves. Your saves are only read, and GD uses the result only if it matches the file exactly. New in v1.2.0 and only lightly tested. |
| Faster level loading | Off | Creates more of a level's objects per frame while it loads, which cuts waiting with VSync or an FPS cap. We saw no clear difference without a cap. New in v1.2.0 and only lightly tested. |
| Load level audio first | On | Loads every sound effect used by SFX triggers before the level starts (from the start position on), instead of freezing the first time each one plays. |
| Keep song loaded on restart | On | Keeps the level's song open across deaths and restarts instead of reopening it each time (saves a 20–30 ms freeze). |
| Keep Bismuth full-quality | On | If Bismuth is installed, turns off its "sprite meshes" option once, since it makes spike edges look jagged. |

### Optional accuracy fix

| Setting | Default | What it does |
|---|---|---|
| Precise moving and rotating objects | Off | Fixes rounding errors that GD 2.2 adds up 240 times per second: positions of objects moved by rotate, scale and advanced follow triggers, the angles of rotating objects, and the clock of moves longer than about a minute. New in v1.2.0. |

**This is the only setting that changes gameplay.** Objects can end up in slightly different places, macros recorded without it can fail, and some levels may have been verified with the errors. Keep it off for leaderboard or demon list completions. It isn't an FPS feature.

### Testing tools

| Setting | Default | What it does |
|---|---|---|
| Profiler | Off | Measures where each frame's time goes (physics, triggers, visibility, drawing, particles, restarts) and writes a summary plus the slowest frames to the Geode log when you leave a level. Costs a few percent FPS while on. |
| Profiler: per-object counts | Off | Extra counters for diagnosis. Slows the game down a lot while on. |
| Test all features in one run | Off | Compares "all off" and "all on" within one run by switching about every 15 ms, and writes the result to the Geode log when you leave the level through the pause menu. Use an uncapped FPS, and turn it off for normal play. |

## Android (experimental beta: testers wanted)

Turbo Dash v1.1.0 and later also run on Android through the [Geode Android launcher](https://github.com/geode-sdk/android-launcher). **It has not been tested on a real phone yet**, so expect rough edges and please report how it goes.

What the Android build includes:

| Setting | Default | What it does on Android |
|---|---|---|
| Game thread scheduling | On | Raises the priority of GD's main thread, if Android allows it. |
| Android: keep the game on fast cores | Off | Keeps GD's main thread on the phone's fast CPU cores. Try it on and compare. |
| Fast loading | On | Loads sprite sheets on all CPU threads (Async Load API). |
| Skip unchanged text | On | Same as on Windows. |
| Low input delay frames | Off | Same as on Windows. |
| Profiler | Off | Same as on Windows, without the between-frame breakdown. |

Not included on Android: skipping driver waits, faster batch drawing, the faster visibility check, section updates and sprite drawing, multi-core moving and particles, memory prefetching, audio preloading and the song cache. Those patch machine code found in the Windows version of the game; the Android game is a different program and would need its own reverse engineering.

**Beta testing:** install the `.geode` from the [latest release](../../releases/latest). Turn on the **Profiler**, play a level, leave it through the pause menu, then open the launcher's logs (`geode-launcher://logs`) and share them in an issue with your phone model. Crashes, visual glitches, "it works fine" and before/after FPS numbers are all useful.

## Results

### v1.2.0

![Bar chart of average FPS with all features off and on. WHAT 435 to 926, Golden Future II 424 to 685, Skeletal Shenanigans 1,474 to 1,772, Future Funk 2,905 to 3,017](docs/results.png)

| Level | All off | All on | Gain | Runs | Measured with |
|---|---|---|---|---|---|
| WHAT | 435 FPS | 926 FPS | **+113%** | 2 | v1.2.0-beta.2 |
| Golden Future II | 424 FPS | 685 FPS | **+62%** | 1 | v1.2.0-beta.7 |
| Skeletal Shenanigans | 1,474 FPS | 1,772 FPS | **+20.2%** | 1 | v1.2.0-beta.1 |
| Future Funk | 2,905 FPS | 3,017 FPS | **+3.8%** | 1 | v1.2.0-beta.4 |

These are test builds of v1.2.0; the Skeletal Shenanigans run was before the faster multi-core moving was added. In the Golden Future II and Future Funk runs, the optional accuracy fix was on for both sides. In the heaviest quarter of WHAT, the average went from 227 to 549 FPS.

### v1.1.0

Tidal Wave, Anathema and Future Funk II haven't been measured again yet.

| Level | All off | All on | Gain | Range over runs | Runs |
|---|---|---|---|---|---|
| Skeletal Shenanigans | 1,421 FPS | 1,739 FPS | +22.4% | 21.6-23.2% | 4 |
| WHAT | 454 FPS | 531 FPS | +17.1% | 14.7-19.3% | 2 |
| Tidal Wave | 2,668 FPS | 2,847 FPS | +6.7% | 6.4-7.1% | 3 |
| Anathema | 2,321 FPS | 2,448 FPS | +5.5% | 5.2-5.8% | 4 |
| Future Funk II | 2,360 FPS | 2,432 FPS | +3.1% | - | 1 |

**How it was measured:** with "Test all features in one run". The mod switches its features on and off about every 15 ms while a level plays, so both sides see the same parts of the level. FPS here is 1000 divided by the average milliseconds per frame, and the gain compares those two numbers. Ryzen 5 5600X, RTX 5060, 1920x1080, Windows, December 25, 2026; v1.1.0 numbers are from beta.6 to beta.8.

**What to know before expecting the same:**

- **This is one PC.** The biggest feature avoids waits in NVIDIA's driver. AMD and Intel graphics haven't been tested.
- **Mega Hack was installed.** Most of the gain in Anathema and Tidal Wave comes from skipping a wait that Mega Hack causes, so expect less there without it. In Skeletal Shenanigans, about two thirds of the waiting came from GD's own shader effects.
- **Levels at 2,000+ FPS gain the least.** There, the graphics card is already busy filling the screen 12-17 times per frame.
- **Not included in these numbers:** the Windows timer and priority settings, loading and restart features, and the small cost of having the mod installed at all. None of these can be switched while a level is running.
- **Stutters** weren't compared; this is about average FPS.
- Runs that covered only part of a level, and one level that hit the FPS cap, are left out.

For a few hours, this page listed +83% for WHAT. That was the typical gain at any one moment, which isn't the gain in average FPS. The numbers above are recalculated from the same runs.

An earlier version of this page said the features cost 2-6% FPS. That came from comparing separate runs with the profiler on, before the driver-wait fix existed. Repeated runs with the same settings differ by about as much, so it wasn't a reliable comparison.

## If something looks wrong

Every feature has its own setting. If a level behaves differently, objects pop in or out, particles look wrong or the game crashes, turn off the most recently added features one at a time and restart GD. Please open an issue with your Geode log (`Geometry Dash\geode\logs`).

## Building it yourself

You need [CMake](https://cmake.org), [Ninja](https://ninja-build.org), Clang (`scoop install llvm ninja`), and the Geode SDK (`geode sdk install`, which sets `GEODE_SDK`).

Close Geometry Dash, then double-click **`build.bat`**. It builds the mod and copies it into your Geode mods folder. Run `build.ps1 -Clean` to start from a fresh build folder if CMake acts up. If GD is installed somewhere other than Steam's default folder, edit `$ModsDir` at the top of `build.ps1`.

Every push is also built by GitHub Actions; the `.geode` file is attached to each run (you need to be signed in to GitHub to download it). Released versions are on the [Releases](../../releases) page.

## License

No license has been chosen yet, so all rights are reserved by the author. Ask before reusing the code.

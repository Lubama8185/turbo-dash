# Turbo Dash

A [Geode](https://geode-sdk.org) mod that makes Geometry Dash run faster and smoother on Windows (and, as an experimental beta, Android), **without changing how the game looks or plays**. No textures, effects or physics are changed. It makes the game's own work cheaper: it spreads heavy work across CPU cores, waits less on RAM, skips work whose result wouldn't change, and stops Windows from slowing the game down.
contact me for bugs and stuff: lucascao8185@gmail.com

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
| Faster visibility check | On | Replaces the game's "which objects are on screen" loop with an equivalent one that skips 4–5 function calls per object, and refreshes moved objects' on-screen boxes inline. |
| Multi-core visibility check | On | Splits that check across CPU cores when 4096+ objects are near the camera. Same result as one core. |
| Multi-core object moving | On | Moves big groups of objects (2048+, from move/rotate/follow triggers) on several cores at once. |
| Multi-core particles | On | Updates particle systems on several cores when the level has 3000+ live particles. |
| Memory prefetching | On | While moving objects, checking visibility and restarting, asks the CPU to load the next objects from RAM early. Doesn't change what the game does, only when memory is read. |
| Skip unneeded section updates | On | Does the game's "did this object move into a new level section?" check inline and only calls the game when it really changed. |
| Faster sprite drawing | On | While one sprite is prepared for drawing, the next sprites' memory is already on its way. Same calls in the same order. |
| Skip unchanged text | On | Text labels (like the percentage) are only rebuilt when their text changes. |

### Loading and restarts

| Setting | Default | What it does |
|---|---|---|
| Fast loading | On | Loads all sprite sheets on every CPU thread at once, so the game starts faster. Turns itself off if Blaze is installed. |
| Load level audio first | On | Loads every sound effect used by SFX triggers before the level starts (from the start position on), instead of freezing the first time each one plays. |
| Keep song loaded on restart | On | Keeps the level's song open across deaths and restarts instead of reopening it each time (saves a 20–30 ms freeze). |
| Keep Bismuth full-quality | On | If Bismuth is installed, turns off its "sprite meshes" option once, since it makes spike edges look jagged. |

### Profiler (for testing)

| Setting | Default | What it does |
|---|---|---|
| Profiler | Off | Measures where each frame's time goes (physics, triggers, visibility, drawing, particles, restarts) and writes a summary plus the slowest frames to the Geode log when you leave a level. Costs a few percent FPS while on. |
| Profiler: per-object counts | Off | Extra counters for diagnosis. Slows the game down a lot while on. |

## Android (experimental beta: testers wanted)

Turbo Dash v1.1.0 betas also run on Android through the [Geode Android launcher](https://github.com/geode-sdk/android-launcher). **It has not been tested on a real phone yet**, so expect rough edges and please report how it goes.

What the Android build includes:

| Setting | Default | What it does on Android |
|---|---|---|
| Game thread scheduling | On | Raises the priority of GD's main thread, if Android allows it. |
| Android: keep the game on fast cores | Off | Keeps GD's main thread on the phone's fast CPU cores. Try it on and compare. |
| Fast loading | On | Loads sprite sheets on all CPU threads (Async Load API). |
| Skip unchanged text | On | Same as on Windows. |
| Low input delay frames | Off | Same as on Windows. |
| Profiler | Off | Same as on Windows, without the between-frame breakdown. |

Not included on Android: the faster visibility check, section updates and sprite drawing, multi-core moving and particles, memory prefetching, audio preloading and the song cache. Those patch machine code found in the Windows version of the game; the Android game is a different program and would need its own reverse engineering.

**Beta testing:** install the `.geode` from the latest pre-release on the [Releases](../../releases) page. Turn on the **Profiler**, play a level, leave it through the pause menu, then open the launcher's logs (`geode-launcher://logs`) and share them in an issue with your phone model. Crashes, visual glitches, "it works fine" and before/after FPS numbers are all useful.

## Results

![Bar charts of average FPS with features off and on: six levels at full speed, 2 to 6 percent slower with features on, and four levels with screen capture running, 8 to 39 percent faster with features on](docs/level-comparison.png)

**Short version:** on a fast PC running at full speed, the features currently cost 2-6% FPS. With screen capture running and FPS around 140-250, the same PC was 8-39% faster with them on. Tested on a Ryzen 5 5600X and RTX 5060, Windows, with the profiler on in every run.

### Full speed

| Level | Features off | Features on | Change |
|---|---|---|---|
| Anathema | 2,071 FPS | 1,966 FPS | -5% |
| Future Funk | 2,742 FPS | 2,602 FPS | -5% |
| Future Funk II | 2,166 FPS | 2,090 FPS | -3% |
| Skeletal Shenanigans | 1,274 FPS | 1,211 FPS | -5% |
| Tidal Wave | 2,289 FPS | 2,240 FPS | -2% |
| Verdant Landscape | 2,660 FPS | 2,504 FPS | -6% |

- The features-on run was slower on all six levels and in 58 of the 60 level sections measured, so this is more than random variation.
- The difference is 0.01-0.04 ms per frame. A 165 Hz screen shows a new frame every 6 ms.
- Most of each level has little for the multi-core features to do, while the mod's own checks run every frame. That is the likely cause, but the features haven't been measured one by one yet.
- Stutters were about the same: neither setup was consistently better for the slowest frame or for frames too slow for 165 Hz.
- "Off" is the average of two runs, except Future Funk and Skeletal Shenanigans (one run). "On" is one run. v1.1.0-beta.2, December 24, 2026.

### With screen capture running

| Level | Features off | Features on | Change |
|---|---|---|---|
| Anathema | 146 FPS | 204 FPS | +39% |
| Future Funk II | 141 FPS | 193 FPS | +37% |
| Tidal Wave | 160 FPS | 210 FPS | +31% |
| Verdant Landscape | 234 FPS | 254 FPS | +8% |

Treat these as less certain:

- It's one run each, on v1.11.0 (a test build from before v1.0.0).
- Low input delay frames was active in the "on" runs, although it's off by default. Much of the gain may come from it.
- The capture load may not have been the same: NVIDIA's capture library showed up in the logs of the "off" runs but not the "on" runs.
- One or two sections per level are left out, where either run jumped far above its usual FPS.

[Detailed Anathema chart with screen capture](docs/anathema-comparison.png)

## If something looks wrong

Every feature has its own setting. If a level behaves differently, objects pop in or out, particles look wrong or the game crashes, turn off the most recently added features one at a time and restart GD. Please open an issue with your Geode log (`Geometry Dash\geode\logs`).

## Building it yourself

You need [CMake](https://cmake.org), [Ninja](https://ninja-build.org), Clang (`scoop install llvm ninja`), and the Geode SDK (`geode sdk install`, which sets `GEODE_SDK`).

Close Geometry Dash, then double-click **`build.bat`**. It builds the mod and copies it into your Geode mods folder. Run `build.ps1 -Clean` to start from a fresh build folder if CMake acts up. If GD is installed somewhere other than Steam's default folder, edit `$ModsDir` at the top of `build.ps1`.

Every push is also built by GitHub Actions; the `.geode` file is attached to each run (you need to be signed in to GitHub to download it). Released versions are on the [Releases](../../releases) page.

## License

No license has been chosen yet, so all rights are reserved by the author. Ask before reusing the code.

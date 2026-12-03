# SwitchSaber

<p align="center">
  <img src="assets/icon_hd.jpg" width="220" alt="SwitchSaber Icon" />
</p>

**SwitchSaber** is a 3D rhythm saber game built natively for the Nintendo Switch (non-VR, fullscreen `720p` Handheld and `1080p` Docked TV at a locked **60 FPS** without overclocking).

Browse, preview, and download community charts directly from **[enchor.us](https://www.enchor.us/)** on your Switch, play across **6 seamless 3D worlds (3 Dark + 3 Bright)**, test the new **Hand Mode (Beta)** with Cyber Fists & Flux Tether, or jump straight in offline with built-in synthwave tracks.

---

## Features

- **6 Seamless 3D Stage Themes (3 Dark + 3 Bright)** — Continuous world-distance scrolling across **Cyberpunk City**, **Midnight Sakura**, **Cosmic Nebula** (Dark) and **Alpine Mountains**, **Sunset Village**, **Emerald Valley** (Bright) with smooth transitions and theme-tuned high-contrast notes.
- **Hand Mode (Beta)** — Punch rhythm blocks with glowing Cyber Fists, smash purple dual-hand targets, slice horizontal golden Flux Rods using the crackling **Flux Tether** beam stretched between both palms, and squeeze `ZL`/`ZR` to activate **Jolt Surge (2X Score)**! Switch anytime via `[Y]` in the Song Library or in Settings.
- **VR-Scale Sleek Sabers & Elastic Physics** — Longer, slimmer lightsabers positioned closer to the player in first-person perspective with flexible spring-damper blade tips, bold luminous swing trails, and layered block-slice SFX.
- **Enchor.us Online Browser with Live Audio Preview & Multi-Stem Mixing** — Search `api.enchor.us` using the native Switch keyboard, browse paginated results (`Page X / Y`), press `[X]` to stream a live song preview before downloading, and decode **all multi-track audio stems** (`song`, `vocals`, `guitar`, `bass`, `drums`, `keys`, etc.) cleanly mixed together so vocals and instruments are never missing.
- **Pre-Game Joy-Con Calibration & Wrist Strap Safety Intro** — Displays a Joy-Con wrist strap safety notice on startup, followed by an automatic pre-gameplay Joy-Con calibration screen before launching every track.
- **Persistent Settings (`settings.cfg`)** — Language, play mode, stage theme, visualizer style (default `OFF`), high-visibility drum side flash lights (default `OFF`), slice SFX, fail mode (default `OFF`), sensitivities, note speed, audio sync offset, and HD Rumble automatically save to `sdmc:/switch/SwitchSaber/settings.cfg`.
- **Dual Control Modes (Auto-Detected)**
  - **Attached / Handheld / Pro Controller**: Dual analog sticks control Left and Right sabers/hands independently.
  - **Detached Dual Joy-Con**: Full 6-axis IMU motion tracking (`hidGetSixAxisSensorStates`) with zero-drift calibration, quick recenter (`-` or `L3+R3`), and **HD Rumble**.
- **Full Memory Mode Validation & Bilingual UI** — Automatically detects Applet Mode and guides players to launch via Title Override (Hold `R` on any installed Switch title). Full **English** (default) and **Bahasa Indonesia** UI.

---

## Controls

| Context | Action | Input |
| :--- | :--- | :--- |
| **Safety Intro** | Continue / Switch Language (EN/ID) | `A` / `Y` |
| **Main Menu** | Navigate / Confirm / Switch Language (EN/ID) | D-Pad or Stick / `A` / `Y` |
| **Song Library** | Difficulty / Switch Saber & Hand Mode (Beta) / Calibrate | `L` & `R` / `Y` / `X` |
| **Enchor.us Online** | Preview Song / Search Keyboard / Download or Play / Page | `X` / `Y` / `A` / `L` & `R` |
| **Stage Themes** | Live 3D Theme Preview (3 Dark + 3 Bright) / Save & Back | D-Pad or `L`/`R` / `A` |
| **Attached Mode** | Left Saber or Hand / Right Saber or Hand | Left Analog Stick / Right Analog Stick |
| **Detached Mode** | Left Saber or Hand / Right Saber or Hand | Left Joy-Con Motion / Right Joy-Con Motion |
| **Hand Mode (Beta)** | Activate Jolt Surge (2X Score) when charged | Squeeze `ZL` or `ZR` |
| **Detached Mode** | Quick Recenter Sabers / Hands | `-` (Minus) or `L3 + R3` |
| **Gameplay** | Pause Menu | `+` (Plus) |

---

## Installation

1. Download `SwitchSaber.nro` from [Releases](https://github.com/ipungsx/SwitchSaber/releases).
2. Copy `SwitchSaber.nro` to `/switch/SwitchSaber/SwitchSaber.nro` on your microSD card.
3. Launch **Homebrew Menu** in **Full Memory Mode** by holding `R` while opening any installed Nintendo Switch game (**Applet Mode / Album is blocked** to guarantee full RAM for 60 FPS 3D rendering and multi-stem Enchor.us audio decoding).
4. Downloaded songs are stored in `sdmc:/switch/SwitchSaber/songs/` and settings persist in `sdmc:/switch/SwitchSaber/settings.cfg`.

---

## Building from Source

Requires [devkitPro](https://devkitpro.org/) with `devkitA64`, `libnx`, and Switch portlibs (`switch-mesa`, `switch-glad`, `switch-glm`, `switch-sdl2`, `switch-curl`, `switch-jansson`, `switch-libvorbis`, `switch-opusfile`, `switch-mpg123`).

### Using Docker

```bash
docker run --rm -v "$(pwd):/src" -w /src devkitpro/devkita64:latest make -j$(nproc)
```

### Local devkitPro Environment

```bash
make -j$(nproc)
```

---

## License

MIT License. Copyright (c) 2026 ipungsx. See [LICENSE](LICENSE) for details.

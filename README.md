# SwitchSaber

<p align="center">
  <img src="assets/icon_hd.jpg" width="220" alt="SwitchSaber Icon" />
</p>

**SwitchSaber** is a 3D rhythm saber game built natively for the Nintendo Switch (non-VR, fullscreen `720p` Handheld and `1080p` Docked TV at a locked **60 FPS** without overclocking).

Browse and download community charts directly from **[enchor.us](https://www.enchor.us/)** on your Switch, choose from 5 atmospheric 3D worlds, enable beat-reactive side flash lights & audio visualizers, or jump straight in offline with built-in synthwave tracks.

---

## Features

- **5 Atmospheric 3D Stage Themes** — Play across **Cyberpunk City**, **Alpine Mountains**, **Sunset Village**, **Sakura Dawn**, and **Emerald Valley** with dynamic daytime/twilight/night lighting, distinct 3D scenery, and theme-tuned high-contrast sabers & blocks.
- **Audio Visualizers & Drum-Synced Side Flashes** — 4 real-time audio visualizers (**Spectrum Bars**, **Pulse Rings**, **Wave Ribbon**, **Aurora Sky**) plus eye-safe left/right side flash beams synced directly to low-frequency drum kicks (both configurable in Settings).
- **Flexible Sabers & Dramatic Swing Trails** — Spring-damper elastic blade tip physics paired with bold dual-layer glowing motion afterimages and juicy layered block-cleave SFX (toggleable in Settings).
- **Dual Control Modes (Auto-Detected)**
  - **Attached / Handheld / Pro Controller**: Dual analog sticks control the Left and Right lightsabers independently.
  - **Detached Dual Joy-Con**: Full 6-axis IMU motion tracking (`hidGetSixAxisSensorStates`) for both Joy-Cons with **pre-gameplay zero-drift calibration**, instant recentering, and **HD Rumble**.
- **Enchor.us Online Song Browser** — Search `api.enchor.us` using the native Switch keyboard, browse with full pagination (`Page X / Y`), see per-song available difficulty levels (`Easy`, `Medium`, `Hard`, `Expert`), and download `.sng` packages straight to `sdmc:/switch/SwitchSaber/songs/`.
- **Beat Saber-Style Multi-Angle Choreography** — 9 cut directions (Up, Down, Left, Right, 45° Diagonals, and Omni-Dot), X-crossovers, vertical double-stacks, inward/outward claps, wide bars, and dodge mines.
- **Full Memory Mode Validation & Bilingual UI** — Automatically detects Applet Mode and guides players to launch via Title Override (Hold `R` on a game). Supports **English** (default) and **Bahasa Indonesia** across all screens.
- **Fail Mode Default OFF** — Practice freely out of the box or enable Fail Mode anytime in Settings.

---

## Controls

| Context | Action | Input |
| :--- | :--- | :--- |
| **Main Menu** | Navigate / Confirm / Switch Language (EN/ID) | D-Pad or Stick / `A` / `Y` |
| **Song Library** | Change Available Difficulty / Calibrate | `L` / `R` (or Left/Right) / `X` |
| **Enchor.us Online** | Search Keyboard / Download or Play / Next & Prev Page | `Y` / `A` / `L` & `R` |
| **Stage Themes** | Live 3D Theme Preview / Apply | Left / Right / `A` |
| **Attached Mode** | Left Saber / Right Saber | Left Analog Stick / Right Analog Stick |
| **Detached Mode** | Left Saber / Right Saber | Left Joy-Con Motion / Right Joy-Con Motion |
| **Detached Mode** | Quick Recenter Sabers | `-` (Minus) or `L3 + R3` |
| **Gameplay** | Pause Menu | `+` (Plus) |

---

## Installation

1. Download `SwitchSaber.nro` from [Releases](https://github.com/ipungsx/SwitchSaber/releases).
2. Copy `SwitchSaber.nro` to `/switch/SwitchSaber/SwitchSaber.nro` on your microSD card.
3. Launch **Homebrew Menu** in **Full Memory Mode** by holding `R` while opening any installed Nintendo Switch game (**Applet Mode / Album is blocked** to prevent out-of-memory crashes during Enchor.us audio decoding).
4. Downloaded songs from Enchor.us are stored in `sdmc:/switch/SwitchSaber/songs/`.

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

# SwitchSaber

<p align="center">
  <img src="assets/icon_hd.jpg" width="220" alt="SwitchSaber Icon" />
</p>

**SwitchSaber** is a 3D cyberpunk rhythm saber game built natively for the Nintendo Switch (non-VR, playable in both Handheld 720p and Docked TV 1080p at 60 FPS without overclocking).

Browse and download community charts directly from **[enchor.us](https://www.enchor.us/)** on your Switch, or jump right in offline with built-in cyberpunk synthwave tracks.

---

## Features

- **Cyberpunk Neon UI & 3D HD Stage** — Semi-dark obsidian glass menus, glowing synthwave perspective floor grid, beat-reactive equalizer arches, metallic saber hilts, white-hot plasma blades with additive glow sheaths, dynamic slash motion trails, sliced block physics, and spark bursts.
- **Dual Control Modes (Auto-Detected)**
  - **Attached / Handheld / Pro Controller**: Dual analog sticks control the Left (Cyan) and Right (Magenta) lightsabers independently with responsive flick detection.
  - **Detached Dual Joy-Con**: Full 6-axis IMU motion tracking (`hidGetSixAxisSensorStates`) for both Left and Right Joy-Cons with **pre-gameplay zero-drift calibration**, on-the-fly recentering, and independent **HD Rumble** on every slice.
- **Enchor.us Online Song Browser** — Search `api.enchor.us` using the native Switch keyboard and download `.sng` chart packages directly to `sdmc:/switch/SwitchSaber/songs/`. Supports both `.chart` and `.mid` beatmaps with `.ogg`, `.opus`, `.mp3`, and `.wav` audio.
- **Multi-Angle & Multi-Shape Rhythm Choreography** — 9 cut directions (Up, Down, Left, Right, 45° Diagonals, and Omni-Directional Dot) paired with distinct 3D block geometries (Cubes, Beveled Diamonds, Wide Chord Bars, and Mines) synced to the music tempo map.
- **Locked 60 FPS Without Overclock** — Hardware-accelerated OpenGL 3.3 Core via Mesa/EGL with pre-uploaded VAO meshes, batched UI quads, VSync, and dynamic 720p/1080p scaling.

---

## Controls

| Mode | Action | Input |
| :--- | :--- | :--- |
| **Menus** | Navigate / Confirm / Back | D-Pad or Stick / `A` / `B` |
| **Song Library** | Change Difficulty / Calibrate | `L` / `R` (or Left/Right) / `X` |
| **Enchor.us Browser** | Open Search Keyboard / Download or Play / Page | `Y` / `A` / `L` & `R` |
| **Attached Mode** | Left Saber / Right Saber | Left Analog Stick / Right Analog Stick |
| **Detached Mode** | Left Saber / Right Saber | Left Joy-Con Motion / Right Joy-Con Motion |
| **Detached Mode** | Quick Recenter Sabers | `-` (Minus) or `L3 + R3` |
| **Gameplay** | Pause Menu | `+` (Plus) |

---

## Installation

1. Copy `SwitchSaber.nro` to `/switch/SwitchSaber/SwitchSaber.nro` on your microSD card.
2. Launch **SwitchSaber** from the Homebrew Menu (title override recommended for full RAM when decoding large Enchor.us tracks).
3. Downloaded songs from Enchor.us are stored in `sdmc:/switch/SwitchSaber/songs/`.

---

## Building from Source

Requires [devkitPro](https://devkitpro.org/) with `devkitA64`, `libnx`, and Switch portlibs (`switch-mesa`, `switch-glad`, `switch-glm`, `switch-sdl2`, `switch-curl`, `switch-jansson`, `switch-libvorbis`, `switch-opusfile`, `switch-mpg123`).

### Using Docker (Recommended)

```bash
docker run --rm -v "$(pwd):/src" -w /src devkitpro/devkita64:latest make -j$(nproc)
```

### Local devkitPro Environment

```bash
make -j$(nproc)
```

This generates `SwitchSaber.nro` with the embedded `icon.jpg` and NACP metadata.

---

## License

MIT License. See [LICENSE](LICENSE) for details.

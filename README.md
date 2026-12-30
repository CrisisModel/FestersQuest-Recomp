# Fester's Quest — Static Recompilation & Unreal Engine 5.9 HD-2D Port

A clean-room, non-commercial static recompilation of **Fester's Quest** (NES, Sunsoft, 1989) powered by [`RetroPortingToolKit/nesrecomp`](https://github.com/RetroPortingToolKit/nesrecomp) and ported to **Unreal Engine 5.9** with an **Octopath-style HD-2D** renderer, a **Faithful 2D (No 3D Effects)** mode (supporting both Ultrawide and true 4:3), graphical filters, standalone **Steam Controller (2026)** native HID support (`SDL 3.4.22`), and NMI-locked turbo fire.

> **Legal & Non-Commercial Notice**: `RetroPortingToolKit/nesrecomp` is licensed under the **PolyForm Noncommercial License 1.0.0**. This repository contains **zero** copyrighted ROM data, PRG code, CHR tiles, or audio—you must supply your own legally dumped `Fester's Quest (USA).nes` (iNES, MMC1/SLROM, 262,160 bytes) locally during setup.

---

## Quick Start (User-Friendly Launcher & Setup App)

1. Ensure you have **Git**, **CMake 3.20+**, **Visual Studio 2022** (with **Desktop development with C++** + **.NET Framework 4.8.1 SDK**), and **Unreal Engine 5.9** installed.
2. Either:
   - Download the pre-compiled **`FestersQuestSetup.exe`** from the **Releases** page (it can automatically clone this repository into your chosen install folder and also acts as your game launcher), **or**
   - Clone this repository and double-click **`Setup_FestersQuest.bat`**.
3. Inside the Setup Wizard:
   - Verify prerequisites and Unreal Engine 5.9 path (auto-detected).
   - Browse for your legally dumped `Fester's Quest (USA).nes` ROM (verified via SHA-256).
   - Click **Build & Set Up Game** to automatically fetch & build `nesrecomp` + `SDL 3.4.22`, recompile `FestersQuestCore.dll`, generate UE5 materials & `Main.umap`, package the standalone game, and enable **Launch Fester's Quest**.

For CLI, manual build, and GitHub Actions release details, see **[BUILDING.md](BUILDING.md)**.

---

## Features

### Octopath-Style HD-2D Mode
- **Live ROM-Tile Rendering**: Decodes the game's own CHR-ROM tiles and live NES palettes into padded `2048×512` / `512×256` atlases (zero tile seams at any angle).
- **Selectable Camera Tilt (`0°` – `35°`)**: Subtle `13.5°` default tilt; smoothly engages tilt-shift Depth of Field across the extended northern horizon at `>= 15°`, and automatically switches to **Faithful 2D (No 3D Effects)** at `0°`.
- **Hand-Tuned 2.5D World Architecture**:
  - Upright 3D houses, manors, and concrete office buildings with pitched/flat roofs and closed gable walls.
  - 5-tier stacked volumetric alpha-masked trees and bushes (no boxy edges or seams).
  - Sculpted park benches, 3D hot dog stand kiosks, descending stone/sewer wall fronts, sunken water basins, and descending sewer platform embankments.
  - Western directional lighting rig & cast shadows matched to *Fester's Quest*'s original painted east-side shadows.
- **Zero-Flicker Sprites**: Fixes the NES 8-sprites-per-scanline flicker limit (all 64 OAM sprites rendered cleanly, toggleable in Settings) and keeps Fester's gun solid when facing down, left, or right.

### Faithful 2D Mode (No 3D Effects)
- **Full Ultrawide OR True 4:3**: Toggle via `F2`, `R5`, Settings Menu, or sliding Camera Tilt to `0°`.
  - **Wide / Ultrawide (`Auto`, `16:9`, `21:9`, `32:9`)**: Renders the entire extended map (`864×240`) and all 64 sprites completely flat and unlit with authentic NES `behind_bg` priority and top-left anchored vanilla `HEALTH` HUD.
  - **Classic `4:3`**: Renders the authentic `256×240` NES framebuffer stretched to true `4:3` NTSC CRT proportions.
- **Zero-Shimmer Scrolling**: Uses Sharp-Bilinear integer prescaling (`4×` for 4:3, `3×` for Ultrawide) and automatically disables FXAA in 2D mode for crisp, crawl-free scrolling at any display resolution.
- **Strict 4:3 Lock on Special Screens**: Title/Intro, Inventory/Pause, First-Person 3D Building Hallways, Indoor Family Rooms, and Boss Rooms always lock cleanly to `4:3` Faithful 2D.

### Ultrawide, Filters, Audio & Gameplay Integrity
- **Full-Map Ultrawide (up to `32:9`)**: Decodes the surrounding PRG-ROM overworld, sewer, and UFO maps immediately across the entire viewport, with coastline-aware eastern ocean continuation.
- **Authentic One-Life Spirit**: **No save states**—only Hard Reset (`Ctrl+R`). Expanded ultrawide bullet/enemy culling is opt-in (OFF by default).
- **6 Graphical Filters** (work in both HD-2D and Faithful 2D):
  `Crisp Pixel`, `CRT Scanlines`, `CRT Aperture Grille`, `ScaleFX Smooth (2x)`, `xBRZ Edge-Aware (2x)`, `Warm Retro CRT + Bloom`.
- **Cycle-Accurate Sunsoft Audio**: Full 2A03 + DPCM slap-bass audio at 48 kHz.

### Standalone Gamepad, Steam Controller (2026) & Turbo Fire
- **Works Outside Steam (`SDL 3.4.22` Native HID)**: Full support for Steam Controller (2026), Steam Deck, Xbox, DualSense, and Switch Pro controllers—including dual trackpads, back grip paddles (`R4/L4/R5/L5`), HD haptics/rumble, and opt-in Grip Sense / Gyro Camera (**OFF by default**).
- **NMI-Synchronized Turbo Fire**: Deterministic `10 / 15 / 20 / 30 Hz` cadence locked to `$4016` NMI polling, automatically suppressed in Title and Inventory screens.

---

## Controls

| Action | Keyboard | Standard Gamepad | Steam Controller (2026) |
| :--- | :--- | :--- | :--- |
| **Move** | `WASD` / Arrow Keys | D-Pad / Left Stick | D-Pad / Left Stick / Left Trackpad |
| **Fire (B)** | `Z` / `J` | `X` / `B` | `X` / `B` |
| **Use Item / Whip (A)** | `X` / `K` | `A` | `A` |
| **Hold Turbo Fire (B)** | `C` / `L` / `Left Shift` | `RB` / `RT` / `Y` | **`R4` Back Paddle** / Right Trackpad Press / `RB` |
| **Toggle Turbo Fire (B)** | `F5` | — | **`L4` Back Paddle** |
| **Start / Inventory** | `Enter` | `Start` / `Menu` | `Menu` |
| **Select** | `Space` / `Right Shift` | `Back` / `View` | `View` |
| **Settings Menu** | `F1` / `Esc` | `Guide` / `L3+R3` | `Steam` / `L3+R3` |
| **Toggle HD-2D / Faithful 2D** | `F2` | — | **`R5` Back Paddle** |
| **Adjust Camera Tilt (`0°–35°`)** | `[` / `]` | — | **`L5` Back Paddle** (Cycle) + Optional Gyro |
| **Cycle Graphical Filter** | `F3` | `R3` | `R3` |
| **Cycle Aspect / Ultrawide** | `F4` | — | Settings Menu |
| **Hard Reset Run** | `Ctrl + R` | Settings Menu | Settings Menu |

---

## Repository Layout

```text
├── .github/workflows/
│   └── release-launcher.yml      # GitHub Action: compiles FestersQuestSetup.exe & publishes versioned releases
├── launcher/FestersQuestSetup/   # Native C# WPF Launcher & Setup Wizard (.NET Framework 4.8 -> single .exe)
├── Setup_FestersQuest.bat        # One-click script launcher for the WPF Setup Wizard
├── tools/
│   ├── SetupWizard.ps1           # Scripted WPF Setup App fallback
│   └── build_and_package.ps1     # Automated CLI builder & packager
├── recomp/
│   ├── CMakeLists.txt            # Builds FestersQuestCore.dll (+ optional Dev DLL)
│   ├── game.toml                 # nesrecomp game configuration
│   ├── seeds.txt                 # Verified 6502 PC seed addresses (no ROM data)
│   └── core_api/                 # Headless C ABI (fq_core.h / fq_core.c / fq_core_test.c)
├── FestersQuestUE/
│   ├── FestersQuestUE.uproject   # Unreal Engine 5.9 project
│   ├── Config/                   # Clean engine/game/input configs
│   └── Source/                   # C++ renderer, SDL3 input, audio synth, UI, asset generator
├── BUILDING.md                   # Detailed build & troubleshooting guide
└── LICENSE                       # Non-commercial & third-party license notices
```

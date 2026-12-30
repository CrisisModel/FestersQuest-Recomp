# Building Fester's Quest 2.5D

This guide covers building the standalone Windows x64 executable from a fresh clone of this repository.

---

## Prerequisites (Windows 10 / 11 x64)

1. **Legally Dumped ROM**: `Fester's Quest (USA).nes`
   - Exact iNES size: `262,160` bytes (Mapper 1 MMC1 / SLROM, 128 KB PRG + 128 KB CHR)
   - Expected SHA-256: `3827DC6D9341105474E8966354AEA5B4114D5957D4D8BFC43D92172750E91260`
2. **Git for Windows** — <https://git-scm.com/download/win>
3. **CMake 3.20+** — <https://cmake.org/download/>
4. **Visual Studio 2022** (Community or Build Tools) with:
   - Workload: **Desktop development with C++** (MSVC v143 x64 build tools + Windows 10/11 SDK)
   - Individual Component: **.NET Framework 4.8.1 SDK** (and/or **.NET Framework 4.8 targeting pack**, required by Unreal Engine's `SwarmInterface` when building the Editor target for asset generation)
5. **Unreal Engine 5.9** installed via Epic Games Launcher.

---

## Option A: One-Click GUI Setup Wizard (Recommended)

Double-click **`Setup_FestersQuest.bat`** in the repository root.

The native Windows WPF Setup Wizard will:
1. Check Git, CMake, Visual Studio 2022 C++, .NET 4.8+ SDK, and auto-detect Unreal Engine 5.9 (or let you browse to it).
2. Let you pick your `Fester's Quest (USA).nes` file and verify its SHA-256 checksum.
3. Automatically download & build `RetroPortingToolKit/nesrecomp` and `SDL 3.4.22`, statically recompile `FestersQuestCore.dll`, generate UE5 materials & `Main.umap`, cook & package `Packaged\Windows\FestersQuestUE.exe`, and generate `Play_FestersQuest.bat`.

---

## Option B: Automated PowerShell CLI Build

Run from the repository root in PowerShell:

```powershell
powershell -ExecutionPolicy Bypass -File .\tools\build_and_package.ps1 `
    -RomPath "C:\Path\To\Fester's Quest (USA).nes" `
    -CreateDesktopShortcut
```

### Useful CLI Flags

| Flag | Description |
| :--- | :--- |
| `-RomPath <path>` | Path to your legally dumped `Fester's Quest (USA).nes` ROM |
| `-UE5Root <path>` | Explicit path to Unreal Engine 5.9 (auto-detected if omitted) |
| `-CheckOnly` | Verify toolchain prerequisites without building anything |
| `-SkipDeps` | Skip cloning/building `nesrecomp` and downloading `SDL 3.4.22` |
| `-SkipCore` | Skip rebuilding `FestersQuestCore.dll` |
| `-SkipUE` | Skip Unreal Engine build & packaging (stage DLLs/ROM only) |
| `-CreateDesktopShortcut` | Create a Desktop shortcut to the packaged game |
| `-DevBuild` | Also stage a strictly isolated **Dev Build** in `Packaged\Windows_Dev\` (with Noclip `F9`/`N`/`L3` and God Mode `F10`/`G`/`LB+L3` for area testing). The Main build in `Packaged\Windows\` remains 100% free of dev code. |

---

## Option C: Manual Step-by-Step Build

If you prefer running each step yourself:

### 1. Fetch & Build `nesrecomp`
```powershell
git clone --recursive https://github.com/RetroPortingToolKit/nesrecomp.git third_party/nesrecomp
git -C third_party/nesrecomp checkout 992c30c236c00269000fcf604d7fc20fdee644ea
git -C third_party/nesrecomp submodule update --init --recursive

cmake -S third_party/nesrecomp/recompiler -B third_party/nesrecomp/build/recompiler -G "Visual Studio 17 2022" -A x64
cmake --build third_party/nesrecomp/build/recompiler --config Release --target NESRecomp --parallel
```

### 2. Fetch Official `SDL 3.4.22` Win64 SDK
Download `SDL3-devel-3.4.22-VC.zip` from <https://github.com/libsdl-org/SDL/releases/tag/release-3.4.22> and extract it so `third_party/sdl3/SDL3-3.4.22/lib/x64/SDL3.dll` exists.

### 3. Place Your ROM & Build `FestersQuestCore.dll`
Place your legally dumped `Fester's Quest (USA).nes` in the repository root (it is ignored by `.gitignore`), then run:

```powershell
cmake -S recomp -B recomp/build_standalone -G "Visual Studio 17 2022" -A x64
cmake --build recomp/build_standalone --config Release --target FestersQuestCore fq_core_test --parallel
.\recomp\build_standalone\Release\fq_core_test.exe ".\Fester's Quest (USA).nes"
```

### 4. Build UE 5.9 Editor & Generate Materials / Map
Replace `$UE5` with your Unreal Engine 5.9 install folder (e.g. `C:\Program Files\Epic Games\UE_5.9`):

```powershell
$UE5  = "C:\Program Files\Epic Games\UE_5.9"
$Proj = (Resolve-Path ".\FestersQuestUE\FestersQuestUE.uproject").Path

& "$UE5\Engine\Build\BatchFiles\Build.bat" FestersQuestUEEditor Win64 Development -Project="$Proj" -WaitMutex -FromMsBuild
& "$UE5\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "$Proj" -run=FQAssetGenerator -unattended -nop4 -nosplash
```

Update `FestersQuestUE\Config\DefaultEngine.ini` so `GameDefaultMap` and `EditorStartupMap` point to `/Game/Maps/Main.Main`.

### 5. Cook & Package Standalone Windows Game
```powershell
$Pack = (Join-Path (Get-Location) "Packaged")
& "$UE5\Engine\Build\BatchFiles\RunUAT.bat" BuildCookRun `
    -project="$Proj" -noP4 -platform=Win64 -clientconfig=Development `
    -cook -allmaps -build -stage -pak -archive -archivedirectory="$Pack"

Copy-Item -Force ".\recomp\build_standalone\Release\FestersQuestCore.dll" ".\Packaged\Windows\FestersQuestUE\Binaries\Win64\"
Copy-Item -Force ".\third_party\sdl3\SDL3-3.4.22\lib\x64\SDL3.dll" ".\Packaged\Windows\FestersQuestUE\Binaries\Win64\"
Copy-Item -Force ".\Fester's Quest (USA).nes" ".\Packaged\Windows\"
```

Launch `Packaged\Windows\FestersQuestUE.exe`!

---

## Building & Releasing the Native Launcher (`FestersQuestSetup.exe`)

### Automated GitHub Actions Release (`.github/workflows/release-launcher.yml`)
- **Automatic on push to `main`**: Whenever changes land in `launcher/`, `tools/`, `FestersQuestUE/`, or `recomp/`, the workflow computes the next SemVer tag (`v1.0.0` → `v1.0.1`), compiles both **`FestersQuestSetup.exe`** and **`FestersQuest-RecompKit.zip`** (clean-room `NESRecomp.exe` + pre-archived `libfq_runtime.a` built with portable Zig), smoke-tests the launcher (`--self-test`), computes `SHA256SUMS.txt`, pushes the tag, and publishes a GitHub Release.
  - Include `[minor]` or `feat:` in the commit message for a minor bump (`v1.0.x` → `v1.1.0`), or `[major]` / `BREAKING CHANGE` for a major bump (`v2.0.0`).
- **Publishing the Clean-Room UE 5.9 Runtime Pack (`FestersQuestUE-Win64.zip`) for Express Install**:
  Because GitHub's hosted runners don't have Unreal Engine 5.9 installed, package your local `Packaged\Windows\` once (and whenever UE 5.9 C++/assets change) using:
  ```powershell
  powershell -ExecutionPolicy Bypass -File .\tools\package_runtime_release.ps1 -PackagedWindowsDir ".\Packaged\Windows"
  ```
  This strictly excludes `FestersQuestCore.dll`, `*.nes`, and `fq_settings.ini`, and outputs `dist\FestersQuestUE-Win64.zip`. Attach it to any GitHub Release—the launcher automatically locates the newest release containing `FestersQuestUE-Win64.zip`, so you don't need to re-upload it on launcher-only releases!
- **Manual Release (`workflow_dispatch`)**: Run the workflow from the **Actions** tab to choose `patch`, `minor`, `major`, or a `custom` version (plus optional pre-release flag).
- **Custom Git Server URL**: If hosting on a self-hosted server, optionally set the repository variable `FQ_REPO_URL` (defaults to `${{ github.server_url }}/${{ github.repository }}.git`).

### Local Launcher Build
```powershell
dotnet build launcher/FestersQuestSetup/FestersQuestSetup.csproj -c Release -o dist -p:Version=1.0.0
.\dist\FestersQuestSetup.exe --self-test
```

---

## Troubleshooting

- **`.NET Framework 4.8.1 SDK` / `SwarmInterface` build error**: Open Visual Studio Installer → **Modify** → **Individual Components** → install **.NET Framework 4.8.1 SDK** (and **.NET Framework 4.8 targeting pack**).
- **`FestersQuestUE.exe` complains about missing `FestersQuestCore.dll` or `SDL3.dll`**: Confirm both DLLs are copied into `Packaged\Windows\FestersQuestUE\Binaries\Win64\`.
- **No graphics / ROM not found**: Ensure `Fester's Quest (USA).nes` is placed next to `FestersQuestUE.exe` (inside `Packaged\Windows\`) or in the repository root.
- **Steam Controller (2026) desktop bindings conflict**: Close Steam or disable Steam Desktop Layout if running outside Steam; the game reads native HID directly via `SDL 3.4.22`.

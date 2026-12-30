<#
.SYNOPSIS
    Builds the 100% clean-room FestersQuest-RecompKit.zip (ZERO ROM data) using portable Zig (zig cc / zig c++).
    Used by GitHub Actions to publish FestersQuest-RecompKit.zip so end users can statically recompile
    FestersQuestCore.dll locally from their own ROM with ZERO Visual Studio, CMake, or Unreal Engine installed.
#>
[CmdletBinding()]
param(
    [string]$NesRecompRoot = "",
    [string]$ZigExe = "",
    [string]$OutZip = "",
    [string]$WorkDir = ""
)

$ErrorActionPreference = "Stop"

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
if (-not $NesRecompRoot) { $NesRecompRoot = Join-Path $RepoRoot "third_party\nesrecomp" }
if (-not $OutZip)        { $OutZip        = Join-Path $RepoRoot "dist\FestersQuest-RecompKit.zip" }
if (-not $WorkDir)       { $WorkDir       = Join-Path $RepoRoot "dist\recomp_kit_work" }

$ZigVersion = "0.14.0"
$ZigZipUrl  = "https://ziglang.org/download/$ZigVersion/zig-windows-x86_64-$ZigVersion.zip"

function Ensure-Zig([string]$Hint) {
    if ($Hint -and (Test-Path $Hint)) { return (Resolve-Path $Hint).Path }
    $cmd = Get-Command zig -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }

    $CacheDir = Join-Path $WorkDir "zig_cache"
    $Existing = Get-ChildItem -Path $CacheDir -Recurse -Filter "zig.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($Existing) { return $Existing.FullName }

    New-Item -ItemType Directory -Force -Path $CacheDir | Out-Null
    $ZipPath = Join-Path $CacheDir "zig-$ZigVersion.zip"
    Write-Host "Downloading portable Zig $ZigVersion..." -ForegroundColor Cyan
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    Invoke-WebRequest -Uri $ZigZipUrl -OutFile $ZipPath -UseBasicParsing
    tar.exe -xf $ZipPath -C $CacheDir
    Remove-Item -Force $ZipPath
    $Found = Get-ChildItem -Path $CacheDir -Recurse -Filter "zig.exe" | Select-Object -First 1
    if (-not $Found) { throw "Failed to locate zig.exe after extracting $ZigZipUrl" }
    return $Found.FullName
}

function Invoke-Zig([string]$ZigPath, [string[]]$ZigArgs) {
    & $ZigPath @ZigArgs
    if ($LASTEXITCODE -ne 0) {
        throw "zig failed (exit $LASTEXITCODE): $($ZigArgs[0..([Math]::Min(6, $ZigArgs.Length-1))] -join ' ')"
    }
}

$Zig = Ensure-Zig $ZigExe
Write-Host "Using Zig: $Zig" -ForegroundColor Green

$KitDir  = Join-Path $WorkDir "kit"
$ObjDir  = Join-Path $WorkDir "obj"
$IncOut  = Join-Path $KitDir "include"
if (Test-Path $KitDir) { Remove-Item -Recurse -Force $KitDir }
if (Test-Path $ObjDir) { Remove-Item -Recurse -Force $ObjDir }
New-Item -ItemType Directory -Force -Path $KitDir, $ObjDir, $IncOut | Out-Null

# Keep Zig's local cache inside WorkDir so nothing touches global user profile
$env:ZIG_LOCAL_CACHE_DIR  = Join-Path $WorkDir "zig_local_cache"
$env:ZIG_GLOBAL_CACHE_DIR = Join-Path $WorkDir "zig_global_cache"
New-Item -ItemType Directory -Force -Path $env:ZIG_LOCAL_CACHE_DIR, $env:ZIG_GLOBAL_CACHE_DIR | Out-Null

$Target = "x86_64-windows-gnu"

# ------------------------------------------------------------------
# 1. Compile NESRecomp.exe (pure C11, zero ROM data, zero external deps)
# ------------------------------------------------------------------
Write-Host "1/4: Compiling portable NESRecomp.exe..." -ForegroundColor Cyan
$RecompSrcDir = Join-Path $NesRecompRoot "recompiler\src"
$RecompC = @(
    "main_nes.c", "rom_parser.c", "cpu6502_decoder.c",
    "cyc_codegen.c", "game_config.c", "toml.c"
) | ForEach-Object { Join-Path $RecompSrcDir $_ }

$NesRecompExeOut = Join-Path $KitDir "NESRecomp.exe"
Invoke-Zig $Zig (@("cc", "-target", $Target, "-std=c11", "-O2", "-DNDEBUG", "-D_CRT_SECURE_NO_WARNINGS", "-I$RecompSrcDir") + $RecompC + @("-o", $NesRecompExeOut))
Write-Host "  Built NESRecomp.exe ($((Get-Item $NesRecompExeOut).Length) bytes)"

# ------------------------------------------------------------------
# 2. Compile all clean-room runtime & shared-core objects -> libfq_runtime.a
# ------------------------------------------------------------------
Write-Host "2/4: Compiling clean-room runtime + shared-cores into libfq_runtime.a..." -ForegroundColor Cyan

$CycDir    = Join-Path $NesRecompRoot "runner\cyc"
$RunIncDir = Join-Path $NesRecompRoot "runner\include"
$RunSrcDir = Join-Path $NesRecompRoot "runner\src"
$SharedDir = Join-Path $NesRecompRoot "external\shared-cores"
$CoreApiDir = Join-Path $RepoRoot "recomp\core_api"

$CommonInc = @(
    "-I$CoreApiDir",
    "-I$CycDir",
    "-I$RunIncDir",
    "-I$(Join-Path $SharedDir 'recomp-mod-core\include')",
    "-I$(Join-Path $SharedDir 'recomp-mod-core\src')",
    "-I$(Join-Path $SharedDir 'recomp-persistence-core\include')",
    "-I$(Join-Path $SharedDir 'recomp-persistence-core\third_party\zlib')",
    "-I$(Join-Path $SharedDir 'recomp-input-core\include')",
    "-I$(Join-Path $SharedDir 'recomp-diagnostics-core\include')",
    "-I$(Join-Path $SharedDir 'recomp-audio-core\include')",
    "-I$(Join-Path $SharedDir 'recomp-presentation-core\include')"
)

$CommonDefs = @(
    "-DWIN32", "-D_WINDOWS", "-DNDEBUG", "-D_CRT_SECURE_NO_WARNINGS",
    "-D_CRT_SECURE_NO_DEPRECATE", "-D_CRT_NONSTDC_NO_DEPRECATE",
    "-DFQ_CORE_EXPORTS=1", "-DFestersQuestCore_EXPORTS",
    "-DNESRECOMP_NATIVE_INTERVALS=1",
    "-DNESRECOMP_DEBUG_RINGS=0", "-DNESRECOMP_DEBUG_TCP=0",
    "-DNESRECOMP_PPU_HLE=1", "-DNESRECOMP_PPU_NATIVE=1", "-DNESRECOMP_NATIVE_WAIT_LOOPS=1",
    "-DZ_PREFIX"
)

$CSources = @(
    # Core runtime (runner/cyc)
    (Join-Path $CycDir "cpu6502.c"),
    (Join-Path $CycDir "cpu6502_interp.c"),
    (Join-Path $CycDir "hw_machine.c"),
    (Join-Path $CycDir "hw_mapper.c"),
    (Join-Path $CycDir "vendor\emu2413\emu2413.c"),
    (Join-Path $CycDir "hw_ppu.c"),
    (Join-Path $CycDir "hw_apu.c"),
    (Join-Path $CycDir "hw_palette.c"),
    (Join-Path $CycDir "cyc_trace.c"),
    (Join-Path $CycDir "cyc_ring.c"),
    (Join-Path $CycDir "cyc_run.c"),
    (Join-Path $CycDir "cyc_ramview.c"),
    (Join-Path $CycDir "cyc_hooks.c"),
    (Join-Path $CycDir "cyc_host_extras_host_free.c"),
    (Join-Path $CycDir "cyc_mod.c"),
    (Join-Path $CycDir "cyc_cheat.c"),
    (Join-Path $CycDir "cyc_state.c"),
    (Join-Path $CycDir "cyc_video.c"),
    (Join-Path $CycDir "cyc_render.c"),
    (Join-Path $CycDir "cyc_widescreen.c"),
    (Join-Path $CycDir "cyc_interpolation.c"),
    (Join-Path $CycDir "cyc_disk_none.c"),
    # Runner mod/pack C files
    (Join-Path $RunSrcDir "mod_function_hooks.c"),
    (Join-Path $RunSrcDir "mod_savestate.c"),
    (Join-Path $RunSrcDir "nes_inflate.c"),
    # Fester's Quest headless C ABI (Main clean build: FQ_DEV_BUILD=0)
    (Join-Path $CoreApiDir "fq_core.c"),
    # Shared-cores C files
    (Join-Path $SharedDir "recomp-audio-core\src\recomp_audio.c"),
    (Join-Path $SharedDir "recomp-audio-core\src\psx_audio.c"),
    (Join-Path $SharedDir "recomp-diagnostics-core\src\diagnostics_server.c"),
    (Join-Path $SharedDir "recomp-diagnostics-core\src\json_command.c"),
    (Join-Path $SharedDir "recomp-input-core\src\recomp_input.c"),
    (Join-Path $SharedDir "recomp-input-core\src\effects.c"),
    (Join-Path $SharedDir "recomp-mod-core\src\rmod_crc32.c"),
    (Join-Path $SharedDir "recomp-mod-core\src\rmod_sha256.c"),
    (Join-Path $SharedDir "recomp-persistence-core\src\atomic_file.c"),
    (Join-Path $SharedDir "recomp-persistence-core\src\native_writer.c")
)

# Add all zlib C sources
$ZlibDir = Join-Path $SharedDir "recomp-persistence-core\third_party\zlib"
$CSources += @(
    "adler32.c","compress.c","crc32.c","deflate.c","gzclose.c","gzlib.c","gzread.c",
    "gzwrite.c","infback.c","inffast.c","inflate.c","inftrees.c","trees.c","uncompr.c","zutil.c"
) | ForEach-Object { Join-Path $ZlibDir $_ }

$CppSources = @(
    (Join-Path $RunSrcDir "nes_zip.cpp"),
    (Join-Path $RunSrcDir "hdpack_image.cpp"),
    (Join-Path $SharedDir "recomp-diagnostics-core\src\replay_writer.cpp"),
    (Join-Path $SharedDir "recomp-diagnostics-core\src\replay_c.cpp"),
    (Join-Path $SharedDir "recomp-diagnostics-core\src\session.cpp"),
    (Join-Path $SharedDir "recomp-diagnostics-core\src\owner_mailbox.cpp"),
    (Join-Path $SharedDir "recomp-diagnostics-core\src\opaque_writer.cpp"),
    (Join-Path $SharedDir "recomp-diagnostics-core\src\opaque_c.cpp"),
    (Join-Path $SharedDir "recomp-diagnostics-core\src\trace_writer.cpp"),
    (Join-Path $SharedDir "recomp-diagnostics-core\src\session_c.cpp"),
    (Join-Path $SharedDir "recomp-mod-core\src\runtime.cpp"),
    (Join-Path $SharedDir "recomp-persistence-core\src\state_envelope.cpp"),
    (Join-Path $SharedDir "recomp-persistence-core\src\sha256.cpp"),
    (Join-Path $SharedDir "recomp-persistence-core\src\worker.cpp"),
    (Join-Path $SharedDir "recomp-persistence-core\src\slot_store.cpp")
)

$AllObjs = New-Object System.Collections.Generic.List[string]
$Idx = 0

foreach ($Src in $CSources) {
    if (-not (Test-Path $Src)) { throw "Missing C source: $Src" }
    $Idx++
    $Obj = Join-Path $ObjDir ("c_{0:D3}_{1}.o" -f $Idx, [IO.Path]::GetFileNameWithoutExtension($Src))
    Invoke-Zig $Zig (@("cc", "-target", $Target, "-std=c11", "-O2", "-Wno-deprecated-declarations") + $CommonDefs + $CommonInc + @("-c", $Src, "-o", $Obj))
    $AllObjs.Add($Obj)
}

foreach ($Src in $CppSources) {
    if (-not (Test-Path $Src)) { throw "Missing C++ source: $Src" }
    $Idx++
    $Obj = Join-Path $ObjDir ("cpp_{0:D3}_{1}.o" -f $Idx, [IO.Path]::GetFileNameWithoutExtension($Src))
    $CppStd = if ($Src -match 'recomp-diagnostics-core') { "-std=c++20" } else { "-std=c++17" }
    Invoke-Zig $Zig (@("c++", "-target", $Target, $CppStd, "-O2", "-Wno-deprecated-declarations") + $CommonDefs + $CommonInc + @("-c", $Src, "-o", $Obj))
    $AllObjs.Add($Obj)
}

$ArchivePath = Join-Path $KitDir "libfq_runtime.a"
Invoke-Zig $Zig (@("ar", "rcs", $ArchivePath) + $AllObjs.ToArray())
Write-Host "  Archived $($AllObjs.Count) clean-room object files -> libfq_runtime.a ($((Get-Item $ArchivePath).Length) bytes)"

# ------------------------------------------------------------------
# 3. Copy minimal headers + game.toml + seeds.txt (100% clean-room!)
# ------------------------------------------------------------------
Write-Host "3/4: Copying minimal headers, game.toml, and seeds.txt..." -ForegroundColor Cyan
Get-ChildItem -Path $CycDir -Filter "*.h" | Copy-Item -Destination $IncOut -Force
Get-ChildItem -Path $RunIncDir -Filter "*.h" | Copy-Item -Destination $IncOut -Force
$CommonDir = Join-Path $NesRecompRoot "common"
if (Test-Path $CommonDir) {
    New-Item -ItemType Directory -Force -Path (Join-Path $IncOut "common") | Out-Null
    Get-ChildItem -Path $CommonDir -Filter "*.h" | Copy-Item -Destination (Join-Path $IncOut "common") -Force
}

Copy-Item -Force (Join-Path $RepoRoot "recomp\game.toml") $KitDir
Copy-Item -Force (Join-Path $RepoRoot "recomp\seeds.txt") $KitDir

# Write DLL export definition file so zig/lld exports EVERY fq_* C ABI symbol cleanly
$DefContent = @"
LIBRARY FestersQuestCore
EXPORTS
    fq_init_from_file
    fq_init_from_memory
    fq_reset
    fq_shutdown
    fq_step_frame
    fq_get_snapshot
    fq_pull_audio_pcm
    fq_set_no_flicker
    fq_get_no_flicker
    fq_set_expanded_ultrawide_culling
    fq_get_expanded_ultrawide_culling
    fq_get_chr_rom
    fq_get_prg_hash
    fq_get_frame_seconds
"@
Set-Content -Path (Join-Path $KitDir "FestersQuestCore.def") -Value $DefContent -Encoding ASCII

# ------------------------------------------------------------------
# 4. Package FestersQuest-RecompKit.zip
# ------------------------------------------------------------------
Write-Host "4/4: Packaging $OutZip..." -ForegroundColor Cyan
$OutDir = Split-Path $OutZip -Parent
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
if (Test-Path $OutZip) { Remove-Item -Force $OutZip }
Compress-Archive -Path (Join-Path $KitDir "*") -DestinationPath $OutZip -CompressionLevel Optimal
Write-Host "DONE! RecompKit size: $([Math]::Round((Get-Item $OutZip).Length / 1MB, 2)) MB ($OutZip)" -ForegroundColor Green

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
    [string]$AndroidNdkRoot = "",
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
# 3b. Optional Android arm64-v8a clean-room runtime + minimal NDK sysroot
#     (auto-enabled when Android NDK is available, e.g. on GitHub Actions!)
# ------------------------------------------------------------------
function Find-AndroidNdk([string]$Hint) {
    $Candidates = New-Object System.Collections.Generic.List[string]
    if ($Hint) { $Candidates.Add($Hint) }
    foreach ($EnvVar in @($env:ANDROID_NDK_LATEST_HOME, $env:ANDROID_NDK_HOME, $env:ANDROID_NDK_ROOT, $env:NDKROOT, $env:NDK_ROOT)) {
        if ($EnvVar) { $Candidates.Add($EnvVar) }
    }
    foreach ($SdkBase in @($env:ANDROID_HOME, $env:ANDROID_SDK_ROOT, "C:\Android\android-sdk", (Join-Path $env:LOCALAPPDATA "Android\Sdk"))) {
        if ($SdkBase -and (Test-Path (Join-Path $SdkBase "ndk"))) {
            $NdkDirs = Get-ChildItem -Path (Join-Path $SdkBase "ndk") -Directory -ErrorAction SilentlyContinue | Sort-Object Name -Descending
            foreach ($d in $NdkDirs) { $Candidates.Add($d.FullName) }
        }
    }
    foreach ($Cand in $Candidates) {
        if ($Cand -and (Test-Path (Join-Path $Cand "toolchains\llvm\prebuilt\windows-x86_64\bin\clang.exe"))) {
            return (Resolve-Path $Cand).Path
        }
    }
    return $null
}

$NdkRoot = Find-AndroidNdk $AndroidNdkRoot
if ($NdkRoot) {
    Write-Host "3b/4: Building Android arm64-v8a clean-room runtime (NDK: $NdkRoot)..." -ForegroundColor Cyan
    $NdkPrebuilt = Join-Path $NdkRoot "toolchains\llvm\prebuilt\windows-x86_64"
    $NdkClang    = Join-Path $NdkPrebuilt "bin\clang.exe"
    $NdkClangPP  = Join-Path $NdkPrebuilt "bin\clang++.exe"
    $NdkAr       = Join-Path $NdkPrebuilt "bin\llvm-ar.exe"
    $NdkSysroot  = Join-Path $NdkPrebuilt "sysroot"

    $AndroidKitDir = Join-Path $KitDir "android_arm64"
    $AndroidObjDir = Join-Path $WorkDir "obj_android_arm64"
    $AndroidLibOut = Join-Path $AndroidKitDir "sysroot_lib"
    $AndroidIncOut = Join-Path $AndroidKitDir "sysroot_inc"
    if (Test-Path $AndroidObjDir) { Remove-Item -Recurse -Force $AndroidObjDir }
    New-Item -ItemType Directory -Force -Path $AndroidKitDir, $AndroidObjDir, $AndroidLibOut, $AndroidIncOut | Out-Null

    $AndroidTarget = "--target=aarch64-none-linux-android28"
    $AndroidDefs = @(
        "-DANDROID", "-D__ANDROID__", "-DNDEBUG",
        "-DHAVE_UNISTD_H", "-DHAVE_STDARG_H",
        "-DFQ_CORE_EXPORTS=1", "-DFestersQuestCore_EXPORTS",
        "-DNESRECOMP_NATIVE_INTERVALS=1",
        "-DNESRECOMP_DEBUG_RINGS=0", "-DNESRECOMP_DEBUG_TCP=0",
        "-DNESRECOMP_PPU_HLE=1", "-DNESRECOMP_PPU_NATIVE=1", "-DNESRECOMP_NATIVE_WAIT_LOOPS=1",
        "-DZ_PREFIX"
    )

    $AndroidObjs = New-Object System.Collections.Generic.List[string]
    $AIdx = 0
    foreach ($Src in $CSources) {
        $AIdx++
        $Obj = Join-Path $AndroidObjDir ("c_{0:D3}_{1}.o" -f $AIdx, [IO.Path]::GetFileNameWithoutExtension($Src))
        & $NdkClang $AndroidTarget "--sysroot=$NdkSysroot" -std=c11 -fPIC -O2 -fvisibility=hidden -Wno-deprecated-declarations @AndroidDefs @CommonInc -c $Src -o $Obj
        if ($LASTEXITCODE -ne 0) { throw "Android NDK clang failed on $Src (exit $LASTEXITCODE)" }
        $AndroidObjs.Add($Obj)
    }
    foreach ($Src in $CppSources) {
        $AIdx++
        $Obj = Join-Path $AndroidObjDir ("cpp_{0:D3}_{1}.o" -f $AIdx, [IO.Path]::GetFileNameWithoutExtension($Src))
        $CppStd = if ($Src -match 'recomp-diagnostics-core') { "-std=c++20" } else { "-std=c++17" }
        & $NdkClangPP $AndroidTarget "--sysroot=$NdkSysroot" $CppStd -fPIC -O2 -fvisibility=hidden -Wno-deprecated-declarations @AndroidDefs @CommonInc -c $Src -o $Obj
        if ($LASTEXITCODE -ne 0) { throw "Android NDK clang++ failed on $Src (exit $LASTEXITCODE)" }
        $AndroidObjs.Add($Obj)
    }

    $AndroidArchive = Join-Path $AndroidKitDir "libfq_runtime.a"
    & $NdkAr rcs $AndroidArchive @($AndroidObjs.ToArray())
    if ($LASTEXITCODE -ne 0) { throw "Android llvm-ar failed (exit $LASTEXITCODE)" }
    Write-Host "  Archived $($AndroidObjs.Count) Android arm64 objects -> libfq_runtime.a ($((Get-Item $AndroidArchive).Length) bytes)"

    # Copy minimal Apache-2.0 Android NDK API-28 link stubs & static C++ runtime
    $NdkArchLib = Join-Path $NdkSysroot "usr\lib\aarch64-linux-android"
    $NdkApiLib  = Join-Path $NdkArchLib "28"
    foreach ($f in @("crtbegin_so.o", "crtend_so.o", "libc.so", "libm.so", "libdl.so", "liblog.so")) {
        $srcF = Join-Path $NdkApiLib $f
        if (-not (Test-Path $srcF)) { throw "Missing NDK API-28 file: $srcF" }
        Copy-Item -Force $srcF $AndroidLibOut
    }
    foreach ($f in @("libc++_static.a", "libc++abi.a")) {
        $srcF = Join-Path $NdkArchLib $f
        if (Test-Path $srcF) { Copy-Item -Force $srcF $AndroidLibOut }
    }
    $Builtins = Get-ChildItem -Path (Join-Path $NdkPrebuilt "lib\clang") -Recurse -Filter "libclang_rt.builtins-aarch64-android.a" -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($Builtins) { Copy-Item -Force $Builtins.FullName (Join-Path $AndroidLibOut "libclang_rt.builtins-aarch64-android.a") }
    $Unwind = Get-ChildItem -Path (Join-Path $NdkPrebuilt "lib\clang") -Recurse -Filter "libunwind.a" -ErrorAction SilentlyContinue | Where-Object { $_.FullName -match 'aarch64' } | Select-Object -First 1
    if ($Unwind) { Copy-Item -Force $Unwind.FullName (Join-Path $AndroidLibOut "libunwind.a") }

    # Copy minimal Bionic C headers (skip huge c++/, vulkan/, media/, GLES*/ trees)
    $NdkUsrInc = Join-Path $NdkSysroot "usr\include"
    $ExcludeDirs = @("c++", "vulkan", "vk_video", "GLES", "GLES2", "GLES3", "EGL", "KHR", "SLES", "OMXAL", "media", "camera", "aaudio", "amidi", "neuralnetworks", "jnigraphics")
    Get-ChildItem -Path $NdkUsrInc -File -Filter "*.h" | Copy-Item -Destination $AndroidIncOut -Force
    foreach ($Sub in @("aarch64-linux-android", "android", "asm-generic", "bits", "linux", "sys")) {
        $SrcSub = Join-Path $NdkUsrInc $Sub
        if (Test-Path $SrcSub) {
            Copy-Item -Recurse -Force $SrcSub (Join-Path $AndroidIncOut $Sub)
        }
    }

    # Linker version script: export ONLY the 14 fq_* C ABI symbols (hides zlib/C++ so zero collision with libUnreal.so!)
    $MapContent = @"
{
  global:
    fq_init_from_file;
    fq_init_from_memory;
    fq_reset;
    fq_shutdown;
    fq_step_frame;
    fq_get_snapshot;
    fq_pull_audio_pcm;
    fq_set_no_flicker;
    fq_get_no_flicker;
    fq_set_expanded_ultrawide_culling;
    fq_get_expanded_ultrawide_culling;
    fq_get_chr_rom;
    fq_get_prg_hash;
    fq_get_frame_seconds;
  local:
    *;
};
"@
    Set-Content -Path (Join-Path $AndroidKitDir "FestersQuestCore.map") -Value $MapContent -Encoding ASCII
} else {
    Write-Host "3b/4: Android NDK not detected — skipping optional android_arm64 runtime (Win64 RecompKit unaffected)." -ForegroundColor Yellow
}

# ------------------------------------------------------------------
# 4. Package FestersQuest-RecompKit.zip
# ------------------------------------------------------------------
Write-Host "4/4: Packaging $OutZip..." -ForegroundColor Cyan
$OutDir = Split-Path $OutZip -Parent
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
if (Test-Path $OutZip) { Remove-Item -Force $OutZip }
Compress-Archive -Path (Join-Path $KitDir "*") -DestinationPath $OutZip -CompressionLevel Optimal
Write-Host "DONE! RecompKit size: $([Math]::Round((Get-Item $OutZip).Length / 1MB, 2)) MB ($OutZip)" -ForegroundColor Green

<#
.SYNOPSIS
    Automated clean-room builder & packager for Fester's Quest (NES Static Recompilation -> Unreal Engine 5.9).

.DESCRIPTION
    Fetches third-party toolchains (nesrecomp, SDL 3.4.22), verifies the user's legally dumped
    Fester's Quest (USA).nes ROM, statically recompiles FestersQuestCore.dll, generates UE5
    materials/map via FQAssetGenerator, and cooks & packages a standalone Windows build.

.EXAMPLE
    .\tools\build_and_package.ps1 -RomPath "C:\ROMs\Fester's Quest (USA).nes"

.EXAMPLE
    .\tools\build_and_package.ps1 -UE5Root "D:\Epic\UE_5.9" -RomPath ".\Fester's Quest (USA).nes" -CreateDesktopShortcut
#>
[CmdletBinding()]
param(
    [string]$RomPath = "",
    [string]$UE5Root = "",
    [switch]$SkipDeps,
    [switch]$SkipCore,
    [switch]$SkipUE,
    [switch]$DevBuild,
    [switch]$CreateDesktopShortcut,
    [switch]$AllowUnverifiedRom,
    [switch]$CheckOnly
)

$ErrorActionPreference = "Stop"

$RepoRoot        = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$ExpectedSha256  = "3827DC6D9341105474E8966354AEA5B4114D5957D4D8BFC43D92172750E91260"
$ExpectedSize    = 262160
$NesRecompUrl    = "https://github.com/RetroPortingToolKit/nesrecomp.git"
$NesRecompCommit = "992c30c236c00269000fcf604d7fc20fdee644ea"
$SdlVersion      = "3.4.22"
$SdlZipUrl       = "https://github.com/libsdl-org/SDL/releases/download/release-$SdlVersion/SDL3-devel-$SdlVersion-VC.zip"

function Write-Step([string]$Msg) {
    Write-Host "`n================================================================" -ForegroundColor DarkCyan
    Write-Host "  $Msg" -ForegroundColor Cyan
    Write-Host "================================================================" -ForegroundColor DarkCyan
}

function Find-Tool([string]$Name, [string[]]$ExtraPaths = @()) {
    $cmd = Get-Command $Name -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    foreach ($p in $ExtraPaths) {
        if ($p -and (Test-Path $p)) { return $p }
    }
    return $null
}

function Find-UE5Root([string]$Hint) {
    if ($Hint) {
        $HintBat = [System.IO.Path]::Combine($Hint, "Engine\Build\BatchFiles\Build.bat")
        if (Test-Path -LiteralPath $HintBat -ErrorAction SilentlyContinue) {
            return $Hint
        }
    }

    # Check Epic Games Launcher manifest
    $Manifest = "C:\ProgramData\Epic\UnrealEngineLauncher\LauncherInstalled.dat"
    if (Test-Path -LiteralPath $Manifest -ErrorAction SilentlyContinue) {
        try {
            $Json = Get-Content $Manifest -Raw | ConvertFrom-Json
            foreach ($app in $Json.InstallationList) {
                if ($app.AppName -eq "UE_5.9" -and $app.InstallLocation) {
                    $Bat = [System.IO.Path]::Combine($app.InstallLocation, "Engine\Build\BatchFiles\Build.bat")
                    if (Test-Path -LiteralPath $Bat -ErrorAction SilentlyContinue) {
                        return $app.InstallLocation
                    }
                }
            }
        } catch {}
    }

    # Check common install locations across C..F (using System.IO.Path::Combine so missing drive letters never throw)
    $Candidates = @(
        "C:\Program Files\Epic Games\UE_5.9",
        "D:\Program Files\Epic Games\UE_5.9",
        "D:\Epic Games\UE_5.9",
        "E:\Program Files\Epic Games\UE_5.9",
        "E:\Games\Epic\UE_5.9",
        "E:\Epic Games\UE_5.9",
        "F:\Epic Games\UE_5.9"
    )
    foreach ($c in $Candidates) {
        $Bat = [System.IO.Path]::Combine($c, "Engine\Build\BatchFiles\Build.bat")
        if (Test-Path -LiteralPath $Bat -ErrorAction SilentlyContinue) {
            return $c
        }
    }
    return $null
}

function Find-VS2022 {
    $VsWhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $VsWhere)) { return $null }
    $Path = & $VsWhere -version "[17.0,18.0)" -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null | Select-Object -First 1
    return $Path
}

function Test-DotNet481DevPack {
    $Paths = @(
        (Join-Path ${env:ProgramFiles(x86)} "Reference Assemblies\Microsoft\Framework\.NETFramework\v4.8.1\mscorlib.dll"),
        (Join-Path ${env:ProgramFiles(x86)} "Reference Assemblies\Microsoft\Framework\.NETFramework\v4.8\mscorlib.dll")
    )
    foreach ($p in $Paths) {
        if (Test-Path $p) { return $true }
    }
    return $false
}

function Invoke-Checked([string]$FilePath, [string[]]$Arguments, [string]$WorkingDir = $RepoRoot) {
    Write-Host "> $FilePath $($Arguments -join ' ')" -ForegroundColor DarkGray
    Push-Location $WorkingDir
    try {
        & $FilePath @Arguments
        if ($LASTEXITCODE -ne 0) {
            throw "Command failed with exit code ${LASTEXITCODE}: $FilePath"
        }
    } finally {
        Pop-Location
    }
}

Write-Step "1/6: Checking Toolchain & Prerequisites"

$GitExe   = Find-Tool "git"   @("C:\Program Files\Git\cmd\git.exe")
$CMakeExe = Find-Tool "cmake" @("C:\Program Files\CMake\bin\cmake.exe")
$VSPath   = Find-VS2022
$HasNet48 = Test-DotNet481DevPack
$DetectedUE = Find-UE5Root $UE5Root

Write-Host ("  Git           : " + $(if ($GitExe)     { "OK ($GitExe)" }     else { "MISSING" }))
Write-Host ("  CMake         : " + $(if ($CMakeExe)   { "OK ($CMakeExe)" }   else { "MISSING" }))
Write-Host ("  VS 2022 C++   : " + $(if ($VSPath)     { "OK ($VSPath)" }     else { "MISSING" }))
Write-Host ("  .NET 4.8+ SDK : " + $(if ($HasNet48)   { "OK" }               else { "MISSING (required for UE5 Editor asset build)" }))
Write-Host ("  UE 5.9        : " + $(if ($DetectedUE) { "OK ($DetectedUE)" } else { "MISSING" }))

if ($CheckOnly) {
    Write-Host "`nCheckOnly complete." -ForegroundColor Green
    exit 0
}

if (-not $SkipDeps -and -not $GitExe)   { throw "Git not found. Install Git for Windows (https://git-scm.com) and re-run." }
if ((-not $SkipDeps -or -not $SkipCore) -and -not $CMakeExe) { throw "CMake not found. Install CMake 3.20+ (https://cmake.org) and re-run." }
if ((-not $SkipDeps -or -not $SkipCore -or -not $SkipUE) -and -not $VSPath) {
    throw "Visual Studio 2022 with C++ Desktop workload (MSVC v143) not found."
}
if (-not $SkipUE -and -not $DetectedUE) {
    throw "Unreal Engine 5.9 not found. Pass -UE5Root 'C:\Path\To\UE_5.9'."
}
if (-not $SkipUE -and -not $HasNet48) {
    throw ".NET Framework 4.8 / 4.8.1 Developer Pack not found. Install via Visual Studio Installer -> Individual Components -> .NET Framework 4.8.1 SDK."
}

# --- Step 2: Verify & stage user's legally dumped ROM ---
Write-Step "2/6: Verifying Local ROM"

$LocalRom = Join-Path $RepoRoot "Fester's Quest (USA).nes"
if ($RomPath -and (Test-Path $RomPath)) {
    $ResolvedIn = (Resolve-Path $RomPath).Path
    if ($ResolvedIn -ne $LocalRom) {
        Copy-Item -Force $ResolvedIn $LocalRom
        Write-Host "  Copied ROM to workspace root (gitignored): $LocalRom"
    }
}

if (-not (Test-Path $LocalRom)) {
    throw "ROM not found! Provide your legally dumped 'Fester's Quest (USA).nes' via -RomPath or place it at: $LocalRom"
}

$RomInfo = Get-Item $LocalRom
$RomHash = (Get-FileHash -Path $LocalRom -Algorithm SHA256).Hash.ToUpperInvariant()
Write-Host "  ROM File : $($RomInfo.Name) ($($RomInfo.Length) bytes)"
Write-Host "  SHA-256  : $RomHash"

if ($RomHash -ne $ExpectedSha256 -or $RomInfo.Length -ne $ExpectedSize) {
    if (-not $AllowUnverifiedRom) {
        throw "ROM checksum mismatch! Expected Fester's Quest (USA).nes ($ExpectedSize bytes, SHA-256 $ExpectedSha256). Pass -AllowUnverifiedRom to bypass."
    }
    Write-Warning "Proceeding with unverified ROM (-AllowUnverifiedRom set)."
} else {
    Write-Host "  Status   : VERIFIED USA ROM (MMC1 / SLROM)" -ForegroundColor Green
}

# --- Step 3: Third-party toolchains (nesrecomp + SDL 3.4.22) ---
$NesRecompDir    = Join-Path $RepoRoot "third_party\nesrecomp"
$NesRecompSrcDir = Join-Path $NesRecompDir "recompiler"
$NesRecompBldDir = Join-Path $NesRecompDir "build\recompiler"
$NesRecompExe    = Join-Path $NesRecompBldDir "Release\NESRecomp.exe"
$SdlRootDir      = Join-Path $RepoRoot "third_party\sdl3\SDL3-$SdlVersion"
$SdlDllPath      = Join-Path $SdlRootDir "lib\x64\SDL3.dll"

if (-not $SkipDeps) {
    Write-Step "3/6: Fetching & Building Third-Party Toolchains (nesrecomp + SDL $SdlVersion)"

    $ThirdParty = Join-Path $RepoRoot "third_party"
    New-Item -ItemType Directory -Force -Path $ThirdParty | Out-Null

    if (-not (Test-Path (Join-Path $NesRecompSrcDir "CMakeLists.txt"))) {
        Write-Host "  Cloning RetroPortingToolKit/nesrecomp..."
        if (Test-Path $NesRecompDir) { Remove-Item -Recurse -Force $NesRecompDir }
        Invoke-Checked $GitExe @("clone", "--recursive", $NesRecompUrl, $NesRecompDir)
        Invoke-Checked $GitExe @("-C", $NesRecompDir, "checkout", $NesRecompCommit)
        Invoke-Checked $GitExe @("-C", $NesRecompDir, "submodule", "update", "--init", "--recursive")
    } else {
        Write-Host "  nesrecomp already present at $NesRecompDir"
    }

    if (-not (Test-Path $NesRecompExe)) {
        Write-Host "  Building NESRecomp host compiler..."
        Invoke-Checked $CMakeExe @("-S", $NesRecompSrcDir, "-B", $NesRecompBldDir, "-G", "Visual Studio 17 2022", "-A", "x64")
        Invoke-Checked $CMakeExe @("--build", $NesRecompBldDir, "--config", "Release", "--target", "NESRecomp", "--parallel")
    } else {
        Write-Host "  NESRecomp.exe already built: $NesRecompExe"
    }

    if (-not (Test-Path $SdlDllPath)) {
        Write-Host "  Downloading Official SDL $SdlVersion Win64 VC SDK..."
        $SdlParent = Join-Path $RepoRoot "third_party\sdl3"
        New-Item -ItemType Directory -Force -Path $SdlParent | Out-Null
        $ZipFile = Join-Path $SdlParent "SDL3-devel-$SdlVersion-VC.zip"
        [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
        Invoke-WebRequest -Uri $SdlZipUrl -OutFile $ZipFile -UseBasicParsing
        Write-Host "  Extracting SDL $SdlVersion SDK..."
        Expand-Archive -Path $ZipFile -DestinationPath $SdlParent -Force
        Remove-Item -Force $ZipFile
    } else {
        Write-Host "  SDL $SdlVersion SDK already present: $SdlRootDir"
    }
} else {
    Write-Step "3/6: Skipping Third-Party Dependency Fetch (-SkipDeps)"
}

# --- Step 4: Statically Recompile Fester's Quest Core DLL ---
$CoreBuildDir = Join-Path $RepoRoot "recomp\build_standalone"
$MainCoreDll  = Join-Path $CoreBuildDir "Release\FestersQuestCore.dll"
$DevCoreDll   = Join-Path $CoreBuildDir "dev\Release\FestersQuestCore.dll"

if (-not $SkipCore) {
    Write-Step "4/6: Statically Recompiling Fester's Quest Core (FestersQuestCore.dll)"
    $RecompSrc = Join-Path $RepoRoot "recomp"
    Invoke-Checked $CMakeExe @(
        "-S", $RecompSrc,
        "-B", $CoreBuildDir,
        "-G", "Visual Studio 17 2022",
        "-A", "x64",
        "-DNESRECOMP_ROOT=$NesRecompDir",
        "-DNESRECOMP_ROM=$LocalRom",
        "-DNESRECOMP_HOST_COMPILER=$NesRecompExe"
    )

    $Targets = @("FestersQuestCore", "fq_core_test")
    if ($DevBuild) { $Targets += "FestersQuestCoreDev" }
    Invoke-Checked $CMakeExe (@("--build", $CoreBuildDir, "--config", "Release", "--parallel", "--target") + $Targets)

    $CoreTestExe = Join-Path $CoreBuildDir "Release\fq_core_test.exe"
    if (Test-Path $CoreTestExe) {
        Write-Host "  Running headless core ABI smoke test..."
        Invoke-Checked $CoreTestExe @($LocalRom)
    }
} else {
    Write-Step "4/6: Skipping Core Recompilation (-SkipCore)"
}

# --- Step 5: Build UE 5.9 Editor, Generate Materials/Map & Package Standalone Game ---
$UProject = Join-Path $RepoRoot "FestersQuestUE\FestersQuestUE.uproject"
$PackDir  = Join-Path $RepoRoot "Packaged"
$WinDir   = Join-Path $PackDir "Windows"
$WinBin   = Join-Path $WinDir "FestersQuestUE\Binaries\Win64"
$BuildBat = Join-Path $DetectedUE "Engine\Build\BatchFiles\Build.bat"
$RunUAT   = Join-Path $DetectedUE "Engine\Build\BatchFiles\RunUAT.bat"
$EditorCmd = Join-Path $DetectedUE "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"

if (-not $SkipUE) {
    Write-Step "5/6: Building Unreal Engine 5.9 Project, Generating Assets & Packaging"

    # Always force clean Main build (FQ_DEV_BUILD=0) for Packaged\Windows
    $env:FQ_DEV_BUILD = "0"
    $MakefileBin = Join-Path $RepoRoot "FestersQuestUE\Intermediate\Build\Win64\x64\FestersQuestUE\Development\Makefile.bin"
    if (Test-Path $MakefileBin) { Remove-Item -Force $MakefileBin }

    Write-Host "  [1/3] Building FestersQuestUEEditor (Win64 Development)..."
    Invoke-Checked $BuildBat @("FestersQuestUEEditor", "Win64", "Development", "-Project=$UProject", "-WaitMutex", "-FromMsBuild")

    Write-Host "  [2/3] Generating 2.5D, SpriteCard, Classic2D, CRT Filter Materials & Main.umap..."
    Invoke-Checked $EditorCmd @($UProject, "-run=FQAssetGenerator", "-unattended", "-nop4", "-nosplash")

    # Point DefaultEngine.ini to generated /Game/Maps/Main.Main
    $IniPath = Join-Path $RepoRoot "FestersQuestUE\Config\DefaultEngine.ini"
    $IniText = Get-Content $IniPath -Raw
    $IniText = $IniText -replace "GameDefaultMap=/Engine/Maps/Entry\.Entry", "GameDefaultMap=/Game/Maps/Main.Main"
    $IniText = $IniText -replace "EditorStartupMap=/Engine/Maps/Entry\.Entry", "EditorStartupMap=/Game/Maps/Main.Main"
    Set-Content -Path $IniPath -Value $IniText -NoNewline

    Write-Host "  [3/3] Cooking & Packaging Standalone Win64 Main Build..."
    Invoke-Checked $RunUAT @(
        "BuildCookRun",
        "-project=$UProject",
        "-noP4", "-platform=Win64", "-clientconfig=Development",
        "-cook", "-allmaps", "-build", "-stage", "-pak", "-archive",
        "-archivedirectory=$PackDir"
    )
} else {
    Write-Step "5/6: Skipping Unreal Engine Build (-SkipUE)"
}

# --- Step 6: Stage Companion DLLs, Local ROM & Launchers ---
Write-Step "6/6: Staging Companion DLLs, Local ROM & Launchers"

if (Test-Path $WinBin) {
    if (Test-Path $MainCoreDll) { Copy-Item -Force $MainCoreDll $WinBin }
    if (Test-Path $SdlDllPath)  { Copy-Item -Force $SdlDllPath  $WinBin }
    Copy-Item -Force $LocalRom $WinDir
    $AppIconSrc = Join-Path $RepoRoot "FestersQuestUE\Build\Windows\Application.ico"
    $AppIconDst = Join-Path $WinDir "FestersQuest.ico"
    if (Test-Path $AppIconSrc) { Copy-Item -Force $AppIconSrc $AppIconDst }

    # Portable launcher (uses %~dp0 so it works from any folder)
    $LauncherPath = Join-Path $RepoRoot "Play_FestersQuest.bat"
    $LauncherBody = "@echo off`r`ncd /d `"%~dp0Packaged\Windows`"`r`nstart `"`" `"%~dp0Packaged\Windows\FestersQuestUE.exe`"`r`n"
    Set-Content -Path $LauncherPath -Value $LauncherBody -Encoding ASCII

    if ($CreateDesktopShortcut) {
        try {
            $Desktop = [Environment]::GetFolderPath("Desktop")
            $Wsh = New-Object -ComObject WScript.Shell
            $Lnk = $Wsh.CreateShortcut((Join-Path $Desktop "Fester's Quest 2.5D.lnk"))
            $Lnk.TargetPath = Join-Path $WinDir "FestersQuestUE.exe"
            $Lnk.WorkingDirectory = $WinDir
            $Lnk.Description = "Fester's Quest - Unreal Engine 5.9 2.5D Static Recompilation"
            if (Test-Path $AppIconDst) {
                $Lnk.IconLocation = "$AppIconDst,0"
            } else {
                $Lnk.IconLocation = "$(Join-Path $WinDir 'FestersQuestUE.exe'),0"
            }
            $Lnk.Save()
            Write-Host "  Created Desktop shortcut: Fester's Quest 2.5D.lnk" -ForegroundColor Green
        } catch {
            Write-Warning "Could not create Desktop shortcut: $_"
        }
    }
} else {
    Write-Warning "Packaged output folder not found at $WinBin (skipping staging)."
}

# Optional isolated Dev Build (Noclip + God Mode, strictly separated into Packaged\Windows_Dev\)
if ($DevBuild -and -not $SkipUE -and (Test-Path $WinDir)) {
    Write-Step "Optional: Building Isolated Dev Build (Packaged\Windows_Dev)"
    $MakefileBin = Join-Path $RepoRoot "FestersQuestUE\Intermediate\Build\Win64\x64\FestersQuestUE\Development\Makefile.bin"
    if (Test-Path $MakefileBin) { Remove-Item -Force $MakefileBin }

    $env:FQ_DEV_BUILD = "1"
    Invoke-Checked $BuildBat @("FestersQuestUE", "Win64", "Development", "-Project=$UProject", "-WaitMutex", "-FromMsBuild")

    $DevDir    = Join-Path $PackDir "Windows_Dev"
    $DevSub    = Join-Path $DevDir "FestersQuestUE"
    $DevBin    = Join-Path $DevSub "Binaries\Win64"
    New-Item -ItemType Directory -Force -Path $DevBin | Out-Null

    # Share read-only Engine & cooked Content via directory junctions (saves ~1 GB disk space)
    $DevEngine  = Join-Path $DevDir "Engine"
    $DevContent = Join-Path $DevSub "Content"
    if (-not (Test-Path $DevEngine))  { cmd /c mklink /J "`"$DevEngine`"" "`"$(Join-Path $WinDir 'Engine')`"" | Out-Null }
    if (-not (Test-Path $DevContent)) { cmd /c mklink /J "`"$DevContent`"" "`"$(Join-Path $WinDir 'FestersQuestUE\Content')`"" | Out-Null }

    # Copy companion runtime DLLs (tbbmalloc, tbb12, D3D12, DML, SDL3) + Dev EXE + Dev Core DLL
    Copy-Item -Force (Join-Path $WinDir "FestersQuestUE.exe") $DevDir -ErrorAction SilentlyContinue
    Copy-Item -Recurse -Force (Join-Path $WinBin "*") $DevBin
    Copy-Item -Force (Join-Path $RepoRoot "FestersQuestUE\Binaries\Win64\FestersQuestUE.exe") $DevBin
    Copy-Item -Force $DevCoreDll $DevBin
    Copy-Item -Force $LocalRom $DevDir

    # Restore main workspace binaries back to clean Main build so no Dev binary lingers
    $env:FQ_DEV_BUILD = "0"
    Copy-Item -Force (Join-Path $WinBin "FestersQuestUE.exe") (Join-Path $RepoRoot "FestersQuestUE\Binaries\Win64\FestersQuestUE.exe")
    Copy-Item -Force $MainCoreDll (Join-Path $RepoRoot "FestersQuestUE\Binaries\Win64\FestersQuestCore.dll")
    if (Test-Path $MakefileBin) { Remove-Item -Force $MakefileBin }

    $DevLauncher = Join-Path $RepoRoot "Play_FestersQuest_DEV.bat"
    $DevBody = "@echo off`r`ncd /d `"%~dp0Packaged\Windows_Dev`"`r`nstart `"`" `"%~dp0Packaged\Windows_Dev\FestersQuestUE.exe`"`r`n"
    Set-Content -Path $DevLauncher -Value $DevBody -Encoding ASCII
    Write-Host "  Isolated Dev build staged at: $DevDir" -ForegroundColor Green
}

Write-Host "`n================================================================" -ForegroundColor Green
Write-Host "  BUILD COMPLETE! Launch your game using:" -ForegroundColor Green
Write-Host "    $(Join-Path $RepoRoot 'Play_FestersQuest.bat')" -ForegroundColor Yellow
Write-Host "================================================================" -ForegroundColor Green

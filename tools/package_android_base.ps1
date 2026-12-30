<#
.SYNOPSIS
    Builds and packages a 100% clean-room FestersQuestUE-Android-Base.apk (ZERO ROMs, ZERO libFestersQuestCore.so)
    from Unreal Engine 5.9 so end users can build their own sideloadable Android APK inside FestersQuestSetup.exe
    without installing Android Studio, NDK, Java, or Unreal Engine!

.EXAMPLE
    .\tools\package_android_base.ps1 -UE5Root "E:\Games\Epic\UE_5.9"
#>
[CmdletBinding()]
param(
    [string]$UE5Root = "E:\Games\Epic\UE_5.9",
    [string]$ProjectFile = "",
    [string]$OutApk = "",
    [ValidateSet("Development", "Shipping")]
    [string]$Config = "Development"
)

$ErrorActionPreference = "Stop"

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
if (-not $ProjectFile) { $ProjectFile = Join-Path $RepoRoot "FestersQuestUE\FestersQuestUE.uproject" }
if (-not $OutApk)      { $OutApk      = Join-Path $RepoRoot "dist\FestersQuestUE-Android-Base.apk" }

$RunUAT = Join-Path $UE5Root "Engine\Build\BatchFiles\RunUAT.bat"
if (-not (Test-Path $RunUAT)) {
    throw "Unreal Engine 5.9 RunUAT.bat not found at: $RunUAT"
}
if (-not (Test-Path $ProjectFile)) {
    throw "UE project file not found at: $ProjectFile"
}
foreach ($v in @('ANDROID_HOME', 'NDKROOT', 'NDK_ROOT', 'JAVA_HOME')) {
    if (-not [Environment]::GetEnvironmentVariable($v, 'Process')) {
        $u = [Environment]::GetEnvironmentVariable($v, 'User')
        if ($u) { [Environment]::SetEnvironmentVariable($v, $u, 'Process') }
    }
}
# UE 5.9 uses Gradle 8.13 which supports JDK 17..21 (fails with "major version 69" on JDK 25 JBR)
$releaseFile = if ($env:JAVA_HOME) { Join-Path $env:JAVA_HOME "release" } else { "" }
if ($releaseFile -and (Test-Path $releaseFile)) {
    $relTxt = Get-Content $releaseFile -Raw
    if ($relTxt -match 'JAVA_VERSION="(2[4-9]|[3-9]\d)\.') {
        foreach ($candJdk in @("C:\Program Files\Java\jdk-21", "C:\Program Files\Java\jdk-17")) {
            if (Test-Path (Join-Path $candJdk "bin\javac.exe")) {
                Write-Host "Using Gradle-compatible JDK: $candJdk (instead of JDK 25 JBR)" -ForegroundColor Yellow
                $env:JAVA_HOME = $candJdk
                $env:PATH = "$candJdk\bin;$env:PATH"
                $jdkFwd = $candJdk.Replace('\', '/')
                $env:GRADLE_OPTS = "-Dorg.gradle.java.home=`"$jdkFwd`""
                break
            }
        }
    }
}
if (-not $env:ANDROID_HOME -or -not (Test-Path $env:ANDROID_HOME)) {
    throw "ANDROID_HOME is not configured. Install Android Studio and run `"$UE5Root\Engine\Extras\Android\SetupAndroid.bat`" first."
}

# Strictly enforce Main clean-room build (zero dev symbols!)
$env:FQ_DEV_BUILD = "0"

$StageOut = Join-Path $RepoRoot "Packaged\Android_Base"
if (Test-Path $StageOut) { Remove-Item -Recurse -Force $StageOut }
New-Item -ItemType Directory -Force -Path $StageOut | Out-Null

Write-Host "Packaging clean-room UE 5.9 Android arm64 Base APK ($Config, ASTC)..." -ForegroundColor Cyan
    & $RunUAT BuildCookRun `
        "-project=$ProjectFile" `
        -noP4 `
        -platform=Android `
        -cookflavor=ASTC `
        "-clientconfig=$Config" `
        -cook -build -stage -pak -package -archive `
        "-archivedirectory=$StageOut" `
        -prereqs -nodebuginfo -utf8output

if ($LASTEXITCODE -ne 0) {
    throw "UE 5.9 Android BuildCookRun failed with exit code $LASTEXITCODE"
}

$BuiltApk = Get-ChildItem -Path $StageOut -Recurse -Filter "*.apk" | Sort-Object Length -Descending | Select-Object -First 1
if (-not $BuiltApk) {
    throw "No .apk found under $StageOut after BuildCookRun!"
}

# Verify clean-room invariant AND that cooked game assets (main.obb.png) are packaged inside the APK!
Add-Type -AssemblyName System.IO.Compression.FileSystem
$Zip = [System.IO.Compression.ZipFile]::OpenRead($BuiltApk.FullName)
$HasObb = $false
try {
    foreach ($Entry in $Zip.Entries) {
        $Name = $Entry.FullName
        if ($Name -match '\.(nes|fds|chr|prg)$' -or $Name -match 'libFestersQuestCore\.so$') {
            throw "ABORTED: Forbidden file found in clean-room Android base APK: $Name"
        }
        if ($Name -match 'main\.obb') { $HasObb = $true }
    }
} finally {
    $Zip.Dispose()
}
if (-not $HasObb) {
    throw "ABORTED: Packaged APK does not contain main.obb.png cooked assets! Check bPackageDataInsideApk=True and -package flag."
}

$OutDir = Split-Path $OutApk -Parent
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
Copy-Item -Force $BuiltApk.FullName $OutApk

$SizeMB = [Math]::Round((Get-Item $OutApk).Length / 1MB, 1)
Write-Host "`nDONE! Clean-room Android Base APK ready ($SizeMB MB):" -ForegroundColor Green
Write-Host "  $OutApk" -ForegroundColor Yellow
Write-Host "`nUpload FestersQuestUE-Android-Base.apk to your GitHub Release (or place it next to FestersQuestSetup.exe)." -ForegroundColor Cyan

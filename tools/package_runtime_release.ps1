<#
.SYNOPSIS
    Packages a 100% clean-room FestersQuestUE-Win64.zip runtime pack (ZERO ROMs, ZERO FestersQuestCore.dll)
    from a packaged Windows build so end users can use Express Install without installing Unreal Engine 5.9!

.EXAMPLE
    .\tools\package_runtime_release.ps1 -PackagedWindowsDir "E:\User\Antigravity\FestersQuest\Packaged\Windows"
#>
[CmdletBinding()]
param(
    [string]$PackagedWindowsDir = "",
    [string]$OutZip = ""
)

$ErrorActionPreference = "Stop"

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
if (-not $PackagedWindowsDir) { $PackagedWindowsDir = Join-Path $RepoRoot "Packaged\Windows" }
if (-not $OutZip)             { $OutZip             = Join-Path $RepoRoot "dist\FestersQuestUE-Win64.zip" }

if (-not (Test-Path (Join-Path $PackagedWindowsDir "FestersQuestUE.exe"))) {
    throw "Packaged Windows build not found at: $PackagedWindowsDir"
}

$StageDir = Join-Path ([IO.Path]::GetTempPath()) ("fq_runtime_stage_" + [Guid]::NewGuid().ToString("N").Substring(0, 8))
New-Item -ItemType Directory -Force -Path $StageDir | Out-Null

try {
    Write-Host "Staging clean-room UE 5.9 runtime from $PackagedWindowsDir..." -ForegroundColor Cyan
    $SrcRoot = (Resolve-Path $PackagedWindowsDir).Path
    $AllFiles = Get-ChildItem -Path $SrcRoot -Recurse -File

    $Copied = 0
    foreach ($File in $AllFiles) {
        $Rel = $File.FullName.Substring($SrcRoot.Length).TrimStart('\')

        # Strictly exclude any ROMs, recompiled ROM core DLL, user settings, or runtime logs/saves
        if ($File.Extension -in @('.nes', '.fds', '.chr', '.prg', '.sav', '.log')) { continue }
        if ($File.Name -ieq 'FestersQuestCore.dll') { continue }
        if ($File.Name -ieq 'fq_settings.ini')      { continue }
        if ($Rel -match '(^|\\)Saved(\\|$)')         { continue }

        $Dst = Join-Path $StageDir $Rel
        New-Item -ItemType Directory -Force -Path (Split-Path $Dst -Parent) | Out-Null
        Copy-Item -Force $File.FullName $Dst
        $Copied++
    }

    # Final clean-room safety assertion
    $Forbidden = Get-ChildItem -Path $StageDir -Recurse -File | Where-Object {
        $_.Extension -in @('.nes', '.fds', '.chr', '.prg') -or $_.Name -ieq 'FestersQuestCore.dll'
    }
    if ($Forbidden) {
        throw "ABORTED: Forbidden file detected in clean-room stage: $($Forbidden.FullName -join ', ')"
    }

    $OutDir = Split-Path $OutZip -Parent
    New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
    if (Test-Path $OutZip) { Remove-Item -Force $OutZip }

    Write-Host "Compressing $Copied clean-room runtime files -> $OutZip..." -ForegroundColor Cyan
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [System.IO.Compression.ZipFile]::CreateFromDirectory($StageDir, $OutZip, [System.IO.Compression.CompressionLevel]::Optimal, $false)

    $SizeMB = [Math]::Round((Get-Item $OutZip).Length / 1MB, 1)
    Write-Host "`nDONE! Clean-room runtime pack ready ($SizeMB MB):" -ForegroundColor Green
    Write-Host "  $OutZip" -ForegroundColor Yellow
    Write-Host "`nUpload this file as a Release asset on your GitHub Release (only needed when UE 5.9 C++/assets change)." -ForegroundColor Cyan
} finally {
    if (Test-Path $StageDir) { Remove-Item -Recurse -Force $StageDir -ErrorAction SilentlyContinue }
}

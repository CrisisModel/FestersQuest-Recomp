<#
.SYNOPSIS
    User-friendly Windows WPF Setup Wizard for Fester's Quest (UE 5.9 HD-2D Static Recompilation).
    Runs natively on Windows 10/11 with zero external runtime dependencies (no Python/pip needed).
#>
[CmdletBinding()]
param(
    [switch]$ValidateOnly
)

$ErrorActionPreference = "Stop"

Add-Type -AssemblyName PresentationFramework
Add-Type -AssemblyName PresentationCore
Add-Type -AssemblyName WindowsBase
Add-Type -AssemblyName System.Windows.Forms

$RepoRoot       = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$BuildScript    = Join-Path $PSScriptRoot "build_and_package.ps1"
$ExpectedSha256 = "3827DC6D9341105474E8966354AEA5B4114D5957D4D8BFC43D92172750E91260"
$ExpectedSize   = 262160

[xml]$Xaml = @"
<Window xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
        xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml"
        Title="Fester's Quest HD-2D — Setup Wizard"
        Width="780" Height="740" MinWidth="720" MinHeight="660"
        WindowStartupLocation="CenterScreen"
        Background="#12141C" Foreground="#EAEFF7" FontFamily="Segoe UI">
    <Window.Resources>
        <Style TargetType="Button">
            <Setter Property="Background" Value="#252B3D"/>
            <Setter Property="Foreground" Value="#F0F4FA"/>
            <Setter Property="BorderBrush" Value="#3A435E"/>
            <Setter Property="BorderThickness" Value="1"/>
            <Setter Property="Padding" Value="14,7"/>
            <Setter Property="Cursor" Value="Hand"/>
            <Setter Property="FontWeight" Value="SemiBold"/>
        </Style>
        <Style TargetType="TextBox">
            <Setter Property="Background" Value="#1B1F2C"/>
            <Setter Property="Foreground" Value="#F0F4FA"/>
            <Setter Property="BorderBrush" Value="#343D56"/>
            <Setter Property="Padding" Value="8,6"/>
            <Setter Property="VerticalContentAlignment" Value="Center"/>
        </Style>
        <Style TargetType="CheckBox">
            <Setter Property="Foreground" Value="#D6DEEE"/>
            <Setter Property="Margin" Value="0,4,0,4"/>
        </Style>
    </Window.Resources>

    <Grid Margin="20">
        <Grid.RowDefinitions>
            <RowDefinition Height="Auto"/>
            <RowDefinition Height="Auto"/>
            <RowDefinition Height="Auto"/>
            <RowDefinition Height="Auto"/>
            <RowDefinition Height="*"/>
            <RowDefinition Height="Auto"/>
        </Grid.RowDefinitions>

        <!-- Header -->
        <StackPanel Grid.Row="0" Margin="0,0,0,14">
            <TextBlock Text="FESTER'S QUEST — HD-2D RECOMPILATION SETUP"
                       FontSize="20" FontWeight="Bold" Foreground="#F5D76E"/>
            <TextBlock Text="Non-commercial clean-room builder for Unreal Engine 5.9 (Octopath HD-2D + Faithful 2D + Ultrawide + SDL3)"
                       FontSize="12" Foreground="#9AA7C2" Margin="0,3,0,0"/>
        </StackPanel>

        <!-- Step 1: Toolchain Status -->
        <Border Grid.Row="1" Background="#191D29" BorderBrush="#2B3247" BorderThickness="1" CornerRadius="6" Padding="14" Margin="0,0,0,12">
            <StackPanel>
                <DockPanel Margin="0,0,0,8">
                    <TextBlock Text="1. Toolchain &amp; Unreal Engine 5.9" FontSize="14" FontWeight="SemiBold" Foreground="#E3ECFF"/>
                    <Button x:Name="BtnRefresh" Content="Re-Check" DockPanel.Dock="Right" Padding="10,3" FontSize="11"/>
                </DockPanel>
                <UniformGrid Columns="2" Margin="0,0,0,8">
                    <TextBlock x:Name="TxtGit"   Text="Git: checking..." FontSize="12" Margin="0,2"/>
                    <TextBlock x:Name="TxtCMake" Text="CMake: checking..." FontSize="12" Margin="0,2"/>
                    <TextBlock x:Name="TxtVS"    Text="VS 2022 C++: checking..." FontSize="12" Margin="0,2"/>
                    <TextBlock x:Name="TxtNet"   Text=".NET 4.8+ SDK: checking..." FontSize="12" Margin="0,2"/>
                </UniformGrid>
                <Grid>
                    <Grid.ColumnDefinitions>
                        <ColumnDefinition Width="Auto"/>
                        <ColumnDefinition Width="*"/>
                        <ColumnDefinition Width="Auto"/>
                    </Grid.ColumnDefinitions>
                    <TextBlock Text="UE 5.9 Folder:" VerticalAlignment="Center" Margin="0,0,10,0" Foreground="#B5C2DC"/>
                    <TextBox x:Name="BoxUE5" Grid.Column="1" Margin="0,0,8,0"/>
                    <Button x:Name="BtnBrowseUE5" Grid.Column="2" Content="Browse..."/>
                </Grid>
            </StackPanel>
        </Border>

        <!-- Step 2: Legal ROM Selection -->
        <Border Grid.Row="2" Background="#191D29" BorderBrush="#2B3247" BorderThickness="1" CornerRadius="6" Padding="14" Margin="0,0,0,12">
            <StackPanel>
                <TextBlock Text="2. Legally Dumped NES ROM (Never Committed to Git)" FontSize="14" FontWeight="SemiBold" Foreground="#E3ECFF" Margin="0,0,0,8"/>
                <Grid>
                    <Grid.ColumnDefinitions>
                        <ColumnDefinition Width="Auto"/>
                        <ColumnDefinition Width="*"/>
                        <ColumnDefinition Width="Auto"/>
                    </Grid.ColumnDefinitions>
                    <TextBlock Text="ROM File (.nes):" VerticalAlignment="Center" Margin="0,0,10,0" Foreground="#B5C2DC"/>
                    <TextBox x:Name="BoxRom" Grid.Column="1" Margin="0,0,8,0"/>
                    <Button x:Name="BtnBrowseRom" Grid.Column="2" Content="Browse..."/>
                </Grid>
                <TextBlock x:Name="TxtRomStatus" Text="Select your legally dumped Fester's Quest (USA).nes (262,160 bytes)"
                           FontSize="12" Foreground="#9AA7C2" Margin="0,8,0,0"/>
            </StackPanel>
        </Border>

        <!-- Step 3: Build Options -->
        <Border Grid.Row="3" Background="#191D29" BorderBrush="#2B3247" BorderThickness="1" CornerRadius="6" Padding="14" Margin="0,0,0,12">
            <StackPanel>
                <TextBlock Text="3. Setup &amp; Build Options" FontSize="14" FontWeight="SemiBold" Foreground="#E3ECFF" Margin="0,0,0,6"/>
                <UniformGrid Columns="2">
                    <CheckBox x:Name="ChkDeps"     Content="Fetch &amp; build nesrecomp + SDL 3.4.22" IsChecked="True"/>
                    <CheckBox x:Name="ChkCore"     Content="Recompile FestersQuestCore.dll" IsChecked="True"/>
                    <CheckBox x:Name="ChkUE"       Content="Build UE 5.9, Generate Assets &amp; Package" IsChecked="True"/>
                    <CheckBox x:Name="ChkShortcut" Content="Create Desktop Shortcut" IsChecked="True"/>
                </UniformGrid>
            </StackPanel>
        </Border>

        <!-- Step 4: Live Build Log -->
        <Border Grid.Row="4" Background="#0D0F16" BorderBrush="#2B3247" BorderThickness="1" CornerRadius="6" Padding="10" Margin="0,0,0,12">
            <DockPanel>
                <ProgressBar x:Name="ProgBar" DockPanel.Dock="Top" Height="8" Margin="0,0,0,8" Minimum="0" Maximum="100" Value="0"
                             Background="#1B1F2C" Foreground="#4CC38A"/>
                <TextBox x:Name="TxtLog" IsReadOnly="True" AcceptsReturn="True" VerticalScrollBarVisibility="Auto"
                         HorizontalScrollBarVisibility="Auto" FontFamily="Consolas" FontSize="11.5"
                         Background="#0D0F16" Foreground="#C8D4E8" BorderThickness="0" TextWrapping="NoWrap"
                         Text="Ready. Verify prerequisites and select your Fester's Quest (USA).nes ROM, then click Build &amp; Set Up Game."/>
            </DockPanel>
        </Border>

        <!-- Action Buttons -->
        <DockPanel Grid.Row="5">
            <TextBlock x:Name="TxtFooter" Text="PolyForm Noncommercial 1.0.0 (nesrecomp)" VerticalAlignment="Center" FontSize="11" Foreground="#7A869E"/>
            <StackPanel Orientation="Horizontal" DockPanel.Dock="Right" HorizontalAlignment="Right">
                <Button x:Name="BtnBuild"  Content="Build &amp; Set Up Game" Background="#2B6CB0" BorderBrush="#3B82C4" Margin="0,0,8,0"/>
                <Button x:Name="BtnCancel" Content="Cancel" IsEnabled="False" Margin="0,0,8,0"/>
                <Button x:Name="BtnLaunch" Content="Launch Fester's Quest" Background="#2F855A" BorderBrush="#3FA370" IsEnabled="False"/>
            </StackPanel>
        </DockPanel>
    </Grid>
</Window>
"@

$Reader = New-Object System.Xml.XmlNodeReader $Xaml
$Window = [Windows.Markup.XamlReader]::Load($Reader)

if ($ValidateOnly) {
    Write-Output "WPF_XAML_VALID: OK"
    exit 0
}

# Bind controls
$BtnRefresh   = $Window.FindName("BtnRefresh")
$TxtGit       = $Window.FindName("TxtGit")
$TxtCMake     = $Window.FindName("TxtCMake")
$TxtVS        = $Window.FindName("TxtVS")
$TxtNet       = $Window.FindName("TxtNet")
$BoxUE5       = $Window.FindName("BoxUE5")
$BtnBrowseUE5 = $Window.FindName("BtnBrowseUE5")
$BoxRom       = $Window.FindName("BoxRom")
$BtnBrowseRom = $Window.FindName("BtnBrowseRom")
$TxtRomStatus = $Window.FindName("TxtRomStatus")
$ChkDeps      = $Window.FindName("ChkDeps")
$ChkCore      = $Window.FindName("ChkCore")
$ChkUE        = $Window.FindName("ChkUE")
$ChkShortcut  = $Window.FindName("ChkShortcut")
$ProgBar      = $Window.FindName("ProgBar")
$TxtLog       = $Window.FindName("TxtLog")
$BtnBuild     = $Window.FindName("BtnBuild")
$BtnCancel    = $Window.FindName("BtnCancel")
$BtnLaunch    = $Window.FindName("BtnLaunch")

$BrushOk   = [Windows.Media.Brushes]::LightGreen
$BrushWarn = [Windows.Media.Brushes]::Khaki
$BrushErr  = [Windows.Media.Brushes]::Salmon

$Script:ActiveProc = $null
$Script:RomValid   = $false

function Append-Log([string]$Line) {
    $Window.Dispatcher.Invoke([Action]{
        $TxtLog.AppendText($Line + "`r`n")
        $TxtLog.ScrollToEnd()
        if ($Line -match "1/6:") { $ProgBar.Value = 10 }
        elseif ($Line -match "2/6:") { $ProgBar.Value = 20 }
        elseif ($Line -match "3/6:") { $ProgBar.Value = 35 }
        elseif ($Line -match "4/6:") { $ProgBar.Value = 55 }
        elseif ($Line -match "5/6:") { $ProgBar.Value = 72 }
        elseif ($Line -match "6/6:") { $ProgBar.Value = 92 }
        elseif ($Line -match "BUILD COMPLETE") { $ProgBar.Value = 100 }
    })
}

function Update-LaunchButton {
    $ExePath = Join-Path $RepoRoot "Packaged\Windows\FestersQuestUE.exe"
    $BtnLaunch.IsEnabled = (Test-Path $ExePath) -and ($null -eq $Script:ActiveProc)
}

function Verify-RomPath([string]$Path) {
    $Script:RomValid = $false
    if (-not $Path -or -not (Test-Path $Path)) {
        $TxtRomStatus.Text = "Select your legally dumped Fester's Quest (USA).nes (262,160 bytes)"
        $TxtRomStatus.Foreground = [Windows.Media.Brushes]::LightSteelBlue
        return
    }
    try {
        $Info = Get-Item $Path
        $Hash = (Get-FileHash -Path $Path -Algorithm SHA256).Hash.ToUpperInvariant()
        if ($Hash -eq $ExpectedSha256 -and $Info.Length -eq $ExpectedSize) {
            $TxtRomStatus.Text = "VERIFIED: Fester's Quest (USA).nes (MMC1/SLROM, 262,160 bytes, SHA-256 OK)"
            $TxtRomStatus.Foreground = $BrushOk
            $Script:RomValid = $true
        } else {
            $TxtRomStatus.Text = "WARNING: Checksum mismatch ($($Info.Length) bytes, SHA-256 $($Hash.Substring(0,12))...). Expected USA iNES dump."
            $TxtRomStatus.Foreground = $BrushWarn
        }
    } catch {
        $TxtRomStatus.Text = "Error reading ROM: $_"
        $TxtRomStatus.Foreground = $BrushErr
    }
}

function Check-Prerequisites {
    $Git = Get-Command git -ErrorAction SilentlyContinue
    if ($Git) { $TxtGit.Text = "[OK] Git found"; $TxtGit.Foreground = $BrushOk }
    else      { $TxtGit.Text = "[MISSING] Git (git-scm.com)"; $TxtGit.Foreground = $BrushErr }

    $CMake = Get-Command cmake -ErrorAction SilentlyContinue
    if (-not $CMake -and (Test-Path "C:\Program Files\CMake\bin\cmake.exe")) { $CMake = "C:\Program Files\CMake\bin\cmake.exe" }
    if ($CMake) { $TxtCMake.Text = "[OK] CMake found"; $TxtCMake.Foreground = $BrushOk }
    else        { $TxtCMake.Text = "[MISSING] CMake 3.20+ (cmake.org)"; $TxtCMake.Foreground = $BrushErr }

    $VsWhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    $VS = $null
    if (Test-Path $VsWhere) {
        $VS = & $VsWhere -version "[17.0,18.0)" -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null | Select-Object -First 1
    }
    if ($VS) { $TxtVS.Text = "[OK] Visual Studio 2022 C++"; $TxtVS.Foreground = $BrushOk }
    else     { $TxtVS.Text = "[MISSING] Visual Studio 2022 C++ Workload"; $TxtVS.Foreground = $BrushErr }

    $HasNet = (Test-Path (Join-Path ${env:ProgramFiles(x86)} "Reference Assemblies\Microsoft\Framework\.NETFramework\v4.8.1\mscorlib.dll")) -or
              (Test-Path (Join-Path ${env:ProgramFiles(x86)} "Reference Assemblies\Microsoft\Framework\.NETFramework\v4.8\mscorlib.dll"))
    if ($HasNet) { $TxtNet.Text = "[OK] .NET Framework 4.8+ SDK"; $TxtNet.Foreground = $BrushOk }
    else         { $TxtNet.Text = "[MISSING] .NET Framework 4.8.1 SDK"; $TxtNet.Foreground = $BrushErr }

    # Auto-detect UE 5.9 if field empty
    if (-not $BoxUE5.Text) {
        $Manifest = "C:\ProgramData\Epic\UnrealEngineLauncher\LauncherInstalled.dat"
        if (Test-Path $Manifest) {
            try {
                $Json = Get-Content $Manifest -Raw | ConvertFrom-Json
                foreach ($app in $Json.InstallationList) {
                    if ($app.AppName -eq "UE_5.9" -and $app.InstallLocation) { $BoxUE5.Text = $app.InstallLocation; break }
                }
            } catch {}
        }
        if (-not $BoxUE5.Text) {
            foreach ($c in @("C:\Program Files\Epic Games\UE_5.9", "D:\Epic Games\UE_5.9", "E:\Games\Epic\UE_5.9", "E:\Epic Games\UE_5.9")) {
                $Bat = [System.IO.Path]::Combine($c, "Engine\Build\BatchFiles\Build.bat")
                if (Test-Path -LiteralPath $Bat -ErrorAction SilentlyContinue) { $BoxUE5.Text = $c; break }
            }
        }
    }

    # Auto-detect local ROM if already copied
    if (-not $BoxRom.Text) {
        $LocalRom = Join-Path $RepoRoot "Fester's Quest (USA).nes"
        if (Test-Path $LocalRom) {
            $BoxRom.Text = $LocalRom
            Verify-RomPath $LocalRom
        }
    }
    Update-LaunchButton
}

$BtnRefresh.Add_Click({ Check-Prerequisites })

$BtnBrowseUE5.Add_Click({
    $Dlg = New-Object System.Windows.Forms.FolderBrowserDialog
    $Dlg.Description = "Select your Unreal Engine 5.9 root directory (contains Engine\Build\BatchFiles\Build.bat)"
    if ($BoxUE5.Text -and (Test-Path $BoxUE5.Text)) { $Dlg.SelectedPath = $BoxUE5.Text }
    if ($Dlg.ShowDialog() -eq [System.Windows.Forms.DialogResult]::OK) {
        $BoxUE5.Text = $Dlg.SelectedPath
    }
})

$BtnBrowseRom.Add_Click({
    $Dlg = New-Object System.Windows.Forms.OpenFileDialog
    $Dlg.Title = "Select Fester's Quest (USA).nes"
    $Dlg.Filter = "NES ROM Files (*.nes)|*.nes|All Files (*.*)|*.*"
    if ($Dlg.ShowDialog() -eq [System.Windows.Forms.DialogResult]::OK) {
        $BoxRom.Text = $Dlg.FileName
        Verify-RomPath $Dlg.FileName
    }
})

$BoxRom.Add_TextChanged({ Verify-RomPath $BoxRom.Text })

$BtnBuild.Add_Click({
    if (-not $BoxRom.Text -or -not (Test-Path $BoxRom.Text)) {
        [System.Windows.MessageBox]::Show("Please select your legally dumped Fester's Quest (USA).nes ROM first.", "ROM Required", "OK", "Warning") | Out-Null
        return
    }
    if ($ChkUE.IsChecked -and (-not $BoxUE5.Text -or -not (Test-Path -LiteralPath ([System.IO.Path]::Combine($BoxUE5.Text, "Engine\Build\BatchFiles\Build.bat")) -ErrorAction SilentlyContinue))) {
        [System.Windows.MessageBox]::Show("Please select a valid Unreal Engine 5.9 folder (must contain Engine\Build\BatchFiles\Build.bat).", "Unreal Engine 5.9 Required", "OK", "Warning") | Out-Null
        return
    }

    $ArgList = @(
        "-NoProfile", "-ExecutionPolicy", "Bypass",
        "-File", "`"$BuildScript`"",
        "-RomPath", "`"$($BoxRom.Text)`""
    )
    if ($BoxUE5.Text)            { $ArgList += @("-UE5Root", "`"$($BoxUE5.Text)`"") }
    if (-not $ChkDeps.IsChecked) { $ArgList += "-SkipDeps" }
    if (-not $ChkCore.IsChecked) { $ArgList += "-SkipCore" }
    if (-not $ChkUE.IsChecked)   { $ArgList += "-SkipUE" }
    if ($ChkShortcut.IsChecked)  { $ArgList += "-CreateDesktopShortcut" }
    if (-not $Script:RomValid) {
        $Ans = [System.Windows.MessageBox]::Show("The selected ROM's SHA-256 does not match the standard USA dump. Continue anyway?", "Unverified ROM", "YesNo", "Question")
        if ($Ans -ne [System.Windows.MessageBoxResult]::Yes) { return }
        $ArgList += "-AllowUnverifiedRom"
    }

    $TxtLog.Clear()
    $ProgBar.Value = 5
    $BtnBuild.IsEnabled  = $false
    $BtnCancel.IsEnabled = $true
    $BtnLaunch.IsEnabled = $false

    $Psi = New-Object System.Diagnostics.ProcessStartInfo
    $Psi.FileName = "powershell.exe"
    $Psi.Arguments = $ArgList -join " "
    $Psi.WorkingDirectory = $RepoRoot
    $Psi.UseShellExecute = $false
    $Psi.RedirectStandardOutput = $true
    $Psi.RedirectStandardError  = $true
    $Psi.CreateNoWindow = $true

    $Proc = New-Object System.Diagnostics.Process
    $Proc.StartInfo = $Psi
    $Proc.EnableRaisingEvents = $true

    $OutHandler = [System.Diagnostics.DataReceivedEventHandler]{
        param($s, $e)
        if ($null -ne $e.Data) { Append-Log $e.Data }
    }
    $ErrHandler = [System.Diagnostics.DataReceivedEventHandler]{
        param($s, $e)
        if ($null -ne $e.Data) { Append-Log ("[ERR] " + $e.Data) }
    }
    $ExitHandler = [System.EventHandler]{
        param($s, $e)
        $Code = $s.ExitCode
        $Window.Dispatcher.Invoke([Action]{
            $Script:ActiveProc = $null
            $BtnBuild.IsEnabled  = $true
            $BtnCancel.IsEnabled = $false
            Update-LaunchButton
            if ($Code -eq 0) {
                $ProgBar.Value = 100
                Append-Log "`r`nSetup finished successfully! Click 'Launch Fester's Quest' to play."
            } else {
                Append-Log "`r`nSetup exited with error code $Code. Review the log above for details."
            }
        })
    }

    $Proc.add_OutputDataReceived($OutHandler)
    $Proc.add_ErrorDataReceived($ErrHandler)
    $Proc.add_Exited($ExitHandler)

    $Script:ActiveProc = $Proc
    [void]$Proc.Start()
    $Proc.BeginOutputReadLine()
    $Proc.BeginErrorReadLine()
})

$BtnCancel.Add_Click({
    if ($Script:ActiveProc -and -not $Script:ActiveProc.HasExited) {
        try {
            $Script:ActiveProc.Kill()
            Append-Log "[CANCELLED] Build process terminated by user."
        } catch {}
    }
})

$BtnLaunch.Add_Click({
    $ExePath = Join-Path $RepoRoot "Packaged\Windows\FestersQuestUE.exe"
    if (Test-Path $ExePath) {
        Start-Process -FilePath $ExePath -WorkingDirectory (Split-Path $ExePath -Parent)
    }
})

$Window.Add_Closing({
    if ($Script:ActiveProc -and -not $Script:ActiveProc.HasExited) {
        try { $Script:ActiveProc.Kill() } catch {}
    }
})

Check-Prerequisites
[void]$Window.ShowDialog()

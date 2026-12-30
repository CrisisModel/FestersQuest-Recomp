using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Media;

namespace FestersQuestSetup
{
    public partial class MainWindow : Window
    {
        private const string ExpectedSha256 = "3827DC6D9341105474E8966354AEA5B4114D5957D4D8BFC43D92172750E91260";
        private const long ExpectedRomSize = 262160;
        private const string DefaultSubfolderName = "FestersQuest25D";
        private const string LegacySubfolderName = "FestersQuestHD2D";
        private const string ZigVersion = "0.14.0";
        private const string ZigZipUrl = "https://ziglang.org/download/0.14.0/zig-windows-x86_64-0.14.0.zip";

        private readonly string _appVersion;
        private readonly string _defaultRepoUrl;
        private readonly string _configPath;

        private enum SetupMode { WindowsExpress, AndroidApk, SourceBuild }

        private Process _activeProc;
        private CancellationTokenSource _cts;
        private bool _isBusy;
        private bool _romValid;
        private bool _loadingSettingsUI;
        private bool _userForcedSetup;
        private SetupMode _setupMode = SetupMode.WindowsExpress;

        public MainWindow()
        {
            InitializeComponent();
            ServicePointManager.SecurityProtocol = SecurityProtocolType.Tls12;

            _appVersion = App.GetMetadata("AppVersion", "1.0.0");
            _defaultRepoUrl = App.GetMetadata("RepoUrl", "");
            _configPath = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData),
                "FestersQuest25D", "launcher.cfg");

            Title = $"Fester's Quest 2.5D (v{_appVersion})";
            TxtVersion.Text = $"v{_appVersion}";

            // Setup mode switcher
            BtnModeExpress.Click += (_, __) => SetInstallMode(SetupMode.WindowsExpress);
            BtnModeAndroid.Click += (_, __) => SetInstallMode(SetupMode.AndroidApk);
            BtnModeSource.Click += (_, __) => SetInstallMode(SetupMode.SourceBuild);

            // Wire Setup View events
            BtnRefresh.Click += (_, __) => CheckPrerequisites();
            BtnBrowseWorkspace.Click += (_, __) => BrowseWorkspace();
            BtnBrowseUE5.Click += (_, __) => BrowseUE5();
            BtnBrowseRom.Click += (_, __) => BrowseRom();
            BoxWorkspace.TextChanged += (_, __) => OnWorkspaceChanged();
            BoxRom.TextChanged += (_, __) => VerifyRomPath(BoxRom.Text);
            BtnBuild.Click += async (_, __) => await StartSetupAsync();
            BtnCancel.Click += (_, __) => CancelActiveOperation();
            BtnBackToPlay.Click += (_, __) => { _userForcedSetup = false; RefreshViewMode(); };

            // Wire Play & Pre-Launch Settings View events
            BtnPlayMain.Click += (_, __) => LaunchGame();
            BtnOpenSetup.Click += (_, __) => { _userForcedSetup = true; SetInstallMode(SetupMode.WindowsExpress); CheckPrerequisites(); RefreshViewMode(); };
            BtnOpenAndroid.Click += (_, __) => { _userForcedSetup = true; SetInstallMode(SetupMode.AndroidApk); RefreshViewMode(); };
            BtnResetSettings.Click += (_, __) => ResetSettingsToDefaults();
            BtnCheckUpdates.Click += async (_, __) => await CheckForUpdatesAsync(interactive: true);
            Loaded += async (_, __) => await CheckForUpdatesAsync(interactive: false);

            CmbVisualMode.SelectionChanged += (_, __) => OnSettingsControlChanged();
            SldTilt.ValueChanged += (_, __) => OnSettingsControlChanged();
            CmbFilter.SelectionChanged += (_, __) => OnSettingsControlChanged();
            CmbAspect.SelectionChanged += (_, __) => OnSettingsControlChanged();
            SldHudScale.ValueChanged += (_, __) => OnSettingsControlChanged();
            TglFlicker.Checked += (_, __) => OnSettingsControlChanged();
            TglFlicker.Unchecked += (_, __) => OnSettingsControlChanged();
            TglCulling.Checked += (_, __) => OnSettingsControlChanged();
            TglCulling.Unchecked += (_, __) => OnSettingsControlChanged();
            CmbTurbo.SelectionChanged += (_, __) => OnSettingsControlChanged();
            TglTurboToggle.Checked += (_, __) => OnSettingsControlChanged();
            TglTurboToggle.Unchecked += (_, __) => OnSettingsControlChanged();
            TglGyro.Checked += (_, __) => OnSettingsControlChanged();
            TglGyro.Unchecked += (_, __) => OnSettingsControlChanged();
            TglHaptics.Checked += (_, __) => OnSettingsControlChanged();
            TglHaptics.Unchecked += (_, __) => OnSettingsControlChanged();

            Closing += (_, __) => CancelActiveOperation();

            InitializeWorkspace();
            SetInstallMode(SetupMode.WindowsExpress);
            LoadGameSettingsIntoUI();
            RefreshViewMode();
        }

        private void SetInstallMode(SetupMode mode)
        {
            _setupMode = mode;
            bool isExpress = (mode == SetupMode.WindowsExpress);
            bool isAndroid = (mode == SetupMode.AndroidApk);
            bool isSource  = (mode == SetupMode.SourceBuild);

            SourceEnvCard.Visibility = isSource ? Visibility.Visible : Visibility.Collapsed;
            SourceOptionsExpander.Visibility = isSource ? Visibility.Visible : Visibility.Collapsed;
            ChkShortcutExpress.Visibility = isExpress ? Visibility.Visible : Visibility.Collapsed;
            ChkAndroidTouch.Visibility = isAndroid ? Visibility.Visible : Visibility.Collapsed;

            TxtCard1Header.Text = isAndroid ? "GAME ROM & ANDROID APK OUTPUT" : "GAME ROM & INSTALL LOCATION";
            TxtFolderLabel.Text = isAndroid ? "Output Folder" : "Install Folder";

            var activeBg = new SolidColorBrush(Color.FromRgb(35, 58, 107));
            var activeBd = new SolidColorBrush(Color.FromRgb(82, 134, 240));
            var idleBg = new SolidColorBrush(Color.FromRgb(20, 25, 38));
            var idleBd = new SolidColorBrush(Color.FromRgb(36, 45, 68));

            BtnModeExpress.Background = isExpress ? activeBg : idleBg;
            BtnModeExpress.BorderBrush = isExpress ? activeBd : idleBd;
            BtnModeAndroid.Background = isAndroid ? activeBg : idleBg;
            BtnModeAndroid.BorderBrush = isAndroid ? activeBd : idleBd;
            BtnModeSource.Background = isSource ? activeBg : idleBg;
            BtnModeSource.BorderBrush = isSource ? activeBd : idleBd;

            if (isSource)
            {
                CheckPrerequisites();
            }

            if (!_isBusy)
            {
                if (isExpress)
                {
                    TxtLog.Text = "Windows Express Install requires ZERO build tools or Unreal Engine. Select your legally dumped Fester's Quest (USA).nes ROM and click Install.";
                }
                else if (isAndroid)
                {
                    TxtLog.Text = "Android APK Builder requires ZERO Android Studio, NDK, Java, or Unreal Engine.\n" +
                                  "Select your legally dumped Fester's Quest (USA).nes ROM and click Build Android APK.\n" +
                                  "The resulting FestersQuest25D-arm64.apk will be saved in <Output Folder>\\Android ready to copy and install on your Android phone or handheld.";
                }
                else
                {
                    TxtLog.Text = "Developer Source Build compiles everything locally using Git, CMake, Visual Studio 2022, .NET 4.8+ SDK, and Unreal Engine 5.9.";
                }
            }
            RefreshViewMode();
        }

        private void InitializeWorkspace()
        {
            string exeDir = AppDomain.CurrentDomain.BaseDirectory.TrimEnd('\\');
            string localSubfolder = Path.Combine(exeDir, DefaultSubfolderName);
            string legacySubfolder = Path.Combine(exeDir, LegacySubfolderName);

            if (IsValidRepoDir(exeDir) || IsGameInstalled(exeDir))
            {
                BoxWorkspace.Text = exeDir;
                return;
            }
            if (IsGameInstalled(localSubfolder) || IsValidRepoDir(localSubfolder))
            {
                BoxWorkspace.Text = localSubfolder;
                return;
            }
            if (IsGameInstalled(legacySubfolder) || IsValidRepoDir(legacySubfolder))
            {
                BoxWorkspace.Text = legacySubfolder;
                return;
            }

            try
            {
                string legacyConfig = Path.Combine(
                    Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData),
                    "FestersQuestHD2D", "launcher.cfg");
                string cfgToRead = File.Exists(_configPath) ? _configPath : legacyConfig;
                if (File.Exists(cfgToRead))
                {
                    string saved = File.ReadAllText(cfgToRead).Trim();
                    if (!string.IsNullOrEmpty(saved) && (IsGameInstalled(saved) || IsValidRepoDir(saved)))
                    {
                        BoxWorkspace.Text = saved;
                        return;
                    }
                }
            }
            catch { }

            BoxWorkspace.Text = localSubfolder;
        }

        private void SaveWorkspaceConfig(string path)
        {
            try
            {
                Directory.CreateDirectory(Path.GetDirectoryName(_configPath));
                File.WriteAllText(_configPath, path);
            }
            catch { }
        }

        private static bool IsValidRepoDir(string dir)
        {
            if (string.IsNullOrWhiteSpace(dir)) return false;
            try
            {
                return File.Exists(Path.Combine(dir, "tools", "build_and_package.ps1")) &&
                       File.Exists(Path.Combine(dir, "FestersQuestUE", "FestersQuestUE.uproject"));
            }
            catch { return false; }
        }

        private static string GetGameExePathFor(string ws)
        {
            if (string.IsNullOrWhiteSpace(ws)) return "";
            try { return Path.Combine(ws, "Packaged", "Windows", "FestersQuestUE.exe"); }
            catch { return ""; }
        }

        private static string GetCoreDllPathFor(string ws)
        {
            if (string.IsNullOrWhiteSpace(ws)) return "";
            try { return Path.Combine(ws, "Packaged", "Windows", "FestersQuestUE", "Binaries", "Win64", "FestersQuestCore.dll"); }
            catch { return ""; }
        }

        private static bool IsGameInstalled(string ws)
        {
            string exe = GetGameExePathFor(ws);
            string dll = GetCoreDllPathFor(ws);
            return !string.IsNullOrEmpty(exe) && File.Exists(exe) && !string.IsNullOrEmpty(dll) && File.Exists(dll);
        }

        private string GetSettingsIniPath()
        {
            string ws = BoxWorkspace.Text?.Trim() ?? "";
            if (string.IsNullOrEmpty(ws)) return "";
            try { return Path.Combine(ws, "Packaged", "Windows", "fq_settings.ini"); }
            catch { return ""; }
        }

        private void OnWorkspaceChanged()
        {
            string ws = BoxWorkspace.Text?.Trim() ?? "";
            if (string.IsNullOrWhiteSpace(BoxRom.Text) && !string.IsNullOrEmpty(ws))
            {
                foreach (string cand in new[] {
                    Path.Combine(ws, "Packaged", "Windows", "Fester's Quest (USA).nes"),
                    Path.Combine(ws, "Fester's Quest (USA).nes") })
                {
                    try { if (File.Exists(cand)) { BoxRom.Text = cand; break; } } catch { }
                }
            }

            if (IsGameInstalled(ws))
            {
                LoadGameSettingsIntoUI();
            }
            RefreshViewMode();
        }

        private void RefreshViewMode()
        {
            string ws = BoxWorkspace.Text?.Trim() ?? "";
            bool installed = IsGameInstalled(ws);
            bool showPlay = installed && !_userForcedSetup && !_isBusy;

            PlayView.Visibility = showPlay ? Visibility.Visible : Visibility.Collapsed;
            SetupView.Visibility = showPlay ? Visibility.Collapsed : Visibility.Visible;
            BtnBackToPlay.Visibility = (installed && !_isBusy) ? Visibility.Visible : Visibility.Collapsed;

            if (installed)
            {
                TxtStatusPill.Text = "● READY TO PLAY";
                TxtStatusPill.Foreground = new SolidColorBrush(Color.FromRgb(91, 227, 161));
                BadgeStatus.Background = new SolidColorBrush(Color.FromRgb(22, 50, 40));
                BadgeStatus.BorderBrush = new SolidColorBrush(Color.FromRgb(38, 104, 78));
                BtnBuild.Content = _setupMode == SetupMode.AndroidApk
                    ? "📱 Build Android APK"
                    : (_setupMode == SetupMode.WindowsExpress ? "⚡ Update / Reinstall Game" : "Update & Rebuild From Source");
            }
            else
            {
                TxtStatusPill.Text = "● SETUP REQUIRED";
                TxtStatusPill.Foreground = new SolidColorBrush(Color.FromRgb(244, 206, 106));
                BadgeStatus.Background = new SolidColorBrush(Color.FromRgb(49, 39, 20));
                BadgeStatus.BorderBrush = new SolidColorBrush(Color.FromRgb(118, 92, 42));
                BtnBuild.Content = _setupMode == SetupMode.AndroidApk
                    ? "📱 Build Android APK"
                    : (_setupMode == SetupMode.WindowsExpress ? "⚡ Install Fester's Quest" : "Build & Install From Source");
            }
        }

        // ---------------- Pre-Launch Game Settings Sync ----------------

        private void LoadGameSettingsIntoUI()
        {
            _loadingSettingsUI = true;
            try
            {
                var s = GameSettings.Load(GetSettingsIniPath());
                CmbVisualMode.SelectedIndex = s.VisualMode == 1 ? 1 : 0;
                SldTilt.Value = s.CameraTiltDegrees;
                CmbFilter.SelectedIndex = Math.Max(0, Math.Min(5, s.FilterPreset));
                CmbAspect.SelectedIndex = Math.Max(0, Math.Min(4, s.AspectMode));
                SldHudScale.Value = Math.Max(0.5, Math.Min(3.0, s.HudScale));
                TglFlicker.IsChecked = s.FixSpriteFlicker;
                TglCulling.IsChecked = s.ExpandedUltrawideCulling;
                CmbTurbo.SelectedIndex = Math.Max(0, Math.Min(4, s.TurboRate));
                TglTurboToggle.IsChecked = s.TurboToggleB;
                TglGyro.IsChecked = s.EnableSteamControllerGyro;
                TglHaptics.IsChecked = s.EnableHDHaptics;
                UpdateTiltReadout();
            }
            finally { _loadingSettingsUI = false; }
        }

        private GameSettings ReadSettingsFromUI()
        {
            return new GameSettings
            {
                VisualMode = CmbVisualMode.SelectedIndex == 1 ? 1 : 0,
                CameraTiltDegrees = Math.Round(SldTilt.Value * 2.0) / 2.0,
                FilterPreset = Math.Max(0, CmbFilter.SelectedIndex),
                AspectMode = Math.Max(0, CmbAspect.SelectedIndex),
                HudScale = Math.Round(SldHudScale.Value * 4.0) / 4.0,
                FixSpriteFlicker = TglFlicker.IsChecked == true,
                ExpandedUltrawideCulling = TglCulling.IsChecked == true,
                TurboRate = Math.Max(0, CmbTurbo.SelectedIndex),
                TurboToggleB = TglTurboToggle.IsChecked == true,
                SuppressTurboInMenu = true,
                EnableSteamControllerGyro = TglGyro.IsChecked == true,
                EnableHDHaptics = TglHaptics.IsChecked == true
            };
        }

        private void UpdateTiltReadout()
        {
            bool is2D = CmbVisualMode.SelectedIndex == 1;
            double tilt = Math.Round(SldTilt.Value * 2.0) / 2.0;
            SldTilt.IsEnabled = !is2D;
            if (is2D) TxtTiltReadout.Text = "Disabled (Faithful 2D)";
            else if (tilt <= 0.05) TxtTiltReadout.Text = "0.0° (Faithful 2D)";
            else TxtTiltReadout.Text = string.Format(CultureInfo.InvariantCulture, "{0:0.0}°", tilt);
            double hud = Math.Round(SldHudScale.Value * 4.0) / 4.0;
            TxtHudScaleReadout.Text = string.Format(CultureInfo.InvariantCulture, "{0:0.00}x", hud);
        }

        private void OnSettingsControlChanged()
        {
            if (_loadingSettingsUI) return;
            UpdateTiltReadout();
            string ws = BoxWorkspace.Text?.Trim() ?? "";
            if (IsGameInstalled(ws))
            {
                ReadSettingsFromUI().Save(GetSettingsIniPath());
                TxtSettingsSaved.Text = "✓ Settings saved";
            }
        }

        private void ResetSettingsToDefaults()
        {
            _loadingSettingsUI = true;
            try
            {
                var def = new GameSettings();
                CmbVisualMode.SelectedIndex = def.VisualMode;
                SldTilt.Value = def.CameraTiltDegrees;
                CmbFilter.SelectedIndex = def.FilterPreset;
                CmbAspect.SelectedIndex = def.AspectMode;
                SldHudScale.Value = def.HudScale;
                TglFlicker.IsChecked = def.FixSpriteFlicker;
                TglCulling.IsChecked = def.ExpandedUltrawideCulling;
                CmbTurbo.SelectedIndex = def.TurboRate;
                TglTurboToggle.IsChecked = def.TurboToggleB;
                TglGyro.IsChecked = def.EnableSteamControllerGyro;
                TglHaptics.IsChecked = def.EnableHDHaptics;
                UpdateTiltReadout();
            }
            finally { _loadingSettingsUI = false; }
            OnSettingsControlChanged();
            TxtSettingsSaved.Text = "✓ Restored default settings";
        }

        // ---------------- Toolchain & ROM Helpers ----------------

        private static string FindExecutableInPath(string exeName, params string[] extraPaths)
        {
            string pathEnv = Environment.GetEnvironmentVariable("PATH") ?? "";
            foreach (string dir in pathEnv.Split(';'))
            {
                if (string.IsNullOrWhiteSpace(dir)) continue;
                try
                {
                    string cand = Path.Combine(dir.Trim(), exeName);
                    if (File.Exists(cand)) return cand;
                }
                catch { }
            }
            foreach (string extra in extraPaths)
            {
                if (!string.IsNullOrEmpty(extra) && File.Exists(extra)) return extra;
            }
            return null;
        }

        private static string FindVS2022()
        {
            string pf86 = Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86);
            string vsWhere = Path.Combine(pf86, "Microsoft Visual Studio", "Installer", "vswhere.exe");
            if (!File.Exists(vsWhere)) return null;
            try
            {
                var psi = new ProcessStartInfo
                {
                    FileName = vsWhere,
                    Arguments = "-version \"[17.0,18.0)\" -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath",
                    UseShellExecute = false, RedirectStandardOutput = true, CreateNoWindow = true
                };
                using (var p = Process.Start(psi))
                {
                    string output = p.StandardOutput.ReadToEnd().Trim();
                    p.WaitForExit(4000);
                    string[] lines = output.Split(new[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries);
                    return lines.Length > 0 ? lines[0] : null;
                }
            }
            catch { return null; }
        }

        private static string AutoDetectUE59()
        {
            string manifest = @"C:\ProgramData\Epic\UnrealEngineLauncher\LauncherInstalled.dat";
            if (File.Exists(manifest))
            {
                try
                {
                    string json = File.ReadAllText(manifest);
                    var m = Regex.Match(json, "\"InstallLocation\"\\s*:\\s*\"([^\"]+)\"\\s*,[^\\{\\}]*\"AppName\"\\s*:\\s*\"UE_5\\.9\"|\"AppName\"\\s*:\\s*\"UE_5\\.9\"[^\\{\\}]*\"InstallLocation\"\\s*:\\s*\"([^\"]+)\"");
                    if (m.Success)
                    {
                        string raw = (m.Groups[1].Success ? m.Groups[1].Value : m.Groups[2].Value).Replace("\\\\", "\\");
                        if (File.Exists(Path.Combine(raw, "Engine", "Build", "BatchFiles", "Build.bat"))) return raw;
                    }
                }
                catch { }
            }

            foreach (string c in new[] {
                @"C:\Program Files\Epic Games\UE_5.9", @"D:\Program Files\Epic Games\UE_5.9",
                @"D:\Epic Games\UE_5.9", @"E:\Program Files\Epic Games\UE_5.9",
                @"E:\Games\Epic\UE_5.9", @"E:\Epic Games\UE_5.9", @"F:\Epic Games\UE_5.9" })
            {
                try { if (File.Exists(Path.Combine(c, "Engine", "Build", "BatchFiles", "Build.bat"))) return c; } catch { }
            }
            return null;
        }

        private void CheckPrerequisites()
        {
            var okBrush = new SolidColorBrush(Color.FromRgb(91, 227, 161));
            var errBrush = new SolidColorBrush(Color.FromRgb(242, 125, 125));

            bool hasGit = FindExecutableInPath("git.exe", @"C:\Program Files\Git\cmd\git.exe") != null;
            TxtGit.Text = hasGit ? "✓ Git" : "✕ Git"; TxtGit.Foreground = hasGit ? okBrush : errBrush;

            bool hasCMake = FindExecutableInPath("cmake.exe", @"C:\Program Files\CMake\bin\cmake.exe") != null;
            TxtCMake.Text = hasCMake ? "✓ CMake" : "✕ CMake"; TxtCMake.Foreground = hasCMake ? okBrush : errBrush;

            bool hasVS = FindVS2022() != null;
            TxtVS.Text = hasVS ? "✓ VS 2022 C++" : "✕ VS 2022 C++"; TxtVS.Foreground = hasVS ? okBrush : errBrush;

            string pf86 = Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86);
            bool hasNet =
                File.Exists(Path.Combine(pf86, @"Reference Assemblies\Microsoft\Framework\.NETFramework\v4.8.1\mscorlib.dll")) ||
                File.Exists(Path.Combine(pf86, @"Reference Assemblies\Microsoft\Framework\.NETFramework\v4.8\mscorlib.dll"));
            TxtNet.Text = hasNet ? "✓ .NET 4.8+ SDK" : "✕ .NET 4.8+ SDK"; TxtNet.Foreground = hasNet ? okBrush : errBrush;

            if (string.IsNullOrWhiteSpace(BoxUE5.Text))
            {
                string ue = AutoDetectUE59();
                if (!string.IsNullOrEmpty(ue)) BoxUE5.Text = ue;
            }
        }

        private void VerifyRomPath(string path)
        {
            _romValid = false;
            if (string.IsNullOrWhiteSpace(path) || !File.Exists(path))
            {
                TxtRomBadge.Text = "Select Fester's Quest (USA).nes";
                TxtRomBadge.Foreground = new SolidColorBrush(Color.FromRgb(143, 160, 196));
                return;
            }

            try
            {
                var info = new FileInfo(path);
                string hash;
                using (var sha = SHA256.Create())
                using (var stream = File.OpenRead(path))
                    hash = BitConverter.ToString(sha.ComputeHash(stream)).Replace("-", "").ToUpperInvariant();

                if (hash == ExpectedSha256 && info.Length == ExpectedRomSize)
                {
                    TxtRomBadge.Text = "✓ Verified USA ROM (SHA-256 OK)";
                    TxtRomBadge.Foreground = new SolidColorBrush(Color.FromRgb(91, 227, 161));
                    _romValid = true;
                }
                else
                {
                    TxtRomBadge.Text = $"⚠ Unverified ROM ({info.Length:N0} bytes)";
                    TxtRomBadge.Foreground = new SolidColorBrush(Color.FromRgb(244, 206, 106));
                }
            }
            catch (Exception ex)
            {
                TxtRomBadge.Text = $"Error: {ex.Message}";
                TxtRomBadge.Foreground = new SolidColorBrush(Color.FromRgb(242, 125, 125));
            }
        }

        private void BrowseWorkspace()
        {
            using (var dlg = new System.Windows.Forms.FolderBrowserDialog())
            {
                dlg.Description = "Select the Fester's Quest install folder";
                if (!string.IsNullOrWhiteSpace(BoxWorkspace.Text) && Directory.Exists(BoxWorkspace.Text))
                    dlg.SelectedPath = BoxWorkspace.Text;
                if (dlg.ShowDialog() == System.Windows.Forms.DialogResult.OK)
                    BoxWorkspace.Text = dlg.SelectedPath;
            }
        }

        private void BrowseUE5()
        {
            using (var dlg = new System.Windows.Forms.FolderBrowserDialog())
            {
                dlg.Description = "Select your Unreal Engine 5.9 folder (contains Engine\\Build\\BatchFiles\\Build.bat)";
                if (!string.IsNullOrWhiteSpace(BoxUE5.Text) && Directory.Exists(BoxUE5.Text))
                    dlg.SelectedPath = BoxUE5.Text;
                if (dlg.ShowDialog() == System.Windows.Forms.DialogResult.OK)
                    BoxUE5.Text = dlg.SelectedPath;
            }
        }

        private void BrowseRom()
        {
            using (var dlg = new System.Windows.Forms.OpenFileDialog())
            {
                dlg.Title = "Select Fester's Quest (USA).nes";
                dlg.Filter = "NES ROM Files (*.nes)|*.nes|All Files (*.*)|*.*";
                if (dlg.ShowDialog() == System.Windows.Forms.DialogResult.OK)
                    BoxRom.Text = dlg.FileName;
            }
        }

        // ---------------- Logging, Downloads, Extraction & Processes ----------------

        private void SetProgress(double val)
        {
            Dispatcher.BeginInvoke(new Action(() => ProgBar.Value = Math.Max(0, Math.Min(100, val))));
        }

        private void AppendLog(string line)
        {
            Dispatcher.BeginInvoke(new Action(() =>
            {
                TxtLog.AppendText(line + Environment.NewLine);
                TxtLog.ScrollToEnd();
            }));
        }

        private Task<int> RunProcessAsync(string fileName, string arguments, string workingDir, Dictionary<string, string> extraEnv = null)
        {
            var tcs = new TaskCompletionSource<int>();
            var psi = new ProcessStartInfo
            {
                FileName = fileName,
                Arguments = arguments,
                WorkingDirectory = workingDir,
                UseShellExecute = false,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                CreateNoWindow = true
            };
            if (extraEnv != null)
            {
                foreach (var kv in extraEnv) psi.EnvironmentVariables[kv.Key] = kv.Value;
            }

            var proc = new Process { StartInfo = psi, EnableRaisingEvents = true };
            proc.OutputDataReceived += (_, e) => { if (e.Data != null) AppendLog(e.Data); };
            proc.ErrorDataReceived += (_, e) => { if (e.Data != null) AppendLog(e.Data); };
            proc.Exited += (_, __) =>
            {
                int code = proc.ExitCode;
                proc.Dispose();
                _activeProc = null;
                tcs.TrySetResult(code);
            };

            _activeProc = proc;
            proc.Start();
            proc.BeginOutputReadLine();
            proc.BeginErrorReadLine();
            return tcs.Task;
        }

        private static string ParseOwnerRepo(string repoUrl)
        {
            if (string.IsNullOrWhiteSpace(repoUrl)) return "";
            var m = Regex.Match(repoUrl, @"github\.com[:/]([^/\s]+/[^/\s]+?)(?:\.git)?/?$", RegexOptions.IgnoreCase);
            return m.Success ? m.Groups[1].Value : "";
        }

        private sealed class ReleaseSnapshot
        {
            public Dictionary<string, string> Assets { get; } = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            public Dictionary<string, string> AssetUpdatedAt { get; } = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            public string LatestLauncherTag { get; set; } = "";
            public string LatestGameTag { get; set; } = "";
            public string ReleasesPageUrl { get; set; } = "";
        }

        private async Task<ReleaseSnapshot> ResolveReleaseSnapshotAsync(string ownerRepo, CancellationToken ct)
        {
            var snap = new ReleaseSnapshot();
            if (string.IsNullOrEmpty(ownerRepo)) return snap;
            snap.ReleasesPageUrl = $"https://github.com/{ownerRepo}/releases";

            using (var http = new HttpClient())
            {
                http.Timeout = TimeSpan.FromSeconds(20);
                http.DefaultRequestHeaders.UserAgent.ParseAdd($"FestersQuestSetup/{_appVersion}");
                http.DefaultRequestHeaders.Accept.ParseAdd("application/vnd.github+json");
                string url = $"https://api.github.com/repos/{ownerRepo}/releases?per_page=20";
                string json = await http.GetStringAsync(url);

                // Parse release blocks in newest-first order: split roughly by each top-level release's "tag_name"
                var tagMatches = Regex.Matches(json, "\"tag_name\"\\s*:\\s*\"([^\"]+)\"");
                for (int i = 0; i < tagMatches.Count; i++)
                {
                    string tag = tagMatches[i].Groups[1].Value;
                    int start = tagMatches[i].Index;
                    int end = (i + 1 < tagMatches.Count) ? tagMatches[i + 1].Index : json.Length;
                    string slice = json.Substring(start, end - start);

                    var assetMatches = Regex.Matches(slice, "\"updated_at\"\\s*:\\s*\"([^\"]+)\"[\\s\\S]*?\"browser_download_url\"\\s*:\\s*\"([^\"]+)\"");
                    foreach (Match am in assetMatches)
                    {
                        string updatedAt = am.Groups[1].Value;
                        string dl = am.Groups[2].Value;
                        string fileName = Path.GetFileName(new Uri(dl).AbsolutePath);
                        if (!snap.Assets.ContainsKey(fileName))
                        {
                            snap.Assets[fileName] = dl;
                            snap.AssetUpdatedAt[fileName] = updatedAt;

                            if (fileName.Equals("FestersQuestSetup.exe", StringComparison.OrdinalIgnoreCase) && string.IsNullOrEmpty(snap.LatestLauncherTag))
                                snap.LatestLauncherTag = tag;
                            if ((fileName.Equals("FestersQuestUE-Win64.zip", StringComparison.OrdinalIgnoreCase) ||
                                 fileName.Equals("FestersQuest-RecompKit.zip", StringComparison.OrdinalIgnoreCase)) &&
                                string.IsNullOrEmpty(snap.LatestGameTag))
                                snap.LatestGameTag = tag;
                        }
                    }

                    // Fallback if an asset didn't match updated_at ordering
                    foreach (Match m in Regex.Matches(slice, "\"browser_download_url\"\\s*:\\s*\"([^\"]+)\""))
                    {
                        string dl = m.Groups[1].Value;
                        string fileName = Path.GetFileName(new Uri(dl).AbsolutePath);
                        if (!snap.Assets.ContainsKey(fileName))
                        {
                            snap.Assets[fileName] = dl;
                            if (fileName.Equals("FestersQuestSetup.exe", StringComparison.OrdinalIgnoreCase) && string.IsNullOrEmpty(snap.LatestLauncherTag))
                                snap.LatestLauncherTag = tag;
                            if ((fileName.Equals("FestersQuestUE-Win64.zip", StringComparison.OrdinalIgnoreCase) ||
                                 fileName.Equals("FestersQuest-RecompKit.zip", StringComparison.OrdinalIgnoreCase)) &&
                                string.IsNullOrEmpty(snap.LatestGameTag))
                                snap.LatestGameTag = tag;
                        }
                    }
                }
            }
            return snap;
        }

        private async Task<Dictionary<string, string>> ResolveReleaseAssetsAsync(string ownerRepo, CancellationToken ct)
        {
            var snap = await ResolveReleaseSnapshotAsync(ownerRepo, ct);
            return snap.Assets;
        }

        private static Version ParseSemVer(string raw)
        {
            if (string.IsNullOrWhiteSpace(raw)) return null;
            string clean = raw.Trim().TrimStart('v', 'V');
            int dash = clean.IndexOf('-');
            if (dash > 0) clean = clean.Substring(0, dash);
            return Version.TryParse(clean, out Version v) ? v : null;
        }

        private string GetInstalledVersionFilePath(string ws)
        {
            if (string.IsNullOrWhiteSpace(ws)) return "";
            try { return Path.Combine(ws, "Packaged", "Windows", "fq_installed_version.txt"); }
            catch { return ""; }
        }

        private Dictionary<string, string> ReadInstalledVersionInfo(string ws)
        {
            var dict = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            string p = GetInstalledVersionFilePath(ws);
            if (string.IsNullOrEmpty(p) || !File.Exists(p)) return dict;
            try
            {
                foreach (string line in File.ReadAllLines(p))
                {
                    int eq = line.IndexOf('=');
                    if (eq > 0) dict[line.Substring(0, eq).Trim()] = line.Substring(eq + 1).Trim();
                }
            }
            catch { }
            return dict;
        }

        private void WriteInstalledVersionInfo(string ws, string tag, string runtimeUrl, string runtimeUpdatedAt, string kitUrl, string kitUpdatedAt)
        {
            string p = GetInstalledVersionFilePath(ws);
            if (string.IsNullOrEmpty(p)) return;
            try
            {
                Directory.CreateDirectory(Path.GetDirectoryName(p));
                File.WriteAllLines(p, new[]
                {
                    $"Tag={tag ?? ""}",
                    $"RuntimeUrl={runtimeUrl ?? ""}",
                    $"RuntimeUpdatedAt={runtimeUpdatedAt ?? ""}",
                    $"KitUrl={kitUrl ?? ""}",
                    $"KitUpdatedAt={kitUpdatedAt ?? ""}",
                    $"InstalledUtc={DateTime.UtcNow:O}"
                });
            }
            catch { }
        }

        private async Task CheckForUpdatesAsync(bool interactive)
        {
            string ownerRepo = ParseOwnerRepo(_defaultRepoUrl);
            if (string.IsNullOrEmpty(ownerRepo))
            {
                if (interactive)
                    MessageBox.Show("No GitHub repository URL is configured in this build.", "Update Check", MessageBoxButton.OK, MessageBoxImage.Information);
                return;
            }

            if (interactive)
            {
                BtnCheckUpdates.IsEnabled = false;
                BtnCheckUpdates.Content = "Checking...";
            }

            try
            {
                var snap = await ResolveReleaseSnapshotAsync(ownerRepo, CancellationToken.None);

                Version curLauncherVer = ParseSemVer(_appVersion);
                Version latestLauncherVer = ParseSemVer(snap.LatestLauncherTag);
                bool launcherUpdateAvail =
                    curLauncherVer != null && latestLauncherVer != null &&
                    latestLauncherVer > curLauncherVer &&
                    snap.Assets.ContainsKey("FestersQuestSetup.exe");

                string ws = BoxWorkspace.Text?.Trim() ?? "";
                bool installed = IsGameInstalled(ws);
                bool gameUpdateAvail = false;
                string installedGameTag = "";
                if (installed)
                {
                    var inst = ReadInstalledVersionInfo(ws);
                    inst.TryGetValue("Tag", out installedGameTag);
                    inst.TryGetValue("RuntimeUrl", out string instRtUrl);
                    inst.TryGetValue("RuntimeUpdatedAt", out string instRtUpd);
                    inst.TryGetValue("KitUrl", out string instKitUrl);
                    inst.TryGetValue("KitUpdatedAt", out string instKitUpd);

                    snap.Assets.TryGetValue("FestersQuestUE-Win64.zip", out string latestRtUrl);
                    snap.AssetUpdatedAt.TryGetValue("FestersQuestUE-Win64.zip", out string latestRtUpd);
                    snap.Assets.TryGetValue("FestersQuest-RecompKit.zip", out string latestKitUrl);
                    snap.AssetUpdatedAt.TryGetValue("FestersQuest-RecompKit.zip", out string latestKitUpd);

                    if (string.IsNullOrEmpty(installedGameTag))
                    {
                        // Installed before version tracking existed -> compare against latest tag if available
                        Version latestGameVer = ParseSemVer(snap.LatestGameTag);
                        if (latestGameVer != null && curLauncherVer != null && latestGameVer > curLauncherVer)
                            gameUpdateAvail = true;
                    }
                    else
                    {
                        if (!string.IsNullOrEmpty(latestRtUrl) && !string.Equals(latestRtUrl, instRtUrl, StringComparison.OrdinalIgnoreCase))
                            gameUpdateAvail = true;
                        else if (!string.IsNullOrEmpty(latestRtUpd) && !string.Equals(latestRtUpd, instRtUpd, StringComparison.OrdinalIgnoreCase))
                            gameUpdateAvail = true;
                        else if (!string.IsNullOrEmpty(latestKitUrl) && !string.Equals(latestKitUrl, instKitUrl, StringComparison.OrdinalIgnoreCase))
                            gameUpdateAvail = true;
                        else if (!string.IsNullOrEmpty(latestKitUpd) && !string.Equals(latestKitUpd, instKitUpd, StringComparison.OrdinalIgnoreCase))
                            gameUpdateAvail = true;
                    }
                }

                if (launcherUpdateAvail || gameUpdateAvail)
                {
                    BtnCheckUpdates.Content = "⬆ Update Available";
                    BtnCheckUpdates.BorderBrush = new SolidColorBrush(Color.FromRgb(244, 206, 106));
                    BtnCheckUpdates.Foreground = new SolidColorBrush(Color.FromRgb(244, 206, 106));
                }
                else
                {
                    BtnCheckUpdates.Content = "↻ Check Updates";
                    BtnCheckUpdates.ClearValue(BorderBrushProperty);
                    BtnCheckUpdates.ClearValue(ForegroundProperty);
                }

                if (!interactive) return;

                if (launcherUpdateAvail)
                {
                    string extraGameNote = gameUpdateAvail ? "\nA game update is also available after the launcher updates." : "";
                    var ans = MessageBox.Show(
                        $"A newer version of FestersQuestSetup.exe is available!\n\nCurrent: v{_appVersion}\nLatest: {snap.LatestLauncherTag}{extraGameNote}\n\nDownload and update the launcher automatically now?",
                        "Launcher Update Available",
                        MessageBoxButton.YesNo,
                        MessageBoxImage.Information);
                    if (ans == MessageBoxResult.Yes)
                    {
                        await SelfUpdateLauncherAsync(snap.Assets["FestersQuestSetup.exe"], snap.LatestLauncherTag);
                    }
                    return;
                }

                if (gameUpdateAvail)
                {
                    string curLabel = string.IsNullOrEmpty(installedGameTag) ? "earlier build" : installedGameTag;
                    var ans = MessageBox.Show(
                        $"A newer game runtime or recompilation kit is available on GitHub!\n\nInstalled: {curLabel}\nLatest Release: {snap.LatestGameTag}\n\nOpen Express Update now? (Uses your cached Zig compiler for a faster rebuild.)",
                        "Game Update Available",
                        MessageBoxButton.YesNo,
                        MessageBoxImage.Information);
                    if (ans == MessageBoxResult.Yes)
                    {
                        _userForcedSetup = true;
                        SetInstallMode(SetupMode.WindowsExpress);
                        RefreshViewMode();
                        if (!string.IsNullOrWhiteSpace(BoxRom.Text) && File.Exists(BoxRom.Text))
                        {
                            await StartSetupAsync();
                        }
                    }
                    return;
                }

                string gameStatus = installed
                    ? $"Game: Up to date ({(string.IsNullOrEmpty(installedGameTag) ? "installed" : installedGameTag)})"
                    : "Game: Not installed yet";
                MessageBox.Show(
                    $"Everything is up to date!\n\nLauncher: v{_appVersion}\n{gameStatus}",
                    "No Updates Available",
                    MessageBoxButton.OK,
                    MessageBoxImage.Information);
            }
            catch (Exception ex)
            {
                if (interactive)
                {
                    MessageBox.Show(
                        $"Could not check GitHub for updates:\n{ex.Message}",
                        "Update Check Failed",
                        MessageBoxButton.OK,
                        MessageBoxImage.Warning);
                }
            }
            finally
            {
                if (interactive)
                {
                    BtnCheckUpdates.IsEnabled = true;
                    if (BtnCheckUpdates.Content as string == "Checking...")
                        BtnCheckUpdates.Content = "↻ Check Updates";
                }
            }
        }

        private async Task SelfUpdateLauncherAsync(string downloadUrl, string newTag)
        {
            string currentExe = Process.GetCurrentProcess().MainModule.FileName;
            string newExe = currentExe + ".new";
            string swapBat = Path.Combine(Path.GetTempPath(), "fq_launcher_selfupdate.cmd");

            try
            {
                BtnCheckUpdates.Content = "Downloading...";
                using (var http = new HttpClient())
                {
                    http.Timeout = TimeSpan.FromMinutes(5);
                    http.DefaultRequestHeaders.UserAgent.ParseAdd($"FestersQuestSetup/{_appVersion}");
                    byte[] data = await http.GetByteArrayAsync(downloadUrl);
                    if (data.Length < 16384 || data[0] != (byte)'M' || data[1] != (byte)'Z')
                        throw new InvalidDataException("Downloaded launcher file is not a valid Windows executable.");
                    File.WriteAllBytes(newExe, data);
                }

                // Write a clean helper script that waits for this process to exit, swaps the exe, and relaunches
                string script =
                    "@echo off\r\n" +
                    "ping 127.0.0.1 -n 2 >nul\r\n" +
                    ":retry\r\n" +
                    $"move /Y \"{newExe}\" \"{currentExe}\" >nul 2>&1\r\n" +
                    "if errorlevel 1 (\r\n" +
                    "  ping 127.0.0.1 -n 2 >nul\r\n" +
                    "  goto retry\r\n" +
                    ")\r\n" +
                    $"start \"\" \"{currentExe}\"\r\n" +
                    "del \"%~f0\" >nul 2>&1\r\n";
                File.WriteAllText(swapBat, script, new System.Text.UTF8Encoding(false));

                Process.Start(new ProcessStartInfo
                {
                    FileName = "cmd.exe",
                    Arguments = $"/c \"{swapBat}\"",
                    UseShellExecute = false,
                    CreateNoWindow = true
                });

                Application.Current.Shutdown();
            }
            catch (Exception ex)
            {
                try { if (File.Exists(newExe)) File.Delete(newExe); } catch { }
                MessageBox.Show(
                    $"Automatic launcher update failed:\n{ex.Message}\n\nYou can download {newTag} manually from the GitHub Releases page.",
                    "Launcher Update Error",
                    MessageBoxButton.OK,
                    MessageBoxImage.Warning);
            }
        }

        private async Task<string> EnsureCachedZigAsync(string exeDir, double progStart, double progEnd, CancellationToken ct)
        {
            string cacheRoot = Path.Combine(exeDir, "cache");
            string zigCacheDir = Path.Combine(cacheRoot, $"zig-{ZigVersion}");

            if (Directory.Exists(zigCacheDir))
            {
                string existing = Directory.GetFiles(zigCacheDir, "zig.exe", SearchOption.AllDirectories).FirstOrDefault();
                if (!string.IsNullOrEmpty(existing))
                {
                    AppendLog($"Using cached portable Zig {ZigVersion} compiler ({zigCacheDir})");
                    SetProgress(progEnd);
                    return existing;
                }
            }

            Directory.CreateDirectory(zigCacheDir);
            string zigZipPath = Path.Combine(cacheRoot, $"zig-{ZigVersion}.zip.tmp");
            double dlEnd = progStart + (progEnd - progStart) * 0.78;
            try
            {
                await DownloadFileWithProgressAsync(ZigZipUrl, zigZipPath, $"Portable Zig {ZigVersion} Compiler (cached for future builds)", progStart, dlEnd, ct);
                AppendLog($"Extracting portable Zig {ZigVersion} into cache ({zigCacheDir})...");
                await ExtractZipOverwriteAsync(zigZipPath, zigCacheDir, ct);
            }
            finally
            {
                try { if (File.Exists(zigZipPath)) File.Delete(zigZipPath); } catch { }
            }

            string zigExe = Directory.GetFiles(zigCacheDir, "zig.exe", SearchOption.AllDirectories).FirstOrDefault();
            if (string.IsNullOrEmpty(zigExe))
                throw new FileNotFoundException("zig.exe not found after extracting portable Zig.");
            SetProgress(progEnd);
            return zigExe;
        }

        private static Dictionary<string, string> CreateCachedZigEnv(string exeDir)
        {
            string zigBuildCache = Path.Combine(exeDir, "cache", "zig-cache");
            string localCache = Path.Combine(zigBuildCache, "local");
            string globalCache = Path.Combine(zigBuildCache, "global");
            Directory.CreateDirectory(localCache);
            Directory.CreateDirectory(globalCache);
            return new Dictionary<string, string>
            {
                ["ZIG_LOCAL_CACHE_DIR"] = localCache,
                ["ZIG_GLOBAL_CACHE_DIR"] = globalCache
            };
        }

        private async Task DownloadFileWithProgressAsync(string url, string dstPath, string label, double progStart, double progEnd, CancellationToken ct)
        {
            AppendLog($"Downloading {label}...");
            Directory.CreateDirectory(Path.GetDirectoryName(dstPath));
            using (var http = new HttpClient())
            {
                http.Timeout = TimeSpan.FromMinutes(30);
                http.DefaultRequestHeaders.UserAgent.ParseAdd($"FestersQuestSetup/{_appVersion}");
                using (var resp = await http.GetAsync(url, HttpCompletionOption.ResponseHeadersRead, ct))
                {
                    resp.EnsureSuccessStatusCode();
                    long total = resp.Content.Headers.ContentLength ?? -1;
                    long readTotal = 0;
                    int lastPctLogged = -20;

                    using (var src = await resp.Content.ReadAsStreamAsync())
                    using (var dst = new FileStream(dstPath, FileMode.Create, FileAccess.Write, FileShare.None, 81920, true))
                    {
                        byte[] buf = new byte[81920];
                        int n;
                        while ((n = await src.ReadAsync(buf, 0, buf.Length, ct)) > 0)
                        {
                            await dst.WriteAsync(buf, 0, n, ct);
                            readTotal += n;
                            if (total > 0)
                            {
                                double frac = (double)readTotal / total;
                                SetProgress(progStart + frac * (progEnd - progStart));
                                int pct = (int)(frac * 100);
                                if (pct >= lastPctLogged + 20)
                                {
                                    lastPctLogged = pct;
                                    AppendLog(string.Format(
                                        CultureInfo.InvariantCulture,
                                        "  {0}: {1}% ({2:F1} / {3:F1} MB)",
                                        label, pct, readTotal / (1024.0 * 1024.0), total / (1024.0 * 1024.0)));
                                }
                            }
                        }
                    }
                }
            }
            SetProgress(progEnd);
        }

        private static Task ExtractZipOverwriteAsync(string zipPath, string dstDir, CancellationToken ct)
        {
            return Task.Run(() =>
            {
                Directory.CreateDirectory(dstDir);
                using (var archive = ZipFile.OpenRead(zipPath))
                {
                    foreach (var entry in archive.Entries)
                    {
                        ct.ThrowIfCancellationRequested();
                        string fullPath = Path.GetFullPath(Path.Combine(dstDir, entry.FullName));
                        if (string.IsNullOrEmpty(entry.Name))
                        {
                            Directory.CreateDirectory(fullPath);
                        }
                        else
                        {
                            Directory.CreateDirectory(Path.GetDirectoryName(fullPath));
                            entry.ExtractToFile(fullPath, true);
                        }
                    }
                }
            }, ct);
        }

        private static void CreateDesktopShortcut(string winDir)
        {
            string exePath = Path.Combine(winDir, "FestersQuestUE.exe");
            string icoPath = Path.Combine(winDir, "FestersQuest.ico");
            string iconLoc = File.Exists(icoPath) ? $"{icoPath},0" : $"{exePath},0";
            string desktop = Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory);
            string lnkPath = Path.Combine(desktop, "Fester's Quest 2.5D.lnk");

            // Use COM WScript.Shell via late binding (no interop DLL required!)
            Type shellType = Type.GetTypeFromProgID("WScript.Shell");
            if (shellType == null) return;
            dynamic shell = Activator.CreateInstance(shellType);
            dynamic lnk = shell.CreateShortcut(lnkPath);
            lnk.TargetPath = exePath;
            lnk.WorkingDirectory = winDir;
            lnk.Description = "Fester's Quest 2.5D — Static Recompilation";
            lnk.IconLocation = iconLoc;
            lnk.Save();
        }

        // ---------------- Master Setup Entrypoint ----------------

        private async Task StartSetupAsync()
        {
            string ws = BoxWorkspace.Text?.Trim() ?? "";
            string rom = BoxRom.Text?.Trim() ?? "";

            if (string.IsNullOrEmpty(ws))
            {
                MessageBox.Show("Please choose an install folder.", "Install Folder Required", MessageBoxButton.OK, MessageBoxImage.Warning);
                return;
            }
            if (string.IsNullOrEmpty(rom) || !File.Exists(rom))
            {
                MessageBox.Show("Please select your legally dumped Fester's Quest (USA).nes ROM first.", "ROM Required", MessageBoxButton.OK, MessageBoxImage.Warning);
                return;
            }

            bool allowUnverified = false;
            if (!_romValid)
            {
                var ans = MessageBox.Show("The selected ROM's SHA-256 does not match the standard USA dump. Continue anyway?", "Unverified ROM", MessageBoxButton.YesNo, MessageBoxImage.Question);
                if (ans != MessageBoxResult.Yes) return;
                allowUnverified = true;
            }

            SaveWorkspaceConfig(ws);
            _cts = new CancellationTokenSource();
            _isBusy = true;
            TxtLog.Clear();
            SetProgress(3);
            BtnBuild.IsEnabled = false;
            BtnModeExpress.IsEnabled = false;
            BtnModeAndroid.IsEnabled = false;
            BtnModeSource.IsEnabled = false;
            BtnCancel.IsEnabled = true;
            BtnBackToPlay.Visibility = Visibility.Collapsed;

            try
            {
                if (_setupMode == SetupMode.WindowsExpress)
                    await RunExpressInstallAsync(ws, rom, _cts.Token);
                else if (_setupMode == SetupMode.AndroidApk)
                    await RunAndroidApkBuildAsync(ws, rom, _cts.Token);
                else
                    await RunSourceBuildAsync(ws, rom, allowUnverified);
            }
            catch (OperationCanceledException)
            {
                AppendLog("[CANCELLED] Setup cancelled by user.");
            }
            catch (Exception ex)
            {
                AppendLog("[ERR] " + ex.Message);
            }
            finally
            {
                _activeProc = null;
                _isBusy = false;
                _cts?.Dispose();
                _cts = null;
                BtnBuild.IsEnabled = true;
                BtnModeExpress.IsEnabled = true;
                BtnModeAndroid.IsEnabled = true;
                BtnModeSource.IsEnabled = true;
                BtnCancel.IsEnabled = false;
                RefreshViewMode();
            }
        }

        private async Task RunExpressInstallAsync(string ws, string romPath, CancellationToken ct)
        {
            string exeDir = AppDomain.CurrentDomain.BaseDirectory.TrimEnd('\\');
            string winDir = Path.Combine(ws, "Packaged", "Windows");
            string winBinDir = Path.Combine(winDir, "FestersQuestUE", "Binaries", "Win64");
            string tmpDir = Path.Combine(ws, "_tmp_recomp");
            string kitDir = Path.Combine(tmpDir, "kit");
            string genDir = Path.Combine(tmpDir, "gen_work");

            Directory.CreateDirectory(winDir);
            if (Directory.Exists(tmpDir)) Directory.Delete(tmpDir, true);
            Directory.CreateDirectory(kitDir);
            Directory.CreateDirectory(genDir);

            // 1. Locate release packages (check local folder beside launcher first, else GitHub Releases API)
            string localRuntimeZip = Path.Combine(exeDir, "FestersQuestUE-Win64.zip");
            string localKitZip = Path.Combine(exeDir, "FestersQuest-RecompKit.zip");
            string runtimeUrl = null, kitUrl = null;
            string runtimeUpdatedAt = null, kitUpdatedAt = null, releaseTag = "";

            if (!File.Exists(localRuntimeZip) || !File.Exists(localKitZip))
            {
                string ownerRepo = ParseOwnerRepo(_defaultRepoUrl);
                AppendLog($"Checking latest releases on GitHub ({ownerRepo})...");
                var snap = await ResolveReleaseSnapshotAsync(ownerRepo, ct);
                snap.Assets.TryGetValue("FestersQuestUE-Win64.zip", out runtimeUrl);
                snap.Assets.TryGetValue("FestersQuest-RecompKit.zip", out kitUrl);
                snap.AssetUpdatedAt.TryGetValue("FestersQuestUE-Win64.zip", out runtimeUpdatedAt);
                snap.AssetUpdatedAt.TryGetValue("FestersQuest-RecompKit.zip", out kitUpdatedAt);
                releaseTag = !string.IsNullOrEmpty(snap.LatestGameTag) ? snap.LatestGameTag : snap.LatestLauncherTag;
            }

            if (!File.Exists(localKitZip) && string.IsNullOrEmpty(kitUrl))
                throw new InvalidOperationException("Could not find FestersQuest-RecompKit.zip on GitHub Releases or next to the launcher.");

            if (!File.Exists(localRuntimeZip) && string.IsNullOrEmpty(runtimeUrl) && !File.Exists(Path.Combine(winDir, "FestersQuestUE.exe")))
                throw new InvalidOperationException(
                    "Pre-built UE 5.9 runtime (FestersQuestUE-Win64.zip) is not attached to a GitHub Release yet.\n" +
                    "Upload FestersQuestUE-Win64.zip (built via tools\\package_runtime_release.ps1) to any Release, or switch to 'Build From Source'.");

            // 2. Download & extract UE 5.9 clean-room runtime (if not already present or updating)
            string runtimeZipPath = File.Exists(localRuntimeZip) ? localRuntimeZip : Path.Combine(tmpDir, "FestersQuestUE-Win64.zip");
            if (!File.Exists(localRuntimeZip) && !string.IsNullOrEmpty(runtimeUrl))
            {
                await DownloadFileWithProgressAsync(runtimeUrl, runtimeZipPath, "UE 5.9 Runtime Pack", 5, 42, ct);
            }
            if (File.Exists(runtimeZipPath))
            {
                AppendLog("Extracting UE 5.9 game runtime...");
                await ExtractZipOverwriteAsync(runtimeZipPath, winDir, ct);
                SetProgress(50);
            }

            // 3. Download & extract FestersQuest-RecompKit.zip (~6.4 MB)
            string kitZipPath = File.Exists(localKitZip) ? localKitZip : Path.Combine(tmpDir, "FestersQuest-RecompKit.zip");
            if (!File.Exists(localKitZip))
            {
                await DownloadFileWithProgressAsync(kitUrl, kitZipPath, "Static Recomp Kit", 50, 56, ct);
            }
            AppendLog("Extracting FestersQuest-RecompKit...");
            await ExtractZipOverwriteAsync(kitZipPath, kitDir, ct);
            SetProgress(58);

            // 4. Use cached portable Zig 0.14.0 beside the launcher (downloaded once, reused for all future builds!)
            string zigExe = await EnsureCachedZigAsync(exeDir, 58, 76, ct);

            // 5. Run NESRecomp.exe locally on user's legally dumped ROM -> generates C banks
            AppendLog("Statically recompiling your Fester's Quest ROM to C11...");
            string nesRecompExe = Path.Combine(kitDir, "NESRecomp.exe");
            string gameToml = Path.Combine(kitDir, "game.toml");
            string seedsTxt = Path.Combine(kitDir, "seeds.txt");
            int nrCode = await RunProcessAsync(
                nesRecompExe,
                $"\"{romPath}\" --game \"{gameToml}\" --cycle-accurate --output-prefix game --cycle-seed-file \"{seedsTxt}\"",
                genDir);
            if (nrCode != 0 || ct.IsCancellationRequested)
                throw new InvalidOperationException($"NESRecomp failed with exit code {nrCode}.");

            string[] genFiles = Directory.GetFiles(Path.Combine(genDir, "generated"), "game_cyc*.c");
            if (genFiles.Length == 0) throw new InvalidOperationException("NESRecomp generated zero C files.");
            AppendLog($"Generated {genFiles.Length} native C translation units. Compiling FestersQuestCore.dll...");
            SetProgress(82);

            // 6. Compile ONLY generated C files + link pre-built clean-room libfq_runtime.a -> FestersQuestCore.dll!
            Directory.CreateDirectory(winBinDir);
            string coreDllOut = Path.Combine(winBinDir, "FestersQuestCore.dll");
            var zigArgs = new List<string>
            {
                "c++", "-target", "x86_64-windows-gnu", "-shared", "-O2", "-static",
                "-DNESRECOMP_NATIVE_INTERVALS=1", "-DNESRECOMP_PPU_HLE=1",
                "-DNESRECOMP_PPU_NATIVE=1", "-DNESRECOMP_NATIVE_WAIT_LOOPS=1",
                $"-I\"{Path.Combine(kitDir, "include")}\""
            };
            foreach (string f in genFiles) zigArgs.Add($"\"{f}\"");
            zigArgs.Add($"\"{Path.Combine(kitDir, "FestersQuestCore.def")}\"");
            zigArgs.Add($"\"{Path.Combine(kitDir, "libfq_runtime.a")}\"");
            zigArgs.Add("-lws2_32");
            zigArgs.Add("-lkernel32");
            zigArgs.Add("-luser32");
            zigArgs.Add("-o");
            zigArgs.Add($"\"{coreDllOut}\"");

            var zigEnv = CreateCachedZigEnv(exeDir);
            int zigCode = await RunProcessAsync(zigExe, string.Join(" ", zigArgs), tmpDir, zigEnv);
            if (zigCode != 0 || ct.IsCancellationRequested || !File.Exists(coreDllOut))
                throw new InvalidOperationException($"Portable C compilation failed with exit code {zigCode}.");
            SetProgress(94);

            // 7. Copy user's ROM locally, record installed release info & create Desktop shortcut
            string romDst = Path.Combine(winDir, "Fester's Quest (USA).nes");
            if (!string.Equals(Path.GetFullPath(romPath), Path.GetFullPath(romDst), StringComparison.OrdinalIgnoreCase))
            {
                File.Copy(romPath, romDst, true);
            }
            WriteInstalledVersionInfo(ws, releaseTag, runtimeUrl, runtimeUpdatedAt, kitUrl, kitUpdatedAt);

            if (ChkShortcutExpress.IsChecked == true)
            {
                try
                {
                    CreateDesktopShortcut(winDir);
                    AppendLog("Created Desktop shortcut: Fester's Quest 2.5D.lnk");
                }
                catch (Exception ex) { AppendLog("Note: could not create shortcut: " + ex.Message); }
            }

            // 8. Clean up temporary working files (keeps cached Zig compiler for instant future rebuilds!)
            AppendLog("Cleaning up temporary build files (Zig compiler kept cached)...");
            try { Directory.Delete(tmpDir, true); } catch { }

            BtnCheckUpdates.Content = "↻ Check Updates";
            BtnCheckUpdates.ClearValue(BorderBrushProperty);
            BtnCheckUpdates.ClearValue(ForegroundProperty);

            SetProgress(100);
            LoadGameSettingsIntoUI();
            _userForcedSetup = false;
            TxtSettingsSaved.Text = "✓ Express install complete! Ready to play.";
        }

        private async Task RunAndroidApkBuildAsync(string ws, string romPath, CancellationToken ct)
        {
            string exeDir = AppDomain.CurrentDomain.BaseDirectory.TrimEnd('\\');
            string outDir = Path.Combine(ws, "Android");
            string tmpDir = Path.Combine(ws, "_tmp_android_recomp");
            string kitDir = Path.Combine(tmpDir, "kit");
            string genDir = Path.Combine(tmpDir, "gen_work");
            string objDir = Path.Combine(tmpDir, "obj_arm64");

            Directory.CreateDirectory(outDir);
            if (Directory.Exists(tmpDir)) Directory.Delete(tmpDir, true);
            Directory.CreateDirectory(kitDir);
            Directory.CreateDirectory(genDir);
            Directory.CreateDirectory(objDir);

            // 1. Locate clean-room FestersQuestUE-Android-Base.apk & FestersQuest-RecompKit.zip
            string localBaseApk = Path.Combine(exeDir, "FestersQuestUE-Android-Base.apk");
            string localKitZip  = Path.Combine(exeDir, "FestersQuest-RecompKit.zip");
            string baseApkUrl = null, kitUrl = null;

            if (!File.Exists(localBaseApk) || !File.Exists(localKitZip))
            {
                string ownerRepo = ParseOwnerRepo(_defaultRepoUrl);
                AppendLog($"Checking latest releases on GitHub ({ownerRepo})...");
                var assets = await ResolveReleaseAssetsAsync(ownerRepo, ct);
                assets.TryGetValue("FestersQuestUE-Android-Base.apk", out baseApkUrl);
                assets.TryGetValue("FestersQuest-RecompKit.zip", out kitUrl);
            }

            if (!File.Exists(localKitZip) && string.IsNullOrEmpty(kitUrl))
                throw new InvalidOperationException("Could not find FestersQuest-RecompKit.zip on GitHub Releases or next to the launcher.");

            if (!File.Exists(localBaseApk) && string.IsNullOrEmpty(baseApkUrl))
                throw new InvalidOperationException(
                    "Clean-room Android base package (FestersQuestUE-Android-Base.apk) is not attached to a GitHub Release yet.\n" +
                    "Package it with tools\\package_android_base.ps1 and upload it to a Release (or place it next to FestersQuestSetup.exe).");

            // 2. Download FestersQuestUE-Android-Base.apk (if not placed locally next to launcher)
            string baseApkPath = File.Exists(localBaseApk) ? localBaseApk : Path.Combine(tmpDir, "FestersQuestUE-Android-Base.apk");
            if (!File.Exists(localBaseApk))
            {
                await DownloadFileWithProgressAsync(baseApkUrl, baseApkPath, "Android Clean-Room Base APK", 5, 42, ct);
            }
            else
            {
                AppendLog($"Using local Android base APK: {localBaseApk}");
                SetProgress(42);
            }

            // 3. Download & extract FestersQuest-RecompKit.zip (must contain android_arm64/)
            string kitZipPath = File.Exists(localKitZip) ? localKitZip : Path.Combine(tmpDir, "FestersQuest-RecompKit.zip");
            if (!File.Exists(localKitZip))
            {
                await DownloadFileWithProgressAsync(kitUrl, kitZipPath, "Static Recomp Kit", 42, 52, ct);
            }
            AppendLog("Extracting FestersQuest-RecompKit...");
            await ExtractZipOverwriteAsync(kitZipPath, kitDir, ct);

            string androidKitDir = Path.Combine(kitDir, "android_arm64");
            string androidRuntimeA = Path.Combine(androidKitDir, "libfq_runtime.a");
            string androidSysInc   = Path.Combine(androidKitDir, "sysroot_inc");
            string androidSysLib   = Path.Combine(androidKitDir, "sysroot_lib");
            string androidMapFile  = Path.Combine(androidKitDir, "FestersQuestCore.map");
            if (!File.Exists(androidRuntimeA) || !Directory.Exists(androidSysInc) || !Directory.Exists(androidSysLib))
            {
                throw new InvalidOperationException(
                    "The downloaded FestersQuest-RecompKit.zip does not include the android_arm64 runtime.\n" +
                    "Wait for the latest GitHub Actions release (built with Android NDK) or rebuild RecompKit with tools\\build_recomp_kit.ps1.");
            }
            SetProgress(56);

            // 4. Use cached portable Zig 0.14.0 beside the launcher (downloaded once, reused for all future builds!)
            string zigExe = await EnsureCachedZigAsync(exeDir, 56, 73, ct);

            // 5. Run NESRecomp.exe locally on user's legally dumped ROM -> generates C banks
            AppendLog("Statically recompiling your Fester's Quest ROM to C11...");
            string nesRecompExe = Path.Combine(kitDir, "NESRecomp.exe");
            string gameToml = Path.Combine(kitDir, "game.toml");
            string seedsTxt = Path.Combine(kitDir, "seeds.txt");
            int nrCode = await RunProcessAsync(
                nesRecompExe,
                $"\"{romPath}\" --game \"{gameToml}\" --cycle-accurate --output-prefix game --cycle-seed-file \"{seedsTxt}\"",
                genDir);
            if (nrCode != 0 || ct.IsCancellationRequested)
                throw new InvalidOperationException($"NESRecomp failed with exit code {nrCode}.");

            string[] genFiles = Directory.GetFiles(Path.Combine(genDir, "generated"), "game_cyc*.c");
            if (genFiles.Length == 0) throw new InvalidOperationException("NESRecomp generated zero C files.");
            AppendLog($"Generated {genFiles.Length} native C translation units. Cross-compiling for Android arm64-v8a...");
            SetProgress(78);

            var zigEnv = CreateCachedZigEnv(exeDir);

            // 6a. Compile each generated C bank to aarch64 Android PIC object file (.o)
            var compiledObjs = new List<string>();
            for (int i = 0; i < genFiles.Length; i++)
            {
                ct.ThrowIfCancellationRequested();
                string srcFile = genFiles[i];
                string objFile = Path.Combine(objDir, Path.GetFileNameWithoutExtension(srcFile) + ".o");
                var ccArgs = new List<string>
                {
                    "cc", "-target", "aarch64-linux-android.28", "-std=c11", "-fPIC", "-O2",
                    "-fvisibility=hidden", "-DANDROID", "-D__ANDROID__", "-DNDEBUG",
                    "-DNESRECOMP_NATIVE_INTERVALS=1", "-DNESRECOMP_PPU_HLE=1",
                    "-DNESRECOMP_PPU_NATIVE=1", "-DNESRECOMP_NATIVE_WAIT_LOOPS=1",
                    $"-I\"{Path.Combine(kitDir, "include")}\"",
                    $"-isystem \"{androidSysInc}\"",
                    $"-isystem \"{Path.Combine(androidSysInc, "aarch64-linux-android")}\"",
                    "-c", $"\"{srcFile}\"", "-o", $"\"{objFile}\""
                };
                int ccCode = await RunProcessAsync(zigExe, string.Join(" ", ccArgs), tmpDir, zigEnv);
                if (ccCode != 0 || !File.Exists(objFile))
                    throw new InvalidOperationException($"Android arm64 compile failed for {Path.GetFileName(srcFile)} (exit {ccCode}).");
                compiledObjs.Add(objFile);
                SetProgress(78 + (10.0 * (i + 1) / genFiles.Length));
            }

            // 6b. Link libFestersQuestCore.so (arm64-v8a, 16 KB ELF page-aligned, clean ABI version-script)
            AppendLog("Linking Android arm64-v8a libFestersQuestCore.so (16 KB page-aligned)...");
            string coreSoOut = Path.Combine(tmpDir, "libFestersQuestCore.so");
            var ldArgs = new List<string>
            {
                "ld.lld", "-shared",
                "-z", "max-page-size=16384",
                "-z", "common-page-size=16384",
                "-soname", "libFestersQuestCore.so",
                "--eh-frame-hdr", "--hash-style=gnu", "--build-id=sha1",
                "--strip-debug", "-u", "fq_init_from_file",
                $"--version-script=\"{androidMapFile}\"",
                $"\"{Path.Combine(androidSysLib, "crtbegin_so.o")}\""
            };
            foreach (string o in compiledObjs) ldArgs.Add($"\"{o}\"");
            ldArgs.Add($"\"{androidRuntimeA}\"");
            foreach (string optStatic in new[] { "libc++_static.a", "libc++abi.a", "libunwind.a", "libclang_rt.builtins-aarch64-android.a" })
            {
                string fullStatic = Path.Combine(androidSysLib, optStatic);
                if (File.Exists(fullStatic)) ldArgs.Add($"\"{fullStatic}\"");
            }
            ldArgs.Add($"-L\"{androidSysLib}\"");
            ldArgs.Add("-lm");
            ldArgs.Add("-ldl");
            ldArgs.Add("-llog");
            ldArgs.Add("-lc");
            ldArgs.Add($"\"{Path.Combine(androidSysLib, "crtend_so.o")}\"");
            ldArgs.Add("-o");
            ldArgs.Add($"\"{coreSoOut}\"");

            int ldCode = await RunProcessAsync(zigExe, string.Join(" ", ldArgs), tmpDir, zigEnv);
            if (ldCode != 0 || ct.IsCancellationRequested || !File.Exists(coreSoOut))
                throw new InvalidOperationException($"Android arm64 link failed with exit code {ldCode}.");
            SetProgress(91);

            // 7. Repack Base APK with libFestersQuestCore.so + user's ROM + initial settings, 16KB-aligned, APK v2 signed!
            string finalApkPath = Path.Combine(outDir, "FestersQuest25D-arm64.apk");
            string keystorePath = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData),
                "FestersQuest25D", "android_signing_key.pfx");

            var androidSettings = ReadSettingsFromUI();
            androidSettings.ShowTouchControls = (ChkAndroidTouch.IsChecked == true);
            byte[] iniBytes = new System.Text.UTF8Encoding(false).GetBytes(androidSettings.SerializeIni());

            var injected = new Dictionary<string, byte[]>
            {
                ["lib/arm64-v8a/libFestersQuestCore.so"] = File.ReadAllBytes(coreSoOut),
                ["assets/festers_quest.nes"]             = File.ReadAllBytes(romPath),
                ["assets/fq_settings.ini"]               = iniBytes
            };

            await Task.Run(() => ApkBuilder.BuildAndSignApk(baseApkPath, finalApkPath, injected, keystorePath, AppendLog), ct);
            SetProgress(97);

            // 8. Clean up temporary working files (keeps cached Zig compiler for instant future builds!)
            AppendLog("Cleaning up temporary build files (Zig compiler kept cached)...");
            try { Directory.Delete(tmpDir, true); } catch { }

            double apkMB = new FileInfo(finalApkPath).Length / (1024.0 * 1024.0);
            string apkSizeStr = string.Format(CultureInfo.InvariantCulture, "{0:F1}", apkMB);
            SetProgress(100);
            AppendLog("");
            AppendLog("================================================================");
            AppendLog($"  SUCCESS! Android APK built ({apkSizeStr} MB):");
            AppendLog($"  {finalApkPath}");
            AppendLog("================================================================");
            AppendLog("Next steps:");
            AppendLog("  1. Copy FestersQuest25D-arm64.apk to your Android phone or handheld.");
            AppendLog("  2. Tap the APK on your device to install (allow 'Install unknown apps' if prompted).");
            AppendLog("  3. Both Bluetooth/USB gamepads and toggleable on-screen touch controls work out of the box!");

            var openRes = MessageBox.Show(
                $"Android APK built successfully ({apkSizeStr} MB)!\n\n{finalApkPath}\n\nCopy this file to your Android device and tap it to install.\n\nOpen the output folder now?",
                "Android APK Ready",
                MessageBoxButton.YesNo,
                MessageBoxImage.Information);
            if (openRes == MessageBoxResult.Yes)
            {
                try { Process.Start("explorer.exe", $"/select,\"{finalApkPath}\""); } catch { }
            }
        }

        private async Task RunSourceBuildAsync(string ws, string rom, bool allowUnverified)
        {
            string ue5 = BoxUE5.Text?.Trim() ?? "";
            if (ChkUE.IsChecked == true && (string.IsNullOrEmpty(ue5) || !File.Exists(Path.Combine(ue5, "Engine", "Build", "BatchFiles", "Build.bat"))))
            {
                MessageBox.Show("Please select a valid Unreal Engine 5.9 folder (must contain Engine\\Build\\BatchFiles\\Build.bat).", "UE 5.9 Required", MessageBoxButton.OK, MessageBoxImage.Warning);
                return;
            }

            string git = FindExecutableInPath("git.exe", @"C:\Program Files\Git\cmd\git.exe");
            if (!IsValidRepoDir(ws))
            {
                if (string.IsNullOrEmpty(_defaultRepoUrl))
                    throw new InvalidOperationException("Folder does not contain tools\\build_and_package.ps1 and no repository URL was embedded.");
                if (git == null)
                    throw new InvalidOperationException("Git is required for Build From Source. Install Git for Windows (https://git-scm.com).");

                string parentDir = Directory.GetParent(ws.TrimEnd('\\'))?.FullName ?? AppDomain.CurrentDomain.BaseDirectory;
                Directory.CreateDirectory(parentDir);
                AppendLog($"Cloning {_defaultRepoUrl} into {ws}...");
                int cloneCode = await RunProcessAsync(git, $"clone \"{_defaultRepoUrl}\" \"{ws}\"", parentDir);
                if (cloneCode != 0 || _cts.IsCancellationRequested)
                    throw new InvalidOperationException($"Git clone failed with exit code {cloneCode}.");
                SetProgress(12);
            }
            else if (git != null && Directory.Exists(Path.Combine(ws, ".git")))
            {
                AppendLog("Checking for repository updates (git pull --ff-only)...");
                await RunProcessAsync(git, "pull --ff-only", ws);
                if (_cts.IsCancellationRequested) return;
            }

            string buildScript = Path.Combine(ws, "tools", "build_and_package.ps1");
            var args = new List<string>
            {
                "-NoProfile", "-ExecutionPolicy", "Bypass",
                "-File", $"\"{buildScript}\"",
                "-RomPath", $"\"{rom}\""
            };
            if (!string.IsNullOrEmpty(ue5)) { args.Add("-UE5Root"); args.Add($"\"{ue5}\""); }
            if (ChkDeps.IsChecked != true) args.Add("-SkipDeps");
            if (ChkCore.IsChecked != true) args.Add("-SkipCore");
            if (ChkUE.IsChecked != true) args.Add("-SkipUE");
            if (ChkShortcut.IsChecked == true) args.Add("-CreateDesktopShortcut");
            if (allowUnverified) args.Add("-AllowUnverifiedRom");

            int exitCode = await RunProcessAsync("powershell.exe", string.Join(" ", args), ws);
            if (exitCode == 0 && !_cts.IsCancellationRequested && IsGameInstalled(ws))
            {
                SetProgress(100);
                LoadGameSettingsIntoUI();
                _userForcedSetup = false;
                TxtSettingsSaved.Text = "✓ Source build complete! Ready to play.";
            }
            else if (!_cts.IsCancellationRequested)
            {
                AppendLog(Environment.NewLine + $"Source build exited with code {exitCode}. Review the log above for details.");
            }
        }

        private void CancelActiveOperation()
        {
            try { _cts?.Cancel(); } catch { }
            try
            {
                if (_activeProc != null && !_activeProc.HasExited)
                {
                    _activeProc.Kill();
                    AppendLog("[CANCELLED] Process terminated by user.");
                }
            }
            catch { }
        }

        private void LaunchGame()
        {
            string ws = BoxWorkspace.Text?.Trim() ?? "";
            string exe = GetGameExePathFor(ws);
            if (!string.IsNullOrEmpty(exe) && File.Exists(exe))
            {
                SaveWorkspaceConfig(ws);
                ReadSettingsFromUI().Save(GetSettingsIniPath());
                TxtSettingsSaved.Text = "✓ Settings applied";

                Process.Start(new ProcessStartInfo
                {
                    FileName = exe,
                    WorkingDirectory = Path.GetDirectoryName(exe),
                    UseShellExecute = true
                });
            }
        }
    }
}

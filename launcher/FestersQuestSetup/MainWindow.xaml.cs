using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Security.Cryptography;
using System.Text.RegularExpressions;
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

        private readonly string _appVersion;
        private readonly string _defaultRepoUrl;
        private readonly string _configPath;

        private Process _activeProc;
        private bool _cancelRequested;
        private bool _romValid;
        private bool _loadingSettingsUI;
        private bool _userForcedSetup;

        public MainWindow()
        {
            InitializeComponent();

            _appVersion = App.GetMetadata("AppVersion", "1.0.0");
            _defaultRepoUrl = App.GetMetadata("RepoUrl", "");
            _configPath = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData),
                "FestersQuest25D", "launcher.cfg");

            Title = $"Fester's Quest 2.5D (v{_appVersion})";
            TxtVersion.Text = $"v{_appVersion}";

            // Wire Setup View events
            BtnRefresh.Click += (_, __) => CheckPrerequisites();
            BtnBrowseWorkspace.Click += (_, __) => BrowseWorkspace();
            BtnBrowseUE5.Click += (_, __) => BrowseUE5();
            BtnBrowseRom.Click += (_, __) => BrowseRom();
            BoxWorkspace.TextChanged += (_, __) => OnWorkspaceChanged();
            BoxRom.TextChanged += (_, __) => VerifyRomPath(BoxRom.Text);
            BtnBuild.Click += async (_, __) => await StartBuildAsync();
            BtnCancel.Click += (_, __) => CancelActiveProcess();
            BtnBackToPlay.Click += (_, __) => { _userForcedSetup = false; RefreshViewMode(); };

            // Wire Play & Pre-Launch Settings View events
            BtnPlayMain.Click += (_, __) => LaunchGame();
            BtnOpenSetup.Click += (_, __) => { _userForcedSetup = true; CheckPrerequisites(); RefreshViewMode(); };
            BtnResetSettings.Click += (_, __) => ResetSettingsToDefaults();

            CmbVisualMode.SelectionChanged += (_, __) => OnSettingsControlChanged();
            SldTilt.ValueChanged += (_, __) => OnSettingsControlChanged();
            CmbFilter.SelectionChanged += (_, __) => OnSettingsControlChanged();
            CmbAspect.SelectionChanged += (_, __) => OnSettingsControlChanged();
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

            Closing += (_, __) => CancelActiveProcess();

            InitializeWorkspace();
            CheckPrerequisites();
            LoadGameSettingsIntoUI();
            RefreshViewMode();
        }

        private void InitializeWorkspace()
        {
            string exeDir = AppDomain.CurrentDomain.BaseDirectory.TrimEnd('\\');
            string localSubfolder = Path.Combine(exeDir, DefaultSubfolderName);
            string legacySubfolder = Path.Combine(exeDir, LegacySubfolderName);

            // 1. If launcher is placed directly inside an existing repository or packaged workspace, use it
            if (IsValidRepoDir(exeDir) || IsGameInstalled(exeDir))
            {
                BoxWorkspace.Text = exeDir;
                return;
            }

            // 2. If the portable subfolder right next to the launcher already exists, prefer it!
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

            // 3. Check saved custom folder if user previously installed elsewhere and it still exists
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

            // 4. Default: clean subfolder right next to the launcher executable!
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

        private static bool IsGameInstalled(string ws)
        {
            string exe = GetGameExePathFor(ws);
            return !string.IsNullOrEmpty(exe) && File.Exists(exe);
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
                try
                {
                    string localRom = Path.Combine(ws, "Fester's Quest (USA).nes");
                    if (File.Exists(localRom)) BoxRom.Text = localRom;
                }
                catch { }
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
            bool showPlay = installed && !_userForcedSetup && (_activeProc == null);

            PlayView.Visibility = showPlay ? Visibility.Visible : Visibility.Collapsed;
            SetupView.Visibility = showPlay ? Visibility.Collapsed : Visibility.Visible;
            BtnBackToPlay.Visibility = (installed && _activeProc == null) ? Visibility.Visible : Visibility.Collapsed;

            if (installed)
            {
                TxtStatusPill.Text = "● READY TO PLAY";
                TxtStatusPill.Foreground = new SolidColorBrush(Color.FromRgb(91, 227, 161));
                BadgeStatus.Background = new SolidColorBrush(Color.FromRgb(22, 50, 40));
                BadgeStatus.BorderBrush = new SolidColorBrush(Color.FromRgb(38, 104, 78));
                BtnBuild.Content = "Update & Rebuild Game";
            }
            else
            {
                TxtStatusPill.Text = "● SETUP REQUIRED";
                TxtStatusPill.Foreground = new SolidColorBrush(Color.FromRgb(244, 206, 106));
                BadgeStatus.Background = new SolidColorBrush(Color.FromRgb(49, 39, 20));
                BadgeStatus.BorderBrush = new SolidColorBrush(Color.FromRgb(118, 92, 42));
                BtnBuild.Content = "Install & Build Game";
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
                TglFlicker.IsChecked = s.FixSpriteFlicker;
                TglCulling.IsChecked = s.ExpandedUltrawideCulling;
                CmbTurbo.SelectedIndex = Math.Max(0, Math.Min(4, s.TurboRate));
                TglTurboToggle.IsChecked = s.TurboToggleB;
                TglGyro.IsChecked = s.EnableSteamControllerGyro;
                TglHaptics.IsChecked = s.EnableHDHaptics;
                UpdateTiltReadout();
            }
            finally
            {
                _loadingSettingsUI = false;
            }
        }

        private GameSettings ReadSettingsFromUI()
        {
            return new GameSettings
            {
                VisualMode = CmbVisualMode.SelectedIndex == 1 ? 1 : 0,
                CameraTiltDegrees = Math.Round(SldTilt.Value * 2.0) / 2.0,
                FilterPreset = Math.Max(0, CmbFilter.SelectedIndex),
                AspectMode = Math.Max(0, CmbAspect.SelectedIndex),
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
            if (is2D)
            {
                TxtTiltReadout.Text = "Disabled (Faithful 2D)";
            }
            else if (tilt <= 0.05)
            {
                TxtTiltReadout.Text = "0.0° (Faithful 2D)";
            }
            else
            {
                TxtTiltReadout.Text = string.Format(CultureInfo.InvariantCulture, "{0:0.0}°", tilt);
            }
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
                TglFlicker.IsChecked = def.FixSpriteFlicker;
                TglCulling.IsChecked = def.ExpandedUltrawideCulling;
                CmbTurbo.SelectedIndex = def.TurboRate;
                TglTurboToggle.IsChecked = def.TurboToggleB;
                TglGyro.IsChecked = def.EnableSteamControllerGyro;
                TglHaptics.IsChecked = def.EnableHDHaptics;
                UpdateTiltReadout();
            }
            finally
            {
                _loadingSettingsUI = false;
            }
            OnSettingsControlChanged();
            TxtSettingsSaved.Text = "✓ Restored default settings";
        }

        // ---------------- Toolchain & ROM Checks ----------------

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
                    UseShellExecute = false,
                    RedirectStandardOutput = true,
                    CreateNoWindow = true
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
                        if (File.Exists(Path.Combine(raw, "Engine", "Build", "BatchFiles", "Build.bat")))
                            return raw;
                    }
                }
                catch { }
            }

            string[] candidates =
            {
                @"C:\Program Files\Epic Games\UE_5.9",
                @"D:\Program Files\Epic Games\UE_5.9",
                @"D:\Epic Games\UE_5.9",
                @"E:\Program Files\Epic Games\UE_5.9",
                @"E:\Games\Epic\UE_5.9",
                @"E:\Epic Games\UE_5.9",
                @"F:\Epic Games\UE_5.9"
            };
            foreach (string c in candidates)
            {
                try
                {
                    if (File.Exists(Path.Combine(c, "Engine", "Build", "BatchFiles", "Build.bat")))
                        return c;
                }
                catch { }
            }
            return null;
        }

        private void CheckPrerequisites()
        {
            var okBrush = new SolidColorBrush(Color.FromRgb(91, 227, 161));
            var errBrush = new SolidColorBrush(Color.FromRgb(242, 125, 125));

            bool hasGit = FindExecutableInPath("git.exe", @"C:\Program Files\Git\cmd\git.exe") != null;
            TxtGit.Text = hasGit ? "✓ Git" : "✕ Git";
            TxtGit.Foreground = hasGit ? okBrush : errBrush;

            bool hasCMake = FindExecutableInPath("cmake.exe", @"C:\Program Files\CMake\bin\cmake.exe") != null;
            TxtCMake.Text = hasCMake ? "✓ CMake" : "✕ CMake";
            TxtCMake.Foreground = hasCMake ? okBrush : errBrush;

            bool hasVS = FindVS2022() != null;
            TxtVS.Text = hasVS ? "✓ VS 2022 C++" : "✕ VS 2022 C++";
            TxtVS.Foreground = hasVS ? okBrush : errBrush;

            string pf86 = Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86);
            bool hasNet =
                File.Exists(Path.Combine(pf86, @"Reference Assemblies\Microsoft\Framework\.NETFramework\v4.8.1\mscorlib.dll")) ||
                File.Exists(Path.Combine(pf86, @"Reference Assemblies\Microsoft\Framework\.NETFramework\v4.8\mscorlib.dll"));
            TxtNet.Text = hasNet ? "✓ .NET 4.8+ SDK" : "✕ .NET 4.8+ SDK";
            TxtNet.Foreground = hasNet ? okBrush : errBrush;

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
                {
                    hash = BitConverter.ToString(sha.ComputeHash(stream)).Replace("-", "").ToUpperInvariant();
                }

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

        // ---------------- Install & Build Pipeline ----------------

        private void AppendLog(string line)
        {
            Dispatcher.BeginInvoke(new Action(() =>
            {
                TxtLog.AppendText(line + Environment.NewLine);
                TxtLog.ScrollToEnd();
                if (line.Contains("1/6:")) ProgBar.Value = 12;
                else if (line.Contains("2/6:")) ProgBar.Value = 24;
                else if (line.Contains("3/6:")) ProgBar.Value = 40;
                else if (line.Contains("4/6:")) ProgBar.Value = 58;
                else if (line.Contains("5/6:")) ProgBar.Value = 75;
                else if (line.Contains("6/6:")) ProgBar.Value = 92;
                else if (line.Contains("BUILD COMPLETE")) ProgBar.Value = 100;
            }));
        }

        private Task<int> RunProcessAsync(string fileName, string arguments, string workingDir)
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

        private async Task StartBuildAsync()
        {
            string ws = BoxWorkspace.Text?.Trim() ?? "";
            string rom = BoxRom.Text?.Trim() ?? "";
            string ue5 = BoxUE5.Text?.Trim() ?? "";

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
            if (ChkUE.IsChecked == true && (string.IsNullOrEmpty(ue5) || !File.Exists(Path.Combine(ue5, "Engine", "Build", "BatchFiles", "Build.bat"))))
            {
                MessageBox.Show("Please select a valid Unreal Engine 5.9 folder (must contain Engine\\Build\\BatchFiles\\Build.bat).", "UE 5.9 Required", MessageBoxButton.OK, MessageBoxImage.Warning);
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
            _cancelRequested = false;
            TxtLog.Clear();
            ProgBar.Value = 4;
            BtnBuild.IsEnabled = false;
            BtnCancel.IsEnabled = true;
            BtnBackToPlay.Visibility = Visibility.Collapsed;

            try
            {
                string git = FindExecutableInPath("git.exe", @"C:\Program Files\Git\cmd\git.exe");
                if (!IsValidRepoDir(ws))
                {
                    if (string.IsNullOrEmpty(_defaultRepoUrl))
                    {
                        AppendLog("[ERR] Folder does not contain tools\\build_and_package.ps1 and no repository URL was embedded.");
                        return;
                    }
                    if (git == null)
                    {
                        AppendLog("[ERR] Git is required to clone the repository. Install Git for Windows (https://git-scm.com).");
                        return;
                    }

                    string parentDir = Directory.GetParent(ws.TrimEnd('\\'))?.FullName ?? AppDomain.CurrentDomain.BaseDirectory;
                    Directory.CreateDirectory(parentDir);
                    AppendLog($"Cloning {_defaultRepoUrl} into {ws}...");
                    int cloneCode = await RunProcessAsync(git, $"clone \"{_defaultRepoUrl}\" \"{ws}\"", parentDir);
                    if (cloneCode != 0 || _cancelRequested)
                    {
                        AppendLog($"Git clone stopped with exit code {cloneCode}.");
                        return;
                    }
                    ProgBar.Value = 8;
                }
                else if (git != null && Directory.Exists(Path.Combine(ws, ".git")))
                {
                    AppendLog("Checking for repository updates (git pull --ff-only)...");
                    int pullCode = await RunProcessAsync(git, "pull --ff-only", ws);
                    if (_cancelRequested) return;
                    if (pullCode != 0)
                    {
                        AppendLog("Note: skipped auto-update (offline or local changes); continuing with local workspace.");
                    }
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
                if (exitCode == 0 && !_cancelRequested && IsGameInstalled(ws))
                {
                    ProgBar.Value = 100;
                    LoadGameSettingsIntoUI();
                    _userForcedSetup = false;
                    TxtSettingsSaved.Text = "✓ Installation complete! Ready to play.";
                }
                else if (!_cancelRequested)
                {
                    AppendLog(Environment.NewLine + $"Setup exited with code {exitCode}. Review the log above for details.");
                }
            }
            catch (Exception ex)
            {
                AppendLog("[ERR] " + ex.Message);
            }
            finally
            {
                _activeProc = null;
                BtnBuild.IsEnabled = true;
                BtnCancel.IsEnabled = false;
                RefreshViewMode();
            }
        }

        private void CancelActiveProcess()
        {
            _cancelRequested = true;
            try
            {
                if (_activeProc != null && !_activeProc.HasExited)
                {
                    _activeProc.Kill();
                    AppendLog("[CANCELLED] Build process terminated by user.");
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
                // Persist latest launcher settings right before launching UE5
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

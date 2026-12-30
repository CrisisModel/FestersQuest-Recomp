using System;
using System.Collections.Generic;
using System.Diagnostics;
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

        private readonly string _appVersion;
        private readonly string _defaultRepoUrl;
        private readonly string _configPath;

        private Process _activeProc;
        private bool _cancelRequested;
        private bool _romValid;

        public MainWindow()
        {
            InitializeComponent();

            _appVersion = App.GetMetadata("AppVersion", "1.0.0");
            _defaultRepoUrl = App.GetMetadata("RepoUrl", "");
            _configPath = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData),
                "FestersQuestHD2D", "launcher.cfg");

            Title = $"Fester's Quest HD-2D — Launcher & Setup (v{_appVersion})";
            TxtVersion.Text = $"v{_appVersion}";

            BtnRefresh.Click += (_, __) => CheckPrerequisites();
            BtnBrowseWorkspace.Click += (_, __) => BrowseWorkspace();
            BtnBrowseUE5.Click += (_, __) => BrowseUE5();
            BtnBrowseRom.Click += (_, __) => BrowseRom();
            BoxWorkspace.TextChanged += (_, __) => UpdateWorkspaceStatus();
            BoxRom.TextChanged += (_, __) => VerifyRomPath(BoxRom.Text);
            BtnBuild.Click += async (_, __) => await StartBuildAsync();
            BtnCancel.Click += (_, __) => CancelActiveProcess();
            BtnLaunch.Click += (_, __) => LaunchGame();
            Closing += (_, __) => CancelActiveProcess();

            InitializeWorkspace();
            CheckPrerequisites();
        }

        private void InitializeWorkspace()
        {
            // 1. Check if exe is running inside or right next to a cloned repository
            string exeDir = AppDomain.CurrentDomain.BaseDirectory.TrimEnd('\\');
            foreach (string candidate in new[] { exeDir, Directory.GetParent(exeDir)?.FullName ?? "" })
            {
                if (IsValidRepoDir(candidate))
                {
                    BoxWorkspace.Text = candidate;
                    return;
                }
            }

            // 2. Check saved launcher workspace config
            try
            {
                if (File.Exists(_configPath))
                {
                    string saved = File.ReadAllText(_configPath).Trim();
                    if (!string.IsNullOrEmpty(saved))
                    {
                        BoxWorkspace.Text = saved;
                        return;
                    }
                }
            }
            catch { }

            // 3. Default standalone install folder
            BoxWorkspace.Text = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                "FestersQuestHD2D");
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

        private string GetGameExePath()
        {
            string ws = BoxWorkspace.Text?.Trim() ?? "";
            if (string.IsNullOrEmpty(ws)) return "";
            try { return Path.Combine(ws, "Packaged", "Windows", "FestersQuestUE.exe"); }
            catch { return ""; }
        }

        private void UpdateWorkspaceStatus()
        {
            string ws = BoxWorkspace.Text?.Trim() ?? "";
            string exe = GetGameExePath();
            bool hasRepo = IsValidRepoDir(ws);
            bool hasGame = !string.IsNullOrEmpty(exe) && File.Exists(exe);

            if (hasRepo && hasGame)
            {
                TxtWorkspaceStatus.Text = "Repository & packaged game detected — ready to Launch or Rebuild.";
                TxtWorkspaceStatus.Foreground = Brushes.LightGreen;
            }
            else if (hasRepo)
            {
                TxtWorkspaceStatus.Text = "Repository detected — ready to build and package.";
                TxtWorkspaceStatus.Foreground = Brushes.LightSkyBlue;
            }
            else if (!string.IsNullOrEmpty(_defaultRepoUrl))
            {
                TxtWorkspaceStatus.Text = $"Standalone mode: Setup will clone {_defaultRepoUrl} into this folder.";
                TxtWorkspaceStatus.Foreground = Brushes.Khaki;
            }
            else
            {
                TxtWorkspaceStatus.Text = "Select your cloned Fester's Quest repository folder (contains tools\\build_and_package.ps1).";
                TxtWorkspaceStatus.Foreground = Brushes.Khaki;
            }

            if (string.IsNullOrWhiteSpace(BoxRom.Text) && !string.IsNullOrEmpty(ws))
            {
                try
                {
                    string localRom = Path.Combine(ws, "Fester's Quest (USA).nes");
                    if (File.Exists(localRom))
                    {
                        BoxRom.Text = localRom;
                    }
                }
                catch { }
            }

            UpdateLaunchButton();
        }

        private void UpdateLaunchButton()
        {
            string exe = GetGameExePath();
            BtnLaunch.IsEnabled = (_activeProc == null) && !string.IsNullOrEmpty(exe) && File.Exists(exe);
        }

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
                    string first = output.Split(new[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries).Length > 0
                        ? output.Split(new[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries)[0]
                        : null;
                    return string.IsNullOrWhiteSpace(first) ? null : first;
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
                    // Lightweight match for UE_5.9 InstallLocation without external JSON packages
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
            string git = FindExecutableInPath("git.exe", @"C:\Program Files\Git\cmd\git.exe");
            TxtGit.Text = git != null ? "[OK] Git found" : "[MISSING] Git (git-scm.com)";
            TxtGit.Foreground = git != null ? Brushes.LightGreen : Brushes.Salmon;

            string cmake = FindExecutableInPath("cmake.exe", @"C:\Program Files\CMake\bin\cmake.exe");
            TxtCMake.Text = cmake != null ? "[OK] CMake found" : "[MISSING] CMake 3.20+ (cmake.org)";
            TxtCMake.Foreground = cmake != null ? Brushes.LightGreen : Brushes.Salmon;

            string vs = FindVS2022();
            TxtVS.Text = vs != null ? "[OK] Visual Studio 2022 C++" : "[MISSING] Visual Studio 2022 C++ Workload";
            TxtVS.Foreground = vs != null ? Brushes.LightGreen : Brushes.Salmon;

            string pf86 = Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86);
            bool hasNet =
                File.Exists(Path.Combine(pf86, @"Reference Assemblies\Microsoft\Framework\.NETFramework\v4.8.1\mscorlib.dll")) ||
                File.Exists(Path.Combine(pf86, @"Reference Assemblies\Microsoft\Framework\.NETFramework\v4.8\mscorlib.dll"));
            TxtNet.Text = hasNet ? "[OK] .NET Framework 4.8+ SDK" : "[MISSING] .NET Framework 4.8.1 SDK";
            TxtNet.Foreground = hasNet ? Brushes.LightGreen : Brushes.Salmon;

            if (string.IsNullOrWhiteSpace(BoxUE5.Text))
            {
                string ue = AutoDetectUE59();
                if (!string.IsNullOrEmpty(ue)) BoxUE5.Text = ue;
            }

            UpdateWorkspaceStatus();
        }

        private void VerifyRomPath(string path)
        {
            _romValid = false;
            if (string.IsNullOrWhiteSpace(path) || !File.Exists(path))
            {
                TxtRomStatus.Text = "Select your legally dumped Fester's Quest (USA).nes (262,160 bytes)";
                TxtRomStatus.Foreground = Brushes.LightSteelBlue;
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
                    TxtRomStatus.Text = "VERIFIED: Fester's Quest (USA).nes (MMC1/SLROM, 262,160 bytes, SHA-256 OK)";
                    TxtRomStatus.Foreground = Brushes.LightGreen;
                    _romValid = true;
                }
                else
                {
                    TxtRomStatus.Text = $"WARNING: Checksum mismatch ({info.Length:N0} bytes, SHA-256 {hash.Substring(0, 12)}...). Expected USA iNES dump.";
                    TxtRomStatus.Foreground = Brushes.Khaki;
                }
            }
            catch (Exception ex)
            {
                TxtRomStatus.Text = $"Error reading ROM: {ex.Message}";
                TxtRomStatus.Foreground = Brushes.Salmon;
            }
        }

        private void BrowseWorkspace()
        {
            using (var dlg = new System.Windows.Forms.FolderBrowserDialog())
            {
                dlg.Description = "Select the Fester's Quest repository or install folder";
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
                MessageBox.Show("Please specify a project/install folder.", "Folder Required", MessageBoxButton.OK, MessageBoxImage.Warning);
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
            BtnLaunch.IsEnabled = false;

            try
            {
                // Standalone download support: clone repository automatically if workspace isn't cloned yet,
                // or fast-forward pull updates if already cloned.
                string git = FindExecutableInPath("git.exe", @"C:\Program Files\Git\cmd\git.exe");
                if (!IsValidRepoDir(ws))
                {
                    if (string.IsNullOrEmpty(_defaultRepoUrl))
                    {
                        AppendLog("[ERR] Workspace does not contain tools\\build_and_package.ps1 and no default repository URL was embedded.");
                        return;
                    }
                    if (git == null)
                    {
                        AppendLog("[ERR] Git is required to clone the repository. Install Git for Windows (https://git-scm.com).");
                        return;
                    }

                    string parentDir = Directory.GetParent(ws.TrimEnd('\\'))?.FullName ?? Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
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
                if (exitCode == 0 && !_cancelRequested)
                {
                    ProgBar.Value = 100;
                    AppendLog(Environment.NewLine + "Setup finished successfully! Click 'Launch Fester's Quest' to play.");
                }
                else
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
                UpdateWorkspaceStatus();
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
            string exe = GetGameExePath();
            if (!string.IsNullOrEmpty(exe) && File.Exists(exe))
            {
                SaveWorkspaceConfig(BoxWorkspace.Text.Trim());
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

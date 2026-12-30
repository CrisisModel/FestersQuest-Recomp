using System;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Windows;

namespace FestersQuestSetup
{
    public partial class App : Application
    {
        public static string GetMetadata(string key, string fallback = "")
        {
            var attrs = Assembly.GetExecutingAssembly()
                .GetCustomAttributes<AssemblyMetadataAttribute>();
            var match = attrs.FirstOrDefault(a => string.Equals(a.Key, key, StringComparison.OrdinalIgnoreCase));
            return match?.Value ?? fallback;
        }

        protected override void OnStartup(StartupEventArgs e)
        {
            base.OnStartup(e);

            if (e.Args.Any(a => a == "--version" || a == "--self-test"))
            {
                string ver = GetMetadata("AppVersion", "1.0.0");
                string repo = GetMetadata("RepoUrl", "");
                string logPath = Path.Combine(Path.GetTempPath(), "fq_setup_selftest.txt");
                try
                {
                    // Verify MainWindow XAML instantiates cleanly and APK v2 repacker/signer passes self-test
                    var win = new MainWindow();
                    win.Close();
                    string apkCheck = ApkBuilder.RunSelfTest();
                    File.WriteAllText(logPath, $"FestersQuestSetup v{ver} | RepoUrl={repo} | {apkCheck} | OK");
                    Console.WriteLine($"FestersQuestSetup v{ver}");
                    Shutdown(0);
                }
                catch (Exception ex)
                {
                    try { File.WriteAllText(logPath, $"SELFTEST_FAILED: {ex}"); } catch { }
                    Console.Error.WriteLine(ex.ToString());
                    Environment.Exit(1);
                }
                return;
            }

            var mainWindow = new MainWindow();
            MainWindow = mainWindow;
            mainWindow.Show();
        }
    }
}

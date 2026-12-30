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
                // Verify MainWindow XAML instantiates cleanly without displaying a window
                var win = new MainWindow();
                win.Close();
                try
                {
                    File.WriteAllText(
                        Path.Combine(Path.GetTempPath(), "fq_setup_selftest.txt"),
                        $"FestersQuestSetup v{ver} | RepoUrl={repo} | OK");
                }
                catch { }
                Console.WriteLine($"FestersQuestSetup v{ver}");
                Shutdown(0);
                return;
            }

            var mainWindow = new MainWindow();
            MainWindow = mainWindow;
            mainWindow.Show();
        }
    }
}

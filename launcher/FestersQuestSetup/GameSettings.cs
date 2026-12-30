using System;
using System.Globalization;
using System.IO;
using System.Text;

namespace FestersQuestSetup
{
    public sealed class GameSettings
    {
        public int VisualMode { get; set; } = 0;                 // 0 = 2.5D Mode, 1 = Faithful 2D (No 3D)
        public double CameraTiltDegrees { get; set; } = 13.5;    // 0.0 .. 35.0
        public int FilterPreset { get; set; } = 0;               // 0..5
        public int AspectMode { get; set; } = 0;                 // 0..4
        public double HudScale { get; set; } = 1.0;              // 0.50 .. 3.00
        public bool FixSpriteFlicker { get; set; } = true;
        public bool ExpandedUltrawideCulling { get; set; } = false;
        public int TurboRate { get; set; } = 4;                  // 0=Off, 1=10Hz, 2=15Hz, 3=20Hz, 4=30Hz
        public bool TurboToggleB { get; set; } = false;
        public bool SuppressTurboInMenu { get; set; } = true;
        public bool EnableSteamControllerGyro { get; set; } = false;
        public bool EnableHDHaptics { get; set; } = true;
        public bool ShowTouchControls { get; set; } = false;

        public static GameSettings Load(string iniPath)
        {
            var s = new GameSettings();
            if (string.IsNullOrWhiteSpace(iniPath) || !File.Exists(iniPath))
            {
                return s;
            }

            try
            {
                foreach (string raw in File.ReadAllLines(iniPath))
                {
                    string line = raw.Trim();
                    if (string.IsNullOrEmpty(line) || line.StartsWith("#") || line.StartsWith(";") || line.StartsWith("["))
                        continue;

                    int eq = line.IndexOf('=');
                    if (eq <= 0) continue;

                    string key = line.Substring(0, eq).Trim();
                    string val = line.Substring(eq + 1).Trim();

                    switch (key.ToLowerInvariant())
                    {
                        case "visualmode":
                            if (int.TryParse(val, out int vm)) s.VisualMode = vm == 1 ? 1 : 0;
                            break;
                        case "cameratiltdegrees":
                            if (double.TryParse(val, NumberStyles.Float, CultureInfo.InvariantCulture, out double tilt))
                                s.CameraTiltDegrees = Math.Max(0.0, Math.Min(35.0, tilt));
                            break;
                        case "filterpreset":
                            if (int.TryParse(val, out int fp)) s.FilterPreset = Math.Max(0, Math.Min(5, fp));
                            break;
                        case "aspectmode":
                            if (int.TryParse(val, out int am)) s.AspectMode = Math.Max(0, Math.Min(4, am));
                            break;
                        case "hudscale":
                            if (double.TryParse(val, NumberStyles.Float, CultureInfo.InvariantCulture, out double hs))
                                s.HudScale = Math.Max(0.5, Math.Min(3.0, hs));
                            break;
                        case "fixspriteflicker":
                            if (int.TryParse(val, out int sf)) s.FixSpriteFlicker = sf != 0;
                            break;
                        case "expandedultrawideculling":
                            if (int.TryParse(val, out int ec)) s.ExpandedUltrawideCulling = ec != 0;
                            break;
                        case "turborate":
                            if (int.TryParse(val, out int tr)) s.TurboRate = Math.Max(0, Math.Min(4, tr));
                            break;
                        case "turbotoggleb":
                            if (int.TryParse(val, out int tb)) s.TurboToggleB = tb != 0;
                            break;
                        case "suppressturboinmenu":
                            if (int.TryParse(val, out int sm)) s.SuppressTurboInMenu = sm != 0;
                            break;
                        case "enablesteamcontrollergyro":
                            if (int.TryParse(val, out int gy)) s.EnableSteamControllerGyro = gy != 0;
                            break;
                        case "enablehdhaptics":
                            if (int.TryParse(val, out int hp)) s.EnableHDHaptics = hp != 0;
                            break;
                        case "showtouchcontrols":
                            if (int.TryParse(val, out int tc)) s.ShowTouchControls = tc != 0;
                            break;
                    }
                }
            }
            catch { }

            return s;
        }

        public string SerializeIni()
        {
            var sb = new StringBuilder();
            sb.AppendLine("[FestersQuest]");
            sb.AppendLine($"VisualMode={VisualMode}");
            sb.AppendLine(string.Format(CultureInfo.InvariantCulture, "CameraTiltDegrees={0:0.0}", CameraTiltDegrees));
            sb.AppendLine($"FilterPreset={FilterPreset}");
            sb.AppendLine($"AspectMode={AspectMode}");
            sb.AppendLine(string.Format(CultureInfo.InvariantCulture, "HudScale={0:0.00}", HudScale));
            sb.AppendLine($"FixSpriteFlicker={(FixSpriteFlicker ? 1 : 0)}");
            sb.AppendLine($"ExpandedUltrawideCulling={(ExpandedUltrawideCulling ? 1 : 0)}");
            sb.AppendLine($"TurboRate={TurboRate}");
            sb.AppendLine($"TurboToggleB={(TurboToggleB ? 1 : 0)}");
            sb.AppendLine($"SuppressTurboInMenu={(SuppressTurboInMenu ? 1 : 0)}");
            sb.AppendLine($"EnableSteamControllerGyro={(EnableSteamControllerGyro ? 1 : 0)}");
            sb.AppendLine($"EnableHDHaptics={(EnableHDHaptics ? 1 : 0)}");
            sb.AppendLine($"ShowTouchControls={(ShowTouchControls ? 1 : 0)}");
            return sb.ToString();
        }

        public void Save(string iniPath)
        {
            if (string.IsNullOrWhiteSpace(iniPath)) return;
            try
            {
                string dir = Path.GetDirectoryName(iniPath);
                if (!string.IsNullOrEmpty(dir)) Directory.CreateDirectory(dir);
                File.WriteAllText(iniPath, SerializeIni(), new UTF8Encoding(false));
            }
            catch { }
        }
    }
}

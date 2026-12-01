using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Text;
using RadianceHDR.UI.Interop;

namespace RadianceHDR.UI.Models
{
    public static class IniStore
    {
        public static List<MonitorPreset> LoadBuiltInPresets(string presetsDir)
        {
            var list = new List<MonitorPreset>();
            if (Directory.Exists(presetsDir))
            {
                foreach (string file in Directory.GetFiles(presetsDir, "*.ini"))
                {
                    var doc = ParseIni(file);
                    string id = GetStr(doc, "Metadata", "Id", Path.GetFileNameWithoutExtension(file));
                    if (string.IsNullOrWhiteSpace(id))
                        continue;

                    list.Add(new MonitorPreset
                    {
                        Id = id,
                        Name = GetStr(doc, "Metadata", "Name", id),
                        Subtitle = GetStr(doc, "Metadata", "Subtitle", ""),
                        PanelType = GetStr(doc, "Metadata", "PanelType", ""),
                        DimmingInfo = GetStr(doc, "Metadata", "DimmingInfo", ""),
                        CalibrationNotes = GetStr(doc, "Metadata", "CalibrationNotes", ""),
                        IsBuiltIn = true,
                        Params = ReadParams(doc, "Parameters", PresetDefaults.CreateDefaultParams())
                    });
                }
            }

            // Ensure ASUS VG27AQ3A appears first and Acer XV275U F3 second if both exist
            list.Sort((a, b) =>
            {
                int Rank(string id) => id switch
                {
                    "ASUS_TUF_VG27AQ3A" => 0,
                    "Acer_Nitro_XV275U_F3" => 1,
                    "Acer_Nitro_XV275U_F3_Night" => 2,
                    _ => 3
                };
                int cmp = Rank(a.Id).CompareTo(Rank(b.Id));
                return cmp != 0 ? cmp : string.Compare(a.Name, b.Name, StringComparison.OrdinalIgnoreCase);
            });

            return list;
        }

        public static AppConfig LoadConfig(string iniPath)
        {
            var cfg = new AppConfig();
            if (!File.Exists(iniPath))
                return cfg;

            var doc = ParseIni(iniPath);
            cfg.Theme = GetStr(doc, "General", "Theme", "Night");
            cfg.PinAboveOverlay = GetStr(doc, "General", "PinAboveOverlay", "1") != "0";
            cfg.ActivePresetId = GetStr(doc, "General", "ActivePresetId", "");

            foreach (var kv in doc)
            {
                if (kv.Key.StartsWith("Preset:", StringComparison.OrdinalIgnoreCase))
                {
                    string id = kv.Key.Substring("Preset:".Length).Trim();
                    if (string.IsNullOrEmpty(id))
                        continue;

                    cfg.CustomPresets.Add(new MonitorPreset
                    {
                        Id = id,
                        Name = GetStr(doc, kv.Key, "Name", id),
                        Subtitle = GetStr(doc, kv.Key, "Subtitle", "Custom user preset"),
                        CalibrationNotes = GetStr(doc, kv.Key, "CalibrationNotes", "User-saved calibration preset."),
                        IsBuiltIn = false,
                        Params = ReadParams(doc, kv.Key, PresetDefaults.CreateDefaultParams())
                    });
                }
                else if (kv.Key.StartsWith("Game:", StringComparison.OrdinalIgnoreCase))
                {
                    string title = kv.Key.Substring("Game:".Length).Trim();
                    if (!string.IsNullOrEmpty(title))
                        cfg.GameProfiles[title] = ReadParams(doc, kv.Key, PresetDefaults.CreateDefaultParams());
                }
            }

            return cfg;
        }

        public static void SaveConfig(string iniPath, AppConfig cfg)
        {
            var sb = new StringBuilder();
            sb.AppendLine("[General]");
            sb.AppendLine($"Theme={cfg.Theme}");
            sb.AppendLine($"PinAboveOverlay={(cfg.PinAboveOverlay ? "1" : "0")}");
            sb.AppendLine($"ActivePresetId={cfg.ActivePresetId}");
            sb.AppendLine();

            foreach (var p in cfg.CustomPresets)
            {
                sb.AppendLine($"[Preset:{p.Id}]");
                sb.AppendLine($"Name={p.Name}");
                sb.AppendLine($"Subtitle={p.Subtitle}");
                sb.AppendLine($"CalibrationNotes={p.CalibrationNotes}");
                AppendParams(sb, p.Params);
                sb.AppendLine();
            }

            foreach (var kv in cfg.GameProfiles)
            {
                sb.AppendLine($"[Game:{kv.Key}]");
                AppendParams(sb, kv.Value);
                sb.AppendLine();
            }

            File.WriteAllText(iniPath, sb.ToString(), new UTF8Encoding(false));
        }

        private static Dictionary<string, Dictionary<string, string>> ParseIni(string path)
        {
            var doc = new Dictionary<string, Dictionary<string, string>>(StringComparer.OrdinalIgnoreCase);
            string current = "General";
            doc[current] = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);

            foreach (string rawLine in File.ReadAllLines(path, Encoding.UTF8))
            {
                string line = rawLine.Trim();
                if (string.IsNullOrEmpty(line) || line.StartsWith(";") || line.StartsWith("#"))
                    continue;

                if (line.StartsWith("[") && line.EndsWith("]") && line.Length >= 2)
                {
                    current = line.Substring(1, line.Length - 2).Trim();
                    if (!doc.ContainsKey(current))
                        doc[current] = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
                    continue;
                }

                int eq = line.IndexOf('=');
                if (eq <= 0)
                    continue;

                string key = line.Substring(0, eq).Trim();
                string val = line.Substring(eq + 1).Trim();
                doc[current][key] = val;
            }

            return doc;
        }

        private static string GetStr(Dictionary<string, Dictionary<string, string>> doc, string sec, string key, string fallback)
        {
            if (doc.TryGetValue(sec, out var kv) && kv.TryGetValue(key, out string? val))
                return val;
            return fallback;
        }

        private static float GetFloat(Dictionary<string, Dictionary<string, string>> doc, string sec, string key, float fallback)
        {
            string s = GetStr(doc, sec, key, "");
            if (float.TryParse(s, NumberStyles.Float, CultureInfo.InvariantCulture, out float v))
                return v;
            return fallback;
        }

        private static RhdrParams ReadParams(Dictionary<string, Dictionary<string, string>> doc, string sec, RhdrParams defaults)
        {
            return new RhdrParams
            {
                PeakBrightness = GetFloat(doc, sec, "PeakBrightness", defaults.PeakBrightness),
                PaperWhite = GetFloat(doc, sec, "PaperWhite", defaults.PaperWhite),
                HighlightRolloff = GetFloat(doc, sec, "HighlightRolloff", defaults.HighlightRolloff),
                Contrast = GetFloat(doc, sec, "Contrast", defaults.Contrast),
                Saturation = GetFloat(doc, sec, "Saturation", defaults.Saturation),
                GamutExpansion = GetFloat(doc, sec, "GamutExpansion", defaults.GamutExpansion),
                BlackFloor = GetFloat(doc, sec, "BlackFloor", defaults.BlackFloor),
                HuePreservation = GetFloat(doc, sec, "HuePreservation", defaults.HuePreservation),
                SdrDecodeGamma = GetFloat(doc, sec, "SdrDecodeGamma", defaults.SdrDecodeGamma),
                Deband = GetFloat(doc, sec, "Deband", defaults.Deband),
                SplitScreen = 0f,
                SplitPosition = 0.50f,
                CalibMode = 0
            };
        }

        private static void AppendParams(StringBuilder sb, RhdrParams p)
        {
            sb.AppendLine($"PeakBrightness={p.PeakBrightness.ToString("0.0", CultureInfo.InvariantCulture)}");
            sb.AppendLine($"PaperWhite={p.PaperWhite.ToString("0.0", CultureInfo.InvariantCulture)}");
            sb.AppendLine($"HighlightRolloff={p.HighlightRolloff.ToString("0.00", CultureInfo.InvariantCulture)}");
            sb.AppendLine($"Contrast={p.Contrast.ToString("0.00", CultureInfo.InvariantCulture)}");
            sb.AppendLine($"Saturation={p.Saturation.ToString("0.00", CultureInfo.InvariantCulture)}");
            sb.AppendLine($"GamutExpansion={p.GamutExpansion.ToString("0.00", CultureInfo.InvariantCulture)}");
            sb.AppendLine($"BlackFloor={p.BlackFloor.ToString("0.000", CultureInfo.InvariantCulture)}");
            sb.AppendLine($"HuePreservation={p.HuePreservation.ToString("0.00", CultureInfo.InvariantCulture)}");
            sb.AppendLine($"SdrDecodeGamma={p.SdrDecodeGamma.ToString("0.00", CultureInfo.InvariantCulture)}");
            sb.AppendLine($"Deband={p.Deband.ToString("0.00", CultureInfo.InvariantCulture)}");
        }
    }
}

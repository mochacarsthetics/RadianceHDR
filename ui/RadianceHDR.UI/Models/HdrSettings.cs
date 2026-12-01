using System;
using System.Collections.Generic;
using RadianceHDR.UI.Interop;

namespace RadianceHDR.UI.Models
{
    public class MonitorPreset
    {
        public string Id { get; set; } = "";
        public string Name { get; set; } = "";
        public string Subtitle { get; set; } = "";
        public string PanelType { get; set; } = "";
        public string DimmingInfo { get; set; } = "";
        public string CalibrationNotes { get; set; } = "";
        public bool IsBuiltIn { get; set; }
        public bool IsAutoEdid { get; set; }
        public RhdrParams Params { get; set; }
    }

    public class AppConfig
    {
        public string Theme { get; set; } = "Night";
        public bool PinAboveOverlay { get; set; } = true;
        public string ActivePresetId { get; set; } = "";
        public List<MonitorPreset> CustomPresets { get; set; } = new List<MonitorPreset>();
        public Dictionary<string, RhdrParams> GameProfiles { get; set; } = new Dictionary<string, RhdrParams>(StringComparer.OrdinalIgnoreCase);
    }

    public static class PresetDefaults
    {
        public static RhdrParams CreateDefaultParams() => new RhdrParams
        {
            PeakBrightness = 400f,
            PaperWhite = 160f,
            HighlightRolloff = 0.60f,
            Contrast = 1.05f,
            Saturation = 1.03f,
            GamutExpansion = 0.35f,
            BlackFloor = 0.006f,
            HuePreservation = 0.85f,
            SdrDecodeGamma = 2.20f,
            Deband = 0.50f,
            SplitScreen = 0f,
            SplitPosition = 0.50f,
            CalibMode = 0
        };

        public static RhdrParams BuildAutoEdidParams(RhdrDisplayInfo display)
        {
            float edidMax = display.MaxLuminance > 150f ? display.MaxLuminance : 350f;
            float sdrWhite = display.SdrWhiteLevelNits >= 80f ? display.SdrWhiteLevelNits : 140f;
            float paper = Math.Clamp(Math.Max(sdrWhite, edidMax * 0.25f), 120f, Math.Min(260f, edidMax * 0.60f));

            return new RhdrParams
            {
                PeakBrightness = MathF.Round(edidMax, 0),
                PaperWhite = MathF.Round(paper, 0),
                HighlightRolloff = edidMax >= 700f ? 0.55f : 0.65f,
                Contrast = 1.05f,
                Saturation = 1.03f,
                GamutExpansion = 0.35f,
                BlackFloor = display.MinLuminance <= 0.05f ? 0.004f : 0.008f,
                HuePreservation = 0.85f,
                SdrDecodeGamma = 2.20f,
                Deband = 0.50f,
                SplitScreen = 0f,
                SplitPosition = 0.50f,
                CalibMode = 0
            };
        }

        public static MonitorPreset CreateAutoEdidPreset(RhdrDisplayInfo? display)
        {
            var p = display.HasValue ? BuildAutoEdidParams(display.Value) : CreateDefaultParams();
            string sub = display.HasValue
                ? $"EDID Peak {p.PeakBrightness:0} nits · SDR White {p.PaperWhite:0} nits"
                : "Reads live display EDID & Windows SDR White Level";

            return new MonitorPreset
            {
                Id = "Auto_EDID",
                Name = "Auto (Display EDID)",
                Subtitle = sub,
                PanelType = "Dynamic DisplayConfig / DXGI 1.6 Detection",
                DimmingInfo = display.HasValue
                    ? $"EDID Min {display.Value.MinLuminance:0.###} nits · Max {display.Value.MaxLuminance:0} nits"
                    : "Automatic",
                CalibrationNotes = "Automatically reads your monitor's reported DXGI MaxLuminance and Windows SDR White Level. Use the Calibration Patterns below to fine-tune Peak Brightness and Black Floor visually.",
                IsBuiltIn = true,
                IsAutoEdid = true,
                Params = p
            };
        }
    }
}

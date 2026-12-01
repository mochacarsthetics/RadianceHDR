using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Threading;
using RadianceHDR.UI.Interop;
using RadianceHDR.UI.Models;

using DrawingBitmap = System.Drawing.Bitmap;
using DrawingGraphics = System.Drawing.Graphics;
using DrawingIcon = System.Drawing.Icon;
using DrawingPen = System.Drawing.Pen;
using DrawingColor = System.Drawing.Color;
using DrawingSmoothingMode = System.Drawing.Drawing2D.SmoothingMode;
using DrawingLinearGradientBrush = System.Drawing.Drawing2D.LinearGradientBrush;
using DrawingPoint = System.Drawing.Point;
using WinFormsNotifyIcon = System.Windows.Forms.NotifyIcon;
using WinFormsContextMenu = System.Windows.Forms.ContextMenuStrip;
using WpfApp = System.Windows.Application;
using WpfBrush = System.Windows.Media.Brush;
using WpfButton = System.Windows.Controls.Button;
using WpfOrientation = System.Windows.Controls.Orientation;
using WpfThickness = System.Windows.Thickness;

namespace RadianceHDR.UI
{
    public partial class MainWindow : Window
    {
        private const int HotkeyToggleHdr = 1;
        private const int HotkeyToggleSplit = 2;
        private const int HotkeyToggleUi = 3;
        private const int HotkeyReloadShader = 4;

        private readonly string _baseDir;
        private readonly string _shaderPath;
        private readonly string _presetsDir;
        private readonly string _iniPath;

        private IntPtr _engine = IntPtr.Zero;
        private IntPtr _hwnd = IntPtr.Zero;
        private HwndSource? _hwndSource;
        private WinFormsNotifyIcon? _trayIcon;
        private DrawingIcon? _trayDrawingIcon;

        private AppConfig _config = new AppConfig();
        private List<RhdrDisplayInfo> _displays = new List<RhdrDisplayInfo>();
        private List<MonitorPreset> _allPresets = new List<MonitorPreset>();
        private MonitorPreset? _activePreset;
        private bool _suppressUiEvents = true;
        private bool _isExiting = false;

        private readonly DispatcherTimer _statusTimer;
        private int _statusTicks = 0;
        private DateTime _noticeUntil = DateTime.MinValue;

        /// Shows a message in the footer for a few seconds before live status resumes.
        private void ShowNotice(string text)
        {
            if (TxtFooterStatus == null)
                return;
            TxtFooterStatus.Text = text;
            _noticeUntil = DateTime.UtcNow.AddSeconds(6);
        }

        /// Re-queries HDR on/off and SDR white for each display without disturbing selection or preset.
        private void RefreshHdrState()
        {
            var fresh = CoreInterop.GetDisplays();
            if (fresh.Count != _displays.Count)
            {
                RefreshDisplays(selectMatchedOnFirstRun: false);
                return;
            }
            for (int i = 0; i < fresh.Count; ++i)
                _displays[i] = fresh[i];
            UpdateDisplayTelemetry();
        }

        private bool IsHdrActiveForWindow(IntPtr hwnd)
        {
            RefreshHdrState();
            if (_displays.Count == 0)
                return true; // cannot tell; let the engine try
            if (!CoreInterop.GetWindowRect(hwnd, out var rc))
                return _displays.Any(d => d.HdrActive != 0);

            int cx = (rc.Left + rc.Right) / 2;
            int cy = (rc.Top + rc.Bottom) / 2;
            foreach (var d in _displays)
            {
                if (cx >= d.Left && cx < d.Left + d.Width && cy >= d.Top && cy < d.Top + d.Height)
                    return d.HdrActive != 0;
            }
            return _displays.Any(d => d.HdrActive != 0);
        }

        public MainWindow()
        {
            InitializeComponent();

            _baseDir = AppContext.BaseDirectory;
            EnsureExtractedAssets(_baseDir);
            _shaderPath = ResolveShaderPath(_baseDir);
            _presetsDir = ResolvePresetsDir(_baseDir);
            _iniPath = Path.Combine(_baseDir, "RadianceHDR.ini");

            _statusTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(350) };
            _statusTimer.Tick += StatusTimer_Tick;

            Loaded += MainWindow_Loaded;
            Closing += MainWindow_Closing;
        }

        private static void EnsureExtractedAssets(string baseDir)
        {
            try
            {
                var asm = Assembly.GetExecutingAssembly();
                var files = new (string resName, string relPath)[]
                {
                    ("Embedded.InverseToneMap.hlsl", Path.Combine("shaders", "InverseToneMap.hlsl")),
                    ("Embedded.ASUS_TUF_VG27AQ3A.ini", Path.Combine("presets", "ASUS_TUF_VG27AQ3A.ini")),
                    ("Embedded.Acer_Nitro_XV275U_F3.ini", Path.Combine("presets", "Acer_Nitro_XV275U_F3.ini")),
                    ("Embedded.Acer_Nitro_XV275U_F3_Night.ini", Path.Combine("presets", "Acer_Nitro_XV275U_F3_Night.ini")),
                };

                foreach (var (resName, relPath) in files)
                {
                    using Stream? s = asm.GetManifestResourceStream(resName);
                    if (s == null)
                        continue;

                    using var ms = new MemoryStream();
                    s.CopyTo(ms);
                    byte[] embedded = ms.ToArray();

                    string targetPath = Path.Combine(baseDir, relPath);

                    // Built-in files are refreshed whenever the app ships a newer version.
                    // (Before, existing files were never overwritten, so updated presets and
                    // shader fixes silently never reached anyone who had run the app once.)
                    // User customisations live in RadianceHDR.ini; an edited shader is kept as .bak.
                    if (File.Exists(targetPath))
                    {
                        byte[] existing = File.ReadAllBytes(targetPath);
                        if (existing.AsSpan().SequenceEqual(embedded))
                            continue;
                        if (relPath.EndsWith(".hlsl", StringComparison.OrdinalIgnoreCase))
                            File.Copy(targetPath, targetPath + ".bak", overwrite: true);
                    }

                    string? parent = Path.GetDirectoryName(targetPath);
                    if (!string.IsNullOrEmpty(parent))
                        Directory.CreateDirectory(parent);

                    File.WriteAllBytes(targetPath, embedded);
                }
            }
            catch
            {
                // Best-effort asset extraction for standalone single-file exe launch.
            }
        }

        private static string ResolveShaderPath(string baseDir)
        {
            string local = Path.Combine(baseDir, "shaders", "InverseToneMap.hlsl");
            if (File.Exists(local))
                return local;
            return Path.GetFullPath(Path.Combine(baseDir, "..", "..", "..", "..", "shaders", "InverseToneMap.hlsl"));
        }

        private static string ResolvePresetsDir(string baseDir)
        {
            string local = Path.Combine(baseDir, "presets");
            if (Directory.Exists(local))
                return local;
            return Path.GetFullPath(Path.Combine(baseDir, "..", "..", "..", "..", "presets"));
        }

        private void MainWindow_Loaded(object sender, RoutedEventArgs e)
        {
            _hwnd = new WindowInteropHelper(this).Handle;
            _hwndSource = HwndSource.FromHwnd(_hwnd);
            _hwndSource?.AddHook(WndProcHook);

            int round = CoreInterop.DWMWCP_ROUND;
            CoreInterop.DwmSetWindowAttribute(_hwnd, CoreInterop.DWMWA_WINDOW_CORNER_PREFERENCE, ref round, sizeof(int));

            // Load config & presets
            _config = IniStore.LoadConfig(_iniPath);

            _suppressUiEvents = true;
            if (string.Equals(_config.Theme, "Day", StringComparison.OrdinalIgnoreCase))
                RbDay.IsChecked = true;
            else
                RbNight.IsChecked = true;
            ChkPinAbove.IsChecked = _config.PinAboveOverlay;

            ApplyDwmTheme(_config.Theme);
            ((App)WpfApp.Current).ApplyTheme(_config.Theme);

            // Create native HDR engine
            _engine = CoreInterop.rhdr_create(_shaderPath);
            if (_engine != IntPtr.Zero && _config.PinAboveOverlay)
                CoreInterop.rhdr_set_ui_hwnd(_engine, (ulong)_hwnd.ToInt64());

            RefreshDisplays(selectMatchedOnFirstRun: string.IsNullOrWhiteSpace(_config.ActivePresetId));
            RefreshWindowsList();
            RefreshGameProfilesCombo();
            SetupTrayIcon();
            RegisterGlobalHotkeys();

            if (_engine != IntPtr.Zero)
            {
                var (ok, err) = CoreInterop.ReloadShader(_engine, _shaderPath);
                UpdateShaderStatusBadge(ok, err);
            }

            _suppressUiEvents = false;
            _statusTimer.Start();
        }

        private void MainWindow_Closing(object? sender, System.ComponentModel.CancelEventArgs e)
        {
            if (!_isExiting)
            {
                // Clean exit by default on X so no orphaned engine remains; Hide to Tray button hides to tray.
                ShutdownCleanup();
                return;
            }
            ShutdownCleanup();
        }

        private void ShutdownCleanup()
        {
            _statusTimer.Stop();
            SaveCurrentConfig();
            UnregisterGlobalHotkeys();

            if (_trayIcon != null)
            {
                _trayIcon.Visible = false;
                _trayIcon.Dispose();
                _trayIcon = null;
            }
            _trayDrawingIcon?.Dispose();
            _trayDrawingIcon = null;

            if (_engine != IntPtr.Zero)
            {
                CoreInterop.rhdr_stop(_engine);
                CoreInterop.rhdr_destroy(_engine);
                _engine = IntPtr.Zero;
            }
        }

        private void SetupTrayIcon()
        {
            _trayDrawingIcon = CreateRadianceOrbIcon();
            var menu = new WinFormsContextMenu();
            menu.Items.Add("Open Radiance HDR", null, (_, _) => ShowMainWindow());
            menu.Items.Add("Toggle HDR Overlay (Alt+Shift+H)", null, (_, _) => ToggleOverlayOrActiveWindow());
            menu.Items.Add("Toggle Split-Screen (Alt+Shift+C)", null, (_, _) => ToggleSplitScreen());
            menu.Items.Add("Reload HLSL Shader (Alt+Shift+R)", null, (_, _) => ReloadShaderFromUi());
            menu.Items.Add("-");
            menu.Items.Add("Exit Radiance HDR", null, (_, _) =>
            {
                _isExiting = true;
                Close();
            });

            _trayIcon = new WinFormsNotifyIcon
            {
                Icon = _trayDrawingIcon,
                Text = "Radiance HDR",
                Visible = true,
                ContextMenuStrip = menu
            };
            _trayIcon.DoubleClick += (_, _) => ShowMainWindow();
        }

        private static DrawingIcon CreateRadianceOrbIcon()
        {
            using var bmp = new DrawingBitmap(32, 32);
            using var g = DrawingGraphics.FromImage(bmp);
            g.SmoothingMode = DrawingSmoothingMode.AntiAlias;
            g.Clear(DrawingColor.Transparent);

            using var brush = new DrawingLinearGradientBrush(
                new DrawingPoint(2, 2),
                new DrawingPoint(30, 30),
                DrawingColor.FromArgb(95, 221, 236),
                DrawingColor.FromArgb(244, 154, 210));
            using var pen = new DrawingPen(brush, 5.0f);
            g.DrawEllipse(pen, 5, 5, 22, 22);

            IntPtr hIcon = bmp.GetHicon();
            return DrawingIcon.FromHandle(hIcon);
        }

        private void RegisterGlobalHotkeys()
        {
            if (_hwnd == IntPtr.Zero)
                return;

            uint mods = CoreInterop.MOD_ALT | CoreInterop.MOD_SHIFT | CoreInterop.MOD_NOREPEAT;
            var failed = new List<string>();
            if (!CoreInterop.RegisterHotKey(_hwnd, HotkeyToggleHdr, mods, (uint)'H')) failed.Add("Alt+Shift+H");
            if (!CoreInterop.RegisterHotKey(_hwnd, HotkeyToggleSplit, mods, (uint)'C')) failed.Add("Alt+Shift+C");
            if (!CoreInterop.RegisterHotKey(_hwnd, HotkeyToggleUi, mods, (uint)'U')) failed.Add("Alt+Shift+U");
            if (!CoreInterop.RegisterHotKey(_hwnd, HotkeyReloadShader, mods, (uint)'R')) failed.Add("Alt+Shift+R");
            if (failed.Count > 0)
                ShowNotice($"Hotkey in use by another app: {string.Join(", ", failed)}");
        }

        private void UnregisterGlobalHotkeys()
        {
            if (_hwnd == IntPtr.Zero)
                return;

            CoreInterop.UnregisterHotKey(_hwnd, HotkeyToggleHdr);
            CoreInterop.UnregisterHotKey(_hwnd, HotkeyToggleSplit);
            CoreInterop.UnregisterHotKey(_hwnd, HotkeyToggleUi);
            CoreInterop.UnregisterHotKey(_hwnd, HotkeyReloadShader);
        }

        private IntPtr WndProcHook(IntPtr hwnd, int msg, IntPtr wParam, IntPtr lParam, ref bool handled)
        {
            if (msg == CoreInterop.WM_HOTKEY)
            {
                int id = wParam.ToInt32();
                if (id == HotkeyToggleHdr)
                    ToggleOverlayOrActiveWindow();
                else if (id == HotkeyToggleSplit)
                    ToggleSplitScreen();
                else if (id == HotkeyToggleUi)
                {
                    if (IsVisible) Hide();
                    else ShowMainWindow();
                }
                else if (id == HotkeyReloadShader)
                    ReloadShaderFromUi();

                handled = true;
            }
            return IntPtr.Zero;
        }

        private void ShowMainWindow()
        {
            Show();
            if (WindowState == WindowState.Minimized)
                WindowState = WindowState.Normal;
            Activate();
        }

        private void ApplyDwmTheme(string theme)
        {
            if (_hwnd == IntPtr.Zero)
                return;
            int dark = string.Equals(theme, "Night", StringComparison.OrdinalIgnoreCase) ? 1 : 0;
            CoreInterop.DwmSetWindowAttribute(_hwnd, CoreInterop.DWMWA_USE_IMMERSIVE_DARK_MODE, ref dark, sizeof(int));
        }

        private void RefreshDisplays(bool selectMatchedOnFirstRun = false)
        {
            _displays = CoreInterop.GetDisplays();
            bool prevSuppress = _suppressUiEvents;
            _suppressUiEvents = true;
            CmbDisplays.ItemsSource = _displays;
            if (_displays.Count > 0)
            {
                int primaryIdx = _displays.FindIndex(d => d.IsPrimary != 0);
                CmbDisplays.SelectedIndex = primaryIdx >= 0 ? primaryIdx : 0;
            }
            _suppressUiEvents = prevSuppress;

            RebuildPresetsList();
            UpdateDisplayTelemetry();

            string targetPresetId = _config.ActivePresetId;
            if (selectMatchedOnFirstRun || string.IsNullOrWhiteSpace(targetPresetId))
            {
                if (CmbDisplays.SelectedItem is RhdrDisplayInfo disp && !string.IsNullOrWhiteSpace(disp.MatchedPresetId))
                    targetPresetId = disp.MatchedPresetId;
                else
                    targetPresetId = "Auto_EDID";
            }

            var preset = _allPresets.FirstOrDefault(p => string.Equals(p.Id, targetPresetId, StringComparison.OrdinalIgnoreCase))
                         ?? _allPresets.FirstOrDefault();
            if (preset != null)
                ApplyPreset(preset);
        }

        private void RebuildPresetsList()
        {
            var builtIn = IniStore.LoadBuiltInPresets(_presetsDir);
            RhdrDisplayInfo? selDisplay = CmbDisplays.SelectedItem is RhdrDisplayInfo d ? d : null;
            var autoEdid = PresetDefaults.CreateAutoEdidPreset(selDisplay);

            _allPresets = new List<MonitorPreset>();
            _allPresets.AddRange(builtIn);
            _allPresets.Add(autoEdid);
            _allPresets.AddRange(_config.CustomPresets);

            RenderPresetButtons();
        }

        private void RenderPresetButtons()
        {
            if (PresetButtonsPanel == null || CmbDisplays == null)
                return;

            PresetButtonsPanel.Children.Clear();
            string matchedId = (CmbDisplays.SelectedItem is RhdrDisplayInfo d) ? d.MatchedPresetId : "";

            foreach (var preset in _allPresets)
            {
                bool isSelected = _activePreset != null && string.Equals(_activePreset.Id, preset.Id, StringComparison.OrdinalIgnoreCase);
                bool isMatched = !string.IsNullOrWhiteSpace(matchedId) && string.Equals(matchedId, preset.Id, StringComparison.OrdinalIgnoreCase);

                var btn = new WpfButton
                {
                    Margin = new WpfThickness(0, 0, 10, 8),
                    Padding = new WpfThickness(14, 10, 14, 10),
                    Cursor = System.Windows.Input.Cursors.Hand,
                    Tag = preset
                };
                btn.Click += PresetCard_Click;

                var cardStack = new StackPanel { Orientation = WpfOrientation.Vertical };
                var titleRow = new StackPanel { Orientation = WpfOrientation.Horizontal };
                titleRow.Children.Add(new TextBlock
                {
                    Text = preset.Name,
                    FontWeight = FontWeights.SemiBold,
                    FontSize = 13,
                    Foreground = (WpfBrush)FindResource("InkBrush")
                });

                if (isMatched)
                {
                    var badge = new Border
                    {
                        CornerRadius = new CornerRadius(999),
                        Background = (WpfBrush)FindResource("OkBgBrush"),
                        Padding = new WpfThickness(7, 1, 7, 1),
                        Margin = new WpfThickness(8, 0, 0, 0),
                        VerticalAlignment = VerticalAlignment.Center,
                        Child = new TextBlock
                        {
                            Text = "MATCHED",
                            FontFamily = (System.Windows.Media.FontFamily)FindResource("MonoFont"),
                            FontSize = 9.5,
                            FontWeight = FontWeights.Bold,
                            Foreground = (WpfBrush)FindResource("OkBrush")
                        }
                    };
                    titleRow.Children.Add(badge);
                }

                cardStack.Children.Add(titleRow);
                cardStack.Children.Add(new TextBlock
                {
                    Text = preset.Subtitle,
                    FontSize = 11.5,
                    Foreground = (WpfBrush)FindResource("Ink2Brush"),
                    Margin = new WpfThickness(0, 3, 0, 0)
                });

                var template = new ControlTemplate(typeof(WpfButton));
                var bdFactory = new FrameworkElementFactory(typeof(Border));
                bdFactory.SetValue(Border.CornerRadiusProperty, new CornerRadius(16));
                bdFactory.SetValue(Border.PaddingProperty, new WpfThickness(14, 10, 14, 10));
                bdFactory.SetValue(Border.BorderThicknessProperty, new WpfThickness(isSelected ? 1.8 : 1.0));
                bdFactory.SetValue(Border.BackgroundProperty,
                    isSelected ? (WpfBrush)FindResource("TileHoverBrush") : (WpfBrush)FindResource("TileBrush"));
                bdFactory.SetValue(Border.BorderBrushProperty,
                    isSelected ? (WpfBrush)FindResource("AccentBrush") : (WpfBrush)FindResource("LineBrush"));

                var cpFactory = new FrameworkElementFactory(typeof(ContentPresenter));
                bdFactory.AppendChild(cpFactory);
                template.VisualTree = bdFactory;
                btn.Template = template;
                btn.Content = cardStack;

                PresetButtonsPanel.Children.Add(btn);
            }
        }

        private void UpdateDisplayTelemetry()
        {
            if (CmbDisplays == null || TxtPnpChip == null || TxtHdrStatus == null)
                return;

            int selIdx = CmbDisplays.SelectedIndex;
            if (selIdx >= 0 && selIdx < _displays.Count)
            {
                RhdrDisplayInfo d = _displays[selIdx];
                TxtPnpChip.Text = string.IsNullOrWhiteSpace(d.PnpId) ? "PNP: —" : $"PNP: {d.PnpId}";
                TxtEdidPeak.Text = $"EDID Peak: {d.MaxLuminance:0} nits";
                TxtSdrWhite.Text = $"SDR White: {d.SdrWhiteLevelNits:0} nits";

                if (d.HdrActive != 0)
                {
                    TxtHdrStatus.Text = "HDR ON";
                    TxtHdrStatus.Foreground = (WpfBrush)FindResource("OkBrush");
                    ChipHdrStatus.Background = (WpfBrush)FindResource("OkBgBrush");
                }
                else
                {
                    TxtHdrStatus.Text = d.HdrSupported != 0 ? "HDR OFF (Enable in Windows)" : "HDR UNSUPPORTED";
                    TxtHdrStatus.Foreground = (WpfBrush)FindResource("WarnBrush");
                    ChipHdrStatus.Background = (WpfBrush)FindResource("WarnBgBrush");
                }
            }
            else
            {
                TxtHdrStatus.Text = "NO DISPLAY";
                TxtPnpChip.Text = "PNP: —";
                TxtEdidPeak.Text = "EDID Peak: —";
                TxtSdrWhite.Text = "SDR White: —";
            }
        }

        private void ApplyPreset(MonitorPreset preset)
        {
            _activePreset = preset;
            _config.ActivePresetId = preset.Id;

            if (preset.IsAutoEdid && CmbDisplays.SelectedItem is RhdrDisplayInfo disp)
                preset.Params = PresetDefaults.BuildAutoEdidParams(disp);

            string meta = string.Join(" · ", new[] { preset.PanelType, preset.DimmingInfo }.Where(s => !string.IsNullOrWhiteSpace(s)));
            TxtPresetMeta.Text = string.IsNullOrWhiteSpace(meta) ? preset.Name : $"{preset.Name} — {meta}";
            TxtCalibrationNotes.Text = string.IsNullOrWhiteSpace(preset.CalibrationNotes)
                ? "Tune Peak Brightness to match your monitor's clipping threshold using the White Clipping pattern."
                : preset.CalibrationNotes;

            SetSlidersFromParams(preset.Params);
            RenderPresetButtons();
            PushParamsToEngine();
            SaveCurrentConfig();
        }

        private void SetSlidersFromParams(RhdrParams p)
        {
            bool prevSuppress = _suppressUiEvents;
            _suppressUiEvents = true;
            SldPeak.Value = Math.Clamp(p.PeakBrightness, SldPeak.Minimum, SldPeak.Maximum);
            SldPaperWhite.Value = Math.Clamp(p.PaperWhite, SldPaperWhite.Minimum, SldPaperWhite.Maximum);
            SldRolloff.Value = Math.Clamp(p.HighlightRolloff, SldRolloff.Minimum, SldRolloff.Maximum);
            SldBlackFloor.Value = Math.Clamp(p.BlackFloor, SldBlackFloor.Minimum, SldBlackFloor.Maximum);
            SldGamma.Value = Math.Clamp(p.SdrDecodeGamma, SldGamma.Minimum, SldGamma.Maximum);
            SldContrast.Value = Math.Clamp(p.Contrast, SldContrast.Minimum, SldContrast.Maximum);
            SldSaturation.Value = Math.Clamp(p.Saturation, SldSaturation.Minimum, SldSaturation.Maximum);
            SldGamut.Value = Math.Clamp(p.GamutExpansion, SldGamut.Minimum, SldGamut.Maximum);
            SldHue.Value = Math.Clamp(p.HuePreservation, SldHue.Minimum, SldHue.Maximum);
            SldDeband.Value = Math.Clamp(p.Deband, SldDeband.Minimum, SldDeband.Maximum);
            _suppressUiEvents = prevSuppress;
            UpdateSliderReadouts();
        }

        private RhdrParams GatherParamsFromUi()
        {
            return new RhdrParams
            {
                PeakBrightness = (float)SldPeak.Value,
                PaperWhite = (float)SldPaperWhite.Value,
                HighlightRolloff = (float)SldRolloff.Value,
                Contrast = (float)SldContrast.Value,
                Saturation = (float)SldSaturation.Value,
                GamutExpansion = (float)SldGamut.Value,
                BlackFloor = (float)SldBlackFloor.Value,
                HuePreservation = (float)SldHue.Value,
                SdrDecodeGamma = (float)SldGamma.Value,
                Deband = (float)SldDeband.Value,
                SplitScreen = ChkSplitScreen.IsChecked == true ? 1.0f : 0.0f,
                SplitPosition = (float)SldSplitPos.Value,
                CalibMode = GetSelectedCalibMode()
            };
        }

        private int GetSelectedCalibMode()
        {
            if (RbCalibWhite.IsChecked == true) return 1;
            if (RbCalibBlack.IsChecked == true) return 2;
            if (RbCalibDeband.IsChecked == true) return 3;
            return 0;
        }

        private void UpdateSliderReadouts()
        {
            if (ValPeak == null || SldPeak == null)
                return;

            ValPeak.Text = $"{SldPeak.Value:0} nits";
            ValPaperWhite.Text = $"{SldPaperWhite.Value:0} nits";
            ValRolloff.Text = $"{SldRolloff.Value:0.00}";
            ValBlackFloor.Text = $"{SldBlackFloor.Value:0.000}";
            ValGamma.Text = $"{SldGamma.Value:0.00}";
            ValContrast.Text = $"{SldContrast.Value:0.00}×";
            ValSaturation.Text = $"{SldSaturation.Value:0.00}×";
            ValGamut.Text = $"{SldGamut.Value:0.00}";
            ValHue.Text = $"{SldHue.Value:0.00}";
            ValDeband.Text = $"{SldDeband.Value:0.00}";
            ValSplitPos.Text = $"{SldSplitPos.Value * 100.0:0}%";
        }

        private void PushParamsToEngine()
        {
            if (_engine == IntPtr.Zero)
                return;
            var p = GatherParamsFromUi();
            CoreInterop.rhdr_set_params(_engine, ref p);
        }

        private void RefreshWindowsList()
        {
            ulong prevHwnd = CmbWindows.SelectedItem is RhdrWindowEntry prev ? prev.Hwnd : 0;
            var windows = CoreInterop.ListWindows();
            CmbWindows.ItemsSource = windows;
            if (windows.Count > 0)
            {
                int idx = prevHwnd != 0 ? windows.FindIndex(w => w.Hwnd == prevHwnd) : 0;
                CmbWindows.SelectedIndex = idx >= 0 ? idx : 0;
            }
        }

        private void RefreshGameProfilesCombo()
        {
            var keys = _config.GameProfiles.Keys.OrderBy(k => k, StringComparer.OrdinalIgnoreCase).ToList();
            CmbGameProfiles.ItemsSource = keys;
            if (keys.Count > 0 && CmbGameProfiles.SelectedIndex < 0)
                CmbGameProfiles.SelectedIndex = 0;
        }

        private void SaveCurrentConfig()
        {
            try { IniStore.SaveConfig(_iniPath, _config); } catch { }
        }

        private void ToggleOverlayOrActiveWindow()
        {
            if (_engine == IntPtr.Zero)
                return;

            CoreInterop.rhdr_get_status(_engine, out var status);
            if (status.Active != 0 && status.CalibMode == 0)
            {
                CoreInterop.rhdr_stop(_engine);
                return;
            }

            // Clear any active calibration pattern radio
            _suppressUiEvents = true;
            RbCalibOff.IsChecked = true;
            _suppressUiEvents = false;

            ulong targetHwnd = 0;
            string targetTitle = "";
            if (CmbWindows.SelectedItem is RhdrWindowEntry sel)
            {
                targetHwnd = sel.Hwnd;
                targetTitle = sel.Title;
            }
            else if (CoreInterop.rhdr_get_foreground_window(out var fg) != 0 && fg.Hwnd != (ulong)_hwnd.ToInt64())
            {
                targetHwnd = fg.Hwnd;
                targetTitle = fg.Title;
            }

            if (targetHwnd == 0)
            {
                ShowNotice("Select a borderless game window first.");
                return;
            }

            // Without Windows HDR the desktop is SDR: every value above SDR white gets clipped,
            // which looks blown out / overexposed. Refuse instead of producing a bad image.
            if (!IsHdrActiveForWindow(new IntPtr((long)targetHwnd)))
            {
                ShowNotice("Windows HDR is OFF on this display. Turn on Settings > System > Display > Use HDR (Win+Alt+B), then try again.");
                return;
            }

            // Auto-apply saved per-game profile if present for this window title
            if (!string.IsNullOrWhiteSpace(targetTitle) && _config.GameProfiles.TryGetValue(targetTitle, out var gameParams))
            {
                SetSlidersFromParams(gameParams);
                ShowNotice($"Loaded per-game profile for \"{targetTitle}\" (overrides the monitor preset).");
            }

            PushParamsToEngine();
            CoreInterop.rhdr_start_window(_engine, targetHwnd);
        }

        private void ToggleSplitScreen()
        {
            ChkSplitScreen.IsChecked = !(ChkSplitScreen.IsChecked == true);
        }

        private void ReloadShaderFromUi()
        {
            if (_engine == IntPtr.Zero)
                return;
            var (ok, err) = CoreInterop.ReloadShader(_engine, _shaderPath);
            UpdateShaderStatusBadge(ok, err);
        }

        private void UpdateShaderStatusBadge(bool ok, string err)
        {
            if (ok)
            {
                TxtShaderStatus.Text = "SHADER OK";
                TxtShaderStatus.Foreground = (WpfBrush)FindResource("OkBrush");
                ChipShaderStatus.Background = (WpfBrush)FindResource("OkBgBrush");
                TxtShaderError.Visibility = Visibility.Collapsed;
                TxtShaderError.Text = "";
            }
            else
            {
                TxtShaderStatus.Text = "SHADER ERROR";
                TxtShaderStatus.Foreground = (WpfBrush)FindResource("WarnBrush");
                ChipShaderStatus.Background = (WpfBrush)FindResource("WarnBgBrush");
                TxtShaderError.Text = err;
                TxtShaderError.Visibility = Visibility.Visible;
            }
        }

        private void StatusTimer_Tick(object? sender, EventArgs e)
        {
            if (_engine == IntPtr.Zero)
                return;

            CoreInterop.rhdr_get_status(_engine, out var st);
            UpdateShaderStatusBadge(st.ShaderOk != 0, st.LastError);

            // Pick up Windows HDR being toggled while the app is open (~every 2 s).
            if (++_statusTicks % 6 == 0)
                RefreshHdrState();

            string footer;
            if (st.Active != 0)
            {
                if (st.CalibMode > 0)
                {
                    BtnToggleOverlay.Content = "Enable HDR Overlay";
                    footer = $"Calibration Pattern #{st.CalibMode} · {st.Fps:0} fps";
                }
                else
                {
                    BtnToggleOverlay.Content = "Stop HDR Overlay";
                    footer = $"Active on \"{st.TargetTitle}\" · {st.Fps:0} fps";
                }
            }
            else
            {
                BtnToggleOverlay.Content = "Enable HDR Overlay";
                footer = string.IsNullOrWhiteSpace(st.LastError)
                    ? "Idle · Borderless Windowed + Windows HDR required"
                    : $"Stopped: {st.LastError}";
            }

            // A recent notice (HDR off, profile loaded, hotkey conflict) stays visible for a few seconds.
            if (DateTime.UtcNow >= _noticeUntil)
                TxtFooterStatus.Text = footer;
        }

        // UI Event Handlers
        private void ThemeRadio_Checked(object sender, RoutedEventArgs e)
        {
            if (_suppressUiEvents) return;
            string theme = RbDay.IsChecked == true ? "Day" : "Night";
            _config.Theme = theme;
            ((App)WpfApp.Current).ApplyTheme(theme);
            ApplyDwmTheme(theme);
            RenderPresetButtons();
            UpdateDisplayTelemetry();
            SaveCurrentConfig();
        }

        private void BtnHideToTray_Click(object sender, RoutedEventArgs e)
        {
            Hide();
        }

        private void CmbDisplays_SelectionChanged(object sender, SelectionChangedEventArgs e)
        {
            if (_suppressUiEvents) return;
            UpdateDisplayTelemetry();
            if (_activePreset != null && _activePreset.IsAutoEdid)
                ApplyPreset(_activePreset);
            else
                RenderPresetButtons();
        }

        private void BtnRefreshDisplays_Click(object sender, RoutedEventArgs e)
        {
            RefreshDisplays(selectMatchedOnFirstRun: false);
        }

        private void PresetCard_Click(object sender, RoutedEventArgs e)
        {
            if (sender is WpfButton btn && btn.Tag is MonitorPreset preset)
                ApplyPreset(preset);
        }

        private void BtnSavePreset_Click(object sender, RoutedEventArgs e)
        {
            string name = TxtNewPresetName.Text.Trim();
            if (string.IsNullOrWhiteSpace(name))
                return;

            string id = "Custom_" + new string(name.Select(c => char.IsLetterOrDigit(c) ? c : '_').ToArray());
            var existing = _config.CustomPresets.FirstOrDefault(p => string.Equals(p.Id, id, StringComparison.OrdinalIgnoreCase));
            var parameters = GatherParamsFromUi();
            if (existing != null)
            {
                existing.Name = name;
                existing.Params = parameters;
                _activePreset = existing;
            }
            else
            {
                var created = new MonitorPreset
                {
                    Id = id,
                    Name = name,
                    Subtitle = $"{parameters.PeakBrightness:0} nits peak · {parameters.PaperWhite:0} nits white · Custom",
                    CalibrationNotes = "Custom user preset saved from current slider calibration.",
                    IsBuiltIn = false,
                    Params = parameters
                };
                _config.CustomPresets.Add(created);
                _activePreset = created;
            }

            _config.ActivePresetId = _activePreset.Id;
            TxtNewPresetName.Clear();
            RebuildPresetsList();
            SaveCurrentConfig();
        }

        private void CalibRadio_Checked(object sender, RoutedEventArgs e)
        {
            if (_suppressUiEvents || _engine == IntPtr.Zero)
                return;

            int mode = GetSelectedCalibMode();
            if (mode == 0)
            {
                CoreInterop.rhdr_stop(_engine);
                return;
            }

            int dispIdx = Math.Max(0, CmbDisplays.SelectedIndex);
            RefreshHdrState();
            if (dispIdx < _displays.Count && _displays[dispIdx].HdrActive == 0)
            {
                ShowNotice("Calibration patterns need Windows HDR ON for this display (Win+Alt+B).");
                _suppressUiEvents = true;
                RbCalibOff.IsChecked = true;
                _suppressUiEvents = false;
                return;
            }
            PushParamsToEngine();
            CoreInterop.rhdr_start_calibration(_engine, dispIdx, mode);
        }

        private void BtnRefreshWindows_Click(object sender, RoutedEventArgs e)
        {
            RefreshWindowsList();
        }

        private void BtnToggleOverlay_Click(object sender, RoutedEventArgs e)
        {
            ToggleOverlayOrActiveWindow();
        }

        private void SplitCheck_Changed(object sender, RoutedEventArgs e)
        {
            if (_suppressUiEvents) return;
            PushParamsToEngine();
        }

        private void PinAbove_Changed(object sender, RoutedEventArgs e)
        {
            if (_suppressUiEvents || _engine == IntPtr.Zero) return;
            _config.PinAboveOverlay = ChkPinAbove.IsChecked == true;
            CoreInterop.rhdr_set_ui_hwnd(_engine, _config.PinAboveOverlay ? (ulong)_hwnd.ToInt64() : 0UL);
            SaveCurrentConfig();
        }

        private void BtnReloadShader_Click(object sender, RoutedEventArgs e)
        {
            ReloadShaderFromUi();
        }

        private void SliderParam_ValueChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
        {
            if (_suppressUiEvents) return;
            UpdateSliderReadouts();
            PushParamsToEngine();
        }

        private void CmbGameProfiles_SelectionChanged(object sender, SelectionChangedEventArgs e)
        {
            if (_suppressUiEvents) return;
            if (CmbGameProfiles.SelectedItem is string title && _config.GameProfiles.TryGetValue(title, out var p))
            {
                SetSlidersFromParams(p);
                PushParamsToEngine();
            }
        }

        private void BtnSaveGameProfile_Click(object sender, RoutedEventArgs e)
        {
            if (CmbWindows.SelectedItem is RhdrWindowEntry win && !string.IsNullOrWhiteSpace(win.Title))
            {
                _config.GameProfiles[win.Title] = GatherParamsFromUi();
                SaveCurrentConfig();
                RefreshGameProfilesCombo();
                CmbGameProfiles.SelectedItem = win.Title;
            }
        }

        private void BtnDeleteGameProfile_Click(object sender, RoutedEventArgs e)
        {
            if (CmbGameProfiles.SelectedItem is string title && _config.GameProfiles.Remove(title))
            {
                SaveCurrentConfig();
                RefreshGameProfilesCombo();
            }
        }

        private void BtnResetPreset_Click(object sender, RoutedEventArgs e)
        {
            if (_activePreset != null)
                ApplyPreset(_activePreset);
        }
    }
}

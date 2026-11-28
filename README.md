# Radiance HDR — Public Edition

An anti-cheat-friendly, GPU-vendor-agnostic **Inverse Tone Mapping (SDR → HDR)** overlay for Windows 11 — an AMD Radeon / Intel / NVIDIA alternative to RTX HDR and SpecialK.

## Why It Is Anti-Cheat Friendly

Unlike **SpecialK**, which injects a DLL into the game process and hooks DirectX swapchains, **Radiance HDR**:

- Captures the borderless game window out-of-process using **Windows Graphics Capture (WGC)** — the same system API used by OBS and Discord.
- Never injects DLLs, never calls `OpenProcess`, `ReadProcessMemory`, `WriteProcessMemory`, or `SetWindowsHookEx`.
- Stores per-game profiles keyed strictly by **window title**.
- Renders a click-through **DirectComposition** `R16G16B16A16_FLOAT` (scRGB) HDR overlay directly over the game client rectangle.

> **Requirements:** Windows 11, **Windows HDR turned ON**, and games running in **Borderless Windowed** mode (adds ~1 frame of latency).

---

## Built-in Calibrated Monitor Presets

### 1. ASUS TUF Gaming VG27AQ3A (`AUS27EF`)
- **Panel:** 27" 2560×1440 @ 180 Hz Fast IPS (Edge-Lit, Wide Gamut ~130% sRGB, no local dimming)
- **EDID Metadata:** Max Luminance `282.8 nits`, Min Luminance `0.201 nits`
- **Preset (`presets/ASUS_TUF_VG27AQ3A.ini`):**
  - `PeakBrightness = 283.0 nits` (prevents monitor tone-mapper clipping)
  - `PaperWhite = 140.0 nits` (+1.0 stop specular headroom without dimming diffuse gameplay)
  - `HighlightRolloff = 0.55`, `Contrast = 1.06`, `Saturation = 1.04`, `GamutExpansion = 0.35`
  - `BlackFloor = 0.008`, `HuePreservation = 0.85`, `SdrDecodeGamma = 2.20`, `Deband = 0.50`
- **Recommended Setup:**
  - Windows Settings → System → Display → **Use HDR = On**.
  - ASUS Monitor OSD → HDR = **ASUS Gaming HDR** or **Console HDR**.
  - Windows HDR Calibration App → Min `0.20`, Max `283`, Full-Frame `283`.

### 2. Acer Nitro XV275U F3 (`UM.HX5AA.302`)
- **Panel:** 27" 2560×1440 @ 320 Hz Fast IPS Quantum Dot Mini-LED (**1,152 local dimming zones**, **VESA DisplayHDR 1000**)
- **Preset (`presets/Acer_Nitro_XV275U_F3.ini`):**
  - `PeakBrightness = 1000.0 nits` (nudge up to `1050`–`1100` using the built-in **White Clipping** pattern if the panel shows extra headroom)
  - `PaperWhite = 220.0 nits` (bright daytime clarity + +2.2 stops highlight punch + minimizes Mini-LED blooming)
  - `HighlightRolloff = 0.75`, `Contrast = 1.05`, `Saturation = 1.03`, `GamutExpansion = 0.45`
  - `BlackFloor = 0.004`, `HuePreservation = 0.90`, `SdrDecodeGamma = 2.20`, `Deband = 0.45`
- **Recommended Setup:**
  - Windows Settings → System → Display → **Use HDR = On**.
  - Acer Monitor OSD → Enable HDR + set **Local Dimming** to **Normal** or **Fast**.
  - Windows HDR Calibration App → Min `0.00`, Max `1000`, Full-Frame `1000`.

### 3. Auto (`Auto_EDID`)
Automatically reads `IDXGIOutput6::GetDesc1()` (`MaxLuminance`, `MinLuminance`) and Windows' `SDRWhiteLevel` for any connected HDR display.

---

## Interactive Calibration Patterns

Inside the **Monitor Calibration Presets** panel, switch **Calibration Patterns** from `Off` to:
1. **White Clipping** — 8 luminance steps from `0.65×` to `1.15×` of your `PeakBrightness` slider (cyan marker sits under `1.00×`). Adjust `Peak Brightness` until the `1.00×` patch is distinctly brighter than `0.96×` without blending into `1.06×`.
2. **Black Floor** — 8 near-black patches processed through your live `SDR Decode Gamma` and `Black Floor` toe. Ensure the first dark grey step separates cleanly from pure black without washing out shadows.
3. **Gradient Deband** — compares raw 8-bit banded gradients (top) against live debanded + IGN-dithered output (bottom).

---

## Global Hotkeys

| Hotkey | Action |
|---|---|
| `Alt + Shift + H` | Toggle HDR overlay on selected / foreground window |
| `Alt + Shift + C` | Toggle Split-Screen SDR / HDR comparison |
| `Alt + Shift + U` | Show / Hide Radiance HDR panel |
| `Alt + Shift + R` | Live reload `shaders/InverseToneMap.hlsl` |

---

## Portable vs. Installable Versions

- **Portable (`RadianceHDR-Portable-win-x64.zip`):** Extract anywhere and run `RadianceHDR.exe`. All settings (`RadianceHDR.ini`), shaders (`shaders\InverseToneMap.hlsl`), and monitor presets (`presets\*.ini`) stay self-contained in the extracted folder.
- **Installable (`RadianceHDR-Setup-win-x64.exe`):** Installs per-user into `%LOCALAPPDATA%\Programs\RadianceHDR` (no administrator elevation required), creates a **Radiance HDR** Start Menu shortcut, and registers an entry in *Windows Settings → Apps → Installed apps* for clean one-click uninstallation.

---

## Building from Source

Prerequisites: Visual Studio 2022 Build Tools (C++ Desktop workload + Windows 10/11 SDK) and .NET 10 SDK.

```cmd
build.cmd
```

This validates `shaders/InverseToneMap.hlsl` with `fxc.exe`, builds `RadianceHDRCore.dll` with static `/MT` CRT and `RadianceHDRTests.exe`, runs all native tests, publishes a self-contained single-file `dist\RadianceHDR.exe`, and builds both `release\RadianceHDR-Portable-win-x64.zip` and `release\RadianceHDR-Setup-win-x64.exe`.

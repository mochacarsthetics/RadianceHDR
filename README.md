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
  - `HighlightRolloff = 0.65` (earlier knee, because there is only ~1 stop of headroom), `Contrast = 1.05`, `Saturation = 1.02`, `GamutExpansion = 0.30`
  - `BlackFloor = 0.008` (offsets IPS glow), `HuePreservation = 0.85`, `SdrDecodeGamma = 2.20`, `Deband = 0.50`
- **Recommended Setup:**
  - Windows Settings → System → Display → **Use HDR = On**.
  - ASUS Monitor OSD → HDR = **ASUS Gaming HDR** or **Console HDR**.
  - Windows HDR Calibration App → Min `0.20`, Max `283`, Full-Frame `283` (edge-lit: full-frame equals peak).

### 2. Acer Nitro XV275U F3 (`UM.HX5AA.302`)
- **Panel:** 27" 2560×1440 @ 320 Hz Fast IPS Quantum Dot Mini-LED (**1,152 local dimming zones**, **VESA DisplayHDR 1000**)
- **Balanced preset (`presets/Acer_Nitro_XV275U_F3.ini`):** for day use / lit rooms
  - `PeakBrightness = 1000 nits`, `PaperWhite = 180 nits`, `HighlightRolloff = 0.55`
  - `Contrast = 1.03`, `Saturation = 1.00`, `GamutExpansion = 0.25` (the QD panel is already wide-gamut; more oversaturates skin and foliage)
  - `BlackFloor = 0.003`, `HuePreservation = 0.90`, `SdrDecodeGamma = 2.20`, `Deband = 0.40`
- **Night preset (`presets/Acer_Nitro_XV275U_F3_Night.ini`):** for dark rooms, with less blooming around the HUD
  - `PeakBrightness = 800 nits`, `PaperWhite = 130 nits`, `HighlightRolloff = 0.50`, `GamutExpansion = 0.20`, `BlackFloor = 0.002`
- See **[Acer Nitro XV275U — Windows 11 HDR Setup](#acer-nitro-xv275u--windows-11-hdr-setup)** below for the monitor and Windows settings.

### 3. Auto (`Auto_EDID`)
Automatically reads `IDXGIOutput6::GetDesc1()` (`MaxLuminance`, `MinLuminance`) and Windows' `SDRWhiteLevel` for any connected HDR display.

## Acer Nitro XV275U — Windows 11 HDR Setup

These settings get the panel working as intended with Windows 11 HDR, whether or not Radiance HDR is running. OSD menu names can differ slightly between firmware versions.

**1. Cable**
- Use **DisplayPort 1.4**. HDMI 2.0 does not have the bandwidth for 1440p at high refresh with 10-bit HDR, so the signal falls back to lower refresh, lower bit depth or chroma subsampling.

**2. Windows**
- Settings → System → Display → **Use HDR = On** (shortcut: `Win + Alt + B`).
- Same page → **SDR content brightness ≈ 25** for gaming (about 180 nits, which matches the Balanced preset's paper white). Use **≈ 10–15** for night use or colour work (about 120–140 nits). The slider maps to roughly `80 + 4 × value` nits.
- Settings → Display → Color profile / Advanced → **Automatic color management = On** (Windows 11 22H2+). This keeps sRGB desktop apps from being stretched to the panel's wide gamut.
- Run the **Windows HDR Calibration** app (Microsoft Store). For each of the three patterns, move the slider until the pattern **just disappears**. Do **not** type `1000` for Full-Frame: Mini-LED full-screen brightness is far lower than its small-window peak, and over-reporting it makes bright scenes clip and blow out. Save the profile.

**3. Monitor OSD**
- **HDR = Auto**, so the monitor follows the signal. Don't force an HDR picture mode while Windows HDR is off: that stretches an SDR signal and causes the overexposed, blown-out look people report.
- In HDR mode, **brightness is locked** and **local dimming may be locked or set automatically**. That is normal, because the HDR signal drives brightness. If local dimming is adjustable, start with the middle setting. Stronger settings add contrast but also more blooming around bright objects on dark backgrounds.
- Turn off extras that fight HDR: dynamic/adaptive contrast, blue-light filter and black boost changes (leave at default). Overdrive: **Normal**.

**4. Games**
- **Native HDR games:** enable HDR in-game. Set peak to the value from the calibration app and paper white/UI brightness to around 180–200 nits.
- **SDR games:** use **Windows Auto HDR** (DX11/DX12) or the Radiance HDR overlay (any API, borderless windowed). Don't stack both on the same game.

**5. Colour-critical / design work**
- Either keep HDR on with Automatic color management on and SDR content brightness around 10–15, or switch to **SDR + the monitor's sRGB mode** for print or web work where exact sRGB matters. Windows HDR shows SDR apps with the piecewise sRGB curve, which can lift shadows slightly compared with a gamma-2.2 SDR display.

---

## How the HDR Expansion Works

- SDR content is decoded and shown at **Paper White**. Only content above a **knee** (set by *Highlight Boost*) is expanded toward **Peak Brightness**, so midtones, skin and ground stay natural.
- **Scene-adaptive brightness:** the engine measures the average picture level of each captured frame (GPU mip chain, read back without stalling) and smoothly reduces highlight expansion in bright, full-screen scenes such as sunny skies, snow or white menus. This avoids glare and the panel's full-field brightness limiter, and keeps Mini-LED blooming down.
- The overlay keeps at most one frame in flight and only re-presents when the game delivers a new frame, to keep added latency low.

> **Screenshots / OBS:** the overlay window is excluded from capture so it can't capture itself. Screenshots and recordings show the original SDR game, not the HDR overlay.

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

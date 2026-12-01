#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

#include "PresetAndIni.h"

namespace rhdr
{
namespace
{
std::wstring Trim(const std::wstring& s)
{
    size_t start = 0;
    while (start < s.size() && (s[start] == L' ' || s[start] == L'\t' || s[start] == L'\r' || s[start] == L'\n'))
        ++start;
    size_t end = s.size();
    while (end > start && (s[end - 1] == L' ' || s[end - 1] == L'\t' || s[end - 1] == L'\r' || s[end - 1] == L'\n'))
        --end;
    return s.substr(start, end - start);
}

std::wstring Utf8ToWide(const std::string& utf8)
{
    if (utf8.empty())
        return L"";
    int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0)
        return L"";
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), needed);
    return wide;
}

std::string WideToUtf8(const std::wstring& wide)
{
    if (wide.empty())
        return "";
    int needed = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0)
        return "";
    std::string utf8(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), utf8.data(), needed, nullptr, nullptr);
    return utf8;
}
} // namespace

std::wstring IniDocument::GetString(const std::wstring& section, const std::wstring& key, const std::wstring& fallback) const
{
    auto secIt = sections.find(section);
    if (secIt == sections.end())
        return fallback;
    auto keyIt = secIt->second.find(key);
    if (keyIt == secIt->second.end())
        return fallback;
    return keyIt->second;
}

float IniDocument::GetFloat(const std::wstring& section, const std::wstring& key, float fallback) const
{
    std::wstring val = GetString(section, key, L"");
    if (val.empty())
        return fallback;
    try
    {
        return std::stof(val);
    }
    catch (...)
    {
        return fallback;
    }
}

void IniDocument::SetString(const std::wstring& section, const std::wstring& key, const std::wstring& value)
{
    sections[section][key] = value;
}

void IniDocument::SetFloat(const std::wstring& section, const std::wstring& key, float value, int precision)
{
    wchar_t fmt[16]{};
    swprintf_s(fmt, L"%%.%df", std::clamp(precision, 0, 6));
    wchar_t buf[64]{};
    swprintf_s(buf, fmt, value);
    sections[section][key] = buf;
}

RhdrParams DefaultParams()
{
    RhdrParams p{};
    p.peakBrightness = 400.0f;
    p.paperWhite = 160.0f;
    p.highlightRolloff = 0.60f;
    p.contrast = 1.05f;
    p.saturation = 1.03f;
    p.gamutExpansion = 0.35f;
    p.blackFloor = 0.006f;
    p.huePreservation = 0.85f;
    p.sdrDecodeGamma = 2.20f;
    p.deband = 0.50f;
    p.splitScreen = 0.0f;
    p.splitPosition = 0.50f;
    p.calibMode = 0;
    return p;
}

RhdrParams ClampParams(const RhdrParams& in)
{
    RhdrParams p = in;
    p.peakBrightness = std::clamp(p.peakBrightness, 150.0f, 4000.0f);
    p.paperWhite = std::clamp(p.paperWhite, 60.0f, std::min(600.0f, p.peakBrightness));
    p.highlightRolloff = std::clamp(p.highlightRolloff, 0.0f, 1.0f);
    p.contrast = std::clamp(p.contrast, 0.50f, 1.80f);
    p.saturation = std::clamp(p.saturation, 0.0f, 2.0f);
    p.gamutExpansion = std::clamp(p.gamutExpansion, 0.0f, 1.0f);
    p.blackFloor = std::clamp(p.blackFloor, 0.0f, 0.05f);
    p.huePreservation = std::clamp(p.huePreservation, 0.0f, 1.0f);
    p.sdrDecodeGamma = std::clamp(p.sdrDecodeGamma, 1.80f, 2.60f);
    p.deband = std::clamp(p.deband, 0.0f, 1.0f);
    p.splitScreen = (p.splitScreen >= 0.5f) ? 1.0f : 0.0f;
    p.splitPosition = std::clamp(p.splitPosition, 0.0f, 1.0f);
    p.calibMode = std::clamp(p.calibMode, 0, 3);
    return p;
}

RhdrParams BuildAutoEdidParams(const RhdrDisplayInfo& display)
{
    RhdrParams p = DefaultParams();
    float edidMax = display.maxLuminance > 150.0f ? display.maxLuminance : 350.0f;
    float sdrWhite = display.sdrWhiteLevelNits >= 80.0f ? display.sdrWhiteLevelNits : 140.0f;
    p.peakBrightness = edidMax;
    p.paperWhite = std::clamp(std::max(sdrWhite, edidMax * 0.25f), 120.0f, std::min(260.0f, edidMax * 0.60f));
    p.highlightRolloff = edidMax >= 700.0f ? 0.55f : 0.65f; // less headroom -> earlier knee
    p.blackFloor = display.minLuminance <= 0.05f ? 0.004f : 0.008f;
    return ClampParams(p);
}

bool LoadIniFile(const std::wstring& path, IniDocument& outDoc)
{
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open())
        return false;

    std::string raw((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    // Strip UTF-8 BOM if present
    if (raw.size() >= 3 && static_cast<unsigned char>(raw[0]) == 0xEF &&
        static_cast<unsigned char>(raw[1]) == 0xBB && static_cast<unsigned char>(raw[2]) == 0xBF)
    {
        raw.erase(0, 3);
    }

    std::wstringstream ss(Utf8ToWide(raw));
    std::wstring line;
    std::wstring currentSection = L"General";

    while (std::getline(ss, line))
    {
        std::wstring t = Trim(line);
        if (t.empty() || t[0] == L';' || t[0] == L'#')
            continue;

        if (t.front() == L'[' && t.back() == L']' && t.size() >= 2)
        {
            currentSection = Trim(t.substr(1, t.size() - 2));
            outDoc.sections[currentSection];
            continue;
        }

        size_t eq = t.find(L'=');
        if (eq == std::wstring::npos)
            continue;

        std::wstring key = Trim(t.substr(0, eq));
        std::wstring val = Trim(t.substr(eq + 1));
        if (!key.empty())
            outDoc.sections[currentSection][key] = val;
    }
    return true;
}

bool SaveIniFile(const std::wstring& path, const IniDocument& doc)
{
    std::wstringstream ss;
    for (const auto& [section, kv] : doc.sections)
    {
        ss << L"[" << section << L"]\n";
        for (const auto& [key, value] : kv)
            ss << key << L"=" << value << L"\n";
        ss << L"\n";
    }

    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file.is_open())
        return false;

    std::string utf8 = WideToUtf8(ss.str());
    file.write(utf8.data(), static_cast<std::streamsize>(utf8.size()));
    return file.good();
}

void WriteParamsToIniSection(IniDocument& doc, const std::wstring& section, const RhdrParams& raw)
{
    RhdrParams p = ClampParams(raw);
    doc.SetFloat(section, L"PeakBrightness", p.peakBrightness, 1);
    doc.SetFloat(section, L"PaperWhite", p.paperWhite, 1);
    doc.SetFloat(section, L"HighlightRolloff", p.highlightRolloff, 2);
    doc.SetFloat(section, L"Contrast", p.contrast, 2);
    doc.SetFloat(section, L"Saturation", p.saturation, 2);
    doc.SetFloat(section, L"GamutExpansion", p.gamutExpansion, 2);
    doc.SetFloat(section, L"BlackFloor", p.blackFloor, 3);
    doc.SetFloat(section, L"HuePreservation", p.huePreservation, 2);
    doc.SetFloat(section, L"SdrDecodeGamma", p.sdrDecodeGamma, 2);
    doc.SetFloat(section, L"Deband", p.deband, 2);
}

RhdrParams ReadParamsFromIniSection(const IniDocument& doc, const std::wstring& section, const RhdrParams& defaults)
{
    RhdrParams p = defaults;
    p.peakBrightness = doc.GetFloat(section, L"PeakBrightness", defaults.peakBrightness);
    p.paperWhite = doc.GetFloat(section, L"PaperWhite", defaults.paperWhite);
    p.highlightRolloff = doc.GetFloat(section, L"HighlightRolloff", defaults.highlightRolloff);
    p.contrast = doc.GetFloat(section, L"Contrast", defaults.contrast);
    p.saturation = doc.GetFloat(section, L"Saturation", defaults.saturation);
    p.gamutExpansion = doc.GetFloat(section, L"GamutExpansion", defaults.gamutExpansion);
    p.blackFloor = doc.GetFloat(section, L"BlackFloor", defaults.blackFloor);
    p.huePreservation = doc.GetFloat(section, L"HuePreservation", defaults.huePreservation);
    p.sdrDecodeGamma = doc.GetFloat(section, L"SdrDecodeGamma", defaults.sdrDecodeGamma);
    p.deband = doc.GetFloat(section, L"Deband", defaults.deband);
    return ClampParams(p);
}

bool LoadPresetFile(const std::wstring& path, PresetDefinition& outPreset)
{
    IniDocument doc;
    if (!LoadIniFile(path, doc))
        return false;

    outPreset.id = doc.GetString(L"Metadata", L"Id", L"");
    outPreset.name = doc.GetString(L"Metadata", L"Name", outPreset.id);
    outPreset.subtitle = doc.GetString(L"Metadata", L"Subtitle", L"");
    outPreset.panelType = doc.GetString(L"Metadata", L"PanelType", L"");
    outPreset.dimmingInfo = doc.GetString(L"Metadata", L"DimmingInfo", L"");
    outPreset.calibrationNotes = doc.GetString(L"Metadata", L"CalibrationNotes", L"");
    outPreset.params = ReadParamsFromIniSection(doc, L"Parameters", DefaultParams());
    return !outPreset.id.empty();
}
} // namespace rhdr

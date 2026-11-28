#pragma once

#include "RadianceHDRCore.h"
#include <map>
#include <string>

namespace rhdr
{
struct PresetDefinition
{
    std::wstring id;
    std::wstring name;
    std::wstring subtitle;
    std::wstring panelType;
    std::wstring dimmingInfo;
    std::wstring calibrationNotes;
    RhdrParams params{};
};

struct IniDocument
{
    // section -> (key -> value)
    std::map<std::wstring, std::map<std::wstring, std::wstring>> sections;

    std::wstring GetString(const std::wstring& section, const std::wstring& key, const std::wstring& fallback = L"") const;
    float GetFloat(const std::wstring& section, const std::wstring& key, float fallback) const;
    void SetString(const std::wstring& section, const std::wstring& key, const std::wstring& value);
    void SetFloat(const std::wstring& section, const std::wstring& key, float value, int precision = 3);
};

RhdrParams DefaultParams();
RhdrParams ClampParams(const RhdrParams& p);
RhdrParams BuildAutoEdidParams(const RhdrDisplayInfo& display);

bool LoadIniFile(const std::wstring& path, IniDocument& outDoc);
bool SaveIniFile(const std::wstring& path, const IniDocument& doc);

bool LoadPresetFile(const std::wstring& path, PresetDefinition& outPreset);
void WriteParamsToIniSection(IniDocument& doc, const std::wstring& section, const RhdrParams& params);
RhdrParams ReadParamsFromIniSection(const IniDocument& doc, const std::wstring& section, const RhdrParams& defaults);
} // namespace rhdr

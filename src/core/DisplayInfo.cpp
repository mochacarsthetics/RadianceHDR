#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <map>
#include <vector>

#include "DisplayInfo.h"

using Microsoft::WRL::ComPtr;

namespace rhdr
{
namespace
{
std::wstring ToLower(std::wstring s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return s;
}

bool ContainsInsensitive(const std::wstring& haystack, const wchar_t* needle)
{
    return ToLower(haystack).find(ToLower(needle)) != std::wstring::npos;
}

struct TargetDisplayMeta
{
    std::wstring friendlyName;
    std::wstring pnpId;
    float sdrWhiteNits = 80.0f;
    bool hdrSupported = false;
    bool hdrActive = false;
};

void QueryDisplayConfigMetadata(std::map<std::wstring, TargetDisplayMeta>& outByGdiDevice)
{
    UINT32 pathCount = 0;
    UINT32 modeCount = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS || pathCount == 0)
        return;

    std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr) != ERROR_SUCCESS)
        return;

    for (UINT32 i = 0; i < pathCount; ++i)
    {
        const auto& p = paths[i];

        DISPLAYCONFIG_SOURCE_DEVICE_NAME srcName{};
        srcName.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        srcName.header.size = sizeof(srcName);
        srcName.header.adapterId = p.sourceInfo.adapterId;
        srcName.header.id = p.sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&srcName.header) != ERROR_SUCCESS)
            continue;

        TargetDisplayMeta meta;

        DISPLAYCONFIG_TARGET_DEVICE_NAME tgtName{};
        tgtName.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        tgtName.header.size = sizeof(tgtName);
        tgtName.header.adapterId = p.targetInfo.adapterId;
        tgtName.header.id = p.targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&tgtName.header) == ERROR_SUCCESS)
        {
            meta.friendlyName = tgtName.monitorFriendlyDeviceName;
            meta.pnpId = DecodeEdidPnpId(tgtName.edidManufactureId, tgtName.edidProductCodeId);
        }

        DISPLAYCONFIG_SDR_WHITE_LEVEL sdrWhite{};
        sdrWhite.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL;
        sdrWhite.header.size = sizeof(sdrWhite);
        sdrWhite.header.adapterId = p.targetInfo.adapterId;
        sdrWhite.header.id = p.targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&sdrWhite.header) == ERROR_SUCCESS && sdrWhite.SDRWhiteLevel > 0)
        {
            meta.sdrWhiteNits = static_cast<float>(sdrWhite.SDRWhiteLevel) * 80.0f / 1000.0f;
        }

        DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO advColor{};
        advColor.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO;
        advColor.header.size = sizeof(advColor);
        advColor.header.adapterId = p.targetInfo.adapterId;
        advColor.header.id = p.targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&advColor.header) == ERROR_SUCCESS)
        {
            meta.hdrSupported = advColor.advancedColorSupported != 0;
            meta.hdrActive = advColor.advancedColorEnabled != 0;
        }

        outByGdiDevice[srcName.viewGdiDeviceName] = meta;
    }
}
} // namespace

std::wstring DecodeEdidPnpId(uint16_t edidManufactureId, uint16_t edidProductCodeId)
{
    // EDID bytes 8-9 are big-endian packed 5-bit ASCII (bit 14..10, 9..5, 4..0).
    // Windows stores those two bytes in little-endian uint16_t, so byte-swap first.
    const uint16_t mfgBe = static_cast<uint16_t>((edidManufactureId >> 8) | (edidManufactureId << 8));
    const wchar_t c1 = static_cast<wchar_t>('A' - 1 + ((mfgBe >> 10) & 0x1F));
    const wchar_t c2 = static_cast<wchar_t>('A' - 1 + ((mfgBe >> 5) & 0x1F));
    const wchar_t c3 = static_cast<wchar_t>('A' - 1 + (mfgBe & 0x1F));

    auto validChar = [](wchar_t c) { return c >= L'A' && c <= L'Z'; };
    if (!validChar(c1) || !validChar(c2) || !validChar(c3))
        return L"";

    // Product code bytes 10-11 are already little-endian in EDID and represent the 4-hex suffix.
    wchar_t buf[16]{};
    swprintf_s(buf, L"%c%c%c%04X", c1, c2, c3, static_cast<unsigned int>(edidProductCodeId));
    return buf;
}

std::wstring MatchDisplayPreset(const std::wstring& pnpId, const std::wstring& friendlyName)
{
    if (ContainsInsensitive(pnpId, L"AUS27EF") || ContainsInsensitive(friendlyName, L"VG27AQ3A"))
        return L"ASUS_TUF_VG27AQ3A";

    if (ContainsInsensitive(friendlyName, L"XV275U") ||
        ContainsInsensitive(friendlyName, L"XV275") ||
        ContainsInsensitive(friendlyName, L"UM.HX5AA.302"))
        return L"Acer_Nitro_XV275U_F3";

    return L"Auto_EDID";
}

std::vector<RhdrDisplayInfo> EnumerateDisplays()
{
    std::vector<RhdrDisplayInfo> result;

    std::map<std::wstring, TargetDisplayMeta> metaMap;
    QueryDisplayConfigMetadata(metaMap);

    ComPtr<IDXGIFactory6> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
        return result;

    for (UINT a = 0;; ++a)
    {
        ComPtr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(a, &adapter) == DXGI_ERROR_NOT_FOUND)
            break;

        DXGI_ADAPTER_DESC1 adDesc{};
        if (SUCCEEDED(adapter->GetDesc1(&adDesc)) && (adDesc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
            continue;

        for (UINT o = 0;; ++o)
        {
            ComPtr<IDXGIOutput> output;
            if (adapter->EnumOutputs(o, &output) == DXGI_ERROR_NOT_FOUND)
                break;

            ComPtr<IDXGIOutput6> output6;
            if (FAILED(output.As(&output6)))
                continue;

            DXGI_OUTPUT_DESC1 desc{};
            if (FAILED(output6->GetDesc1(&desc)))
                continue;

            RhdrDisplayInfo info{};
            wcsncpy_s(info.deviceName, desc.DeviceName, _TRUNCATE);
            info.left = desc.DesktopCoordinates.left;
            info.top = desc.DesktopCoordinates.top;
            info.width = desc.DesktopCoordinates.right - desc.DesktopCoordinates.left;
            info.height = desc.DesktopCoordinates.bottom - desc.DesktopCoordinates.top;
            info.bitsPerColor = static_cast<int32_t>(desc.BitsPerColor);
            info.minLuminance = desc.MinLuminance;
            info.maxLuminance = desc.MaxLuminance;
            info.maxFullFrameLuminance = desc.MaxFullFrameLuminance;
            info.hdrActive = (desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020) ? 1 : 0;
            info.hdrSupported = info.hdrActive;
            info.sdrWhiteLevelNits = 80.0f;
            info.redPrimary[0] = desc.RedPrimary[0];
            info.redPrimary[1] = desc.RedPrimary[1];
            info.greenPrimary[0] = desc.GreenPrimary[0];
            info.greenPrimary[1] = desc.GreenPrimary[1];
            info.bluePrimary[0] = desc.BluePrimary[0];
            info.bluePrimary[1] = desc.BluePrimary[1];
            info.whitePoint[0] = desc.WhitePoint[0];
            info.whitePoint[1] = desc.WhitePoint[1];
            info.isPrimary = (info.left == 0 && info.top == 0) ? 1 : 0;

            auto it = metaMap.find(desc.DeviceName);
            if (it != metaMap.end())
            {
                wcsncpy_s(info.friendlyName, it->second.friendlyName.c_str(), _TRUNCATE);
                wcsncpy_s(info.pnpId, it->second.pnpId.c_str(), _TRUNCATE);
                info.sdrWhiteLevelNits = it->second.sdrWhiteNits;
                if (it->second.hdrSupported)
                    info.hdrSupported = 1;
                if (it->second.hdrActive)
                    info.hdrActive = 1;
            }
            else
            {
                wcsncpy_s(info.friendlyName, desc.DeviceName, _TRUNCATE);
            }

            std::wstring presetId = MatchDisplayPreset(info.pnpId, info.friendlyName);
            wcsncpy_s(info.matchedPresetId, presetId.c_str(), _TRUNCATE);
            result.push_back(info);
        }
    }

    return result;
}
} // namespace rhdr

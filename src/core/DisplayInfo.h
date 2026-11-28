#pragma once

#include "RadianceHDRCore.h"
#include <string>
#include <vector>

namespace rhdr
{
/// Decodes raw EDID ManufactureId + ProductCodeId into a 7-char PNP ID (e.g. "AUS27EF").
std::wstring DecodeEdidPnpId(uint16_t edidManufactureId, uint16_t edidProductCodeId);

/// Matches a monitor PNP ID / friendly name to a calibrated preset ID ("ASUS_TUF_VG27AQ3A",
/// "Acer_Nitro_XV275U_F3", or "Auto_EDID").
std::wstring MatchDisplayPreset(const std::wstring& pnpId, const std::wstring& friendlyName);

/// Enumerates active displays via DXGI 1.6 and QueryDisplayConfig.
std::vector<RhdrDisplayInfo> EnumerateDisplays();
} // namespace rhdr

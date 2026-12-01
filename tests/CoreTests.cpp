#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <cassert>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

#include "DisplayInfo.h"
#include "PresetAndIni.h"
#include "RadianceHDRCore.h"

using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

namespace
{
bool Approx(float a, float b, float eps = 0.001f)
{
    return std::fabs(a - b) <= eps;
}

#define CHECK(cond)                                                                           \
    do                                                                                        \
    {                                                                                         \
        if (!(cond))                                                                          \
        {                                                                                     \
            std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond);            \
            return 1;                                                                         \
        }                                                                                     \
    } while (0)
} // namespace

int main()
{
    std::printf("=== RadianceHDR Core Tests ===\n");

    // 1. EDID PNP ID decoding
    {
        std::wstring asusPnp = rhdr::DecodeEdidPnpId(0xB306, 0x27EF);
        CHECK(asusPnp == L"AUS27EF");
        std::wstring acerPnp = rhdr::DecodeEdidPnpId(0x7204, 0x1234);
        CHECK(acerPnp == L"ACR1234");
        std::printf("[PASS] EDID PNP ID decoding (AUS27EF, ACR1234)\n");
    }

    // 2. Display preset auto-matching
    {
        CHECK(rhdr::MatchDisplayPreset(L"AUS27EF", L"Generic PnP Monitor") == L"ASUS_TUF_VG27AQ3A");
        CHECK(rhdr::MatchDisplayPreset(L"AUS0000", L"ASUS VG27AQ3A") == L"ASUS_TUF_VG27AQ3A");
        CHECK(rhdr::MatchDisplayPreset(L"ACR1234", L"Nitro XV275U F3") == L"Acer_Nitro_XV275U_F3");
        CHECK(rhdr::MatchDisplayPreset(L"ACR9999", L"Acer XV275U") == L"Acer_Nitro_XV275U_F3");
        CHECK(rhdr::MatchDisplayPreset(L"DEL1234", L"Dell U2723QE") == L"Auto_EDID");
        std::printf("[PASS] Monitor preset auto-matching\n");
    }

    // 3. Load calibrated preset files
    fs::path root = fs::path(RHDR_SOURCE_DIR);
    {
        rhdr::PresetDefinition asus;
        CHECK(rhdr::LoadPresetFile((root / "presets" / "ASUS_TUF_VG27AQ3A.ini").wstring(), asus));
        CHECK(asus.id == L"ASUS_TUF_VG27AQ3A");
        CHECK(Approx(asus.params.peakBrightness, 283.0f));
        CHECK(Approx(asus.params.paperWhite, 140.0f));
        CHECK(Approx(asus.params.highlightRolloff, 0.65f));
        CHECK(Approx(asus.params.blackFloor, 0.008f));
        CHECK(Approx(asus.params.sdrDecodeGamma, 2.20f));

        rhdr::PresetDefinition acer;
        CHECK(rhdr::LoadPresetFile((root / "presets" / "Acer_Nitro_XV275U_F3.ini").wstring(), acer));
        CHECK(acer.id == L"Acer_Nitro_XV275U_F3");
        CHECK(Approx(acer.params.peakBrightness, 1000.0f));
        CHECK(Approx(acer.params.paperWhite, 180.0f));
        CHECK(Approx(acer.params.highlightRolloff, 0.55f));
        CHECK(Approx(acer.params.blackFloor, 0.003f));
        CHECK(Approx(acer.params.huePreservation, 0.90f));

        rhdr::PresetDefinition acerNight;
        CHECK(rhdr::LoadPresetFile((root / "presets" / "Acer_Nitro_XV275U_F3_Night.ini").wstring(), acerNight));
        CHECK(acerNight.id == L"Acer_Nitro_XV275U_F3_Night");
        CHECK(Approx(acerNight.params.peakBrightness, 800.0f));
        CHECK(Approx(acerNight.params.paperWhite, 130.0f));
        CHECK(acerNight.params.paperWhite < acer.params.paperWhite);
        std::printf("[PASS] Calibrated presets loaded (ASUS VG27AQ3A, Acer Nitro XV275U F3 + Night)\n");
    }

    // 4. INI save/load round-trip with per-game profile
    {
        fs::path tmpIni = fs::temp_directory_path() / "radiance_hdr_test.ini";
        rhdr::IniDocument outDoc;
        outDoc.SetString(L"General", L"Theme", L"Night");
        RhdrParams p = rhdr::DefaultParams();
        p.peakBrightness = 1000.0f;
        p.paperWhite = 220.0f;
        p.gamutExpansion = 0.45f;
        rhdr::WriteParamsToIniSection(outDoc, L"Game:Overwatch", p);
        CHECK(rhdr::SaveIniFile(tmpIni.wstring(), outDoc));

        rhdr::IniDocument inDoc;
        CHECK(rhdr::LoadIniFile(tmpIni.wstring(), inDoc));
        CHECK(inDoc.GetString(L"General", L"Theme") == L"Night");
        RhdrParams loaded = rhdr::ReadParamsFromIniSection(inDoc, L"Game:Overwatch", rhdr::DefaultParams());
        CHECK(Approx(loaded.peakBrightness, 1000.0f));
        CHECK(Approx(loaded.paperWhite, 220.0f));
        CHECK(Approx(loaded.gamutExpansion, 0.45f));
        fs::remove(tmpIni);
        std::printf("[PASS] INI round-trip and per-game profile persistence\n");
    }

    // 5. Parameter clamping edge cases
    {
        RhdrParams bad{};
        bad.peakBrightness = 50.0f;
        bad.paperWhite = 900.0f;
        bad.contrast = 9.0f;
        bad.blackFloor = -1.0f;
        bad.sdrDecodeGamma = 0.5f;
        RhdrParams clamped = rhdr::ClampParams(bad);
        CHECK(clamped.peakBrightness >= 150.0f);
        CHECK(clamped.paperWhite <= clamped.peakBrightness);
        CHECK(clamped.contrast <= 1.80f);
        CHECK(clamped.blackFloor >= 0.0f);
        CHECK(clamped.sdrDecodeGamma >= 1.80f);
        std::printf("[PASS] Parameter clamping\n");
    }

    // 6. Runtime HLSL compilation check via D3DCompileFromFile
    {
        std::wstring shaderPath = (root / "shaders" / "InverseToneMap.hlsl").wstring();
        ComPtr<ID3DBlob> vsBlob, psBlob, errBlob;
        UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;

        HRESULT hrVs = D3DCompileFromFile(shaderPath.c_str(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
                                          "VSMain", "vs_5_0", flags, 0, &vsBlob, &errBlob);
        if (FAILED(hrVs) && errBlob)
            std::fprintf(stderr, "VS error: %.*s\n", static_cast<int>(errBlob->GetBufferSize()),
                         static_cast<const char*>(errBlob->GetBufferPointer()));
        CHECK(SUCCEEDED(hrVs));

        errBlob.Reset();
        HRESULT hrPs = D3DCompileFromFile(shaderPath.c_str(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
                                          "PSMain", "ps_5_0", flags, 0, &psBlob, &errBlob);
        if (FAILED(hrPs) && errBlob)
            std::fprintf(stderr, "PS error: %.*s\n", static_cast<int>(errBlob->GetBufferSize()),
                         static_cast<const char*>(errBlob->GetBufferPointer()));
        CHECK(SUCCEEDED(hrPs));
        std::printf("[PASS] HLSL runtime compilation (VSMain + PSMain)\n");
    }

    // 7. Live display enumeration smoke check
    {
        RhdrDisplayInfo displays[8]{};
        int count = rhdr_get_displays(displays, 8);
        std::printf("[INFO] Live DXGI/DisplayConfig displays detected: %d\n", count);
        for (int i = 0; i < count; ++i)
        {
            std::wprintf(L"  Display %d: '%s' PNP='%s' MatchedPreset='%s' %dx%d HDR_Supp=%d HDR_On=%d MaxNits=%.1f SDRWhite=%.1f\n",
                         i, displays[i].friendlyName, displays[i].pnpId, displays[i].matchedPresetId,
                         displays[i].width, displays[i].height,
                         displays[i].hdrSupported, displays[i].hdrActive,
                         displays[i].maxLuminance, displays[i].sdrWhiteLevelNits);
        }
    }

    std::printf("=== All Core Tests Passed ===\n");
    return 0;
}

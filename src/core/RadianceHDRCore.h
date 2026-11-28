#pragma once

#include <stdint.h>

#ifdef RHDR_BUILD_DLL
#define RHDR_API __declspec(dllexport)
#else
#define RHDR_API __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

#pragma pack(push, 8)

typedef struct RhdrParams
{
    float peakBrightness;
    float paperWhite;
    float highlightRolloff;
    float contrast;
    float saturation;
    float gamutExpansion;
    float blackFloor;
    float huePreservation;
    float sdrDecodeGamma;
    float deband;
    float splitScreen;
    float splitPosition;
    int32_t calibMode; // 0=Live, 1=WhiteClip, 2=BlackFloor, 3=DebandGradient
} RhdrParams;

typedef struct RhdrDisplayInfo
{
    wchar_t deviceName[64];
    wchar_t friendlyName[128];
    wchar_t pnpId[32];
    wchar_t matchedPresetId[64];
    int32_t left;
    int32_t top;
    int32_t width;
    int32_t height;
    int32_t hdrSupported;
    int32_t hdrActive;
    float minLuminance;
    float maxLuminance;
    float maxFullFrameLuminance;
    float sdrWhiteLevelNits;
    int32_t bitsPerColor;
    float redPrimary[2];
    float greenPrimary[2];
    float bluePrimary[2];
    float whitePoint[2];
    int32_t isPrimary;
} RhdrDisplayInfo;

typedef struct RhdrWindowEntry
{
    uint64_t hwnd;
    wchar_t title[256];
    int32_t width;
    int32_t height;
} RhdrWindowEntry;

typedef struct RhdrEngineStatus
{
    int32_t active;
    int32_t calibMode;
    uint64_t targetHwnd;
    float fps;
    int32_t shaderOk;
    wchar_t lastError[512];
    wchar_t targetTitle[256];
} RhdrEngineStatus;

#pragma pack(pop)

RHDR_API void* rhdr_create(const wchar_t* shaderPath);
RHDR_API void rhdr_destroy(void* handle);

RHDR_API int32_t rhdr_get_displays(RhdrDisplayInfo* outList, int32_t maxCount);
RHDR_API int32_t rhdr_list_windows(RhdrWindowEntry* outList, int32_t maxCount);
RHDR_API int32_t rhdr_get_foreground_window(RhdrWindowEntry* outWin);

RHDR_API void rhdr_set_params(void* handle, const RhdrParams* params);
RHDR_API void rhdr_set_ui_hwnd(void* handle, uint64_t uiHwnd);

RHDR_API int32_t rhdr_start_window(void* handle, uint64_t targetHwnd);
RHDR_API int32_t rhdr_start_calibration(void* handle, int32_t displayIndex, int32_t calibMode);
RHDR_API void rhdr_stop(void* handle);

RHDR_API int32_t rhdr_reload_shader(void* handle, const wchar_t* shaderPath, wchar_t* errBuf, int32_t errBufChars);
RHDR_API void rhdr_get_status(void* handle, RhdrEngineStatus* outStatus);

#ifdef __cplusplus
}
#endif

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define RHDR_BUILD_DLL
#include <windows.h>
#include <dwmapi.h>
#include <algorithm>
#include <cstring>
#include <vector>

#include "DisplayInfo.h"
#include "HdrOverlay.h"
#include "RadianceHDRCore.h"

namespace
{
struct WindowEnumCtx
{
    std::vector<RhdrWindowEntry> entries;
    int maxCount = 0;
    DWORD selfPid = 0;
};

BOOL CALLBACK EnumWindowsProc(HWND hwnd, LPARAM lParam)
{
    auto* ctx = reinterpret_cast<WindowEnumCtx*>(lParam);
    if (static_cast<int>(ctx->entries.size()) >= ctx->maxCount)
        return FALSE;

    if (!IsWindowVisible(hwnd) || IsIconic(hwnd))
        return TRUE;

    // Never enumerate our own process windows; also never open handles to other processes.
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == ctx->selfPid)
        return TRUE;

    LONG exStyle = GetWindowLongW(hwnd, GWL_EXSTYLE);
    if (exStyle & WS_EX_TOOLWINDOW)
        return TRUE;

    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)
        return TRUE;

    wchar_t title[256]{};
    int len = GetWindowTextW(hwnd, title, 256);
    if (len <= 0)
        return TRUE;

    RECT rc{};
    if (!GetClientRect(hwnd, &rc))
        return TRUE;

    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w < 200 || h < 150)
        return TRUE;

    RhdrWindowEntry entry{};
    entry.hwnd = reinterpret_cast<uint64_t>(hwnd);
    wcsncpy_s(entry.title, title, _TRUNCATE);
    entry.width = w;
    entry.height = h;
    ctx->entries.push_back(entry);
    return TRUE;
}
} // namespace

extern "C" {

RHDR_API void* rhdr_create(const wchar_t* shaderPath)
{
    std::wstring path = shaderPath ? shaderPath : L"shaders\\InverseToneMap.hlsl";
    return new rhdr::HdrOverlay(path);
}

RHDR_API void rhdr_destroy(void* handle)
{
    auto* overlay = static_cast<rhdr::HdrOverlay*>(handle);
    delete overlay;
}

RHDR_API int32_t rhdr_get_displays(RhdrDisplayInfo* outList, int32_t maxCount)
{
    auto displays = rhdr::EnumerateDisplays();
    if (!outList || maxCount <= 0)
        return static_cast<int32_t>(displays.size());

    int count = std::min<int>(maxCount, static_cast<int>(displays.size()));
    for (int i = 0; i < count; ++i)
        outList[i] = displays[i];
    return count;
}

RHDR_API int32_t rhdr_list_windows(RhdrWindowEntry* outList, int32_t maxCount)
{
    if (!outList || maxCount <= 0)
        return 0;

    WindowEnumCtx ctx;
    ctx.maxCount = maxCount;
    ctx.selfPid = GetCurrentProcessId();
    EnumWindows(EnumWindowsProc, reinterpret_cast<LPARAM>(&ctx));

    int count = static_cast<int>(ctx.entries.size());
    for (int i = 0; i < count; ++i)
        outList[i] = ctx.entries[i];
    return count;
}

RHDR_API int32_t rhdr_get_foreground_window(RhdrWindowEntry* outWin)
{
    if (!outWin)
        return 0;

    HWND fg = GetForegroundWindow();
    if (!fg || !IsWindowVisible(fg))
        return 0;

    wchar_t title[256]{};
    if (GetWindowTextW(fg, title, 256) <= 0)
        return 0;

    RECT rc{};
    GetClientRect(fg, &rc);

    *outWin = RhdrWindowEntry{};
    outWin->hwnd = reinterpret_cast<uint64_t>(fg);
    wcsncpy_s(outWin->title, title, _TRUNCATE);
    outWin->width = rc.right - rc.left;
    outWin->height = rc.bottom - rc.top;
    return 1;
}

RHDR_API void rhdr_set_params(void* handle, const RhdrParams* params)
{
    if (!handle || !params)
        return;
    static_cast<rhdr::HdrOverlay*>(handle)->SetParams(*params);
}

RHDR_API void rhdr_set_ui_hwnd(void* handle, uint64_t uiHwnd)
{
    if (!handle)
        return;
    static_cast<rhdr::HdrOverlay*>(handle)->SetUiHwnd(reinterpret_cast<HWND>(uiHwnd));
}

RHDR_API int32_t rhdr_start_window(void* handle, uint64_t targetHwnd)
{
    if (!handle)
        return 0;
    return static_cast<rhdr::HdrOverlay*>(handle)->StartWindow(reinterpret_cast<HWND>(targetHwnd)) ? 1 : 0;
}

RHDR_API int32_t rhdr_start_calibration(void* handle, int32_t displayIndex, int32_t calibMode)
{
    if (!handle)
        return 0;
    return static_cast<rhdr::HdrOverlay*>(handle)->StartCalibration(displayIndex, calibMode) ? 1 : 0;
}

RHDR_API void rhdr_stop(void* handle)
{
    if (!handle)
        return;
    static_cast<rhdr::HdrOverlay*>(handle)->Stop();
}

RHDR_API int32_t rhdr_reload_shader(void* handle, const wchar_t* shaderPath, wchar_t* errBuf, int32_t errBufChars)
{
    if (!handle)
        return 0;
    std::wstring path = shaderPath ? shaderPath : L"";
    std::wstring err;
    bool ok = static_cast<rhdr::HdrOverlay*>(handle)->ReloadShader(path, err);
    if (errBuf && errBufChars > 0)
        wcsncpy_s(errBuf, static_cast<size_t>(errBufChars), err.c_str(), _TRUNCATE);
    return ok ? 1 : 0;
}

RHDR_API void rhdr_get_status(void* handle, RhdrEngineStatus* outStatus)
{
    if (!handle || !outStatus)
        return;
    static_cast<rhdr::HdrOverlay*>(handle)->GetStatus(*outStatus);
}

} // extern "C"

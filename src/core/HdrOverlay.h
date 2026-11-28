#pragma once

#include "RadianceHDRCore.h"
#include <memory>
#include <string>

namespace rhdr
{
class HdrOverlay
{
public:
    explicit HdrOverlay(const std::wstring& shaderPath);
    ~HdrOverlay();

    HdrOverlay(const HdrOverlay&) = delete;
    HdrOverlay& operator=(const HdrOverlay&) = delete;

    void SetParams(const RhdrParams& params);
    void SetUiHwnd(HWND uiHwnd);

    bool StartWindow(HWND targetHwnd);
    bool StartCalibration(int displayIndex, int calibMode);
    void Stop();

    bool ReloadShader(const std::wstring& shaderPath, std::wstring& outError);
    void GetStatus(RhdrEngineStatus& outStatus);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rhdr

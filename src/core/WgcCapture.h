#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <cstdint>
#include <memory>
#include <string>

namespace rhdr
{
class WgcCapture
{
public:
    WgcCapture();
    ~WgcCapture();

    WgcCapture(const WgcCapture&) = delete;
    WgcCapture& operator=(const WgcCapture&) = delete;

    bool Start(ID3D11Device* device, HWND targetHwnd, std::wstring& outError);
    void Stop();

    /// Returns true if a new frame was acquired and copied into *outTexture (owned by WgcCapture).
    bool AcquireLatestFrame(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11Texture2D** outTexture, int& outWidth, int& outHeight);

    HANDLE FrameEvent() const;
    bool IsActive() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rhdr

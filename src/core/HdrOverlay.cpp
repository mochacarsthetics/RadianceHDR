#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <unknwn.h>
#include <winrt/base.h>
#include <d3d11_4.h>
#include <d3dcompiler.h>
#include <dcomp.h>
#include <dxgi1_6.h>
#include <dwmapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "DisplayInfo.h"
#include "HdrOverlay.h"
#include "PresetAndIni.h"
#include "WgcCapture.h"

using Microsoft::WRL::ComPtr;

namespace rhdr
{
namespace
{
struct alignas(16) ShaderConstants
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

    float calibMode;
    float texWidth;
    float texHeight;
    float frameIndex;

    // Engine-internal fields (not part of the public RhdrParams ABI)
    float srcU0;      // UV offset of the client area inside the captured window
    float srcV0;
    float srcUScale;  // UV scale of the client area inside the captured window
    float srcVScale;

    float sceneApl;   // smoothed average picture level (0..1, gamma-encoded)
    float pad0;
    float pad1;
    float pad2;
};

static_assert(sizeof(ShaderConstants) == 96, "Constant buffer must be 96 bytes (6x float4) and match HdrParams in the HLSL.");

const wchar_t* kOverlayClassName = L"RadianceHDROverlayWindowClass";

LRESULT CALLBACK OverlayWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCHITTEST)
        return HTTRANSPARENT;
    if (msg == WM_MOUSEACTIVATE)
        return MA_NOACTIVATE;
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void RegisterOverlayClass()
{
    static std::once_flag once;
    std::call_once(once, []() {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = OverlayWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kOverlayClassName;
        RegisterClassExW(&wc);
    });
}

std::wstring NarrowToWide(const char* s, size_t len)
{
    if (!s || len == 0)
        return L"";
    int needed = MultiByteToWideChar(CP_UTF8, 0, s, static_cast<int>(len), nullptr, 0);
    if (needed <= 0)
        return L"";
    std::wstring w(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, static_cast<int>(len), w.data(), needed);
    return w;
}
} // namespace

struct HdrOverlay::Impl
{
    std::mutex stateMtx;
    std::wstring shaderPath;
    RhdrParams params = DefaultParams();
    HWND uiHwnd = nullptr;

    std::atomic<bool> running{false};
    std::atomic<bool> stopRequested{false};
    std::atomic<bool> shaderReloadRequested{false};
    std::atomic<int> mode{0}; // 0=idle, 1=window, 2=calibration

    HWND targetHwnd = nullptr;
    std::wstring targetTitle;
    int calibDisplayIndex = 0;
    int calibPatternMode = 0;

    std::atomic<float> fps{0.0f};
    std::atomic<bool> shaderOk{false};
    std::wstring lastError;

    std::thread renderThread;

    // D3D11 + DComp objects (owned on renderThread while active)
    HWND overlayHwnd = nullptr;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGIFactory2> dxgiFactory;
    ComPtr<IDXGISwapChain3> swapChain;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<IDCompositionDevice> dcompDevice;
    ComPtr<IDCompositionTarget> dcompTarget;
    ComPtr<IDCompositionVisual> dcompVisual;

    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11Buffer> cbuffer;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11ShaderResourceView> srv;
    ID3D11Texture2D* srvSourceTex = nullptr;

    int scWidth = 0;
    int scHeight = 0;
    bool overlayVisible = false;
    RECT lastOverlayRect{};
    HWND lastInsertAfter = nullptr;

    // Average-picture-level readback (1x1 smallest mip -> staging ring, read one frame late, no GPU stall)
    ComPtr<ID3D11Texture2D> aplStaging[2];
    bool aplPending[2] = {false, false};
    int aplWriteIdx = 0;
    float aplSmoothed = 0.25f;
    std::chrono::steady_clock::time_point aplLastUpdate{};

    explicit Impl(const std::wstring& sp) : shaderPath(sp) {}

    ~Impl()
    {
        StopRenderThread();
    }

    bool CompileShadersFromPath(const std::wstring& path, std::wstring& outErr)
    {
        ComPtr<ID3DBlob> vsBlob, psBlob, errBlob;
        UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;

        HRESULT hr = D3DCompileFromFile(path.c_str(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
                                        "VSMain", "vs_5_0", flags, 0, &vsBlob, &errBlob);
        if (FAILED(hr))
        {
            outErr = errBlob ? NarrowToWide(static_cast<const char*>(errBlob->GetBufferPointer()), errBlob->GetBufferSize())
                             : L"Failed to compile VSMain in shader file.";
            return false;
        }

        errBlob.Reset();
        hr = D3DCompileFromFile(path.c_str(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
                                "PSMain", "ps_5_0", flags, 0, &psBlob, &errBlob);
        if (FAILED(hr))
        {
            outErr = errBlob ? NarrowToWide(static_cast<const char*>(errBlob->GetBufferPointer()), errBlob->GetBufferSize())
                             : L"Failed to compile PSMain in shader file.";
            return false;
        }

        ComPtr<ID3D11VertexShader> newVs;
        ComPtr<ID3D11PixelShader> newPs;
        if (FAILED(device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &newVs)) ||
            FAILED(device->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &newPs)))
        {
            outErr = L"D3D11 shader object creation failed.";
            return false;
        }

        vs = newVs;
        ps = newPs;
        outErr.clear();
        return true;
    }

    bool InitGraphics(std::wstring& outErr)
    {
        RegisterOverlayClass();
        overlayHwnd = CreateWindowExW(
            WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            kOverlayClassName,
            L"RadianceHDR Overlay",
            WS_POPUP,
            0, 0, 1280, 720,
            nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!overlayHwnd)
        {
            outErr = L"CreateWindowExW failed for HDR overlay window.";
            return false;
        }

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

        SetWindowDisplayAffinity(overlayHwnd, WDA_EXCLUDEFROMCAPTURE);

        D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
        UINT createFlags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        D3D_FEATURE_LEVEL achieved{};
        HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, createFlags,
                                       levels, _countof(levels), D3D11_SDK_VERSION,
                                       &device, &achieved, &ctx);
        if (FAILED(hr))
        {
            outErr = L"D3D11CreateDevice failed.";
            return false;
        }

        ComPtr<IDXGIDevice> dxgiDev;
        device.As(&dxgiDev);

        // Default DXGI frame queue is 3 deep. The overlay already sits one capture frame behind
        // the game, so keep at most one frame in flight to minimise added input latency.
        ComPtr<IDXGIDevice1> dxgiDev1;
        if (SUCCEEDED(dxgiDev.As(&dxgiDev1)))
            dxgiDev1->SetMaximumFrameLatency(1);

        ComPtr<IDXGIAdapter> adapter;
        dxgiDev->GetAdapter(&adapter);
        adapter->GetParent(IID_PPV_ARGS(&dxgiFactory));

        hr = DCompositionCreateDevice(dxgiDev.Get(), IID_PPV_ARGS(&dcompDevice));
        if (FAILED(hr))
        {
            outErr = L"DCompositionCreateDevice failed.";
            return false;
        }

        if (FAILED(dcompDevice->CreateTargetForHwnd(overlayHwnd, TRUE, &dcompTarget)) ||
            FAILED(dcompDevice->CreateVisual(&dcompVisual)))
        {
            outErr = L"DirectComposition target/visual setup failed.";
            return false;
        }

        if (!CreateOrResizeSwapChain(1280, 720, outErr))
            return false;

        D3D11_BUFFER_DESC cbDesc{};
        cbDesc.ByteWidth = sizeof(ShaderConstants);
        cbDesc.Usage = D3D11_USAGE_DYNAMIC;
        cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(device->CreateBuffer(&cbDesc, nullptr, &cbuffer)))
        {
            outErr = L"Failed to create shader constant buffer.";
            return false;
        }

        D3D11_SAMPLER_DESC sampDesc{};
        sampDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        if (FAILED(device->CreateSamplerState(&sampDesc, &sampler)))
        {
            outErr = L"Failed to create linear clamp sampler.";
            return false;
        }

        std::wstring sp;
        {
            std::lock_guard<std::mutex> lock(stateMtx);
            sp = shaderPath;
        }

        if (!CompileShadersFromPath(sp, outErr))
        {
            shaderOk.store(false);
            return false;
        }

        shaderOk.store(true);
        return true;
    }

    bool CreateOrResizeSwapChain(int w, int h, std::wstring& outErr)
    {
        if (w <= 0 || h <= 0)
            return false;
        if (swapChain && scWidth == w && scHeight == h)
            return true;

        rtv.Reset();
        if (!swapChain)
        {
            DXGI_SWAP_CHAIN_DESC1 scDesc{};
            scDesc.Width = static_cast<UINT>(w);
            scDesc.Height = static_cast<UINT>(h);
            scDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            scDesc.SampleDesc.Count = 1;
            scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            scDesc.BufferCount = 2;
            scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            scDesc.Scaling = DXGI_SCALING_STRETCH;
            scDesc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

            ComPtr<IDXGISwapChain1> sc1;
            HRESULT hr = dxgiFactory->CreateSwapChainForComposition(device.Get(), &scDesc, nullptr, &sc1);
            if (FAILED(hr) || FAILED(sc1.As(&swapChain)))
            {
                outErr = L"CreateSwapChainForComposition (R16G16B16A16_FLOAT) failed.";
                return false;
            }

            // Linear scRGB color space for Windows DWM HDR composition
            swapChain->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709);
            dcompVisual->SetContent(swapChain.Get());
            dcompTarget->SetRoot(dcompVisual.Get());
            dcompDevice->Commit();
        }
        else
        {
            HRESULT hr = swapChain->ResizeBuffers(2, static_cast<UINT>(w), static_cast<UINT>(h),
                                                  DXGI_FORMAT_R16G16B16A16_FLOAT, 0);
            if (FAILED(hr))
            {
                outErr = L"SwapChain ResizeBuffers failed.";
                return false;
            }
        }

        ComPtr<ID3D11Texture2D> backBuf;
        if (FAILED(swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuf))) ||
            FAILED(device->CreateRenderTargetView(backBuf.Get(), nullptr, &rtv)))
        {
            outErr = L"Failed to create swapchain RTV.";
            return false;
        }

        scWidth = w;
        scHeight = h;
        return true;
    }

    void CleanupGraphics()
    {
        aplStaging[0].Reset();
        aplStaging[1].Reset();
        aplPending[0] = aplPending[1] = false;
        lastOverlayRect = RECT{};
        lastInsertAfter = nullptr;
        srv.Reset();
        srvSourceTex = nullptr;
        sampler.Reset();
        cbuffer.Reset();
        ps.Reset();
        vs.Reset();
        rtv.Reset();
        swapChain.Reset();
        dcompVisual.Reset();
        dcompTarget.Reset();
        dcompDevice.Reset();
        dxgiFactory.Reset();
        ctx.Reset();
        device.Reset();
        if (overlayHwnd)
        {
            DestroyWindow(overlayHwnd);
            overlayHwnd = nullptr;
        }
        scWidth = 0;
        scHeight = 0;
        overlayVisible = false;
    }

    void PumpOverlayMessages()
    {
        MSG msg{};
        while (PeekMessageW(&msg, overlayHwnd, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    void HideOverlay()
    {
        if (overlayVisible && overlayHwnd)
        {
            ShowWindow(overlayHwnd, SW_HIDE);
            overlayVisible = false;
        }
    }

    void PositionOverlay(int x, int y, int w, int h, HWND placeBehindHwnd)
    {
        if (!overlayHwnd)
            return;

        HWND insertAfter = HWND_TOPMOST;
        if (placeBehindHwnd && IsWindow(placeBehindHwnd) && IsWindowVisible(placeBehindHwnd))
            insertAfter = placeBehindHwnd;

        // Skip the SetWindowPos syscall when nothing moved (it ran every frame before).
        RECT rc{x, y, x + w, y + h};
        if (overlayVisible && EqualRect(&rc, &lastOverlayRect) && insertAfter == lastInsertAfter)
            return;

        UINT flags = SWP_NOACTIVATE | SWP_SHOWWINDOW;
        SetWindowPos(overlayHwnd, insertAfter, x, y, w, h, flags);
        lastOverlayRect = rc;
        lastInsertAfter = insertAfter;
        overlayVisible = true;
    }

    // Copy the smallest mip (= frame average) to staging and read the previous copy back without stalling.
    void UpdateSceneApl(ID3D11Texture2D* frameTex)
    {
        if (!frameTex || !srv)
            return;

        D3D11_TEXTURE2D_DESC desc{};
        frameTex->GetDesc(&desc);
        if (desc.MipLevels <= 1 || !(desc.MiscFlags & D3D11_RESOURCE_MISC_GENERATE_MIPS))
            return;

        ctx->GenerateMips(srv.Get());

        if (!aplStaging[0])
        {
            D3D11_TEXTURE2D_DESC sd{};
            sd.Width = 1;
            sd.Height = 1;
            sd.MipLevels = 1;
            sd.ArraySize = 1;
            sd.Format = desc.Format;
            sd.SampleDesc.Count = 1;
            sd.Usage = D3D11_USAGE_STAGING;
            sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(device->CreateTexture2D(&sd, nullptr, &aplStaging[0])) ||
                FAILED(device->CreateTexture2D(&sd, nullptr, &aplStaging[1])))
            {
                aplStaging[0].Reset();
                aplStaging[1].Reset();
                return;
            }
        }

        const UINT lastMip = desc.MipLevels - 1;
        ctx->CopySubresourceRegion(aplStaging[aplWriteIdx].Get(), 0, 0, 0, 0, frameTex, lastMip, nullptr);
        aplPending[aplWriteIdx] = true;

        const int readIdx = aplWriteIdx ^ 1;
        aplWriteIdx = readIdx;
        if (!aplPending[readIdx])
            return;

        D3D11_MAPPED_SUBRESOURCE m{};
        if (ctx->Map(aplStaging[readIdx].Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m) != S_OK)
            return;
        const uint8_t* px = static_cast<const uint8_t*>(m.pData); // B8G8R8A8
        float b = px[0] / 255.0f, g = px[1] / 255.0f, r = px[2] / 255.0f;
        ctx->Unmap(aplStaging[readIdx].Get(), 0);
        aplPending[readIdx] = false;

        float apl = 0.2126f * r + 0.7152f * g + 0.0722f * b;

        // Exponential smoothing (~0.4 s time constant) so scene cuts do not pump brightness.
        auto now = std::chrono::steady_clock::now();
        float dt = aplLastUpdate.time_since_epoch().count() == 0
                       ? 1.0f
                       : std::chrono::duration<float>(now - aplLastUpdate).count();
        aplLastUpdate = now;
        float k = 1.0f - std::exp(-std::clamp(dt, 0.0f, 1.0f) / 0.4f);
        aplSmoothed += (apl - aplSmoothed) * k;
    }

    void RenderThreadMain()
    {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);

        // Work in physical pixels regardless of the host UI's DPI mode, so client rects,
        // DWM frame bounds and WGC frames all agree on scaled / mixed-DPI setups.
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

        std::wstring err;
        if (!InitGraphics(err))
        {
            {
                std::lock_guard<std::mutex> lock(stateMtx);
                lastError = err;
            }
            CleanupGraphics();
            running.store(false);
            winrt::uninit_apartment();
            return;
        }

        WgcCapture capture;
        int curMode = mode.load();
        if (curMode == 1)
        {
            HWND tgt = nullptr;
            {
                std::lock_guard<std::mutex> lock(stateMtx);
                tgt = targetHwnd;
            }
            if (!capture.Start(device.Get(), tgt, err))
            {
                {
                    std::lock_guard<std::mutex> lock(stateMtx);
                    lastError = err;
                }
                CleanupGraphics();
                running.store(false);
                winrt::uninit_apartment();
                return;
            }
        }

        uint64_t frameCounter = 0;
        auto fpsWindowStart = std::chrono::steady_clock::now();
        int fpsFrames = 0;
        RhdrParams lastRenderedParams{};
        bool haveRendered = false;
        auto lastPresent = std::chrono::steady_clock::now();
        float srcRect[4] = {0.0f, 0.0f, 1.0f, 1.0f};

        while (!stopRequested.load())
        {
            PumpOverlayMessages();

            if (shaderReloadRequested.exchange(false))
            {
                std::wstring sp, reloadErr;
                {
                    std::lock_guard<std::mutex> lock(stateMtx);
                    sp = shaderPath;
                }
                bool ok = CompileShadersFromPath(sp, reloadErr);
                shaderOk.store(ok);
                std::lock_guard<std::mutex> lock(stateMtx);
                lastError = reloadErr;
            }

            RhdrParams localParams{};
            HWND localTarget = nullptr;
            HWND localUi = nullptr;
            int localCalibDisp = 0;
            int localCalibMode = 0;
            {
                std::lock_guard<std::mutex> lock(stateMtx);
                localParams = params;
                localTarget = targetHwnd;
                localUi = uiHwnd;
                localCalibDisp = calibDisplayIndex;
                localCalibMode = calibPatternMode;
            }

            curMode = mode.load();
            int renderX = 0, renderY = 0, renderW = 0, renderH = 0;
            bool shouldRender = false;
            ID3D11Texture2D* frameTex = nullptr;
            int texW = 0, texH = 0;
            bool isNewFrame = false;

            if (curMode == 2)
            {
                // Full-monitor calibration pattern mode
                auto displays = EnumerateDisplays();
                if (displays.empty())
                {
                    renderX = 0;
                    renderY = 0;
                    renderW = GetSystemMetrics(SM_CXSCREEN);
                    renderH = GetSystemMetrics(SM_CYSCREEN);
                }
                else
                {
                    int idx = std::clamp(localCalibDisp, 0, static_cast<int>(displays.size()) - 1);
                    renderX = displays[idx].left;
                    renderY = displays[idx].top;
                    renderW = displays[idx].width;
                    renderH = displays[idx].height;
                }
                localParams.calibMode = localCalibMode;
                texW = renderW;
                texH = renderH;
                shouldRender = (renderW > 0 && renderH > 0);
                PositionOverlay(renderX, renderY, renderW, renderH, localUi);
            }
            else if (curMode == 1)
            {
                if (!IsWindow(localTarget))
                {
                    std::lock_guard<std::mutex> lock(stateMtx);
                    lastError = L"Target window was closed.";
                    break;
                }

                HWND fg = GetForegroundWindow();
                bool isTargetFg = (fg == localTarget);
                bool isUiFg = (localUi && fg == localUi);
                if (IsIconic(localTarget) || (!isTargetFg && !isUiFg))
                {
                    HideOverlay();
                    std::this_thread::sleep_for(std::chrono::milliseconds(16));
                    continue;
                }

                RECT clientRc{};
                POINT topLeft{0, 0};
                if (!GetClientRect(localTarget, &clientRc) || !ClientToScreen(localTarget, &topLeft))
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(8));
                    continue;
                }

                renderX = topLeft.x;
                renderY = topLeft.y;
                renderW = clientRc.right - clientRc.left;
                renderH = clientRc.bottom - clientRc.top;
                if (renderW <= 0 || renderH <= 0)
                {
                    HideOverlay();
                    std::this_thread::sleep_for(std::chrono::milliseconds(16));
                    continue;
                }

                // Wait briefly for new WGC frame if event available
                HANDLE ev = capture.FrameEvent();
                if (ev)
                    WaitForSingleObject(ev, 8);

                if (!capture.AcquireLatestFrame(device.Get(), ctx.Get(), &frameTex, texW, texH, &isNewFrame) || !frameTex)
                {
                    if (!capture.IsActive())
                    {
                        std::lock_guard<std::mutex> lock(stateMtx);
                        lastError = L"WGC capture session ended.";
                        break;
                    }
                    continue;
                }

                localParams.calibMode = 0;
                PositionOverlay(renderX, renderY, renderW, renderH, isUiFg ? localUi : nullptr);

                // WGC captures the window's visible frame (title bar + borders included).
                // Map the client area inside it so windowed (non-borderless) games line up.
                srcRect[0] = 0.0f; srcRect[1] = 0.0f; srcRect[2] = 1.0f; srcRect[3] = 1.0f;
                RECT frameRc{};
                if (texW > 0 && texH > 0 && (texW != renderW || texH != renderH) &&
                    SUCCEEDED(DwmGetWindowAttribute(localTarget, DWMWA_EXTENDED_FRAME_BOUNDS, &frameRc, sizeof(frameRc))))
                {
                    int offX = renderX - frameRc.left;
                    int offY = renderY - frameRc.top;
                    if (offX >= 0 && offY >= 0 && offX + renderW <= texW && offY + renderH <= texH)
                    {
                        srcRect[0] = static_cast<float>(offX) / texW;
                        srcRect[1] = static_cast<float>(offY) / texH;
                        srcRect[2] = static_cast<float>(renderW) / texW;
                        srcRect[3] = static_cast<float>(renderH) / texH;
                    }
                }

                // Only re-render when there is something new to show: a fresh game frame, a slider
                // change, a resize, or a slow keep-alive. Previously every loop re-presented.
                bool paramsChanged = !haveRendered || std::memcmp(&localParams, &lastRenderedParams, sizeof(RhdrParams)) != 0;
                bool resized = (renderW != scWidth || renderH != scHeight);
                bool keepAlive = std::chrono::steady_clock::now() - lastPresent > std::chrono::milliseconds(250);
                shouldRender = isNewFrame || paramsChanged || resized || keepAlive;
            }

            if (shouldRender && CreateOrResizeSwapChain(renderW, renderH, err))
            {
                if (frameTex && frameTex != srvSourceTex)
                {
                    srv.Reset();
                    if (SUCCEEDED(device->CreateShaderResourceView(frameTex, nullptr, &srv)))
                        srvSourceTex = frameTex;
                }

                if (curMode == 1 && isNewFrame)
                    UpdateSceneApl(frameTex);

                D3D11_MAPPED_SUBRESOURCE mapped{};
                if (SUCCEEDED(ctx->Map(cbuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
                {
                    auto* cb = static_cast<ShaderConstants*>(mapped.pData);
                    cb->peakBrightness = localParams.peakBrightness;
                    cb->paperWhite = localParams.paperWhite;
                    cb->highlightRolloff = localParams.highlightRolloff;
                    cb->contrast = localParams.contrast;
                    cb->saturation = localParams.saturation;
                    cb->gamutExpansion = localParams.gamutExpansion;
                    cb->blackFloor = localParams.blackFloor;
                    cb->huePreservation = localParams.huePreservation;
                    cb->sdrDecodeGamma = localParams.sdrDecodeGamma;
                    cb->deband = localParams.deband;
                    cb->splitScreen = localParams.splitScreen;
                    cb->splitPosition = localParams.splitPosition;
                    cb->calibMode = static_cast<float>(localParams.calibMode);
                    cb->texWidth = static_cast<float>(texW > 0 ? texW : renderW);
                    cb->texHeight = static_cast<float>(texH > 0 ? texH : renderH);
                    cb->frameIndex = static_cast<float>(frameCounter & 0xFFFF);
                    cb->srcU0 = (curMode == 1) ? srcRect[0] : 0.0f;
                    cb->srcV0 = (curMode == 1) ? srcRect[1] : 0.0f;
                    cb->srcUScale = (curMode == 1) ? srcRect[2] : 1.0f;
                    cb->srcVScale = (curMode == 1) ? srcRect[3] : 1.0f;
                    cb->sceneApl = (curMode == 1) ? aplSmoothed : 0.0f;
                    cb->pad0 = cb->pad1 = cb->pad2 = 0.0f;
                    ctx->Unmap(cbuffer.Get(), 0);
                }

                D3D11_VIEWPORT vp{};
                vp.Width = static_cast<float>(renderW);
                vp.Height = static_cast<float>(renderH);
                vp.MinDepth = 0.0f;
                vp.MaxDepth = 1.0f;

                ID3D11RenderTargetView* rtvPtr = rtv.Get();
                ctx->OMSetRenderTargets(1, &rtvPtr, nullptr);
                ctx->RSSetViewports(1, &vp);
                ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                ctx->IASetInputLayout(nullptr);
                ctx->VSSetShader(vs.Get(), nullptr, 0);
                ctx->PSSetShader(ps.Get(), nullptr, 0);

                ID3D11Buffer* cbPtr = cbuffer.Get();
                ctx->PSSetConstantBuffers(0, 1, &cbPtr);

                ID3D11SamplerState* sampPtr = sampler.Get();
                ctx->PSSetSamplers(0, 1, &sampPtr);

                ID3D11ShaderResourceView* srvPtr = srv.Get();
                ctx->PSSetShaderResources(0, 1, &srvPtr);

                ctx->Draw(3, 0);

                ID3D11ShaderResourceView* nullSrv = nullptr;
                ctx->PSSetShaderResources(0, 1, &nullSrv);

                swapChain->Present(1, 0);
                lastPresent = std::chrono::steady_clock::now();
                lastRenderedParams = localParams;
                haveRendered = true;
                ++frameCounter;
                ++fpsFrames;

                auto now = std::chrono::steady_clock::now();
                double elapsed = std::chrono::duration<double>(now - fpsWindowStart).count();
                if (elapsed >= 0.5)
                {
                    fps.store(static_cast<float>(fpsFrames / elapsed));
                    fpsFrames = 0;
                    fpsWindowStart = now;
                }
            }

            if (curMode == 2)
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }

        capture.Stop();
        CleanupGraphics();
        fps.store(0.0f);
        running.store(false);
        winrt::uninit_apartment();
    }

    void StopRenderThread()
    {
        stopRequested.store(true);
        if (renderThread.joinable())
            renderThread.join();
        stopRequested.store(false);
        mode.store(0);
        running.store(false);
        fps.store(0.0f);
    }
};

HdrOverlay::HdrOverlay(const std::wstring& shaderPath)
    : impl_(std::make_unique<Impl>(shaderPath))
{
}

HdrOverlay::~HdrOverlay() = default;

void HdrOverlay::SetParams(const RhdrParams& params)
{
    std::lock_guard<std::mutex> lock(impl_->stateMtx);
    impl_->params = ClampParams(params);
}

void HdrOverlay::SetUiHwnd(HWND uiHwnd)
{
    std::lock_guard<std::mutex> lock(impl_->stateMtx);
    impl_->uiHwnd = uiHwnd;
}

bool HdrOverlay::StartWindow(HWND targetHwnd)
{
    impl_->StopRenderThread();
    if (!targetHwnd || !IsWindow(targetHwnd))
    {
        std::lock_guard<std::mutex> lock(impl_->stateMtx);
        impl_->lastError = L"Selected target window is invalid.";
        return false;
    }

    wchar_t titleBuf[256]{};
    GetWindowTextW(targetHwnd, titleBuf, 256);

    {
        std::lock_guard<std::mutex> lock(impl_->stateMtx);
        impl_->targetHwnd = targetHwnd;
        impl_->targetTitle = titleBuf;
        impl_->calibPatternMode = 0;
        impl_->lastError.clear();
    }

    impl_->mode.store(1);
    impl_->running.store(true);
    impl_->renderThread = std::thread(&Impl::RenderThreadMain, impl_.get());
    return true;
}

bool HdrOverlay::StartCalibration(int displayIndex, int calibMode)
{
    impl_->StopRenderThread();
    {
        std::lock_guard<std::mutex> lock(impl_->stateMtx);
        impl_->targetHwnd = nullptr;
        impl_->targetTitle = L"Calibration Pattern";
        impl_->calibDisplayIndex = displayIndex;
        impl_->calibPatternMode = std::clamp(calibMode, 1, 3);
        impl_->lastError.clear();
    }

    impl_->mode.store(2);
    impl_->running.store(true);
    impl_->renderThread = std::thread(&Impl::RenderThreadMain, impl_.get());
    return true;
}

void HdrOverlay::Stop()
{
    impl_->StopRenderThread();
}

bool HdrOverlay::ReloadShader(const std::wstring& shaderPath, std::wstring& outError)
{
    {
        std::lock_guard<std::mutex> lock(impl_->stateMtx);
        if (!shaderPath.empty())
            impl_->shaderPath = shaderPath;
    }

    if (impl_->running.load())
    {
        impl_->shaderReloadRequested.store(true);
        for (int i = 0; i < 40 && impl_->shaderReloadRequested.load(); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));

        std::lock_guard<std::mutex> lock(impl_->stateMtx);
        outError = impl_->lastError;
        return impl_->shaderOk.load();
    }

    // Validate compile offline when overlay is idle
    std::wstring pathCopy;
    {
        std::lock_guard<std::mutex> lock(impl_->stateMtx);
        pathCopy = impl_->shaderPath;
    }
    ComPtr<ID3DBlob> vsBlob, psBlob, errBlob;
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;

    if (FAILED(D3DCompileFromFile(pathCopy.c_str(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
                                  "VSMain", "vs_5_0", flags, 0, &vsBlob, &errBlob)))
    {
        outError = errBlob ? NarrowToWide(static_cast<const char*>(errBlob->GetBufferPointer()), errBlob->GetBufferSize())
                           : L"Failed to compile VSMain.";
        impl_->shaderOk.store(false);
        std::lock_guard<std::mutex> lock(impl_->stateMtx);
        impl_->lastError = outError;
        return false;
    }
    errBlob.Reset();
    if (FAILED(D3DCompileFromFile(pathCopy.c_str(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
                                  "PSMain", "ps_5_0", flags, 0, &psBlob, &errBlob)))
    {
        outError = errBlob ? NarrowToWide(static_cast<const char*>(errBlob->GetBufferPointer()), errBlob->GetBufferSize())
                           : L"Failed to compile PSMain.";
        impl_->shaderOk.store(false);
        std::lock_guard<std::mutex> lock(impl_->stateMtx);
        impl_->lastError = outError;
        return false;
    }

    impl_->shaderOk.store(true);
    outError.clear();
    std::lock_guard<std::mutex> lock(impl_->stateMtx);
    impl_->lastError.clear();
    return true;
}

void HdrOverlay::GetStatus(RhdrEngineStatus& outStatus)
{
    outStatus = RhdrEngineStatus{};
    outStatus.active = impl_->running.load() ? 1 : 0;
    outStatus.fps = impl_->fps.load();
    outStatus.shaderOk = impl_->shaderOk.load() ? 1 : 0;

    std::lock_guard<std::mutex> lock(impl_->stateMtx);
    outStatus.calibMode = (impl_->mode.load() == 2) ? impl_->calibPatternMode : 0;
    outStatus.targetHwnd = reinterpret_cast<uint64_t>(impl_->targetHwnd);
    wcsncpy_s(outStatus.lastError, impl_->lastError.c_str(), _TRUNCATE);
    wcsncpy_s(outStatus.targetTitle, impl_->targetTitle.c_str(), _TRUNCATE);
}
} // namespace rhdr

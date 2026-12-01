#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <unknwn.h>
#include <inspectable.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include <atomic>
#include <mutex>

#include "WgcCapture.h"

using Microsoft::WRL::ComPtr;
namespace wgc = winrt::Windows::Graphics::Capture;
namespace wgdx = winrt::Windows::Graphics::DirectX;
namespace wgd3d = winrt::Windows::Graphics::DirectX::Direct3D11;

namespace rhdr
{
namespace
{
template <typename Session>
auto TryDisableCursorImpl(Session& s, int) -> decltype(s.IsCursorCaptureEnabled(false), void())
{
    try { s.IsCursorCaptureEnabled(false); } catch (...) {}
}

template <typename Session>
void TryDisableCursorImpl(Session&, ...)
{
}

template <typename Session>
auto TryDisableBorderImpl(Session& s, int) -> decltype(s.IsBorderRequired(false), void())
{
    try { s.IsBorderRequired(false); } catch (...) {}
}

template <typename Session>
void TryDisableBorderImpl(Session&, ...)
{
}
} // namespace

struct WgcCapture::Impl
{
    std::mutex mtx;
    std::atomic<bool> active{false};
    HANDLE frameEvent = nullptr;

    wgd3d::IDirect3DDevice winrtDevice{nullptr};
    wgc::GraphicsCaptureItem item{nullptr};
    wgc::Direct3D11CaptureFramePool framePool{nullptr};
    wgc::GraphicsCaptureSession session{nullptr};
    winrt::event_token frameToken{};
    winrt::event_token closedToken{};

    winrt::Windows::Graphics::SizeInt32 poolSize{};
    ComPtr<ID3D11Texture2D> gpuCopyTex;
    int copyWidth = 0;
    int copyHeight = 0;

    Impl()
    {
        frameEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    }

    ~Impl()
    {
        StopInternal();
        if (frameEvent)
        {
            CloseHandle(frameEvent);
            frameEvent = nullptr;
        }
    }

    void StopInternal()
    {
        active.store(false);
        std::lock_guard<std::mutex> lock(mtx);
        if (framePool)
        {
            try { framePool.FrameArrived(frameToken); } catch (...) {}
        }
        if (item)
        {
            try { item.Closed(closedToken); } catch (...) {}
        }
        if (session)
        {
            try { session.Close(); } catch (...) {}
            session = nullptr;
        }
        if (framePool)
        {
            try { framePool.Close(); } catch (...) {}
            framePool = nullptr;
        }
        item = nullptr;
        winrtDevice = nullptr;
        gpuCopyTex.Reset();
        copyWidth = 0;
        copyHeight = 0;
    }

    bool EnsureCopyTexture(ID3D11Device* device, int width, int height, DXGI_FORMAT format)
    {
        if (gpuCopyTex && copyWidth == width && copyHeight == height)
            return true;

        gpuCopyTex.Reset();
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<UINT>(width);
        desc.Height = static_cast<UINT>(height);
        desc.MipLevels = 0; // full chain: lets the renderer GenerateMips() to measure average picture level
        desc.ArraySize = 1;
        desc.Format = format;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;

        if (FAILED(device->CreateTexture2D(&desc, nullptr, &gpuCopyTex)))
        {
            // Fallback: single-mip texture (scene-adaptive brightness is then disabled).
            desc.MipLevels = 1;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            desc.MiscFlags = 0;
            if (FAILED(device->CreateTexture2D(&desc, nullptr, &gpuCopyTex)))
                return false;
        }

        copyWidth = width;
        copyHeight = height;
        return true;
    }
};

WgcCapture::WgcCapture() : impl_(std::make_unique<Impl>()) {}
WgcCapture::~WgcCapture() = default;

bool WgcCapture::Start(ID3D11Device* device, HWND targetHwnd, std::wstring& outError)
{
    Stop();
    if (!device || !targetHwnd || !IsWindow(targetHwnd))
    {
        outError = L"Invalid D3D11 device or target window.";
        return false;
    }

    try
    {
        if (!wgc::GraphicsCaptureSession::IsSupported())
        {
            outError = L"Windows Graphics Capture is not supported on this OS build.";
            return false;
        }

        ComPtr<IDXGIDevice> dxgiDevice;
        if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgiDevice))))
        {
            outError = L"Failed to query IDXGIDevice.";
            return false;
        }

        winrt::com_ptr<::IInspectable> inspectableDevice;
        HRESULT hr = CreateDirect3D11DeviceFromDXGIDevice(dxgiDevice.Get(), inspectableDevice.put());
        if (FAILED(hr))
        {
            outError = L"CreateDirect3D11DeviceFromDXGIDevice failed.";
            return false;
        }
        auto winrtDev = inspectableDevice.as<wgd3d::IDirect3DDevice>();

        auto interopFactory = winrt::get_activation_factory<wgc::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
        wgc::GraphicsCaptureItem capItem{nullptr};
        hr = interopFactory->CreateForWindow(
            targetHwnd,
            winrt::guid_of<wgc::GraphicsCaptureItem>(),
            winrt::put_abi(capItem));
        if (FAILED(hr) || !capItem)
        {
            outError = L"Could not create WGC capture item for target window.";
            return false;
        }

        auto sz = capItem.Size();
        if (sz.Width <= 0 || sz.Height <= 0)
        {
            sz.Width = 1280;
            sz.Height = 720;
        }

        auto pool = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(
            winrtDev,
            wgdx::DirectXPixelFormat::B8G8R8A8UIntNormalized,
            2,
            sz);

        auto sess = pool.CreateCaptureSession(capItem);
        TryDisableCursorImpl(sess, 0);
        TryDisableBorderImpl(sess, 0);

        {
            std::lock_guard<std::mutex> lock(impl_->mtx);
            impl_->winrtDevice = winrtDev;
            impl_->item = capItem;
            impl_->framePool = pool;
            impl_->session = sess;
            impl_->poolSize = sz;

            impl_->frameToken = impl_->framePool.FrameArrived([this](auto&&, auto&&) {
                if (impl_->frameEvent)
                    SetEvent(impl_->frameEvent);
            });
            impl_->closedToken = impl_->item.Closed([this](auto&&, auto&&) {
                impl_->active.store(false);
                if (impl_->frameEvent)
                    SetEvent(impl_->frameEvent);
            });
        }

        sess.StartCapture();
        impl_->active.store(true);
        return true;
    }
    catch (const winrt::hresult_error& ex)
    {
        outError = std::wstring(L"WGC error: ") + ex.message().c_str();
        Stop();
        return false;
    }
    catch (...)
    {
        outError = L"Unexpected WGC initialization failure.";
        Stop();
        return false;
    }
}

void WgcCapture::Stop()
{
    impl_->StopInternal();
}

bool WgcCapture::AcquireLatestFrame(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11Texture2D** outTexture, int& outWidth, int& outHeight,
                                    bool* outIsNewFrame)
{
    if (outIsNewFrame)
        *outIsNewFrame = false;
    if (!impl_->active.load() || !device || !ctx)
        return false;

    std::lock_guard<std::mutex> lock(impl_->mtx);
    if (!impl_->framePool)
        return false;

    wgc::Direct3D11CaptureFrame frame{nullptr};
    try
    {
        // Drain to the very latest frame to keep latency minimal (~1 frame).
        while (true)
        {
            auto next = impl_->framePool.TryGetNextFrame();
            if (!next)
                break;
            if (frame)
                frame.Close();
            frame = std::move(next);
        }
    }
    catch (...)
    {
        return false;
    }

    if (!frame)
    {
        if (impl_->gpuCopyTex && impl_->copyWidth > 0 && impl_->copyHeight > 0)
        {
            *outTexture = impl_->gpuCopyTex.Get();
            outWidth = impl_->copyWidth;
            outHeight = impl_->copyHeight;
            return true;
        }
        return false;
    }

    bool copied = false;
    try
    {
        auto contentSize = frame.ContentSize();
        auto surface = frame.Surface();
        auto access = surface.as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();

        ComPtr<ID3D11Texture2D> srcTex;
        if (SUCCEEDED(access->GetInterface(IID_PPV_ARGS(&srcTex))) && srcTex)
        {
            D3D11_TEXTURE2D_DESC srcDesc{};
            srcTex->GetDesc(&srcDesc);

            int w = contentSize.Width > 0 ? std::min<int>(contentSize.Width, static_cast<int>(srcDesc.Width))
                                          : static_cast<int>(srcDesc.Width);
            int h = contentSize.Height > 0 ? std::min<int>(contentSize.Height, static_cast<int>(srcDesc.Height))
                                           : static_cast<int>(srcDesc.Height);

            if (w > 0 && h > 0 && impl_->EnsureCopyTexture(device, w, h, srcDesc.Format))
            {
                D3D11_BOX box{};
                box.left = 0;
                box.top = 0;
                box.front = 0;
                box.right = static_cast<UINT>(w);
                box.bottom = static_cast<UINT>(h);
                box.back = 1;
                ctx->CopySubresourceRegion(impl_->gpuCopyTex.Get(), 0, 0, 0, 0, srcTex.Get(), 0, &box);
                *outTexture = impl_->gpuCopyTex.Get();
                outWidth = w;
                outHeight = h;
                copied = true;
                if (outIsNewFrame)
                    *outIsNewFrame = true;
            }
        }

        if (contentSize.Width > 0 && contentSize.Height > 0 &&
            (contentSize.Width != impl_->poolSize.Width || contentSize.Height != impl_->poolSize.Height))
        {
            impl_->poolSize = contentSize;
            impl_->framePool.Recreate(
                impl_->winrtDevice,
                wgdx::DirectXPixelFormat::B8G8R8A8UIntNormalized,
                2,
                impl_->poolSize);
        }
    }
    catch (...)
    {
        copied = false;
    }

    try { frame.Close(); } catch (...) {}
    return copied;
}

HANDLE WgcCapture::FrameEvent() const
{
    return impl_->frameEvent;
}

bool WgcCapture::IsActive() const
{
    return impl_->active.load();
}
} // namespace rhdr

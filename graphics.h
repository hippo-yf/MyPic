#pragma once
#include "slideshow.h"
#include "viewer.h"
#include <cmath>
#include <d2d1_1.h>
#include <d3d11.h>
#include <dwrite.h>
#include <dxgi1_2.h>
#include <wincodec.h>
#include <wrl/implements.h>
using namespace D2D1;

// Software Direct2D can read the decoder's BGRA storage in place. The lock
// owns the image until Direct2D releases it, even across a navigation event.
class StillLock final
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                          IWICBitmapLock> {
    Picture image;

  public:
    explicit StillLock(Picture source) : image(std::move(source)) {}
    HRESULT STDMETHODCALLTYPE GetSize(UINT *w, UINT *h) override {
        if (!w || !h)
            return E_POINTER;
        *w = image->width;
        *h = image->height;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetStride(UINT *stride) override {
        if (!stride)
            return E_POINTER;
        *stride = image->width * 4;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDataPointer(UINT *size, BYTE **data) override {
        if (!size || !data)
            return E_POINTER;
        auto &bytes = image->frames.front().pixels;
        *size = UINT(bytes.size());
        *data = bytes.data();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPixelFormat(WICPixelFormatGUID *format) override {
        if (!format)
            return E_POINTER;
        *format = GUID_WICPixelFormat32bppPBGRA;
        return S_OK;
    }
};

struct Graphics {
    ComPtr<IDXGISwapChain1> swap;
    ComPtr<ID2D1RenderTarget> dc;
    ComPtr<ID2D1DeviceContext> accelerated;
    ComPtr<ID2D1HwndRenderTarget> compact;
    ComPtr<ID2D1DCRenderTarget> clipped;
    ComPtr<ID2D1Bitmap1> target;
    ComPtr<ID2D1Bitmap> bitmap;
    ComPtr<ID2D1Bitmap> detail;
    ComPtr<ID2D1BitmapBrush> checker;
    ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<IDWriteFactory> fonts;
    ComPtr<IDWriteTextFormat> body, infoSmall, badge, icons;
    UINT width = 0, height = 0;
    bool gpuRequested = false;
    bool sharedStill = false;
    // Hold just the displayed Direct2D bitmap during a transition. Its device
    // lifetime matches this render target, including when switching to the GPU.
    struct ImageView {
        ComPtr<ID2D1Bitmap> image;
        Matrix3x2F transform = Matrix3x2F::Identity();
        D2D1_RECT_F dest{};
        float scale = 1, cell = 0;
        float width = 0, height = 0;
        bool subpixel = false;
    } outgoing;
    bool upload(const Picture &source, UINT frame, ComPtr<ID2D1Bitmap> &dest) {
        auto props = BitmapProperties(PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        if (compact && source->frames.size() == 1) {
            ComPtr<IWICBitmapLock> pixels = Microsoft::WRL::Make<StillLock>(source);
            if (pixels &&
                SUCCEEDED(dc->CreateSharedBitmap(__uuidof(IWICBitmapLock), pixels.Get(), &props, &dest))) {
                return true;
            }
        }
        check(dc->CreateBitmap(SizeU(source->width, source->height), source->frames[frame].pixels.data(),
                               source->width * 4, &props, &dest));
        return false;
    }
    void initGpu(HWND window) {
        ComPtr<ID3D11Device> gpu;
        for (auto driver : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
            if (SUCCEEDED(D3D11CreateDevice(nullptr, driver, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                            nullptr, 0, D3D11_SDK_VERSION, &gpu, nullptr, nullptr)))
                break;
        }
        if (!gpu)
            throw E_FAIL;
        ComPtr<IDXGIDevice> device;
        check(gpu.As(&device));
        ComPtr<IDXGIAdapter> adapter;
        check(device->GetAdapter(&adapter));
        ComPtr<IDXGIFactory2> factory;
        check(adapter->GetParent(IID_PPV_ARGS(&factory)));
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        // This HWND alternates between software output and DXGI. Use a
        // single blit back buffer so both presentation paths can share it.
        desc.BufferCount = 1;
        desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        check(factory->CreateSwapChainForHwnd(gpu.Get(), window, &desc, nullptr, nullptr, &swap));
        factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER);
        ComPtr<ID2D1Device> d2d;
        check(D2D1CreateDevice(device.Get(), nullptr, &d2d));
        check(d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &accelerated));
        dc = accelerated;
    }
    void init(HWND window, UINT w, UINT h, bool useGpu, bool clipToDesktop = false) {
        gpuRequested = useGpu;
        // A single software surface avoids the driver and swap chain for small stills.
        if (clipToDesktop || !useGpu) {
            ComPtr<ID2D1Factory> factory;
            check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()));
            auto props = RenderTargetProperties(
                D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96, 96);
            if (clipToDesktop) {
                // Bind just the part of an oversized window on the desktop.
                // A swap chain would allocate the full client area.
                check(factory->CreateDCRenderTarget(&props, &clipped));
                dc = clipped;
            } else if (SUCCEEDED(factory->CreateHwndRenderTarget(
                    props,
                    HwndRenderTargetProperties(window, SizeU(w, h),
                        D2D1_PRESENT_OPTIONS_RETAIN_CONTENTS | D2D1_PRESENT_OPTIONS_IMMEDIATELY),
                    &compact))) {
                dc = compact;
                width = w;
                height = h;
            }
        }
        if (!dc)
            initGpu(window);
        initUi();
    }
    void initUi() {
        dc->SetDpi(96, 96);
        check(dc->CreateSolidColorBrush(ColorF(0xffffff), &brush));
        check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                  reinterpret_cast<IUnknown **>(fonts.GetAddressOf())));
        auto font = [&](LPCWSTR family, float size, IDWriteTextFormat **out) {
            check(fonts->CreateTextFormat(family, nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                          DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size,
                                          L"zh-CN", out));
            (*out)->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            (*out)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        };
        font(L"Microsoft YaHei UI", 13, &body);
        font(L"Microsoft YaHei UI", 12, &infoSmall);
        font(L"Microsoft YaHei UI", 11, &badge);
        ComPtr<IDWriteInlineObject> ellipsis;
        check(fonts->CreateEllipsisTrimmingSign(infoSmall.Get(), &ellipsis));
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        check(infoSmall->SetTrimming(&trim, ellipsis.Get()));
        font(L"Segoe Fluent Icons", 17, &icons);
    }
    ComPtr<IDXGISurface> surfaceForInit() {
        ComPtr<IDXGISurface> surface;
        check(swap->GetBuffer(0, IID_PPV_ARGS(&surface)));
        return surface;
    }
    void resize(UINT w, UINT h) {
        if (w == width && h == height)
            return;
        if (compact) {
            check(compact->Resize(SizeU(w, h)));
            width = w;
            height = h;
            return;
        }
        accelerated->SetTarget(nullptr);
        target.Reset();
        check(swap->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0));
        auto props = BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
                                       PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
        check(accelerated->CreateBitmapFromDxgiSurface(surfaceForInit().Get(), &props, &target));
        accelerated->SetTarget(target.Get());
        width = w;
        height = h;
    }
    // A compatible target shares the current image, detail tile and brushes.
    // It can be submitted as a single HDC without resizing the HWND surface.
    void initLayer(const Graphics &source, UINT w, UINT h) {
        ComPtr<ID2D1BitmapRenderTarget> targetDC;
        auto size = SizeU(w, h);
        auto format = PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
        check(source.dc->CreateCompatibleRenderTarget(
            nullptr, &size, &format, D2D1_COMPATIBLE_RENDER_TARGET_OPTIONS_GDI_COMPATIBLE, &targetDC));
        dc = targetDC;
        if (source.accelerated)
            check(dc.As(&accelerated));
        brush = source.brush;
        checker = source.checker;
        body = source.body;
        infoSmall = source.infoSmall;
        badge = source.badge;
        icons = source.icons;
        width = w;
        height = h;
    }
    void drawCheckerboard(D2D1_RECT_F area, float cell) {
        if (!checker) {
            constexpr UINT light = 0xffffffff, gray = 0xffe6e6e6;
            constexpr UINT pattern[] = {light, gray, gray, light};
            ComPtr<ID2D1Bitmap> tile;
            auto format = BitmapProperties(PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            check(dc->CreateBitmap(SizeU(2, 2), pattern, 2 * sizeof(UINT), &format, &tile));
            auto props = BitmapBrushProperties(D2D1_EXTEND_MODE_WRAP, D2D1_EXTEND_MODE_WRAP,
                                               D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
            check(dc->CreateBitmapBrush(tile.Get(), &props, nullptr, &checker));
        }
        // The brush origin stays at image (0, 0), even for a cropped detail tile.
        checker->SetTransform(Matrix3x2F::Scale(cell, cell));
        auto mode = dc->GetAntialiasMode();
        dc->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
        dc->FillRectangle(area, checker.Get());
        dc->SetAntialiasMode(mode);
    }
    void rect(D2D1_RECT_F area, UINT color, float radius = 0) {
        brush->SetColor(ColorF(color));
        dc->FillRoundedRectangle(RoundedRect(area, radius, radius), brush.Get());
    }
    void drawView(const ImageView &v, float x = 0, float y = 0) {
        dc->SetTransform(v.transform * Matrix3x2F::Translation(x, y));
        if (v.cell > 0)
            drawCheckerboard(v.dest, v.cell);
        if (accelerated && v.scale < 1)
            accelerated->DrawBitmap(v.image.Get(), &v.dest, 1.f, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC,
                                    nullptr);
        else {
            // A centered window can put an odd-size picture between pixels
            // at 100%. Nearest sampling would shift that one frame by half a pixel.
            auto filter = v.scale == 1 && !v.subpixel ? D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR
                                                      : D2D1_BITMAP_INTERPOLATION_MODE_LINEAR;
            dc->DrawBitmap(v.image.Get(), &v.dest, 1.f, filter);
        }
    }
    void drawTransition(const ImageView &next, SlideEffect effect, float progress, UINT background,
                        D2D1_POINT_2F offset = {}) {
        float w = next.width, h = next.height;
        auto canvas = RectF(0, 0, w, h);
        auto base = Matrix3x2F::Translation(offset.x, offset.y);
        dc->SetTransform(base);
        dc->PushAxisAlignedClip(canvas, D2D1_ANTIALIAS_MODE_ALIASED);
        // BorderFollow can change the viewport between the two pictures.
        auto old = outgoing;
        if (w != old.width || h != old.height) {
            float s = std::min(w / old.width, h / old.height);
            old.transform = old.transform * Matrix3x2F::Scale(s, s) *
                            Matrix3x2F::Translation((w - s * old.width) / 2, (h - s * old.height) / 2);
            old.scale *= s;
        }
        float t = progress * progress * (3.f - 2.f * progress);
        if (effect == SlideEffect::Fade) {
            drawView(old, offset.x, offset.y);
            dc->SetTransform(base);
            // Fade the entire incoming canvas as one opaque group, including
            // letterboxing and the checkerboard behind translucent pixels.
            auto layer = LayerParameters(canvas);
            layer.opacity = t;
            dc->PushLayer(layer, nullptr);
            rect(canvas, background);
            drawView(next, offset.x, offset.y);
            dc->PopLayer();
        } else {
            float x = effect == SlideEffect::Left ? std::round(w * (1 - t)) : 0;
            float y = effect == SlideEffect::Up ? std::round(h * (1 - t)) : 0;
            drawView(old, offset.x + (x ? x - w : 0), offset.y + (y ? y - h : 0));
            dc->SetTransform(base);
            float inset = effect == SlideEffect::Reveal ? std::floor(w * (1 - t) / 2) : 0;
            dc->PushAxisAlignedClip(RectF(x + inset, y, w - inset, h), D2D1_ANTIALIAS_MODE_ALIASED);
            dc->Clear(ColorF(background));
            drawView(next, offset.x + x, offset.y + y);
            dc->PopAxisAlignedClip();
        }
        dc->PopAxisAlignedClip();
    }
    void label(const wstring &str, D2D1_RECT_F area, UINT color, IDWriteTextFormat *font,
               DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_CENTER) {
        brush->SetColor(ColorF(color));
        font->SetTextAlignment(align);
        dc->DrawText(str.data(), UINT(str.size()), font, area, brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
};

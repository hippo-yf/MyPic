#pragma once
#include "viewer.h"
#include <cmath>
#include <wincodec.h>

// Keep only the DPI-sized mark. Button buffers live for one paint.
struct WelcomeSurface {
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ previous = nullptr;
    UINT *pixels = nullptr;
    int width = 0, height = 0;
    WelcomeSurface() = default;
    WelcomeSurface(const WelcomeSurface &) = delete;
    ~WelcomeSurface() { clear(); }
    void clear() {
        if (previous)
            SelectObject(dc, previous);
        if (bitmap)
            DeleteObject(bitmap);
        if (dc)
            DeleteDC(dc);
        dc = nullptr;
        bitmap = nullptr;
        previous = nullptr;
        pixels = nullptr;
        width = height = 0;
    }
    bool create(int w, int h) {
        clear();
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        void *bits = nullptr;
        dc = CreateCompatibleDC(nullptr);
        bitmap = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!dc || !bitmap || !(previous = SelectObject(dc, bitmap))) {
            clear();
            return false;
        }
        width = w;
        height = h;
        pixels = static_cast<UINT *>(bits);
        return true;
    }
    bool loadMark(int side) {
        if (width == side && bitmap)
            return true;
        auto module = GetModuleHandle(nullptr);
        auto resource = FindResource(module, MAKEINTRESOURCE(102), RT_RCDATA);
        if (!resource)
            return false;
        auto bytes = static_cast<BYTE *>(LockResource(LoadResource(module, resource)));
        if (!bytes)
            return false;
        ComPtr<IWICImagingFactory> factory;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> converter;
        ComPtr<IWICBitmapScaler> scaler;
        try {
            check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&factory)));
            check(factory->CreateStream(&stream));
            check(stream->InitializeFromMemory(bytes, SizeofResource(module, resource)));
            check(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand,
                                                   &decoder));
            check(decoder->GetFrame(0, &frame));
            check(factory->CreateFormatConverter(&converter));
            check(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                        nullptr, 0, WICBitmapPaletteTypeCustom));
            check(factory->CreateBitmapScaler(&scaler));
            check(scaler->Initialize(converter.Get(), side, side, WICBitmapInterpolationModeFant));
            if (!create(side, side))
                return false;
            check(scaler->CopyPixels(nullptr, side * 4, side * side * 4, reinterpret_cast<BYTE *>(pixels)));
            return true;
        } catch (HRESULT) {
            clear();
            return false;
        }
    }
    void rounded(int radius, UINT fill, UINT canvas) {
        std::fill_n(pixels, width * height, fill);
        radius = std::min({radius, width / 2, height / 2});
        // Average eight horizontal spans per corner pixel. All four corners
        // share the same coverage, including at fractional DPI scales.
        for (int y = 0; y < radius; ++y) {
            float inset[8];
            for (int i = 0; i < 8; ++i) {
                float dy = radius - y - (i + .5f) / 8;
                inset[i] = radius - std::sqrt(radius * radius - dy * dy);
            }
            for (int x = 0; x < radius; ++x) {
                float coverage = 0;
                for (float edge : inset)
                    coverage += std::clamp(x + 1 - edge, 0.f, 1.f);
                if (coverage == 8)
                    break;
                UINT color = 0;
                for (int shift : {0, 8, 16}) {
                    int a = (canvas >> shift) & 255, b = (fill >> shift) & 255;
                    color |= UINT(std::round(a + (b - a) * coverage / 8)) << shift;
                }
                for (int row : {y, height - 1 - y})
                    pixels[row * width + x] = pixels[row * width + width - 1 - x] = color;
            }
        }
    }
};

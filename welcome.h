#pragma once
#include "viewer.h"
#include <cmath>
#include <wincodec.h>

// Top-down RGB surface for the welcome screen and owner-drawn popup controls.
struct UiSurface {
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ previous = nullptr;
    UINT *pixels = nullptr;
    int width = 0, height = 0;
    UiSurface() = default;
    UiSurface(const UiSurface &) = delete;
    ~UiSurface() { clear(); }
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
    void rounded(int radius, UINT fill, UINT canvas, int stroke = 0, UINT border = 0) {
        radius = std::min({radius, width / 2, height / 2});
        stroke = std::min(stroke, radius);
        std::fill_n(pixels, width * height, stroke ? border : fill);
        if (stroke) {
            for (int y = stroke; y < height - stroke; ++y)
                std::fill_n(pixels + y * width + stroke, width - 2 * stroke, fill);
            corners(radius - stroke, fill, border, stroke);
        }
        // Apply the outer silhouette last, including the inner bitmap's square corners.
        corners(radius, stroke ? border : fill, canvas, 0);
    }
    void corners(int radius, UINT fill, UINT canvas, int offset) {
        // Sample one octant and mirror it so the two axes match exactly.
        for (int y = 0; y < radius; ++y) {
            float inset[8];
            for (int i = 0; i < 8; ++i) {
                float dy = radius - y - (i + .5f) / 8;
                inset[i] = radius - std::sqrt(radius * radius - dy * dy);
            }
            for (int x = 0; x <= y; ++x) {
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
                int u = x + offset, v = y + offset;
                for (int row : {v, height - 1 - v})
                    pixels[row * width + u] = pixels[row * width + width - 1 - u] = color;
                for (int row : {u, height - 1 - u})
                    pixels[row * width + v] = pixels[row * width + width - 1 - v] = color;
            }
        }
    }
};

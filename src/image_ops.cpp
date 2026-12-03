#include "image_ops.h"
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#include <algorithm>
#include <cmath>

namespace xf {
namespace {

template <class T> struct Com {
    T* p = nullptr;
    ~Com() { if (p) p->Release(); }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

IWICImagingFactory* Factory() {
    static IWICImagingFactory* factory = [] {
        const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);   // the host may have its own mode: fine either way
        (void)init;
        IWICImagingFactory* f = nullptr;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) return static_cast<IWICImagingFactory*>(nullptr);
        return f;
    }();
    return factory;
}

}  // namespace

bool ReadBitmap(const std::wstring& path, Bitmap& out) {
    IWICImagingFactory* factory = Factory();
    if (!factory) return false;
    Com<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder))) return false;
    Com<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) return false;
    Com<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter))) return false;
    if (FAILED(converter->Initialize(frame.p, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) return false;
    UINT w = 0, h = 0;
    if (FAILED(converter->GetSize(&w, &h)) || !w || !h || double(w) * h > 400e6) return false;
    out.width = int(w); out.height = int(h);
    out.rgba.assign(size_t(w) * h * 4, 0);
    return SUCCEEDED(converter->CopyPixels(nullptr, w * 4, UINT(out.rgba.size()), out.rgba.data()));
}

bool EncodePng(const Bitmap& bitmap, bool alpha, std::string& bytes) {
    IWICImagingFactory* factory = Factory();
    if (!factory || !bitmap.Valid()) return false;
    IStream* stream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))) return false;
    bool ok = false;
    {
        Com<IWICBitmapEncoder> encoder;
        Com<IWICBitmapFrameEncode> frame;
        Com<IPropertyBag2> options;
        if (SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) && SUCCEEDED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) &&
            SUCCEEDED(encoder->CreateNewFrame(&frame, &options)) && SUCCEEDED(frame->Initialize(options.p)) && SUCCEEDED(frame->SetSize(UINT(bitmap.width), UINT(bitmap.height)))) {
            WICPixelFormatGUID format = alpha ? GUID_WICPixelFormat32bppBGRA : GUID_WICPixelFormat24bppBGR;
            if (SUCCEEDED(frame->SetPixelFormat(&format)) && (format == GUID_WICPixelFormat32bppBGRA || format == GUID_WICPixelFormat24bppBGR)) {
                const size_t n = size_t(bitmap.width) * size_t(bitmap.height), step = format == GUID_WICPixelFormat32bppBGRA ? 4 : 3;
                std::vector<uint8_t> pixels(n * step);
                for (size_t i = 0; i < n; ++i) {
                    pixels[i * step] = bitmap.rgba[i * 4 + 2]; pixels[i * step + 1] = bitmap.rgba[i * 4 + 1]; pixels[i * step + 2] = bitmap.rgba[i * 4];
                    if (step == 4) pixels[i * step + 3] = bitmap.rgba[i * 4 + 3];
                }
                if (SUCCEEDED(frame->WritePixels(UINT(bitmap.height), UINT(bitmap.width * step), UINT(pixels.size()), pixels.data())) && SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit())) {
                    HGLOBAL memory = nullptr;
                    if (SUCCEEDED(GetHGlobalFromStream(stream, &memory))) {
                        const SIZE_T size = GlobalSize(memory);
                        if (const void* data = GlobalLock(memory)) {
                            bytes.assign(static_cast<const char*>(data), size);
                            GlobalUnlock(memory);
                            ok = !bytes.empty();
                        }
                    }
                }
            }
        }
    }
    stream->Release();
    return ok;
}

bool IsGreyscale(const std::wstring& path) {
    Bitmap bitmap;
    if (!ReadBitmap(path, bitmap)) return false;
    const size_t n = size_t(bitmap.width) * size_t(bitmap.height), stride = (std::max)(size_t(1), n / 1000000);
    for (size_t i = 0; i < n; i += stride) {
        const uint8_t* p = &bitmap.rgba[i * 4];
        if (std::abs(int(p[0]) - int(p[1])) > 2 || std::abs(int(p[1]) - int(p[2])) > 2) return false;
    }
    return true;
}

bool Pack(const Source sources[4], Bitmap& out) {
    int w = 0, h = 0;
    for (int k = 0; k < 4; ++k)
        if (sources[k].image && sources[k].image->Valid() && sources[k].channel != Channel::Constant) { w = (std::max)(w, sources[k].image->width); h = (std::max)(h, sources[k].image->height); }
    if (!w || !h) return false;
    out.width = w; out.height = h;
    out.rgba.assign(size_t(w) * h * 4, 255);
    for (int k = 0; k < 4; ++k) {
        const Source& s = sources[k];
        const bool constant = !s.image || !s.image->Valid() || s.channel == Channel::Constant;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                uint8_t value = s.constant;
                if (!constant) {
                    const Bitmap& b = *s.image;
                    // bilinear, where the source is another size
                    const double fx = w > 1 ? double(x) * (b.width - 1) / (w - 1) : 0.0, fy = h > 1 ? double(y) * (b.height - 1) / (h - 1) : 0.0;
                    const int x0 = int(fx), y0 = int(fy), x1 = (std::min)(x0 + 1, b.width - 1), y1 = (std::min)(y0 + 1, b.height - 1);
                    const double tx = fx - x0, ty = fy - y0;
                    auto at = [&](int px, int py) {
                        const uint8_t* p = &b.rgba[(size_t(py) * b.width + size_t(px)) * 4];
                        switch (s.channel) {
                            case Channel::Red: return double(p[0]);
                            case Channel::Green: return double(p[1]);
                            case Channel::Blue: return double(p[2]);
                            case Channel::Alpha: return double(p[3]);
                            case Channel::InvertedGrey: return 255.0 - (p[0] + p[1] + p[2]) / 3.0;
                            default: return (p[0] + p[1] + p[2]) / 3.0;
                        }
                    };
                    const double v = (at(x0, y0) * (1 - tx) + at(x1, y0) * tx) * (1 - ty) + (at(x0, y1) * (1 - tx) + at(x1, y1) * tx) * ty;
                    value = uint8_t((std::min)((std::max)(v + 0.5, 0.0), 255.0));
                }
                out.rgba[(size_t(y) * w + size_t(x)) * 4 + size_t(k)] = value;
            }
        }
    }
    return true;
}

}  // namespace xf

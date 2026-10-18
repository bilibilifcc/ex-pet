#include <windows.h>
#include <wincodec.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include "artwork.h"
#include "gaussian_blur.h"
using Microsoft::WRL::ComPtr;

static bool crop_image(IWICImagingFactory *factory, IWICBitmapFrameDecode *frame,
                       int width, int height, std::vector<uint8_t> &result) {
    UINT source_width, source_height;
    if (FAILED(frame->GetSize(&source_width, &source_height)) || !source_width || !source_height ||
        source_width > 4096 || source_height > 4096 || uint64_t(source_width) * source_height > 16000000) return false;
    double ratio = double(width) / height;
    int crop_width = std::min(int(source_width), std::max(1, int(std::lround(source_height * ratio))));
    int crop_height = std::min(int(source_height), std::max(1, int(std::lround(source_width / ratio))));
    WICRect rect{(int(source_width) - crop_width) / 2, (int(source_height) - crop_height) / 2, crop_width, crop_height};
    ComPtr<IWICBitmapClipper> clipper;
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateBitmapClipper(&clipper)) || FAILED(clipper->Initialize(frame, &rect)) ||
        FAILED(factory->CreateBitmapScaler(&scaler)) || FAILED(scaler->Initialize(clipper.Get(), width, height, WICBitmapInterpolationModeFant)) ||
        FAILED(factory->CreateFormatConverter(&converter)) || FAILED(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppBGRA,
        WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return false;
    result.resize(size_t(width) * height * 4);
    return SUCCEEDED(converter->CopyPixels(nullptr, width * 4, UINT(result.size()), result.data()));
}
static void describe(lv_image_dsc_t &image, std::vector<uint8_t> &pixels, int width, int height) {
    image.header.magic = LV_IMAGE_HEADER_MAGIC;
    image.header.cf = LV_COLOR_FORMAT_ARGB8888;
    image.header.w = width; image.header.h = height; image.header.stride = width * 4;
    image.data_size = uint32_t(pixels.size()); image.data = pixels.data();
}
std::shared_ptr<Artwork> decode_artwork(const std::vector<uint8_t> &encoded) {
    if (encoded.empty() || encoded.size() > 4 * 1024 * 1024) return {};
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) return {};
    stream.Attach(SHCreateMemStream(encoded.data(), UINT(encoded.size())));
    if (!stream || FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame))) return {};
    auto artwork = std::make_shared<Artwork>();
    std::vector<uint8_t> small_pixels;
    if (!crop_image(factory.Get(), frame.Get(), 216, 216, artwork->cover_pixels) ||
        !crop_image(factory.Get(), frame.Get(), 320, 113, small_pixels) || !gaussian_blur_bgra(small_pixels, 320, 113, 9)) return {};
    // 背景先在低分辨率卷积，再放大并混入深色底，避免高亮封面遮住歌词。
    artwork->background_pixels.resize(1280 * 452 * 4);
    const int base[] = {0x21, 0x1a, 0x10};
    for (int y = 0; y < 452; ++y) for (int x = 0; x < 1280; ++x) {
        double sx = std::clamp((x + 0.5) / 4 - 0.5, 0.0, 319.0);
        double sy = std::clamp((y + 0.5) / 4 - 0.5, 0.0, 112.0);
        int x0 = int(sx), y0 = int(sy), x1 = std::min(x0 + 1, 319), y1 = std::min(y0 + 1, 112);
        double tx = sx - x0, ty = sy - y0;
        size_t dest = (size_t(y) * 1280 + x) * 4;
        for (int c = 0; c < 3; ++c) {
            double upper = small_pixels[(y0 * 320 + x0) * 4 + c] * (1 - tx) + small_pixels[(y0 * 320 + x1) * 4 + c] * tx;
            double lower = small_pixels[(y1 * 320 + x0) * 4 + c] * (1 - tx) + small_pixels[(y1 * 320 + x1) * 4 + c] * tx;
            artwork->background_pixels[dest + c] = uint8_t(std::lround((upper * (1 - ty) + lower * ty) * 0.27 + base[c] * 0.73));
        }
        artwork->background_pixels[dest + 3] = 255;
    }
    describe(artwork->cover, artwork->cover_pixels, 216, 216);
    artwork->palette = album_palette(artwork->cover_pixels);
    describe(artwork->background, artwork->background_pixels, 1280, 452);
    return artwork;
}

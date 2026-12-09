#include "TextureLoader.h"
#include "FileSystem.h"
#include <algorithm>
#include <cstring>
#include <mutex>
#include <vector>

#include <basisu_transcoder.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_GIF
#define STBI_NO_PSD
#define STBI_NO_PIC
#define STBI_NO_PNM
#include <stb_image.h>

namespace tex {

static void initBasis() {
    static std::once_flag once;
    std::call_once(once, [] { basist::basisu_transcoder_init(); });
}

size_t mipOffset(const TextureData& t, uint32_t level) {
    size_t off = 0;
    uint32_t w = t.width, h = t.height;
    for (uint32_t i = 0; i < level; ++i) {
        off += static_cast<size_t>(w) * h * 4;
        w = std::max(1u, w / 2);
        h = std::max(1u, h / 2);
    }
    return off;
}

bool decodeKtx2(const uint8_t* data, size_t size, TextureData& out) {
    initBasis();
    basist::ktx2_transcoder tr;
    if (!tr.init(data, static_cast<uint32_t>(size))) return false;
    if (!tr.start_transcoding()) return false;

    out.width = tr.get_width();
    out.height = tr.get_height();
    out.mipCount = std::max(1u, tr.get_levels());
    out.rgbaPixels.resize(mipOffset(out, out.mipCount));

    for (uint32_t level = 0; level < out.mipCount; ++level) {
        basist::ktx2_image_level_info info;
        if (!tr.get_image_level_info(info, level, 0, 0)) return false;
        uint32_t w = std::max(1u, out.width >> level);
        uint32_t h = std::max(1u, out.height >> level);
        uint8_t* dst = out.rgbaPixels.data() + mipOffset(out, level);
        if (!tr.transcode_image_level(level, 0, 0, dst, w * h,
                                      basist::transcoder_texture_format::cTFRGBA32)) {
            return false;
        }
    }
    return true;
}

void generateMips(TextureData& t) {
    if (t.width == 0 || t.height == 0) return;
    uint32_t levels = 1;
    for (uint32_t s = std::max(t.width, t.height); s > 1; s >>= 1) ++levels;
    std::vector<uint8_t> base(t.rgbaPixels.begin(), t.rgbaPixels.begin() + static_cast<size_t>(t.width) * t.height * 4);
    t.mipCount = levels;
    t.rgbaPixels.resize(mipOffset(t, levels));
    std::copy(base.begin(), base.end(), t.rgbaPixels.begin());

    uint32_t pw = t.width, ph = t.height;
    for (uint32_t l = 1; l < levels; ++l) {
        uint32_t w = std::max(1u, pw / 2), h = std::max(1u, ph / 2);
        const uint8_t* src = t.rgbaPixels.data() + mipOffset(t, l - 1);
        uint8_t* dst = t.rgbaPixels.data() + mipOffset(t, l);
        for (uint32_t y = 0; y < h; ++y) {
            for (uint32_t x = 0; x < w; ++x) {
                uint32_t x0 = std::min(x * 2, pw - 1), x1 = std::min(x * 2 + 1, pw - 1);
                uint32_t y0 = std::min(y * 2, ph - 1), y1 = std::min(y * 2 + 1, ph - 1);
                for (int c = 0; c < 4; ++c) {
                    uint32_t sum = src[(y0 * pw + x0) * 4 + c] + src[(y0 * pw + x1) * 4 + c] +
                                   src[(y1 * pw + x0) * 4 + c] + src[(y1 * pw + x1) * 4 + c];
                    dst[(y * w + x) * 4 + c] = static_cast<uint8_t>((sum + 2) / 4);
                }
            }
        }
        pw = w; ph = h;
    }
}

void limitSize(TextureData& t, uint32_t maxSize) {
    if (maxSize == 0 || t.width == 0 || t.height == 0) return;
    if (std::max(t.width, t.height) <= maxSize) return;
    if (t.mipCount <= 1) generateMips(t);
    uint32_t drop = 0;
    uint32_t w = t.width, h = t.height;
    while (std::max(w, h) > maxSize && drop + 1 < t.mipCount) {
        w = std::max(1u, w / 2);
        h = std::max(1u, h / 2);
        ++drop;
    }
    if (drop == 0) return;
    size_t off = mipOffset(t, drop);
    t.rgbaPixels.erase(t.rgbaPixels.begin(), t.rgbaPixels.begin() + static_cast<std::ptrdiff_t>(off));
    t.width = w;
    t.height = h;
    t.mipCount -= drop;
}

bool decodeImage(const uint8_t* data, size_t size, TextureData& out) {
    static const uint8_t ktx2Magic[12] = {0xAB, 'K', 'T', 'X', ' ', '2', '0', 0xBB, '\r', '\n', 0x1A, '\n'};
    if (size >= 12 && std::memcmp(data, ktx2Magic, 12) == 0) return decodeKtx2(data, size, out);

    int w = 0, h = 0, comp = 0;
    stbi_uc* pixels = stbi_load_from_memory(data, static_cast<int>(size), &w, &h, &comp, 4);
    if (!pixels) return false;
    out.width = static_cast<uint32_t>(w);
    out.height = static_cast<uint32_t>(h);
    out.mipCount = 1;
    out.rgbaPixels.assign(pixels, pixels + static_cast<size_t>(w) * h * 4);
    stbi_image_free(pixels);
    generateMips(out);
    return true;
}

bool loadTexture(const std::string& path, TextureData& out) {
    std::vector<uint8_t> bytes;
    if (!fs::readFile(path, bytes)) return false;
    return decodeImage(bytes.data(), bytes.size(), out);
}

TextureData solid(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    TextureData t;
    t.width = t.height = 4;
    t.mipCount = 1;
    t.rgbaPixels.resize(4 * 4 * 4);
    for (size_t i = 0; i < 16; ++i) {
        t.rgbaPixels[i * 4 + 0] = r;
        t.rgbaPixels[i * 4 + 1] = g;
        t.rgbaPixels[i * 4 + 2] = b;
        t.rgbaPixels[i * 4 + 3] = a;
    }
    return t;
}
}  // namespace tex

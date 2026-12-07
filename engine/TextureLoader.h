#pragma once
// Decodage des textures : KTX2 (Basis Universal ETC1S / UASTC, avec ou sans Zstd), JPEG, PNG, HDR->LDR.
#include "WorldData.h"
#include <string>

namespace tex {
bool decodeKtx2(const uint8_t* data, size_t size, TextureData& out);
bool decodeImage(const uint8_t* data, size_t size, TextureData& out); // detection automatique du format
bool loadTexture(const std::string& path, TextureData& out);          // via fs::readFile
void generateMips(TextureData& tex);                                  // mips CPU (filtre boite)
TextureData solid(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255);
size_t mipOffset(const TextureData& tex, uint32_t level);
}

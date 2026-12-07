#include "FileSystem.h"
#include <cstdio>
#ifdef __ANDROID__
#include <android/asset_manager.h>
#endif

namespace fs {
static AAssetManager* gAssetManager = nullptr;

void setAssetManager(AAssetManager* mgr) { gAssetManager = mgr; }

static bool readLocal(const std::string& path, std::vector<uint8_t>& out) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (size <= 0) { std::fclose(f); return false; }
    out.resize(static_cast<size_t>(size));
    size_t got = std::fread(out.data(), 1, out.size(), f);
    std::fclose(f);
    return got == out.size();
}

bool readFile(const std::string& path, std::vector<uint8_t>& out) {
#ifdef __ANDROID__
    if (gAssetManager) {
        AAsset* asset = AAssetManager_open(gAssetManager, path.c_str(), AASSET_MODE_BUFFER);
        if (asset) {
            off_t len = AAsset_getLength(asset);
            out.resize(static_cast<size_t>(len));
            int read = AAsset_read(asset, out.data(), out.size());
            AAsset_close(asset);
            return read == static_cast<int>(len);
        }
    }
#endif
    if (readLocal(path, out)) return true;
    return readLocal("assets/" + path, out);
}
}  // namespace fs

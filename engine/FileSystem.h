#pragma once
// Acces aux fichiers : AAssetManager (APK) sur Android, sinon systeme de fichiers local.
#include <cstdint>
#include <string>
#include <vector>

struct AAssetManager;

namespace fs {
void setAssetManager(AAssetManager* mgr);
// Chemin relatif a la racine des assets, ex: "models/vehicles/family-sedan_lod2.glb".
bool readFile(const std::string& path, std::vector<uint8_t>& out);
}

# Marv Engine 1.1 — build Android

L'APK est construit automatiquement par GitHub Actions a chaque push sur `main`
(onglet **Actions** > *Android APK* > artefact `marv-engine-debug-apk`).

En local : `gradle -p android assembleDebug` (JDK 17, SDK 34, NDK 27.2, CMake 3.22).

## Moteur
- `engine/GltfLoader.*` : GLB/glTF 2.0, `EXT_meshopt_compression`, `KHR_mesh_quantization`, `KHR_texture_basisu`
- `engine/TextureLoader.*` : KTX2 Basis (ETC1S / UASTC, Zstd) + JPEG/PNG, mipmaps complets
- `engine/Animator.*` : animations squelettiques, reciblage par nom d'os (Rocketbox), fondus
- `engine/VulkanEngine.*` : rendu PBR (normal maps, ORM, lightmaps), skinning GPU, alpha, UI tactile
- Shaders dans `shaders/`, compiles en SPIR-V par CMake et integres au binaire

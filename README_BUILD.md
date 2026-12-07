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

## Gameplay (physique, son, tactile)

- **Physique** : Jolt Physics v5.7 (`game/Physics.*`) — voiture a 4 roues avec suspension, moteur et boite auto, personnage (CharacterVirtual), collisions avec le garage.
- **Corps actif** : substitut libre a Euphoria (proprietaire, non disponible). Chaque personnage a un ragdoll motorise (SwingTwist + moteurs) qui suit l'animation : muscles tendus au choc, relachement progressif, puis relevage anime depuis la pose physique.
- **Voiture** : bouton bleu pres de la portiere conducteur → le personnage marche jusqu'a la portiere, l'ouvre (`door_FL` pivote autour de sa charniere), s'assoit, referme. En roulant, le bouton bleu fait sortir : arret + ouverture + sortie a pied sous 28 km/h, ejection en ragdoll au-dessus.
- **Commandes** : joystick a gauche, camera en glissant a droite. A pied : sprint (jaune), saut (vert), chute (violet). En voiture : gaz (vert), frein (rouge), frein a main (jaune).
- **Son** : miniaudio, sons generes (moteur selon le regime, crissement de pneus, portieres, impacts, pas).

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

## Monde (rues, streaming, LOD)

- **Reseau de rues** (`engine/RoadNetwork.*`, decrit dans `assets/world/city.txt`) : rues droites nord-sud / est-ouest,
  carrefours et ilots deduits de leurs croisements. Chaussee en asphalte, trottoirs en dalles sureleves de 15 cm,
  bordures en beton, marquages a l'americaine (double ligne jaune, tirets, stationnement, lignes d'arret, passages pietons),
  lampadaires en quinconce. Un mesh fusionne par materiau (6 draw calls pour tout le quartier), une boite de collision par ilot.
- **Streaming du decor** (`engine/WorldStreamer.*`, `assets/world/port.txt`) : chargement en arriere-plan selon la distance,
  LOD avec hysteresis, fondu en trame de 0,8 s entre deux LOD (ombre comprise). Le LOD affiche ne depend que de la distance ;
  la vitesse du joueur sert seulement a precharger.
- **Anti-aliasing speculaire** (`shaders/pbr.frag`) : rugosite elargie selon la variation des normales (Kaplanyan + Toksvig),
  pour que l'asphalte et les sols ne scintillent pas en roulant.

## Eclairage (ombres, lumieres, jour/nuit)

- **Ombres portees** : shadow map 2048 du soleil (ou de la lune la nuit), projection orthographique centree devant la camera,
  arrondie au texel (pas de scintillement), PCF 3x3, biais de pente + decalage selon la normale. Les materiaux alpha test
  (feuillages) projettent une ombre decoupee, les transparents (verre) n'en projettent pas. Reglages : `WorldConfig::shadowMapSize`,
  `WorldConfig::shadowDistance`.
- **Lumieres dynamiques** : jusqu'a 16 par frame (`VulkanEngine::addLight`), ponctuelles ou spots, les plus proches de la camera
  sont gardees. Utilisees pour les lampadaires, les phares, les feux arriere/stop et les gyrophares de la police.
- **Cycle jour/nuit** (`engine/DayNight.h`) : soleil, lune, ciel, ambiance et brouillard calcules selon l'heure. Rythme GTA 4 :
  2 s reelles = 1 min de jeu (journee de 48 min). Depart a 17h30 pour voir le coucher de soleil (`Game::timeOfDay_`).

## Gameplay (physique, son, tactile)

- **Physique** : Jolt Physics v5.7 (`game/Physics.*`) — voiture a 4 roues avec suspension, moteur et boite auto, personnage (CharacterVirtual), collisions avec le garage.
- **Corps actif** : substitut libre a Euphoria (proprietaire, non disponible). Chaque personnage a un ragdoll motorise (SwingTwist + moteurs) qui suit l'animation : muscles tendus au choc, relachement progressif, puis relevage anime depuis la pose physique.
- **Voiture** : bouton bleu pres de la portiere conducteur → le personnage marche jusqu'a la portiere, l'ouvre (`door_FL` pivote autour de sa charniere), s'assoit, referme. En roulant, le bouton bleu fait sortir : arret + ouverture + sortie a pied sous 28 km/h, ejection en ragdoll au-dessus.
- **Commandes** : joystick a gauche, camera en glissant a droite. A pied : sprint (jaune), saut (vert), chute (violet). En voiture : gaz (vert), frein (rouge), frein a main (jaune).
- **Son** : miniaudio, sons generes (moteur selon le regime, crissement de pneus, portieres, impacts, pas).

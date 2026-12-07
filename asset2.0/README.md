# asset2.0 : bibliothèque d'assets open world de Marv Engine

~3,2 Go d'assets **100 % gratuits et libres** (CC0 ou équivalent), choisis pour une ville moderne réaliste façon GTA 4 / Vice City.
Tout est utilisable commercialement, sans attribution obligatoire. Rien ne provient d'un jeu Rockstar ou d'un autre jeu commercial.

## Contenu

| Dossier | Contenu | Source | Licence |
|---|---|---|---|
| `vehicles/realistic/` | **406 véhicules réalistes** (berlines, SUV, taxis, police, ambulances, pompiers, camions, bus, motos, utilitaires, sportives, lowriders, classiques 50s-90s…), GLB ~20k triangles, textures intégrées. `catalog.json` = nom, dimensions, triangles | mint.gg | CC0 |
| `vehicles/` | 51 véhicules supplémentaires avec 3 LOD (trains, métro, tram, avions, hélicoptère, bateaux, engins de chantier, porte-conteneurs…) | tevy.dev | CC0 |
| `buildings/` | 148 bâtiments et modules de façade, 3 LOD | tevy.dev | CC0 |
| `props/` | 328 objets urbains et intérieurs (mobilier urbain, enseignes, poubelles, commerces, bureaux, cuisine, garage, armes…), 3 LOD | tevy.dev | CC0 |
| `road/` | 44 éléments de voirie (barrières, signalisation, feux, cônes…), 3 LOD | tevy.dev | CC0 |
| `vegetation/` | 24 arbres + 75 plantes, 3 LOD | tevy.dev | CC0 |
| `environment/` | rochers, terrain, animaux, 3 LOD | tevy.dev | CC0 |
| `textures/polyhaven/` | 45 matériaux PBR 2K scannés (asphalte, béton, brique, plâtre, métal rouillé, carrelage, bois…) : `diff`, `nor_gl`, `arm` | polyhaven.com | CC0 |
| `textures/ambientcg/` | 32 matériaux PBR 2K (15 façades d'immeubles, routes, asphalte, béton, pavés tactiles) : `diff`, `nor_gl`, `arm` | ambientcg.com | CC0 |
| `hdri/` | 19 ciels HDR 2K (villes, couchers de soleil, nuits, ciels purs) pour l'éclairage et le jour/nuit | polyhaven.com | CC0 |
| `animations/cmu_mocap_bvh/` | **~1 480 animations motion capture** BVH (47 sujets : marche, course, sauts, combat, blessé, furtif, porter, escaliers, gestes quotidiens), zippées par sujet (gros sujets en plusieurs parties `_partN`) + index | CMU Graphics Lab (conversion B. Hahne) | Libre pour tout usage |
| `docs/` | Sources, licences, plan d'intégration et alternative à Euphoria | | |
| `manifest.json` | Liste de chaque fichier avec taille, source et licence | | |

## Conventions
- Unités en mètres, +Y en haut. Modèles tevy : +Z vers l'avant, `_lod0` (proche) → `_lod2` (lointain).
- Textures : `arm` = AO (R), roughness (G), metalness (B), identique au format ORM du moteur. Normales au format OpenGL.
- Les fichiers ne sont **pas** embarqués dans l'APK : ajouter les chemins voulus dans `android/demo-assets.txt`.

## Étapes d'intégration recommandées
1. Convertir les textures en KTX2 (UASTC pour les normales, ETC1S pour le reste) avec `basisu` / `toktx` pour diviser la mémoire GPU par 4 à 6.
2. Compresser les GLB de `vehicles/realistic` avec `gltfpack -cc -tc` (meshopt + KTX2), déjà supporté par `GltfLoader`.
3. Générer des LOD pour `vehicles/realistic` (`gltfpack -si 0.5` et `-si 0.15`).
4. Retargeter les BVH CMU sur le squelette Rocketbox (Blender + script, ou retargeting par nom d'os dans `Animator`), puis exporter en GLB.
5. Voir `docs/EUPHORIA_ALTERNATIVE.md` pour le corps actif.

Ce dossier complète `assets/` (aucun doublon avec les modèles déjà présents).

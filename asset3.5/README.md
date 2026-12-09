# Asset3.5 — bibliothèque urbaine de Marv Engine

Asset3.5 est la bibliothèque sélectionnée pour construire une ville ouverte d'environ **3 km²**, avec une direction artistique urbaine réaliste et une cible Android/Vulkan.

> **État actuel :** première sélection de ressources 3D, textures PBR et HDRI copiées logiquement depuis `asset2.0/` vers leurs catégories Asset3.5. Les objets Git sont réutilisés pour éviter de dupliquer inutilement le stockage du dépôt.

## Première sélection importée

- **Bâtiments :** maison adobe, commerce général, façade de ruelle et panneaux publicitaires, avec LOD0/LOD1/LOD2.
- **Props urbains :** chevalet de commerce, poteau électrique, chariot de vente, banc, vélo et comptoir de rue, avec LOD0/LOD1/LOD2.
- **Végétation :** figuier étrangleur, avec trois niveaux de détail.
- **Voirie :** jeu de textures PBR Asphalt031 (ARM, couleur, normal).
- **Matériaux :** jeu PBR Concrete034 (ARM, couleur, normal).
- **Éclairage :** HDRI Wide Street et Belfast Sunset en 2K.

Les ressources sont rangées dans `buildings/`, `props/`, `vegetation/`, `roads/`, `materials/` et `lighting/`. La liste exacte, la provenance, les licences et les tailles figurent dans [manifest.json](manifest.json) et [metadata/ASSET_CREDITS.csv](metadata/ASSET_CREDITS.csv).

## Licences et validation

- Les ressources de cette première sélection sont enregistrées dans le manifeste Asset2.0 sous **CC0-1.0**.
- Les chemins d'origine sont conservés dans le manifeste afin de retracer chaque fichier.
- Les SHA Git blob sont consignés. Les sommes **SHA-256 restent à calculer** avant validation finale.
- Les fichiers sont importés dans la bibliothèque, mais ne sont **pas encore approuvés pour l'APK** ni déclarés compatibles avec le pipeline Vulkan.
- Avant validation : calcul SHA-256, inspection des modèles (échelle, normales, UV, triangles), test des LOD, matériaux, collisions, mémoire GPU et test sur appareil Android.

## Principes

- Préserver intégralement `asset2.0/` et `assets/` : Asset3.5 complète les bibliothèques existantes, il ne les remplace pas.
- Préférer CC0 ou CC-BY correctement attribué ; refuser les licences inconnues, non commerciales et les extractions non autorisées de jeux.
- Ne pas embarquer automatiquement la bibliothèque dans l'APK.
- Compléter ensuite les manques spécifiques à l'identité caribéenne : façades originales, enseignes fictives, architecture tropicale, détails de quartiers et végétation locale.

## Carte cible

Rectangle de travail de **1,5 km × 2,0 km**, découpé en **12 cellules de 500 m × 500 m**. La grille reste provisoire et sera ajustée aux rues, au littoral et aux quartiers.

Voir [ASSET_PLAN.md](ASSET_PLAN.md), [manifest.json](manifest.json) et les guides par catégorie.

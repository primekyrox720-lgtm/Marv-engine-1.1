# Asset3.5 — bibliothèque urbaine de Marv Engine

Asset3.5 est le plan de production et de sélection d'assets pour construire une ville ouverte d'environ **3 km²**, avec une direction artistique urbaine réaliste et une cible Android/Vulkan.

> **État de cette première intégration :** structure documentaire, manifeste initial et règles de sélection uniquement. Aucun modèle, texture ou son tiers n'est ajouté dans ce commit.

## Principes

- Préserver intégralement `asset2.0/` et `assets/` : Asset3.5 complète les bibliothèques existantes, il ne les remplace pas.
- Auditer les ressources déjà présentes avant toute nouvelle acquisition afin d'éviter les doublons.
- Utiliser des ressources originales ou dont la licence autorise explicitement l'usage prévu dans le jeu.
- Préférer CC0. Pour CC-BY, enregistrer l'auteur, la source, la version et l'attribution exacte.
- Refuser les ressources sans licence vérifiable, les licences non commerciales et les contenus extraits d'autres jeux.
- Ne pas embarquer automatiquement la bibliothèque dans l'APK. Les ressources sélectionnées passent par le pipeline de conversion et la liste Android dédiée.
- Garder les fichiers source, les licences et les sommes SHA-256 dans le registre d'assets.

## Structure

| Dossier | Contenu prévu |
|---|---|
| `buildings/` | bâtiments modulaires, façades, toits, portes et fenêtres |
| `roads/` | chaussées, trottoirs, intersections, marquages et signalisation |
| `props/` | mobilier urbain, commerces, éclairage public et objets de décor |
| `vehicles/` | véhicules civils et transports urbains |
| `characters/` | personnages civils et animations quotidiennes |
| `vegetation/` | arbres, plantes, pelouses et végétation de bord de route |
| `materials/` | matériaux PBR et textures de surfaces |
| `lighting/` | HDRI, ciels et profils d'éclairage |
| `audio/` | ambiances urbaines et sons d'environnement |
| `metadata/` | licences, crédits, provenance et empreintes |

## Carte cible

La première proposition est un rectangle de **1,5 km × 2,0 km**, découpé en **12 cellules de 500 m × 500 m**. Cette grille est une base de travail, pas une carte finale : les limites seront adaptées aux rues, au littoral et aux quartiers.

Répartition indicative : résidentiel 0,75 km² ; commercial 0,45 km² ; industriel/portuaire 0,55 km² ; centre-ville 0,35 km² ; parcs et canaux 0,40 km² ; voirie et grands carrefours 0,50 km².

## Pipeline d'intégration

1. Comparer chaque ressource au contenu de `asset2.0/` et `assets/`.
2. Vérifier la licence sur la page officielle de la ressource et archiver une copie du texte de licence.
3. Inspecter le modèle : échelle en mètres, orientation, normales, UV, matériaux, nombre de triangles et niveaux de détail.
4. Créer des collisions simples et des LOD adaptés aux distances d'affichage.
5. Convertir les textures vers un format GPU adapté à l'appareil Android ciblé, puis mesurer la mémoire réelle.
6. Ajouter uniquement les fichiers de démonstration nécessaires dans `android/demo-assets.txt`.
7. Tester le streaming, les temps de chargement et la stabilité sur un appareil réel avant validation.

## Budgets de départ (à mesurer)

- Textures courantes : 512 à 1024 px ; réserver 2K aux surfaces proches réellement visibles.
- Trois niveaux de détail pour les objets répétés ou visibles à longue distance.
- Instancing pour les éléments répétés (lampadaires, arbres, mobilier).
- Collisions simplifiées ; ne pas utiliser les maillages visuels détaillés comme colliders par défaut.
- Streaming par cellule ; garder une marge mémoire pour le moteur, le système et les pics de chargement.

Voir [ASSET_PLAN.md](ASSET_PLAN.md), [manifest.json](manifest.json) et les guides par catégorie.

# Audit initial d'Asset2.0

Audit realise depuis `asset2.0/manifest.json` sur la branche `main` (commit `76b0d516592f25cf2206fa3a5f57d55eeb0389`).

## Resultat global

| Indicateur | Valeur |
|---|---:|
| Entrees du manifeste | 2 860 |
| Taille totale declaree | 3 335 744 084 octets (3,11 Gio) |
| Modeles GLB | 2 548 |
| Archives BVH | 59 |
| HDRI | 19 |
| Textures JPG | 231 |
| Fichiers texte | 2 |
| Fichier JSON (manifeste) | 1 |

## Repartition par provenance

| Source | Fichiers | Taille declaree |
|---|---:|---:|
| tevy.dev | 2 142 | 1 248 458 296 octets |
| mint.gg | 407 | 811 033 104 octets |
| Poly Haven | 154 | 414 737 903 octets |
| ambientCG | 96 | 213 520 671 octets |
| CMU Graphics Lab / conversion BVH | 61 | 647 994 110 octets |

## Repartition des licences declarees

| Licence declaree | Fichiers |
|---|---:|
| CC0-1.0 | 2 799 |
| Free for any use | 61 |

La licence CMU est referencee dans `asset2.0/docs/SOURCES_ET_LICENCES.md` et `asset2.0/animations/cmu_mocap_bvh/READMEFIRST.txt`. Ne pas la normaliser en CC0 : conserver la formulation et le credit recommande par la source.

## Decisions de production

1. Ne pas importer une nouvelle bibliotheque generaliste de voitures, arbres ou props avant un audit de couverture : Asset2.0 en contient deja beaucoup.
2. Prioriser la construction des quartiers avec les ressources existantes : choix de silhouettes, variantes de materiaux, agencement et modules.
3. Chercher en priorite les manques specifiques a la direction artistique (architecture tropicale/caribeenne, enseignes originales, mobilier urbain coherent, commerces et details de rue).
4. Garder les ressources sources hors APK ; la liste `android/demo-assets.txt` reste une selection explicite.
5. Avant tout nouvel ajout : licence par asset, provenance, taille, empreinte SHA-256, verification GLB et test visuel.

## Limites de cet audit

- Les tailles sont celles declarees dans le manifeste, pas une mesure recalculee sur le systeme de fichiers.
- Le manifeste Asset2.0 ne contient pas de SHA-256 : l'integrite cryptographique n'est donc pas encore verifiee.
- Les compteurs de ce rapport decrivent les entrees du manifeste, pas necessairement le nombre d'objets 3D distincts (plusieurs LOD par objet).
- La licence est celle declaree par le depot ; la preuve primaire doit rester la page/source de licence conservee avec les fichiers.


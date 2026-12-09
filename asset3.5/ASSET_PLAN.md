# Plan de production Asset3.5

## Objectif de monde

- Surface cible : 3 km².
- Grille initiale : 12 cellules de 500 × 500 m.
- Monde organisé en quartiers reliés par des axes principaux et secondaires.
- Les cellules doivent pouvoir être chargées et libérées indépendamment.

## Quartiers et surfaces indicatives

| Zone | Surface | Identité visuelle |
|---|---:|---|
| Résidentiel | 0,75 km² | maisons, petits immeubles, cours, rues locales |
| Commercial | 0,45 km² | boutiques, vitrines, marchés, rues animées |
| Industriel et portuaire | 0,55 km² | entrepôts, quais, cours logistiques |
| Centre-ville | 0,35 km² | immeubles plus hauts, places et avenues |
| Parcs et canaux | 0,40 km² | espaces verts, berges et promenades |
| Voirie et carrefours | 0,50 km² | boulevards, échangeurs simples et intersections |

Les surfaces sont des cibles de planification et pourront être ajustées après le blockout.

## Cibles de contenu (après audit d'Asset2.0)

| Catégorie | Cible indicative | Priorité |
|---|---:|---|
| Coques de bâtiments et modules | 35–50 coques, 80 modules environ | Très haute |
| Routes et intersections | 25–35 pièces modulaires | Très haute |
| Mobilier urbain et décor | 60–90 éléments | Haute |
| Détails de commerces | 30–45 éléments | Haute |
| Véhicules civils | compléter seulement les manques | Haute |
| Personnages civils | 8–12 bases cohérentes | Moyenne |
| Végétation | 15–25 modèles adaptés aux biomes | Moyenne |
| Matériaux PBR | 25–40 matériaux utiles | Haute |
| Profils de ciel/éclairage | 4–6 ambiances | Moyenne |
| Ambiances audio | 30–50 sons d'environnement | Basse à moyenne |

Ces nombres ne sont pas des commandes d'achat : les éléments déjà présents dans Asset2.0 ou assets/ doivent être réutilisés.

## Règles techniques

- Unités : mètres ; origine et axes conformes au pipeline d'import du moteur.
- Formats source : GLB/glTF pour les modèles ; conserver les sources éditables quand elles sont disponibles.
- Géométrie : LOD0/LOD1/LOD2 selon la taille, la silhouette et la distance d'affichage.
- Textures : PBR cohérent avec le shader du moteur ; contrôler l'espace colorimétrique des cartes.
- Répétition : instancing et variantes de matériaux plutôt que copies de maillages.
- Collisions : proxies simples, séparés des maillages de rendu.
- Streaming : métadonnées par cellule, dépendances explicites et budget d'upload.
- Android : aucune ressource nouvelle n'est ajoutée à l'APK sans validation de taille et de mémoire.

## Critères d'acceptation d'un asset

1. Licence et provenance documentées.
2. Aucun doublon évident dans les bibliothèques actuelles.
3. Échelle, orientation, normales et UV corrects.
4. Matériaux lisibles par le pipeline existant.
5. LOD et collisions appropriés à l'usage.
6. Taille disque et mémoire GPU mesurées.
7. Test visuel dans une scène représentative et test sur appareil cible.

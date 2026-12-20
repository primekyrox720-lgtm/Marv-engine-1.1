# Marv Football — preview isolée du stade gratuit

Cette branche est une zone de préparation séparée. Elle ne modifie ni `feature/marv-football-game` ni la scène de match actuelle.

## Source et licence

- Pack : Football Soccer Stadium and Club Grounds
- Source : https://3dassets.dev/packs/football-soccer-club-grounds
- Licence déclarée par le fournisseur : CC0 1.0 Universal (aucune attribution requise)
- 72 modèles GLB, 1 683 264 octets au total, 33 428 triangles annoncés pour le pack.
- Scène assemblée : https://cdn.3dassets.dev/assets/19143/v1/model.glb
- Manifeste des 72 modèles : https://3dassets.dev/api/v1/packs/football-soccer-club-grounds
- Démo/layout 83 placements : https://3dassets.dev/api/v1/demos/football-soccer-club-grounds

## Limites constatées avant import

- La scène assemblée fournie est une installation de football grandeur nature : terrain marqué 105 × 68 m, six baies de tribune, deux buts et drapeaux. Elle mesure environ 80 × 12,352 × 113,11 m.
- Le modèle de départ annoncé fait 274 392 octets, 6 076 triangles, 22 meshes, 7 matériaux, aucune texture, aucune animation.
- Le pack est explicitement tagué Low Poly et les assets sont déclarés générés par IA par le fournisseur. Ce n'est pas un stade photoréaliste.
- La démo publique de 83 placements utilise 23 modèles sur une zone 52 × 64 m. La description précise que les vestiaires et l'assemblage complet du stade ne sont pas placés dans cette démo.
- Le pack fournit du mobilier de vestiaire séparé (casiers, bancs, étagère à chaussures, douche, lavabo, toilettes, serviettes). Il ne fournit pas une pièce intérieure de vestiaire entièrement assemblée dans la scène de démo.
- Le terrain principal est beaucoup trop grand pour Volta 5v5. Le demi-terrain d'entraînement fourni mesure 38 × 52 m ; il faudra créer une disposition compacte dédiée après validation.

## Compatibilité Marv — analyse statique seulement

Le chargeur natif `engine/GltfLoader.cpp` utilise cgltf et traite les primitives triangulées, les nœuds, les matériaux PBR, les textures intégrées et les meshes skinnés. Le GLB assemblé annonce :
- pas de Draco ;
- pas de meshopt ;
- pas de KTX2 ;
- extension `KHR_mesh_quantization` ;
- matériaux sans texture.

Cela paraît favorable à une première lecture par cgltf, mais **aucun import réel dans Marv n'a encore été exécuté**. Le support effectif de `KHR_mesh_quantization`, l'orientation, l'échelle, les matériaux et les performances doivent être vérifiés avec le fichier binaire.

## Règle de sécurité du prototype

Ne pas changer `game/Game.cpp`, `Game.h`, `android/demo-assets.txt`, le mode de lancement, ni les scènes football existantes dans cette branche de préparation. Le fichier GLB n'est pas encore présent dans Git : la récupération du binaire doit précéder le test natif.

## Étapes de validation à faire

1. Récupérer le GLB source et le vérifier avec un parseur glTF indépendant.
2. Placer le modèle sous `assets/stadium_preview/source/` dans cette branche uniquement.
3. Créer une scène de test isolée qui charge ce modèle sans dépendre du mode match.
4. Compiler et capturer le rendu sur émulateur Android.
5. Montrer les captures et les métriques (meshes, matériaux, mémoire GPU, temps de chargement).
6. Attendre l'accord de l'utilisateur avant toute fusion ou remplacement de la scène de match.

## Fichiers de préparation

- `scene-source.json` : liens et métadonnées vérifiés, pas un fichier de scène exécutable.

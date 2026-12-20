# Marv Football — Prototype 01

Objectif de cette premiere tranche : une scene de football 3D jouable sur Android avec :
- un terrain de football a l'echelle ;
- un ballon dynamique ;
- un joueur humain en tenue de football, pilote au tactile ;
- un defenseur controle par une IA qui ferme l'angle, garde une distance et tente l'interception ;
- une camera de suivi et un affichage minimal.

## Architecture

Le prototype reutilise le runtime natif existant de Marv Engine (C++17, Vulkan, Jolt, chargeur glTF et Animator). Il ne depend pas de Godot ni d'un autre moteur de jeu.

- `FootballMatch` : etat et logique du duel joueur/defenseur/ballon.
- `FootballPrototype` : integration scene, chargement des assets, rendu et commandes Android (a raccorder a Game).
- `assets/football/` : modeles et animations dedies au football.

## Regles de la premiere version

1. Un seul joueur controllable et un seul defenseur IA.
2. Le defenseur se place entre le joueur et son but, suit a vitesse limitee et declenche une tentative d'interception a courte portee.
3. Le ballon reste au pied en conduite, puis passe en mouvement libre lors d'une frappe/passe.
4. Terrain cible : 105 x 68 metres ; buts et lignes visibles.
5. Le personnage final doit etre un vrai modele 3D rigge en tenue de football (maillot, short, chaussettes, chaussures). Un mannequin ou une capsule ne constitue pas le livrable visuel final.

## Etat

Cette branche prepare le module de simulation et son contrat d'integration. Le rendu de la scene, le modele sportif, les animations et le build Android doivent encore etre raccordes et testes avant de qualifier le prototype de jouable.

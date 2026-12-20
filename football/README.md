# Marv Football — Prototype 01

Prototype d'entrainement 1 contre 1 integre au runtime natif Android de Marv Engine.

## Ce qui est maintenant raccorde dans le code

- Scene Vulkan avec terrain de 105 x 68 m, lignes de touche, ligne mediane, cercle central, surfaces de reparation et buts simples.
- Ballon 3D procedural, controle au pied, frappe, rebond et friction.
- Logique de deplacement du joueur et defenseur IA dans `FootballMatch`.
- Avatar glTF Rocketbox `Sports_Male_01` charge deux fois pour le joueur et le defenseur.
- Animations Rocketbox partagees (repos, marche, course) reciblees sur les avatars.
- Commandes tactiles : joystick a gauche, sprint et frappe a droite, glissement sur la partie droite pour orienter la camera.
- Mode de lancement de prototype active par la propriete Android `debug.marv.view=football`.

## Lancer le mode football

Sur un appareil de test connecte avec ADB, definir la propriete avant de lancer l'application :

```sh
adb shell setprop debug.marv.view football
```

Puis lancer Marv Engine. Pour revenir au monde normal :

```sh
adb shell setprop debug.marv.view port
```

## Limites connues — transparence

- `Sports_Male_01` est l'avatar sportif present dans les assets du depot. Son nom indique un personnage sportif, mais sa tenue n'a pas encore ete verifiee comme un vrai equipement de football (maillot, short, chaussettes et crampons).
- Le ballon est une sphere generee proceduralement ; son materiau est encore uni, sans panneaux/noir et blanc ni texture realiste.
- Le but est une structure simple sans filet physique.
- Les animations de frappe, conduite de balle, tacle et gardien ne sont pas encore disponibles. Le ballon suit donc le joueur via la logique de prototype, et la frappe utilise une impulsion physique simplifiee.
- Le code a ete modifie sur la branche de fonctionnalite, mais aucun build Android ni test sur appareil n'a encore ete execute. Ne pas considerer ce prototype comme valide ou jouable avant compilation et essai sur telephone.

## Fichiers

- `FootballMatch.h/.cpp` : simulation joueur, ballon et defenseur IA.
- `Game.cpp/.h` : integration au cycle natif de chargement, mise a jour et rendu Vulkan.
- `CMakeLists.txt` : inclusion de `FootballMatch.cpp` dans la bibliotheque native.

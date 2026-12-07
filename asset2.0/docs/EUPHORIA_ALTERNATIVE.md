# Remplacer Euphoria : le "Marv Active Body"

Euphoria (NaturalMotion) est propriétaire et indisponible. Ce qui le rend unique n'est pas un algorithme secret mais trois couches :
1. **Muscles** : un ragdoll complet dont chaque articulation est motorisée vers une pose cible.
2. **Équilibre** : le personnage cherche activement à rester debout (centre de masse, pas de rattrapage).
3. **Comportements** : des réflexes (se protéger la tête, tendre les bras, s'agripper, tituber) choisis selon la situation.

Marv Engine a déjà la couche 1 (`game/Physics.*` : ragdoll Jolt SwingTwist + moteurs, relâchement, relevage). La meilleure solution est de **construire les couches 2 et 3 au-dessus de Jolt**, en C++, sans dépendance propriétaire.

## Architecture recommandée

```
Animation (Animator)  ->  pose cible
        |
Behaviour Brain (réflexes, priorités)  ->  modifie la pose cible + gains musculaires
        |
Balance Controller (COM, polygone d'appui, pas de rattrapage)
        |
Muscles : Stable PD par articulation -> moteurs Jolt SwingTwist (couple limité)
        |
Jolt Physics (sous-pas 120-240 Hz pour le ragdoll)
```

### Couche muscles (à améliorer)
- Passer aux **Stable PD controllers** (Tan, Liu, Turk 2011) : stables avec des gains élevés, donc personnage ferme sans exploser.
- Gains par groupe musculaire (jambes > tronc > bras > cou) et **couple max** réaliste par articulation.
- Masses et inerties anthropométriques (tables de Winter / Dempster).

### Couche équilibre (nouvelle)
- Calcul du centre de masse et de sa vitesse, projection sur le sol (capture point / modèle pendule inversé).
- Si le capture point sort du polygone d'appui : **pas de rattrapage** (placement du pied type SIMBICON) au lieu de tomber.
- Couples de hanche et de cheville pour corriger les petites poussées.

### Couche comportements (nouvelle, cœur "Euphoria")
| Comportement | Déclencheur | Action |
|---|---|---|
| Stagger | impact moyen | 1 à 4 pas de rattrapage, bras écartés |
| Brace | chute vers un mur/sol | IK des mains vers le point d'impact prévu |
| Protect head | chute arrière / explosion | mains vers la tête, menton rentré |
| Grab | rambarde ou voiture à portée | contrainte de saisie temporaire main-objet |
| Writhe | au sol blessé | mouvements faibles, main sur la blessure |
| Shot reaction | balle | impulsion locale sur l'os touché, perte de gain de la zone, escalade de la douleur |
| Car hit / ejection | véhicule | ragdoll actif qui tente de se rattraper puis se relâche |

Chaque comportement est un module qui reçoit l'état physique et sort des modifications de pose + gains. Un arbitre choisit selon la priorité.

## Références open source à étudier (licence vérifiée)
- **ashleve/ActiveRagdoll** (MIT, Unity) : suivi d'animation par PID, base simple.
- **DanilKhmyrov/godot-active-ragdoll** (MIT, Godot + Jolt) : puppet mode, pas de rattrapage, bras vers le sol, relevage. Le plus proche de notre stack (Jolt).
- **blugart-dev/kickback** (MIT, Godot) : réactions aux tirs façon Euphoria, sensing d'équilibre, machine à états.
- À éviter dans le code du moteur : projets GPL (contaminent la licence) ou qui lisent des données de GTA IV.

## Étape suivante (R&D) : aller au-delà d'Euphoria
Les jeux récents entraînent des **contrôleurs neuronaux physiques** (DeepMimic, AMP, PHC) qui imitent la motion capture tout en restant physiques. Plan :
1. Entraîner une politique en simulation (MuJoCo ou Isaac Lab) sur les clips CMU de `asset2.0/animations`.
2. Exporter un petit réseau (MLP de quelques centaines de neurones) en ONNX.
3. L'exécuter dans le moteur (ONNX Runtime Mobile ou inférence C++ maison) pour piloter les cibles des muscles Jolt.

## Plan de livraison
1. Stable PD + masses réalistes (1 à 2 semaines).
2. Balance controller + stagger (2 à 3 semaines).
3. Brace / protect head / shot reaction (3 à 4 semaines).
4. Grab + intégration véhicules (2 semaines).
5. R&D contrôleur neuronal (en parallèle, long terme).

# MARV — Architecture technique et premier quartier jouable

Statut : cahier des charges validé, architecture cible proposée.  
Branche de travail : `feature/vulkan-renderer-rearchitecture`.  
Décisions produit : solo, univers tropical fictif caribéen, campagne scénarisée + activités libres, caméras première et troisième personne.

## 1. État réel du dépôt au moment de cette spécification

Le dépôt possède déjà plusieurs fondations réutilisables :
- moteur Android natif C++17 / Vulkan 1.0 ;
- rendu PBR, matériaux ORM/normal maps, ombres, MSAA et lumières ponctuelles ;
- chargement de modèles glTF et animations squelettiques ;
- physique Jolt pour personnage, véhicules et ragdoll ;
- contrôleur tactile, entrée/sortie de véhicule et caméra de poursuite ;
- cycle jour/nuit, audio et système de streaming de décor avec LOD ;
- quartier portuaire décrit dans `assets/world/port.txt` ;
- mission de stationnement dans `game/ParkingMission.*`.

Ces systèmes existent dans le code, mais leur présence ne prouve pas encore qu'ils forment une boucle de jeu complète, stable et bien équilibrée. Les captures précédentes montrent un rendu de port encore simple ; certaines captures de niveaux étaient noires. Les étapes ci-dessous sont donc des objectifs à valider, pas des fonctionnalités déclarées terminées.

## 2. Architecture logique cible

Conserver `VulkanEngine` comme façade de rendu pendant la modularisation. Ne pas réécrire tout le moteur en une seule opération.

### Couche plateforme
- `AndroidApp` : cycle de vie NativeActivity, surface et événements tactiles.
- `InputRouter` : transforme les entrées tactiles/manette en actions abstraites.
- `SaveStore` : sauvegarde versionnée et atomique de la progression locale.

### Couche simulation
- `GameSession` : état global, pause, chargement et progression.
- `WorldSimulation` : horloge, météo, zones actives et mise à jour déterministe.
- `CharacterSystem` : contrôleur joueur, animations, interactions et caméra.
- `VehicleSystem` : véhicules, conduite, dégâts visuels et garages.
- `NpcSystem` : routines simples, navigation locale, réactions et densité adaptative.
- `MissionSystem` : objectifs, conditions, déclencheurs, récompenses et journal.
- `InteractionSystem` : points d'interaction communs (portes, PNJ, objets, commerces).
- `EconomyProgression` : monnaie virtuelle, inventaire, propriétés et déblocages.

### Couche monde et contenu
- `WorldStreamer` : conserver le chargement asynchrone glTF, LOD, budget GPU et hystérésis existants.
- `WorldDefinition` : données de quartiers, routes, volumes, points d'intérêt et limites.
- `NavigationData` : graphe de routes véhicules et chemins piétons par quartier.
- `SpawnDirector` : densité de PNJ/véhicules en fonction de la distance, de l'heure et des performances.
- `AssetCatalog` : identifiants stables, variantes LOD, collisions et dépendances.

### Couche rendu
- `VulkanEngine` demeure propriétaire des ressources Vulkan.
- Introduire progressivement `RenderDeviceVk`, `SwapchainVk`, `GpuResourceStore`, `ShadowRenderer`, `FrameScheduler` et `SceneRenderer`.
- Ajouter un graphe de rendu léger seulement après stabilisation des passes actuelles.
- Toute fonctionnalité HDR/post-traitement doit être activée selon les capacités réelles du GPU avec une voie de repli.
- Le thread de simulation ne détruit jamais directement une ressource GPU ; la libération reste différée et synchronisée avec les frames en vol.

## 3. Contrats entre systèmes

- La simulation avance à pas fixe (cible 60 Hz) avec accumulateur ; le rendu peut fonctionner à fréquence variable.
- Les commandes d'entrée sont converties en actions : déplacer, regarder, interagir, accélérer, freiner, changer de caméra.
- Les missions ne pilotent pas directement Vulkan ou la physique ; elles observent des événements de gameplay.
- Les PNJ et véhicules utilisent des budgets de simulation : proche = simulation complète, moyen = simulation simplifiée, loin = état approximé.
- Le streaming charge les données CPU en arrière-plan ; création/destruction des objets GPU sur le thread de rendu.
- Les sauvegardes contiennent des identifiants de contenu et des états, jamais des pointeurs ou handles Vulkan.

## 4. Premier quartier jouable : « Port-Soleil »

### Intention
Transformer le quartier portuaire existant en petite zone tropicale cohérente, dense et jouable. Le port sert de porte d'entrée vers les futures zones urbaines et rurales.

### Périmètre initial
- Quai principal et canal avec pont.
- Parc à conteneurs et entrepôts.
- Rue d'accès au port avec quelques commerces et habitations.
- Petite place de quartier et arrêt de transport.
- Front de mer avec phare et point de vue.
- Une liaison routière visible vers une zone encore fermée (future campagne).

Le premier niveau doit rester volontairement compact. Les limites de jeu sont explicites : pas de route qui se termine dans le vide, pas de bâtiments accessibles sans intérieur, pas de zone décorative qui semble jouable mais ne l'est pas.

### Boucle jouable minimale
1. Le joueur apparaît dans une zone sûre, avec une courte introduction.
2. Il peut marcher, courir, regarder librement et changer de caméra.
3. Il rencontre quelques PNJ avec dialogue contextuel.
4. Il rejoint un véhicule, monte, conduit et en sort.
5. Il accomplit cinq missions courtes reliées par un fil narratif.
6. Il reçoit des récompenses et débloque au moins une activité libre.
7. Il sauvegarde, quitte et reprend sans perdre sa progression.

### Cinq missions vertical-slice
1. **Premier service** : rejoindre le responsable du quai et apprendre l'interaction.
2. **Livraison locale** : prendre un véhicule utilitaire et livrer une cargaison dans le quartier.
3. **Stationnement précis** : réutiliser et améliorer la mission de parking existante.
4. **Panne au bord du canal** : rejoindre un PNJ, diagnostiquer un objectif simple et rapporter un objet.
5. **Fin de journée au phare** : conduire jusqu'au point de vue et conclure le premier chapitre.

Les missions restent non violentes dans cette première tranche afin de concentrer le développement sur le monde, la conduite, les interactions et la narration.

## 5. Caméras

- Troisième personne : caméra épaule à pied et caméra de poursuite en véhicule.
- Première personne : caméra à hauteur des yeux à pied et caméra cockpit simplifiée en véhicule.
- Commutation instantanée par bouton ; position et orientation interpolées pour éviter les sauts.
- Collisions caméra contre géométrie, limites de pitch et sensibilité tactile réglable.
- Les deux modes utilisent le même contrôleur de personnage et la même simulation.

## 6. PNJ et circulation — périmètre réaliste

Pour la première version, viser une petite population crédible plutôt qu'une foule coûteuse :
- 8 à 12 piétons actifs à proximité ;
- 3 à 6 véhicules circulant sur des routes définies ;
- routines simples : marcher, attendre, entrer/sortir d'un point d'intérêt ;
- navigation par graphe de chemins avec évitement local rudimentaire ;
- simulation réduite ou désactivée hors du rayon actif ;
- densité ajustable selon la mémoire et le temps de frame.

Les nombres sont des cibles de conception à mesurer sur appareils réels, pas des performances déjà obtenues.

## 7. Cibles techniques et profils

- Simulation : pas fixe 60 Hz, rattrapage plafonné après une pause.
- Profil Bas : textures et ombres réduites, densité PNJ faible, effets désactivés.
- Profil Moyen : LOD et éclairage équilibrés, densité moyenne.
- Profil Élevé : meilleures ombres, textures et effets si les capacités le permettent.
- Budget initial à profiler : mémoire GPU du décor streamé, temps CPU simulation, temps GPU frame, nombre de draw calls et chargements par seconde.
- Les objectifs FPS et mémoire seront fixés après mesures sur au moins un téléphone d'entrée de gamme et un appareil de milieu de gamme.

## 8. Plan de réalisation

### Étape 0 — Audit et stabilisation
- Vérifier la scène port, les captures noires, les logs et les chemins d'assets.
- Ajouter un écran de diagnostic avec nom du GPU, profil actif, FPS et état du streaming.
- Définir une scène de référence reproductible pour les tests.

### Étape 1 — Vertical slice Port-Soleil
- Corriger le parcours piéton et la conduite dans le quartier.
- Définir les routes et les points d'intérêt.
- Ajouter interactions et dialogues simples.
- Formaliser le système de missions et brancher les cinq missions.
- Ajouter sauvegarde locale versionnée.
- Valider les deux caméras.

### Étape 2 — Vie du quartier
- Ajouter PNJ et trafic avec budgets adaptatifs.
- Ajouter horaires et variations jour/nuit visibles.
- Ajouter audio d'ambiance par zone.
- Ajouter intérieurs ciblés : garage, bureau du port et petit commerce.

### Étape 3 — Extension de la carte
- Ajouter le centre urbain dense.
- Connecter la périphérie et la campagne.
- Mettre en place les transitions et le streaming multi-quartiers.

### Étape 4 — Qualité et optimisation
- Modulariser les responsabilités Vulkan sans casser la voie actuelle.
- HDR + tone mapping réellement validés.
- IBL, ombres en cascades, SSAO et anti-aliasing temporel selon compatibilité.
- Profilage sur matériel Android physique.

## 9. Critères d'acceptation du premier quartier

La tranche est considérée jouable lorsque :
- elle démarre sans écran noir sur l'appareil de test ;
- le joueur peut parcourir la zone sans traverser les bâtiments ou tomber hors du monde ;
- les caméras première et troisième personne fonctionnent à pied et en véhicule ;
- l'entrée/sortie et la conduite du véhicule sont fiables ;
- les PNJ et véhicules suivent leurs chemins sans blocage permanent ;
- les cinq missions peuvent être terminées dans l'ordre et après rechargement ;
- la sauvegarde restaure position sûre, argent, mission et déblocages ;
- les captures d'écran automatiques montrent des scènes non noires aux points de contrôle ;
- les performances sont consignées sur appareil physique, séparément de SwiftShader.

## 10. Hors périmètre de la première tranche

- Multijoueur.
- Carte gigantesque entièrement ouverte.
- Destruction avancée des bâtiments.
- Simulation complète de chaque PNJ hors écran.
- Système criminel complexe.
- Promesse de parité graphique avec Unreal Engine 5.

La priorité est un petit quartier cohérent, stable et rejouable. L'extension du monde vient après la validation de cette base.

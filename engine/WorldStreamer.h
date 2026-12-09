#pragma once
// Streaming du monde : les modeles du decor sont charges et decharges selon la distance a la camera,
// avec plusieurs niveaux de detail (LOD) par modele.
//
//  - La description du quartier est une donnee (fichier texte, ex: world/port.txt), pas du code.
//  - Lecture et decodage (glTF, meshopt, KTX2) sur un thread de fond : le jeu ne se fige pas.
//  - Envoi au GPU sur le thread de rendu, avec un budget par frame (pas de pic de temps de frame).
//  - Hysteresis sur les distances (pas de clignotement de LOD a la frontiere).
//  - Tant que le LOD voulu n'est pas pret, on dessine le LOD le plus proche deja charge (pas de trou).
//  - Changement de LOD en fondu (trame de pixels complementaires, ~0,8 s), ombre comprise : plus de "pop" visible.
//    Meme chose quand un modele entre ou sort de la distance de vue.
//  - Le LOD affiche ne depend que de la distance : la vitesse sert seulement a precharger
//    (le LOD et ses textures ne changent plus quand on accelere ou qu'on freine).
//  - Les ressources inutilisees sont liberees apres un delai, et plus vite si le budget memoire est depasse.
#include "GltfLoader.h"
#include "Model.h"
#include "WorldData.h"
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class VulkanEngine;

struct StreamingConfig {
    float lodDistance[2] = {45.0f, 130.0f};  // LOD0 en dessous de 45 m, LOD1 jusqu'a 130 m, LOD2 au-dela
    float hysteresis = 12.0f;                // marge (m) avant de changer de niveau ou de decharger
    float unloadDelay = 3.0f;                // secondes sans utilisation avant liberation
    size_t gpuBudgetBytes = 192u * 1024u * 1024u;  // budget memoire GPU du decor streame
    size_t uploadBytesPerFrame = 6u * 1024u * 1024u;  // budget d'envoi GPU par frame (au moins 1 modele)
    uint32_t maxTextureSize = 1024;          // textures reduites a 1024 px (Adreno 5xx : memoire limitee)
    float lodFadeTime = 0.8f;                // duree du fondu entre deux LOD (s), 0 = changement sec
};

struct StreamStats {
    int instances = 0, visible = 0, drawn = 0;
    int resourcesLoaded = 0, resourcesPending = 0;
    int fading = 0;  // instances en cours de fondu de LOD
    size_t gpuBytes = 0;
};

class WorldStreamer {
public:
    WorldStreamer() = default;
    ~WorldStreamer();
    WorldStreamer(const WorldStreamer&) = delete;
    WorldStreamer& operator=(const WorldStreamer&) = delete;

    // Lit la description du monde et demarre le thread de chargement.
    bool init(VulkanEngine* engine, const std::string& layoutPath, const StreamingConfig& config = {});
    void shutdown();

    // Collision : appelle cb pour chaque instance "collision 1" avec la geometrie du LOD le plus simple
    // (chargee une fois, sans textures). A appeler apres init, avant la boucle de jeu.
    void buildCollision(const std::function<void(const Model&, const Mat4&)>& cb);

    // Chaque frame, avant render : choix des LOD, demandes de chargement, envois GPU, liberations.
    // focus = position de la camera, velocity = vitesse du joueur (anticipation en voiture).
    void update(float dt, Vec3 focus, Vec3 velocity);
    // Soumet les instances visibles (apres VulkanEngine::setCamera, avant renderFrame).
    void draw(VulkanEngine& engine);
    // Lumieres des instances proches (lampadaires, projecteurs), ponderees par night (0..1).
    void collectLights(float night, Vec3 focus, std::vector<PointLight>& out) const;

    const StreamStats& stats() const { return stats_; }

private:
    struct LightDef { bool enabled = false; Vec3 offset; float radius = 20.0f, intensity = 60.0f; Vec3 color{1, 1, 1}; float cosOuter = -2.0f, cosInner = 1.0f; };
    struct AssetDef {
        std::string name;
        std::vector<std::string> files;  // du plus detaille (LOD0) au plus simple
        float maxDistance = 300.0f;
        bool collide = false;
        LightDef light;
        int resource[3] = {-1, -1, -1};  // une ressource par fichier
        float radius = 0.0f;             // rayon englobant (mesure a l'init sur le LOD le plus simple)
        Vec3 center;                     // centre des bornes (espace modele)
        std::unique_ptr<Model> collision;  // geometrie de collision (LOD le plus simple), le temps de buildCollision
    };
    struct Instance {
        int asset = -1;
        Mat4 world;
        Vec3 position;
        float scale = 1.0f;
        int wanted = -1;   // niveau voulu (-1 = hors de portee)
        int drawn = -1;    // ressource dessinee (peut differer de wanted pendant un chargement)
        int fadeFrom = -1; // ressource qui s'efface pendant le fondu (-1 = aucune)
        float fade = 1.0f; // avancement du fondu vers drawn (0 = debut, 1 = termine)
    };
    enum class ResState { Unloaded, Queued, Loading, Parsed, Ready };
    struct Resource {
        int asset = -1, level = 0;
        std::string path, modelId;
        ResState state = ResState::Unloaded;
        std::unique_ptr<GltfCpuModel> cpu;  // resultat du thread de fond, en attente d'envoi GPU
        Model model;
        std::vector<Mat4> bind;             // matrices de repos (cache, evite un calcul par instance)
        size_t gpuBytes = 0;
        float idleTime = 0.0f;
        float priority = 1e9f;              // distance la plus courte demandee (plus petit = plus urgent)
        int users = 0;
        bool failed = false;
    };

    bool parseLayout(const std::string& text);
    int levelFor(const AssetDef& a, float dist, int current) const;
    void workerLoop();
    void release(Resource& r);

    VulkanEngine* engine_ = nullptr;
    StreamingConfig config_;
    std::vector<AssetDef> assets_;
    std::vector<Instance> instances_;
    std::vector<Resource> resources_;
    StreamStats stats_;
    size_t gpuBytes_ = 0;

    // Thread de chargement : file d'indices de ressources, triee par priorite a chaque update
    std::thread worker_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<int> queue_;
    std::vector<std::pair<int, std::unique_ptr<GltfCpuModel>>> done_;  // nullptr = echec de lecture
    bool stop_ = false;
    bool running_ = false;
};

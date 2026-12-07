#pragma once
// Mission "parking" : le joueur rejoint la voiture a pied, monte (portiere animee), roule jusqu'a la
// place indiquee et s'y gare (bien aligne, a l'arret). 3 niveaux de difficulte croissante.
// Tout est dessine avec des formes (pas de texte) : balise lumineuse, cadre au sol, fleche au bord
// de l'ecran, jauge de stationnement, etoiles.
#include "../engine/VulkanEngine.h"
#include <vector>

class ParkingMission {
public:
    enum class Phase { FindCar, Drive, Success, Finished };

    struct Neighbor { Vec3 pos; float yaw; bool police; };  // voiture garee autour de la place (monde)
    struct Level {
        Vec3 center;          // centre de la place (monde, au sol)
        float yaw;            // orientation de la place (avant = +Z local)
        float halfWidth;      // demi-largeur (X local)
        float halfLength;     // demi-longueur (Z local)
        float parTime;        // temps pour 3 etoiles (secondes)
        bool allowReverse;    // accepte la voiture garee dans les deux sens
        std::vector<Neighbor> neighbors;
    };

    // Enregistre les meshes et materiaux des marqueurs. A appeler apres VulkanEngine::init.
    void init(VulkanEngine& engine);
    const std::vector<Level>& levels() const { return levels_; }

    struct Input {
        bool playerOnFoot = false;
        bool playerDriving = false;
        Vec3 playerPos;
        Mat4 carWorld;
        float carSpeedKmh = 0.0f;
        Vec3 carDoorWorld;    // point devant la portiere conducteur (monde)
        Vec3 carHalfExtents;  // demi-taille de la voiture (X largeur, Z longueur)
        Vec3 carCenterLocal;  // centre des bounds dans l'espace voiture
    };
    void update(float dt, const Input& in);
    void notifyImpact(float deltaV);  // choc de la voiture du joueur (penalite)

    // Marqueurs 3D (avant renderFrame) puis interface (camera = la meme que setCamera).
    void render(VulkanEngine& engine, Vec3 camPos, Vec3 camTarget, float fovDeg, float time) const;

    Phase phase() const { return phase_; }
    int level() const { return level_; }
    // Lumiere de la balise (a passer a VulkanEngine::addLight)
    PointLight beaconLight(float time) const;

private:
    void drawArrowTo(VulkanEngine& e, const Mat4& viewProj, Vec3 world, Vec4 color, float time) const;
    int starsFor(float t, int impacts) const;

    std::vector<Level> levels_;
    Phase phase_ = Phase::FindCar;
    int level_ = 0;
    float levelTime_ = 0.0f;
    float holdTime_ = 0.0f;       // temps passe bien gare a l'arret
    float successTime_ = 0.0f;
    float impactFlash_ = 0.0f;
    int impacts_ = 0;
    float impactCooldown_ = 0.0f;
    int lastStars_ = 0;
    int totalStars_ = 0;
    // Etat de la place pour la couleur du cadre : 0 = dehors, 1 = dedans mal gare, 2 = bien gare
    int spotState_ = 0;
    float distance_ = 0.0f;
    float startDistance_ = 1.0f;
    Vec3 carPos_, doorPos_;
    bool ready_ = false;
};

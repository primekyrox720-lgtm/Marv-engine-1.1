#pragma once
// Jeu : monde ouvert, voiture physique (Jolt), personnage controle au tactile, entree/sortie de voiture
// animee avec ouverture des portieres, pietons a corps actif (ragdoll motorise) et son procedural.
#include "../engine/Animator.h"
#include "../engine/DayNight.h"
#include "../engine/Model.h"
#include "../engine/VulkanEngine.h"
#include "../engine/RoadNetwork.h"
#include "../engine/WorldStreamer.h"
#include "Audio.h"
#include "ParkingMission.h"
#include "Physics.h"
#include <memory>
#include <string>
#include <vector>

struct CarInstance {
    Model* model = nullptr;
    phys::Vehicle vehicle;
    float doorAngle[4] = {0, 0, 0, 0};   // radians, + = ouverte
    float doorTarget[4] = {0, 0, 0, 0};
    float doorSpeed = 2.6f;
    std::vector<Mat4> globals;
    int doorNodes[4] = {-1, -1, -1, -1};  // FL, FR, RL, RR
    int wheelNodes[4] = {-1, -1, -1, -1}; // steer_FL, steer_FR, wheel_RL, wheel_RR
    int steeringWheelNode = -1;
    // Portiere conducteur (calculee depuis le modele : gauche = +X, droite = -X pour les conduites a droite)
    int driverDoor = 0;        // index dans doorNodes (0 = FL, 1 = FR)
    float driverSide = 1.0f;   // +1 = conducteur a gauche (+X), -1 = a droite (-X)
    Vec3 doorStand{1.32f, 0.0f, 0.05f};   // devant la portiere, a l'exterieur
    Vec3 doorIn{0.98f, 0.0f, -0.25f};     // dans l'ouverture de la portiere
    Vec3 seat{0.37f, 0.08f, -0.38f};      // siege conducteur
    float throttle = 0.0f;
    bool engineOn = false;
    bool siren = false;  // gyrophares (voiture de police)
};

enum class PersonState {
    OnFoot,
    WalkToCar, OpeningDoor, GettingIn, ClosingDoorIn, Driving,
    OpeningDoorOut, GettingOut, ClosingDoorOut,
    Ragdoll, GettingUp,
};

struct Clips {
    int idle = -1, walk = -1, run = -1, sitDown = -1, sitIdle = -1, standUp = -1, crouchIdle = -1, crouchOut = -1;
};

struct Person {
    Model* model = nullptr;
    Animator anim;
    Clips clips;
    phys::ActiveRagdoll ragdoll;
    PersonState state = PersonState::OnFoot;
    float stateTime = 0.0f;
    Vec3 pos;
    float yaw = 0.0f;
    Vec3 velocity;
    std::vector<Mat4> animGlobals, globals;
    std::vector<std::vector<Mat4>> palettes;
    float stillTime = 0.0f;
    float stepTimer = 0.0f;
    // PNJ : patrouille entre deux points
    bool npc = false;
    Vec3 pathA, pathB;
    bool toB = true;
    float hitCooldown = 0.0f;
};

struct TouchState {
    int id = -1;
    int role = 0;
    float x = 0, y = 0, sx = 0, sy = 0;
};

class Game {
public:
    bool init(ANativeWindow* window, uint32_t width, uint32_t height);
    void update(float dt);
    void render(float dt);
    void shutdown();
    bool ready() const { return engine_ != nullptr; }

    void onTouchDown(int id, float x, float y);
    void onTouchMove(int id, float x, float y);
    void onTouchUp(int id, float x, float y);

private:
    enum Button { BTN_NONE = 0, BTN_STICK, BTN_CAMERA, BTN_ACTION, BTN_SPRINT, BTN_JUMP, BTN_RAGDOLL, BTN_GAS, BTN_BRAKE, BTN_HANDBRAKE, BTN_COUNT };
    struct ButtonDef { Button id; float x, y, r; Vec4 color; bool visible; };

    void loadAssets();
    bool loadClip(const std::string& name);
    void setupPerson(Person& p, Model* model, Vec3 pos, float yaw);
    void buildWorld();
    void layoutButtons();
    Button hitButton(float x, float y) const;
    bool held(Button b) const;
    Vec3 stickVector() const;  // x = droite, y = haut (-1..1)

    void updatePlayer(float dt);
    void updateNpc(Person& p, float dt);
    void updatePersonAnimation(Person& p, float dt);
    void updateCar(CarInstance& car, float dt);
    void updateCamera(float dt);
    void updateDayNight(float dt);
    void submitLights();
    void keepPlayerOnLand(float dt);  // remise sur le quai apres une chute a l'eau
    void startRagdoll(Person& p, Vec3 velocity);
    void updateRagdoll(Person& p, float dt);
    void computeCarGlobals(CarInstance& car);
    Mat4 personWorld(const Person& p) const;
    bool nearDriverDoor() const;

    std::unique_ptr<VulkanEngine> engine_;
    phys::World physics_;
    Audio audio_;
    bool audioReady_ = false;

    Model sedan_, taxi_, police_, garage_, streetLamp_;
    std::vector<Vec3> lampLights_;  // position monde des ampoules des lampadaires
    std::vector<Mat4> lampWorlds_;  // lampadaires des rues (dessines hors chunks : pas d'apparition brutale)
    Mat4 garageWorld_ = Mat4::identity();
    RoadNetwork city_;              // rues, trottoirs et marquages (world/city.txt)
    bool cityReady_ = false;

    // Cycle jour/nuit (GTA 4 : 2 s reelles = 1 min de jeu -> 0.5 min/s, journee de 48 min)
    float timeOfDay_ = 17.5f;       // heure de depart : fin d'apres-midi pour voir le coucher de soleil
    float gameMinutesPerSecond_ = 0.5f;
    LightingState lighting_;
    std::vector<std::unique_ptr<Model>> avatars_;
    std::vector<AnimClip> clips_;
    std::vector<std::string> clipNames_;

    std::vector<std::unique_ptr<CarInstance>> cars_;
    CarInstance* playerCar_ = nullptr;
    std::vector<std::unique_ptr<Person>> people_;
    Person* player_ = nullptr;
    phys::Character playerController_;

    // Camera facon Rockstar (GTA) : epaule a pied, poursuite en voiture, anti-collision
    Vec3 camPos_{0, 3, -8}, camTarget_{0, 1, 0};
    float camYaw_ = 3.14159f, camPitch_ = 0.18f, camDist_ = 3.4f;
    float camIdle_ = 0.0f;
    Vec3 camPivot_{0, 1.5f, 0};    // point suivi, lisse (amorti)
    float camDistSmooth_ = 3.4f;   // distance courante (raccourcie par les murs, revient doucement)
    float camShoulder_ = 0.45f;    // decalage epaule droite (lisse)
    float camFov_ = 52.0f;         // champ de vision courant (lisse)
    float camCarPitch_ = 0.0f;     // inclinaison supplementaire en voiture (vitesse)
    Vec3 camLookAhead_;            // anticipation de la trajectoire en voiture

    // Tactile
    std::vector<TouchState> touches_;
    std::vector<ButtonDef> buttons_;
    float stickCx_ = 0, stickCy_ = 0;
    bool actionPressed_ = false, jumpPressed_ = false, ragdollPressed_ = false;
    float time_ = 0.0f;
    float lastImpactSpeed_ = 0.0f;
    Vec3 lastCarVel_;

    // Mission parking (rejoindre la voiture, rouler, se garer)
    ParkingMission mission_;

    // Quartier du port : decor streame selon la distance (assets/world/port.txt)
    WorldStreamer streamer_;
    float streamLogTimer_ = 0.0f;
    // Derniere position sure (au sol, hors de l'eau) du joueur a pied et de sa voiture
    Vec3 safeFootPos_;
    Vec3 safeCarPos_;
    float safeCarYaw_ = 0.0f;
    float safeTimer_ = 0.0f;
    Vec3 missionCarVel_;
};

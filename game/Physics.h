#pragma once
// Physique Jolt : monde, vehicule a roues, personnage controle, corps actif (ragdoll motorise).
#include "../engine/Model.h"
#include <memory>
#include <string>
#include <vector>

namespace JPH {
class PhysicsSystem;
class TempAllocator;
class JobSystem;
class BodyInterface;
class VehicleConstraint;
class CharacterVirtual;
class Ragdoll;
class RagdollSettings;
class BroadPhaseLayerInterfaceTable;
class ObjectVsBroadPhaseLayerFilterTable;
class ObjectLayerPairFilterTable;
}

namespace phys {

enum Layer : uint16_t { NON_MOVING = 0, MOVING = 1, RAGDOLL = 2, NUM_LAYERS = 3 };

class World {
public:
    World();
    ~World();
    bool init();
    void shutdown();
    void step(float dt);

    void addGroundPlane(float halfSize);
    // Boite statique (dalles de sol des quartiers, fond marin)
    void addStaticBox(Vec3 center, Vec3 halfExtents);
    // Ajoute la geometrie de collision d'un modele (keepCollisionMesh) en statique
    void addStaticModel(const Model& model, const Mat4& world);
    // Corps dynamique en boite (voitures garees, props)
    uint32_t addDynamicBox(Vec3 center, Vec3 halfExtents, Quat rot, float mass);
    Mat4 bodyTransform(uint32_t bodyId) const;

    JPH::PhysicsSystem* system() { return system_.get(); }
    JPH::TempAllocator* temp() { return temp_.get(); }
    JPH::BodyInterface& bodies();
    Vec3 gravity() const;
    // Lancer de rayon contre le decor et les vehicules (ignore les ragdolls et le corps ignoreBody).
    // Retourne true si touche, fraction = position de l'impact entre from (0) et to (1).
    bool castRay(Vec3 from, Vec3 to, float& fraction, uint32_t ignoreBody = 0xffffffff) const;

private:
    std::unique_ptr<JPH::TempAllocator> temp_;
    std::unique_ptr<JPH::JobSystem> jobs_;
    std::unique_ptr<JPH::BroadPhaseLayerInterfaceTable> bpLayers_;
    std::unique_ptr<JPH::ObjectLayerPairFilterTable> pairFilter_;
    std::unique_ptr<JPH::ObjectVsBroadPhaseLayerFilterTable> objBpFilter_;
    std::unique_ptr<JPH::PhysicsSystem> system_;
    float accumulator_ = 0.0f;
    bool ready_ = false;
};

// Vehicule 4 roues (traction avant) construit depuis les noeuds du GLB :
// steer_FL / steer_FR / wheel_RL / wheel_RR, rayon depuis la position des roues.
class Vehicle {
public:
    ~Vehicle();
    bool create(World& world, const Model& car, Vec3 position, float yaw);
    void destroy();
    void setInput(float throttle, float steer, float brake, bool handBrake);
    // Replace le vehicule (remise sur la route apres une chute a l'eau), vitesses remises a zero
    void teleport(Vec3 position, float yaw);
    Mat4 transform() const;
    Vec3 position() const;
    Vec3 velocity() const;
    Vec3 forward() const;
    float speedKmh() const;
    float engineRpm() const;
    float wheelSlip() const;  // 0..1 pour le crissement des pneus
    float steerAngle() const { return steer_; }
    // Matrice roue (espace vehicule), orientation neutre = identite
    Mat4 wheelLocalTransform(int i) const;
    uint32_t bodyId() const { return bodyId_; }

private:
    World* world_ = nullptr;
    uint32_t bodyId_ = 0xffffffff;
    JPH::VehicleConstraint* constraint_ = nullptr;
    float steer_ = 0.0f;
};

class Character {
public:
    ~Character();
    bool create(World& world, Vec3 position);
    void destroy();
    // Vitesse horizontale souhaitee (m/s, espace monde)
    void update(World& world, float dt, Vec3 desiredVelocity, bool jump);
    void teleport(Vec3 position);
    Vec3 position() const;
    Vec3 velocity() const;
    bool onGround() const;

private:
    JPH::CharacterVirtual* character_ = nullptr;
    float verticalVel_ = 0.0f;
};

// "Corps actif" : ragdoll Jolt dont les articulations sont des moteurs qui suivent la pose
// animee avec une force musculaire variable (equivalent libre d'Euphoria / NaturalMotion).
class ActiveRagdoll {
public:
    ~ActiveRagdoll();
    bool build(World& world, const Model& avatar, uint32_t groupId);
    void destroy();

    // Active la physique a partir de la pose animee courante (globals = espace modele).
    void activate(const Mat4& characterWorld, const std::vector<Mat4>& globals, Vec3 initialVelocity);
    void deactivate();
    bool active() const { return active_; }

    // Les muscles visent la pose cible (espace modele) avec une force 0..1.
    void drive(const Mat4& characterWorld, const std::vector<Mat4>& targetGlobals, float muscleStrength);
    void applyImpulse(Vec3 impulse, int partIndex = -1);

    // Ecrit les transformations des os simules dans globals (espace modele de characterWorld),
    // les os non simules (doigts, visage) suivent leur parent.
    void readPose(const Mat4& characterWorld, const Model& avatar, const std::vector<Mat4>& animGlobals,
                  std::vector<Mat4>& outGlobals) const;
    Vec3 pelvisPosition() const;
    Vec3 pelvisVelocity() const;
    Vec3 headPosition() const;
    bool faceUp() const;  // vrai si le torse regarde le ciel

private:
    struct PartDef { int node; int parentPart; };
    World* world_ = nullptr;
    JPH::Ragdoll* ragdoll_ = nullptr;
    JPH::RagdollSettings* settings_ = nullptr;
    std::vector<PartDef> parts_;
    bool active_ = false;
};

}  // namespace phys

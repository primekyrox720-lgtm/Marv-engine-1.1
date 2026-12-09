#include "Physics.h"

#include <Jolt/Jolt.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayerInterfaceTable.h>
#include <Jolt/Physics/Collision/BroadPhase/ObjectVsBroadPhaseLayerFilterTable.h>
#include <Jolt/Physics/Collision/ObjectLayerPairFilterTable.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Ragdoll/Ragdoll.h>
#include <Jolt/Physics/Vehicle/VehicleCollisionTester.h>
#include <Jolt/Physics/Vehicle/VehicleConstraint.h>
#include <Jolt/Physics/Vehicle/WheeledVehicleController.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Skeleton/Skeleton.h>
#include <Jolt/Skeleton/SkeletonPose.h>

#include <android/log.h>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cmath>
#include <thread>

#define PLOGI(...) __android_log_print(ANDROID_LOG_INFO, "Physics", __VA_ARGS__)

using namespace JPH::literals;

namespace phys {

static JPH::Vec3 toJ(Vec3 v) { return JPH::Vec3(v.x, v.y, v.z); }
static Vec3 fromJ(JPH::Vec3 v) { return {v.GetX(), v.GetY(), v.GetZ()}; }
static JPH::Quat toJ(Quat q) { return JPH::Quat(q.x, q.y, q.z, q.w).Normalized(); }
static Quat fromJ(JPH::Quat q) { return {q.GetX(), q.GetY(), q.GetZ(), q.GetW()}; }
static Mat4 fromJ(const JPH::Mat44& m) {
    Mat4 r;
    for (int c = 0; c < 4; ++c) {
        JPH::Vec4 col = m.GetColumn4(c);
        r.m[c * 4 + 0] = col.GetX(); r.m[c * 4 + 1] = col.GetY(); r.m[c * 4 + 2] = col.GetZ(); r.m[c * 4 + 3] = col.GetW();
    }
    return r;
}
static Mat4 rigid(Vec3 t, Quat q) { return Mat4::fromTRS(t, q, Vec3{1, 1, 1}); }
// Supprime l'echelle d'une matrice (Jolt ne gere que des transformations rigides)
static void decomposeRigid(const Mat4& m, Vec3& t, Quat& q) { Vec3 s; m.decompose(t, q, s); }

static bool gJoltRegistered = false;

static void joltTrace(const char* fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    PLOGI("%s", buf);
}
#ifdef JPH_ENABLE_ASSERTS
static bool joltAssert(const char* expr, const char* msg, const char* file, JPH::uint line) {
    PLOGI("Assert Jolt %s:%u (%s) %s", file, line, expr, msg ? msg : "");
    return false;
}
#endif

World::World() = default;
World::~World() { shutdown(); }

bool World::init() {
    if (!gJoltRegistered) {
        JPH::RegisterDefaultAllocator();
        JPH::Trace = joltTrace;
        JPH_IF_ENABLE_ASSERTS(JPH::AssertFailed = joltAssert;)
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
        gJoltRegistered = true;
    }
    temp_ = std::make_unique<JPH::TempAllocatorImpl>(16 * 1024 * 1024);
    int threads = std::max(1, std::min(3, static_cast<int>(std::thread::hardware_concurrency()) - 1));
    jobs_ = std::make_unique<JPH::JobSystemThreadPool>(4096, JPH::cMaxPhysicsBarriers, threads);

    pairFilter_ = std::make_unique<JPH::ObjectLayerPairFilterTable>(NUM_LAYERS);
    pairFilter_->EnableCollision(MOVING, NON_MOVING);
    pairFilter_->EnableCollision(MOVING, MOVING);
    pairFilter_->EnableCollision(RAGDOLL, NON_MOVING);
    pairFilter_->EnableCollision(RAGDOLL, MOVING);
    pairFilter_->EnableCollision(RAGDOLL, RAGDOLL);

    bpLayers_ = std::make_unique<JPH::BroadPhaseLayerInterfaceTable>(NUM_LAYERS, 2);
    bpLayers_->MapObjectToBroadPhaseLayer(NON_MOVING, JPH::BroadPhaseLayer(0));
    bpLayers_->MapObjectToBroadPhaseLayer(MOVING, JPH::BroadPhaseLayer(1));
    bpLayers_->MapObjectToBroadPhaseLayer(RAGDOLL, JPH::BroadPhaseLayer(1));
    objBpFilter_ = std::make_unique<JPH::ObjectVsBroadPhaseLayerFilterTable>(*bpLayers_, 2, *pairFilter_, NUM_LAYERS);

    system_ = std::make_unique<JPH::PhysicsSystem>();
    system_->Init(4096, 0, 4096, 2048, *bpLayers_, *objBpFilter_, *pairFilter_);
    system_->SetGravity(JPH::Vec3(0, -9.81f, 0));
    ready_ = true;
    return true;
}

void World::shutdown() {
    system_.reset();
    objBpFilter_.reset();
    pairFilter_.reset();
    bpLayers_.reset();
    jobs_.reset();
    temp_.reset();
    ready_ = false;
}

JPH::BodyInterface& World::bodies() { return system_->GetBodyInterface(); }
Vec3 World::gravity() const { return fromJ(system_->GetGravity()); }

namespace {
// Le rayon de camera ne doit pas buter sur les ragdolls (passants, joueur au sol)
class NoRagdollLayerFilter final : public JPH::ObjectLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer layer) const override { return layer != RAGDOLL; }
};
}

bool World::castRay(Vec3 from, Vec3 to, float& fraction, uint32_t ignoreBody) const {
    fraction = 1.0f;
    if (!ready_ || !system_) return false;
    JPH::RRayCast ray(JPH::RVec3(from.x, from.y, from.z), toJ(to - from));
    JPH::RayCastResult hit;
    NoRagdollLayerFilter layerFilter;
    JPH::BroadPhaseLayerFilter bpFilter;
    JPH::IgnoreSingleBodyFilter ignoreOne{JPH::BodyID(ignoreBody)};
    JPH::BodyFilter acceptAll;
    const JPH::BodyFilter& bodyFilter = ignoreBody != 0xffffffff ? static_cast<const JPH::BodyFilter&>(ignoreOne) : acceptAll;
    if (!system_->GetNarrowPhaseQuery().CastRay(ray, hit, bpFilter, layerFilter, bodyFilter)) return false;
    fraction = hit.mFraction;
    return true;
}

void World::step(float dt) {
    if (!ready_) return;
    constexpr float kStep = 1.0f / 60.0f;
    accumulator_ = std::min(accumulator_ + dt, 4 * kStep);
    while (accumulator_ >= kStep) {
        system_->Update(kStep, 1, temp_.get(), jobs_.get());
        accumulator_ -= kStep;
    }
}

void World::addGroundPlane(float halfSize) {
    JPH::BodyCreationSettings s(new JPH::BoxShape(JPH::Vec3(halfSize, 1.0f, halfSize)), JPH::RVec3(0, -1.0f, 0),
                                JPH::Quat::sIdentity(), JPH::EMotionType::Static, NON_MOVING);
    s.mFriction = 0.9f;
    bodies().CreateAndAddBody(s, JPH::EActivation::DontActivate);
}

void World::addStaticBox(Vec3 center, Vec3 halfExtents) {
    JPH::BodyCreationSettings s(new JPH::BoxShape(toJ(halfExtents)), JPH::RVec3(center.x, center.y, center.z),
                                JPH::Quat::sIdentity(), JPH::EMotionType::Static, NON_MOVING);
    s.mFriction = 0.9f;
    bodies().CreateAndAddBody(s, JPH::EActivation::DontActivate);
}

void World::addStaticModel(const Model& model, const Mat4& world) {
    if (model.collisionIndices.size() < 3) return;
    JPH::VertexList verts;
    verts.reserve(model.collisionVertices.size());
    for (const Vec3& v : model.collisionVertices) {
        Vec3 w = world.transformPoint(v);
        verts.push_back(JPH::Float3(w.x, w.y, w.z));
    }
    JPH::IndexedTriangleList tris;
    tris.reserve(model.collisionIndices.size() / 3);
    for (size_t i = 0; i + 2 < model.collisionIndices.size(); i += 3)
        tris.push_back(JPH::IndexedTriangle(model.collisionIndices[i], model.collisionIndices[i + 1], model.collisionIndices[i + 2], 0));
    JPH::MeshShapeSettings ms(std::move(verts), std::move(tris));
    auto res = ms.Create();
    if (res.HasError()) {
        PLOGI("Mesh de collision invalide pour %s: %s", model.id.c_str(), res.GetError().c_str());
        return;
    }
    JPH::BodyCreationSettings s(res.Get(), JPH::RVec3::sZero(), JPH::Quat::sIdentity(), JPH::EMotionType::Static, NON_MOVING);
    bodies().CreateAndAddBody(s, JPH::EActivation::DontActivate);
}

uint32_t World::addDynamicBox(Vec3 center, Vec3 he, Quat rot, float mass) {
    JPH::BodyCreationSettings s(new JPH::BoxShape(toJ(he)), JPH::RVec3(center.x, center.y, center.z), toJ(rot),
                                JPH::EMotionType::Dynamic, MOVING);
    s.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
    s.mMassPropertiesOverride.mMass = mass;
    return bodies().CreateAndAddBody(s, JPH::EActivation::Activate).GetIndexAndSequenceNumber();
}

Mat4 World::bodyTransform(uint32_t id) const {
    JPH::RMat44 m = system_->GetBodyInterface().GetWorldTransform(JPH::BodyID(id));
    return fromJ(JPH::Mat44(m));
}

// ---------------------------------------------------------------------------
// Vehicule
// ---------------------------------------------------------------------------
Vehicle::~Vehicle() { destroy(); }

void Vehicle::teleport(Vec3 position, float yaw) {
    if (!world_ || bodyId_ == 0xffffffff) return;
    JPH::BodyID id(bodyId_);
    JPH::BodyInterface& bi = world_->bodies();
    bi.SetPositionAndRotation(id, JPH::RVec3(position.x, position.y, position.z),
                              JPH::Quat::sRotation(JPH::Vec3::sAxisY(), yaw), JPH::EActivation::Activate);
    bi.SetLinearAndAngularVelocity(id, JPH::Vec3::sZero(), JPH::Vec3::sZero());
}

bool Vehicle::create(World& world, const Model& car, Vec3 position, float yaw) {
    world_ = &world;
    std::vector<Mat4> bind;
    car.computeBindGlobals(bind);
    const char* wheelNodes[4] = {"steer_FL", "steer_FR", "wheel_RL", "wheel_RR"};
    Vec3 wheelPos[4] = {{0.8f, 0.33f, 1.45f}, {-0.8f, 0.33f, 1.45f}, {0.8f, 0.33f, -1.35f}, {-0.8f, 0.33f, -1.35f}};
    for (int i = 0; i < 4; ++i) {
        int n = car.findNode(wheelNodes[i]);
        if (n >= 0) wheelPos[i] = bind[n].getTranslation();
    }
    float radius = std::max(0.25f, wheelPos[0].y);
    Vec3 bmin = car.boundsMin, bmax = car.boundsMax;
    if (bmin.x > bmax.x) { bmin = {-1, 0, -2.4f}; bmax = {1, 1.45f, 2.4f}; }

    // Caisse : boite basse (chassis) + boite haute (habitacle), centre de masse abaisse
    float bodyBottom = radius * 0.9f;
    Vec3 lowHalf{(bmax.x - bmin.x) * 0.48f, (bmax.y * 0.55f - bodyBottom) * 0.5f, (bmax.z - bmin.z) * 0.49f};
    Vec3 lowCenter{0.0f, bodyBottom + lowHalf.y, (bmax.z + bmin.z) * 0.5f};
    Vec3 topHalf{lowHalf.x * 0.85f, (bmax.y - bmax.y * 0.55f) * 0.5f, lowHalf.z * 0.55f};
    Vec3 topCenter{0.0f, bmax.y * 0.55f + topHalf.y, lowCenter.z - lowHalf.z * 0.15f};
    JPH::Ref<JPH::StaticCompoundShapeSettings> compound = new JPH::StaticCompoundShapeSettings;
    compound->AddShape(toJ(lowCenter), JPH::Quat::sIdentity(), new JPH::BoxShape(toJ(lowHalf), 0.05f));
    compound->AddShape(toJ(topCenter), JPH::Quat::sIdentity(), new JPH::BoxShape(toJ(topHalf), 0.05f));
    JPH::Ref<JPH::Shape> shape = JPH::OffsetCenterOfMassShapeSettings(JPH::Vec3(0, -0.25f, 0.1f), compound).Create().Get();

    JPH::Quat rot = JPH::Quat::sRotation(JPH::Vec3::sAxisY(), yaw);
    JPH::BodyCreationSettings bcs(shape, JPH::RVec3(position.x, position.y, position.z), rot, JPH::EMotionType::Dynamic, MOVING);
    bcs.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
    bcs.mMassPropertiesOverride.mMass = 1350.0f;
    bcs.mAllowSleeping = true;
    JPH::Body* body = world.bodies().CreateBody(bcs);
    if (!body) return false;
    world.bodies().AddBody(body->GetID(), JPH::EActivation::Activate);
    bodyId_ = body->GetID().GetIndexAndSequenceNumber();

    JPH::VehicleConstraintSettings vs;
    vs.mUp = JPH::Vec3::sAxisY();
    vs.mForward = JPH::Vec3::sAxisZ();
    vs.mMaxPitchRollAngle = JPH::DegreesToRadians(60.0f);
    const float suspTop = 0.32f;
    for (int i = 0; i < 4; ++i) {
        auto* w = new JPH::WheelSettingsWV;
        w->mPosition = JPH::Vec3(wheelPos[i].x, wheelPos[i].y + suspTop, wheelPos[i].z);
        w->mSuspensionMinLength = 0.12f;
        w->mSuspensionMaxLength = suspTop + 0.08f;
        w->mSuspensionSpring.mFrequency = 1.6f;
        w->mSuspensionSpring.mDamping = 0.55f;
        w->mRadius = radius;
        w->mWidth = 0.22f;
        bool front = i < 2;
        w->mMaxSteerAngle = front ? JPH::DegreesToRadians(34.0f) : 0.0f;
        w->mMaxHandBrakeTorque = front ? 0.0f : 4000.0f;
        w->mMaxBrakeTorque = 2200.0f;
        vs.mWheels.push_back(w);
    }
    vs.mAntiRollBars.resize(2);
    vs.mAntiRollBars[0].mLeftWheel = 0; vs.mAntiRollBars[0].mRightWheel = 1; vs.mAntiRollBars[0].mStiffness = 2500.0f;
    vs.mAntiRollBars[1].mLeftWheel = 2; vs.mAntiRollBars[1].mRightWheel = 3; vs.mAntiRollBars[1].mStiffness = 2000.0f;

    auto* controller = new JPH::WheeledVehicleControllerSettings;
    controller->mEngine.mMaxTorque = 380.0f;
    controller->mEngine.mMaxRPM = 6500.0f;
    controller->mEngine.mMinRPM = 900.0f;
    controller->mTransmission.mMode = JPH::ETransmissionMode::Auto;
    controller->mDifferentials.resize(1);
    controller->mDifferentials[0].mLeftWheel = 0;
    controller->mDifferentials[0].mRightWheel = 1;
    vs.mController = controller;

    constraint_ = new JPH::VehicleConstraint(*body, vs);
    constraint_->SetVehicleCollisionTester(new JPH::VehicleCollisionTesterCastCylinder(MOVING, 0.05f));
    world.system()->AddConstraint(constraint_);
    world.system()->AddStepListener(constraint_);
    return true;
}

void Vehicle::destroy() {
    if (world_ && constraint_) {
        world_->system()->RemoveStepListener(constraint_);
        world_->system()->RemoveConstraint(constraint_);  // libere par le compteur de references
    }
    constraint_ = nullptr;
    if (world_ && bodyId_ != 0xffffffff) {
        JPH::BodyID id(bodyId_);
        world_->bodies().RemoveBody(id);
        world_->bodies().DestroyBody(id);
    }
    bodyId_ = 0xffffffff;
    world_ = nullptr;
}

void Vehicle::setInput(float throttle, float steer, float brake, bool handBrake) {
    if (!constraint_) return;
    steer_ = steer;
    auto* c = static_cast<JPH::WheeledVehicleController*>(constraint_->GetController());
    // Frein en marche avant = marche arriere une fois arrete
    float fwdSpeed = dot(velocity(), forward());
    float forwardInput = throttle;
    float brakeInput = 0.0f;
    if (brake > 0.01f) {
        if (fwdSpeed > 1.0f) brakeInput = brake;
        else forwardInput = -brake * 0.6f;
    }
    if (throttle > 0.01f && fwdSpeed < -1.0f) { brakeInput = throttle; forwardInput = 0.0f; }
    c->SetDriverInput(forwardInput, steer, brakeInput, handBrake ? 1.0f : 0.0f);
    if (std::fabs(forwardInput) > 0.0f || std::fabs(steer) > 0.0f || brakeInput > 0.0f || handBrake)
        world_->bodies().ActivateBody(JPH::BodyID(bodyId_));
}

Mat4 Vehicle::transform() const { return world_ ? world_->bodyTransform(bodyId_) : Mat4::identity(); }
Vec3 Vehicle::position() const { return transform().getTranslation(); }
Vec3 Vehicle::velocity() const {
    return world_ ? fromJ(world_->system()->GetBodyInterface().GetLinearVelocity(JPH::BodyID(bodyId_))) : Vec3{};
}
Vec3 Vehicle::forward() const { return normalize(transform().transformDir({0, 0, 1})); }
float Vehicle::speedKmh() const { return length(velocity()) * 3.6f; }
float Vehicle::engineRpm() const {
    if (!constraint_) return 0.0f;
    return static_cast<JPH::WheeledVehicleController*>(constraint_->GetController())->GetEngine().GetCurrentRPM();
}
float Vehicle::wheelSlip() const {
    if (!constraint_) return 0.0f;
    float slip = 0.0f;
    for (int i = 0; i < 4; ++i) {
        const auto* w = static_cast<const JPH::WheelWV*>(constraint_->GetWheel(i));
        if (!w->HasContact()) continue;
        slip = std::max(slip, std::fabs(w->mLateralSlip) * 1.5f);
        slip = std::max(slip, std::min(1.0f, std::fabs(w->mLongitudinalSlip)));
    }
    return clampf(slip, 0.0f, 1.0f);
}
Mat4 Vehicle::wheelLocalTransform(int i) const {
    if (!constraint_) return Mat4::identity();
    return fromJ(constraint_->GetWheelLocalTransform(i, JPH::Vec3(-1, 0, 0), JPH::Vec3::sAxisY()));
}

// ---------------------------------------------------------------------------
// Personnage
// ---------------------------------------------------------------------------
Character::~Character() { destroy(); }

bool Character::create(World& world, Vec3 position) {
    JPH::CharacterVirtualSettings s;
    const float height = 1.75f, radius = 0.3f;
    float halfCyl = (height - 2 * radius) * 0.5f;
    s.mShape = JPH::RotatedTranslatedShapeSettings(JPH::Vec3(0, halfCyl + radius, 0), JPH::Quat::sIdentity(),
                                                   new JPH::CapsuleShape(halfCyl, radius)).Create().Get();
    s.mMaxSlopeAngle = JPH::DegreesToRadians(50.0f);
    s.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -radius);
    s.mMass = 75.0f;
    s.mMaxStrength = 300.0f;
    character_ = new JPH::CharacterVirtual(&s, JPH::RVec3(position.x, position.y, position.z), JPH::Quat::sIdentity(), 0, world.system());
    character_->AddRef();
    return true;
}

void Character::destroy() {
    if (character_) character_->Release();
    character_ = nullptr;
}

void Character::update(World& world, float dt, Vec3 desired, bool jump) {
    if (!character_) return;
    bool grounded = character_->GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;
    if (grounded) verticalVel_ = jump ? 4.5f : 0.0f;
    else verticalVel_ += world.gravity().y * dt;
    character_->SetLinearVelocity(JPH::Vec3(desired.x, verticalVel_, desired.z));
    JPH::CharacterVirtual::ExtendedUpdateSettings eus;
    eus.mStickToFloorStepDown = JPH::Vec3(0, -0.4f, 0);
    eus.mWalkStairsStepUp = JPH::Vec3(0, 0.35f, 0);
    auto* sys = world.system();
    character_->ExtendedUpdate(dt, sys->GetGravity(), eus, sys->GetDefaultBroadPhaseLayerFilter(MOVING),
                               sys->GetDefaultLayerFilter(MOVING), {}, {}, *world.temp());
}

void Character::teleport(Vec3 p) {
    if (!character_) return;
    character_->SetPosition(JPH::RVec3(p.x, p.y, p.z));
    character_->SetLinearVelocity(JPH::Vec3::sZero());
    verticalVel_ = 0.0f;
}
Vec3 Character::position() const { return character_ ? fromJ(JPH::Vec3(character_->GetPosition())) : Vec3{}; }
Vec3 Character::velocity() const { return character_ ? fromJ(character_->GetLinearVelocity()) : Vec3{}; }
bool Character::onGround() const {
    return character_ && character_->GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;
}

// ---------------------------------------------------------------------------
// Corps actif
// ---------------------------------------------------------------------------
namespace {
struct BoneSpec {
    const char* name;
    const char* parent;   // os parent dans le ragdoll
    const char* tip;      // os qui definit la fin de la capsule (ou nullptr)
    float radius;
    float tipLength;      // longueur si pas de tip
    float mass;
    float cone, plane, twistMin, twistMax;  // degres
};
// Squelette Biped (3ds Max) des avatars Rocketbox
const BoneSpec kBones[] = {
    {"Bip01 Pelvis", nullptr, "Bip01 Spine", 0.14f, 0.0f, 12.0f, 0, 0, 0, 0},
    {"Bip01 Spine", "Bip01 Pelvis", "Bip01 Spine2", 0.13f, 0.0f, 10.0f, 20, 20, -15, 15},
    {"Bip01 Spine2", "Bip01 Spine", "Bip01 Neck", 0.15f, 0.0f, 12.0f, 20, 20, -15, 15},
    {"Bip01 Head", "Bip01 Spine2", nullptr, 0.11f, 0.2f, 5.0f, 40, 35, -50, 50},
    {"Bip01 L UpperArm", "Bip01 Spine2", "Bip01 L Forearm", 0.05f, 0.0f, 2.5f, 80, 65, -60, 60},
    {"Bip01 L Forearm", "Bip01 L UpperArm", "Bip01 L Hand", 0.045f, 0.0f, 1.5f, 5, 75, -60, 20},
    {"Bip01 R UpperArm", "Bip01 Spine2", "Bip01 R Forearm", 0.05f, 0.0f, 2.5f, 80, 65, -60, 60},
    {"Bip01 R Forearm", "Bip01 R UpperArm", "Bip01 R Hand", 0.045f, 0.0f, 1.5f, 5, 75, -60, 20},
    {"Bip01 L Thigh", "Bip01 Pelvis", "Bip01 L Calf", 0.075f, 0.0f, 9.0f, 50, 35, -25, 25},
    {"Bip01 L Calf", "Bip01 L Thigh", "Bip01 L Foot", 0.06f, 0.0f, 4.0f, 5, 70, -5, 5},
    {"Bip01 R Thigh", "Bip01 Pelvis", "Bip01 R Calf", 0.075f, 0.0f, 9.0f, 50, 35, -25, 25},
    {"Bip01 R Calf", "Bip01 R Thigh", "Bip01 R Foot", 0.06f, 0.0f, 4.0f, 5, 70, -5, 5},
};
}  // namespace

ActiveRagdoll::~ActiveRagdoll() { destroy(); }

bool ActiveRagdoll::build(World& world, const Model& avatar, uint32_t groupId) {
    world_ = &world;
    std::vector<Mat4> bind;
    avatar.computeBindGlobals(bind);

    settings_ = new JPH::RagdollSettings;
    settings_->AddRef();
    settings_->mSkeleton = new JPH::Skeleton;
    parts_.clear();

    for (const BoneSpec& b : kBones) {
        int node = avatar.findNode(b.name);
        if (node < 0) { destroy(); return false; }
        int parentPart = -1;
        if (b.parent) {
            for (size_t p = 0; p < parts_.size(); ++p)
                if (avatar.nodes[parts_[p].node].name == b.parent) parentPart = static_cast<int>(p);
        }
        settings_->mSkeleton->AddJoint(b.name, parentPart);
        parts_.push_back({node, parentPart});

        Vec3 jointPos; Quat jointRot;
        decomposeRigid(bind[node], jointPos, jointRot);
        // Segment de l'os dans l'espace local du joint
        Vec3 tipLocal{b.tipLength, 0, 0};
        if (b.tip) {
            int t = avatar.findNode(b.tip);
            if (t >= 0) tipLocal = rotate(conjugate(jointRot), bind[t].getTranslation() - jointPos);
        }
        float len = length(tipLocal);
        Vec3 dir = len > 1e-4f ? tipLocal * (1.0f / len) : Vec3{1, 0, 0};
        float halfCyl = std::max(0.01f, len * 0.5f - b.radius * 0.6f);
        Quat capRot = fromTo({0, 1, 0}, dir);  // capsule Jolt alignee sur Y
        JPH::Ref<JPH::Shape> shape = JPH::RotatedTranslatedShapeSettings(toJ(tipLocal * 0.5f), toJ(capRot),
                                                                         new JPH::CapsuleShape(halfCyl, b.radius)).Create().Get();

        JPH::RagdollSettings::Part part;
        part.SetShape(shape);
        part.mPosition = JPH::RVec3(jointPos.x, jointPos.y, jointPos.z);
        part.mRotation = toJ(jointRot);
        part.mMotionType = JPH::EMotionType::Dynamic;
        part.mObjectLayer = RAGDOLL;
        part.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
        part.mMassPropertiesOverride.mMass = b.mass;
        part.mLinearDamping = 0.1f;
        part.mAngularDamping = 0.6f;
        part.mFriction = 0.8f;

        if (parentPart >= 0) {
            auto* c = new JPH::SwingTwistConstraintSettings;
            c->mSpace = JPH::EConstraintSpace::WorldSpace;
            c->mPosition1 = c->mPosition2 = JPH::RVec3(jointPos.x, jointPos.y, jointPos.z);
            Vec3 twist = rotate(jointRot, dir);
            Vec3 plane = normalize(cross(twist, std::fabs(twist.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}));
            c->mTwistAxis1 = c->mTwistAxis2 = toJ(twist);
            c->mPlaneAxis1 = c->mPlaneAxis2 = toJ(plane);
            c->mNormalHalfConeAngle = JPH::DegreesToRadians(b.cone);
            c->mPlaneHalfConeAngle = JPH::DegreesToRadians(b.plane);
            c->mTwistMinAngle = JPH::DegreesToRadians(b.twistMin);
            c->mTwistMaxAngle = JPH::DegreesToRadians(b.twistMax);
            c->mMaxFrictionTorque = 2.0f;
            c->mSwingMotorSettings = JPH::MotorSettings(8.0f, 1.0f, 0.0f, 120.0f);
            c->mTwistMotorSettings = JPH::MotorSettings(8.0f, 1.0f, 0.0f, 120.0f);
            part.mToParent = c;
        }
        settings_->mParts.push_back(part);
    }
    settings_->mSkeleton->CalculateParentJointIndices();
    settings_->Stabilize();
    settings_->DisableParentChildCollisions();
    settings_->CalculateBodyIndexToConstraintIndex();
    ragdoll_ = settings_->CreateRagdoll(groupId, 0, world.system());
    if (!ragdoll_) { destroy(); return false; }
    ragdoll_->AddRef();
    return true;
}

void ActiveRagdoll::destroy() {
    if (ragdoll_) {
        if (active_) ragdoll_->RemoveFromPhysicsSystem();
        ragdoll_->Release();
    }
    ragdoll_ = nullptr;
    if (settings_) settings_->Release();
    settings_ = nullptr;
    active_ = false;
}

static void buildSkeletonPose(const JPH::RagdollSettings* settings, const std::vector<int>& nodes, const std::vector<int>& parents,
                              const Mat4& characterWorld, const std::vector<Mat4>& globals, JPH::SkeletonPose& pose) {
    pose.SetSkeleton(settings->GetSkeleton());
    pose.SetRootOffset(JPH::RVec3::sZero());
    std::vector<Mat4> world(nodes.size());
    for (size_t i = 0; i < nodes.size(); ++i) {
        Vec3 t; Quat q;
        decomposeRigid(characterWorld * globals[nodes[i]], t, q);
        world[i] = rigid(t, q);
        Mat4 local = parents[i] >= 0 ? Mat4::inverse(world[parents[i]]) * world[i] : world[i];
        Vec3 lt; Quat lq;
        decomposeRigid(local, lt, lq);
        JPH::SkeletonPose::JointState& js = pose.GetJoint(static_cast<int>(i));
        js.mTranslation = toJ(lt);
        js.mRotation = toJ(lq);
    }
    pose.CalculateJointMatrices();
}

void ActiveRagdoll::activate(const Mat4& characterWorld, const std::vector<Mat4>& globals, Vec3 v) {
    if (!ragdoll_ || active_) return;
    std::vector<int> nodes, parents;
    for (auto& p : parts_) { nodes.push_back(p.node); parents.push_back(p.parentPart); }
    JPH::SkeletonPose pose;
    buildSkeletonPose(settings_, nodes, parents, characterWorld, globals, pose);
    ragdoll_->SetPose(pose);
    ragdoll_->ResetWarmStart();
    ragdoll_->AddToPhysicsSystem(JPH::EActivation::Activate);
    ragdoll_->SetLinearVelocity(toJ(v));
    active_ = true;
}

void ActiveRagdoll::deactivate() {
    if (!ragdoll_ || !active_) return;
    ragdoll_->RemoveFromPhysicsSystem();
    active_ = false;
}

void ActiveRagdoll::drive(const Mat4& characterWorld, const std::vector<Mat4>& targetGlobals, float strength) {
    if (!ragdoll_ || !active_) return;
    std::vector<int> nodes, parents;
    for (auto& p : parts_) { nodes.push_back(p.node); parents.push_back(p.parentPart); }
    JPH::SkeletonPose pose;
    buildSkeletonPose(settings_, nodes, parents, characterWorld, targetGlobals, pose);
    // Force musculaire : couple max des moteurs, plus de raideur quand le corps est tendu
    float torque = 4.0f + 220.0f * strength * strength;
    for (size_t i = 0; i < ragdoll_->GetConstraintCount(); ++i) {
        auto* c = static_cast<JPH::SwingTwistConstraint*>(ragdoll_->GetConstraint(static_cast<int>(i)));
        c->GetSwingMotorSettings().SetTorqueLimit(torque);
        c->GetTwistMotorSettings().SetTorqueLimit(torque);
        c->GetSwingMotorSettings().mSpringSettings.mFrequency = 2.0f + 10.0f * strength;
        c->GetTwistMotorSettings().mSpringSettings.mFrequency = 2.0f + 10.0f * strength;
    }
    ragdoll_->DriveToPoseUsingMotors(pose);
}

void ActiveRagdoll::applyImpulse(Vec3 impulse, int partIndex) {
    if (!ragdoll_ || !active_) return;
    auto& bi = world_->bodies();
    if (partIndex >= 0 && partIndex < static_cast<int>(ragdoll_->GetBodyCount())) {
        bi.AddImpulse(ragdoll_->GetBodyID(partIndex), toJ(impulse));
        return;
    }
    float n = static_cast<float>(ragdoll_->GetBodyCount());
    for (size_t i = 0; i < ragdoll_->GetBodyCount(); ++i) bi.AddImpulse(ragdoll_->GetBodyID(static_cast<int>(i)), toJ(impulse * (1.0f / n)));
}

void ActiveRagdoll::readPose(const Mat4& characterWorld, const Model& avatar, const std::vector<Mat4>& animGlobals,
                             std::vector<Mat4>& out) const {
    out = animGlobals;
    if (!ragdoll_ || !active_) return;
    Mat4 invChar = Mat4::inverse(characterWorld);
    std::vector<int> override(avatar.nodes.size(), 0);
    auto& bi = world_->system()->GetBodyInterface();
    for (size_t i = 0; i < parts_.size(); ++i) {
        JPH::RVec3 p; JPH::Quat q;
        bi.GetPositionAndRotation(ragdoll_->GetBodyID(static_cast<int>(i)), p, q);
        Vec3 pos{static_cast<float>(p.GetX()), static_cast<float>(p.GetY()), static_cast<float>(p.GetZ())};
        out[parts_[i].node] = invChar * rigid(pos, fromJ(q));
        override[parts_[i].node] = 1;
    }
    // Os non simules : on garde leur pose locale animee par rapport au parent
    std::vector<int> stack(avatar.roots.begin(), avatar.roots.end());
    while (!stack.empty()) {
        int n = stack.back();
        stack.pop_back();
        for (int c : avatar.nodes[n].children) {
            if (!override[c]) out[c] = out[n] * (Mat4::inverse(animGlobals[n]) * animGlobals[c]);
            stack.push_back(c);
        }
    }
}

Vec3 ActiveRagdoll::pelvisPosition() const {
    if (!ragdoll_) return {};
    return fromJ(JPH::Vec3(world_->system()->GetBodyInterface().GetPosition(ragdoll_->GetBodyID(0))));
}
Vec3 ActiveRagdoll::pelvisVelocity() const {
    if (!ragdoll_) return {};
    return fromJ(world_->system()->GetBodyInterface().GetLinearVelocity(ragdoll_->GetBodyID(0)));
}
Vec3 ActiveRagdoll::headPosition() const {
    if (!ragdoll_) return {};
    return fromJ(JPH::Vec3(world_->system()->GetBodyInterface().GetPosition(ragdoll_->GetBodyID(3))));
}
bool ActiveRagdoll::faceUp() const {
    if (!ragdoll_) return true;
    JPH::Quat q = world_->system()->GetBodyInterface().GetRotation(ragdoll_->GetBodyID(2));
    // Biped Rocketbox : l avant du torse est l axe local +Y de Spine2
    return (q * JPH::Vec3(0, 1, 0)).GetY() > 0.0f;
}

}  // namespace phys

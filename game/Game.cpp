#include "Game.h"
#include "../engine/GltfLoader.h"
#include "../engine/TextureLoader.h"
#include <android/log.h>
#include <sys/system_properties.h>
#include <algorithm>
#include <cmath>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "MarvGame", __VA_ARGS__)

namespace {
// Les points d'interaction avec la portiere conducteur (espace voiture, avant = +Z, gauche = +X)
// sont calcules par voiture dans addCar (CarInstance::doorStand / doorIn / seat).
const float kDoorOpenAngle = 1.15f;          // ~66 degres
const float kBailOutKmh = 28.0f;

float smoothstep01(float t) { t = clampf(t, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }
float wrapAngle(float a) {
    while (a > kPi) a -= 2 * kPi;
    while (a < -kPi) a += 2 * kPi;
    return a;
}
float approachAngle(float a, float target, float maxStep) {
    float d = wrapAngle(target - a);
    return a + clampf(d, -maxStep, maxStep);
}
Quat yawQuat(float yaw) { return Quat::fromAxisAngle({0, 1, 0}, yaw); }
Vec3 yawDir(float yaw) { return {std::sin(yaw), 0.0f, std::cos(yaw)}; }
float yawOf(const Mat4& m) { Vec3 f = m.transformDir({0, 0, 1}); return std::atan2(f.x, f.z); }
Mat4 rigid(Vec3 p, float yaw) { return Mat4::fromTRS(p, yawQuat(yaw), Vec3{1, 1, 1}); }
Vec3 nodeWorldPos(const Model& m, int n) {
    Mat4 w = m.localMatrix(n);
    for (int p = m.nodes[n].parent; p >= 0; p = m.nodes[p].parent) w = m.localMatrix(p) * w;
    return w.transformPoint(Vec3{0, 0, 0});
}

MeshData makeGroundTile(float size, float uvRepeat) {
    MeshData m;
    float h = size * 0.5f;
    Vec3 n{0, 1, 0};
    m.vertices = {
        {{-h, 0, -h}, n, {0, 0}, {0, 0}},
        {{h, 0, -h}, n, {uvRepeat, 0}, {1, 0}},
        {{h, 0, h}, n, {uvRepeat, uvRepeat}, {1, 1}},
        {{-h, 0, h}, n, {0, uvRepeat}, {0, 1}},
    };
    m.indices = {0, 2, 1, 0, 3, 2};
    return m;
}

// Dalle rectangulaire (sol du quai, eau), UV en metres / uvMeters
MeshData makeGroundRect(float x0, float z0, float x1, float z1, float uvMeters) {
    MeshData m;
    Vec3 n{0, 1, 0};
    float u = (x1 - x0) / uvMeters, v = (z1 - z0) / uvMeters;
    m.vertices = {
        {{x0, 0, z0}, n, {0, 0}, {0, 0}},
        {{x1, 0, z0}, n, {u, 0}, {1, 0}},
        {{x1, 0, z1}, n, {u, v}, {1, 1}},
        {{x0, 0, z1}, n, {0, v}, {0, 1}},
    };
    m.indices = {0, 2, 1, 0, 3, 2};
    return m;
}

// Vue de depart pour les captures de la CI : adb shell setprop debug.marv.view port|port_night
std::string debugView() {
    char value[PROP_VALUE_MAX] = {0};
    if (__system_property_get("debug.marv.view", value) <= 0) return {};
    return value;
}

// Niveau de l'eau du port et du canal
constexpr float kWaterLevel = -1.5f;

const char* kClipFiles[] = {
    "m_idle_neutral_01", "m_walk_neutral", "m_run_neutral", "m_sit_down_chair_01",
    "m_sit_chair_idle_neutral_01", "m_sit_stand_up_chair_01", "m_crouch_idle", "m_crouch_out",
};
const bool kClipLoop[] = {true, true, true, false, true, false, true, false};
}  // namespace

// ---------------------------------------------------------------------------
// Initialisation
// ---------------------------------------------------------------------------
bool Game::init(ANativeWindow* window, uint32_t width, uint32_t height) {
    WorldConfig cfg;
    cfg.chunkSize = 128.0f;
    cfg.viewRadiusChunks = 1;
    // Le prototype football est le mode de lancement de cet APK. Pour revenir au monde ouvert : setprop debug.marv.view world.
    footballMode_ = debugView() != "world";
    engine_ = std::make_unique<VulkanEngine>(cfg);
    if (!engine_->init(window, width, height)) {
        engine_.reset();
        return false;
    }
    physics_.init();
    audioReady_ = audio_.init();
    loadAssets();
    buildWorld();
    return true;
}

bool Game::loadClip(const std::string& name) {
    std::vector<AnimClip> loaded;
    if (!loadGltfAnimations("characters/rocketbox/animations/" + name + ".glb", loaded) || loaded.empty()) {
        LOGI("Animation manquante: %s", name.c_str());
        return false;
    }
    clips_.push_back(std::move(loaded[0]));
    clipNames_.push_back(name);
    return true;
}

void Game::loadAssets() {
    VulkanEngine& e = *engine_;

    // Asphalte KTX2 avec normal map et ORM
    TextureData tex;
    PbrMaterialDesc asphalt;
    if (tex::loadTexture("materials/asphalt/color-1k.ktx2", tex) && e.registerTexture("asphalt/color", tex, true)) asphalt.albedoTex = "asphalt/color";
    else asphalt.baseColor = {0.25f, 0.25f, 0.27f, 1.0f};
    if (tex::loadTexture("materials/asphalt/normal-1k.ktx2", tex) && e.registerTexture("asphalt/normal", tex, false)) asphalt.normalTex = "asphalt/normal";
    if (tex::loadTexture("materials/asphalt/orm-1k.ktx2", tex) && e.registerTexture("asphalt/orm", tex, false)) asphalt.ormTex = "asphalt/orm";
    e.registerPbrMaterial("mat_asphalt", asphalt);
    e.registerMesh("ground_tile", makeGroundTile(128.0f, 32.0f));

    if (footballMode_) {
        PbrMaterialDesc turf; turf.baseColor = {0.075f, 0.34f, 0.11f, 1.0f}; turf.roughness = 0.96f;
        PbrMaterialDesc chalk; chalk.baseColor = {0.88f, 0.91f, 0.82f, 1.0f}; chalk.roughness = 0.9f;
        PbrMaterialDesc leather; leather.baseColor = {0.94f, 0.94f, 0.90f, 1.0f}; leather.roughness = 0.48f;
        PbrMaterialDesc post; post.baseColor = {0.92f, 0.92f, 0.88f, 1.0f}; post.metallic = 0.15f;
        e.registerPbrMaterial("football_turf", turf);
        e.registerPbrMaterial("football_chalk", chalk);
        e.registerPbrMaterial("football_ball", leather);
        e.registerPbrMaterial("football_goal", post);
        e.registerMesh("football_pitch", makeGroundRect(-34.0f, -52.5f, 34.0f, 52.5f, 1.0f));
        auto stripe = [](float x0, float z0, float x1, float z1) {
            MeshData m = makeGroundRect(x0, z0, x1, z1, 1.0f);
            for (auto& v : m.vertices) v.pos.y = 0.035f;
            return m;
        };
        e.registerMesh("football_touch_top", stripe(-34.0f, 52.0f, 34.0f, 52.18f));
        e.registerMesh("football_touch_bottom", stripe(-34.0f, -52.18f, 34.0f, -52.0f));
        e.registerMesh("football_touch_left", stripe(-34.18f, -52.0f, -34.0f, 52.0f));
        e.registerMesh("football_touch_right", stripe(34.0f, -52.0f, 34.18f, 52.0f));
        e.registerMesh("football_halfway", stripe(-34.0f, -0.09f, 34.0f, 0.09f));
        e.registerMesh("football_box_top", stripe(-20.0f, 36.0f, 20.0f, 36.18f));
        e.registerMesh("football_box_bottom", stripe(-20.0f, -36.18f, 20.0f, -36.0f));
        e.registerMesh("football_box_left_pos", stripe(-20.18f, 36.0f, -20.0f, 52.0f));
        e.registerMesh("football_box_right_pos", stripe(20.0f, 36.0f, 20.18f, 52.0f));
        e.registerMesh("football_box_left_neg", stripe(-20.18f, -52.0f, -20.0f, -36.0f));
        e.registerMesh("football_box_right_neg", stripe(20.0f, -52.0f, 20.18f, -36.0f));
        e.registerMesh("football_goalbox_front_pos", stripe(-9.16f, 45.5f, 9.16f, 45.68f));
        e.registerMesh("football_goalbox_front_neg", stripe(-9.16f, -45.68f, 9.16f, -45.5f));
        e.registerMesh("football_goalbox_left_pos", stripe(-9.34f, 45.5f, -9.16f, 52.0f));
        e.registerMesh("football_goalbox_right_pos", stripe(9.16f, 45.5f, 9.34f, 52.0f));
        e.registerMesh("football_goalbox_left_neg", stripe(-9.34f, -52.0f, -9.16f, -45.5f));
        e.registerMesh("football_goalbox_right_neg", stripe(9.16f, -52.0f, 9.34f, -45.5f));
        MeshData centerCircle;
        constexpr int circleSegments = 64;
        for (int i = 0; i < circleSegments; ++i) {
            float a0 = (2.0f * kPi * i) / circleSegments;
            float a1 = (2.0f * kPi * (i + 1)) / circleSegments;
            float c = std::cos(a0), sn = std::sin(a0);
            float c1 = std::cos(a1), sn1 = std::sin(a1);
            Vec3 p0{9.15f*c,0.035f,9.15f*sn}, p1{9.15f*c1,0.035f,9.15f*sn1};
            Vec3 q0{9.32f*c,0.035f,9.32f*sn}, q1{9.32f*c1,0.035f,9.32f*sn1};
            uint32_t base = static_cast<uint32_t>(centerCircle.vertices.size());
            centerCircle.vertices.push_back({p0,{0,1,0},{},{}}); centerCircle.vertices.push_back({p1,{0,1,0},{},{}});
            centerCircle.vertices.push_back({q0,{0,1,0},{},{}}); centerCircle.vertices.push_back({q1,{0,1,0},{},{}});
            centerCircle.indices.insert(centerCircle.indices.end(),{base,base+2,base+1,base+1,base+2,base+3});
        }
        e.registerMesh("football_center_circle", centerCircle);
        MeshData ball;
        constexpr int rings = 12, segments = 20;
        for (int y = 0; y <= rings; ++y) {
            float v = static_cast<float>(y) / rings, phi = v * kPi;
            for (int x = 0; x <= segments; ++x) {
                float u = static_cast<float>(x) / segments, theta = u * 2.0f * kPi;
                Vec3 n{std::sin(phi) * std::cos(theta), std::cos(phi), std::sin(phi) * std::sin(theta)};
                ball.vertices.push_back({n * 0.12f, n, {u, v}, {u, v}});
            }
        }
        for (int y = 0; y < rings; ++y) for (int x = 0; x < segments; ++x) {
            uint32_t a = static_cast<uint32_t>(y * (segments + 1) + x), b = a + segments + 1;
            ball.indices.insert(ball.indices.end(), {a, b, a + 1, a + 1, b, b + 1});
        }
        e.registerMesh("football_ball_mesh", ball);
        MeshData postMesh;
        const Vec3 corners[] = {{-0.08f,0,-0.08f},{0.08f,0,-0.08f},{0.08f,0,0.08f},{-0.08f,0,0.08f},
                                {-0.08f,2.44f,-0.08f},{0.08f,2.44f,-0.08f},{0.08f,2.44f,0.08f},{-0.08f,2.44f,0.08f}};
        const uint32_t faces[] = {0,2,1,0,3,2,4,5,6,4,6,7,0,1,5,0,5,4,1,2,6,1,6,5,2,3,7,2,7,6,3,0,4,3,4,7};
        for (int i=0;i<8;++i) postMesh.vertices.push_back({corners[i], normalize(corners[i]), {}, {}});
        postMesh.indices = {0,2,1,0,3,2,4,5,6,4,6,7,0,1,5,0,5,4,1,2,6,1,6,5,2,3,7,2,7,6,3,0,4,3,4,7};
        e.registerMesh("football_goal_post", postMesh);
        clips_.reserve(8);
        for (const char* name : kClipFiles) {
            if (!loadClip(name)) clips_.push_back(AnimClip{}), clipNames_.push_back(name);
        }
        for (const char* id : {"Football_Player", "Football_Defender"}) {
            auto m = std::make_unique<Model>();
            if (loadGltfModel(&e, "characters/rocketbox/avatars/Sports_Male_01.glb", id, *m))
                avatars_.push_back(std::move(m));
        }
        return;
    }

    // Quartier du port : sol du quai (meme asphalte), canal et mer
    e.registerMesh("port_ground", makeGroundRect(-128.0f, 144.0f, 128.0f, 256.0f, 4.0f));
    e.registerMesh("water_canal", makeGroundRect(-128.0f, 128.0f, 128.0f, 144.0f, 8.0f));
    e.registerMesh("water_sea", makeGroundRect(-700.0f, 256.0f, 700.0f, 900.0f, 8.0f));
    PbrMaterialDesc water;
    water.baseColor = {0.025f, 0.06f, 0.075f, 1.0f};
    water.roughness = 0.12f;
    water.metallic = 0.0f;
    e.registerPbrMaterial("mat_water", water);
    // Le decor du port est streame : rien n'est envoye au GPU ici, seulement la description et les bornes.
    streamer_.init(&e, "world/port.txt");

    GltfLoadOptions collide;
    collide.keepCollisionMesh = true;
    loadGltfModel(&e, "models/vehicles/family-sedan_lod2.glb", "sedan", sedan_);
    loadGltfModel(&e, "models/vehicles/city-taxi_lod1.glb", "taxi", taxi_);
    loadGltfModel(&e, "models/vehicles/police-car_lod2.glb", "police", police_);
    if (loadGltfModel(&e, "models/buildings/garage_lod0.glb", "garage", garage_, collide)) e.registerModel(&garage_);
    if (loadGltfModel(&e, "models/road/city-street-lamp_lod0.glb", "street_lamp", streetLamp_, collide)) e.registerModel(&streetLamp_);

    // Animations partagees (reciblees par nom d'os sur tous les avatars Rocketbox)
    clips_.reserve(16);
    for (const char* name : kClipFiles) {
        if (!loadClip(name)) clips_.push_back(AnimClip{}), clipNames_.push_back(name);
    }

    const char* avatarFiles[] = {"Male_Adult_04", "Business_Male_01", "Female_Adult_01", "Construction_Male_01"};
    for (const char* name : avatarFiles) {
        auto m = std::make_unique<Model>();
        if (loadGltfModel(&e, std::string("characters/rocketbox/avatars/") + name + ".glb", name, *m)) avatars_.push_back(std::move(m));
    }
}

void Game::setupPerson(Person& p, Model* model, Vec3 pos, float yaw) {
    p.model = model;
    p.pos = pos;
    p.yaw = yaw;
    p.anim.bind(model);
    int* slots[] = {&p.clips.idle, &p.clips.walk, &p.clips.run, &p.clips.sitDown,
                    &p.clips.sitIdle, &p.clips.standUp, &p.clips.crouchIdle, &p.clips.crouchOut};
    for (size_t i = 0; i < clips_.size() && i < 8; ++i) {
        int idx = p.anim.addClip(&clips_[i], kClipLoop[i], true);
        *slots[i] = clips_[i].channels.empty() ? -1 : idx;
    }
    p.anim.play(p.clips.idle >= 0 ? p.clips.idle : p.clips.walk, 0.0f);
    static uint32_t group = 1;
    p.ragdoll.build(physics_, *model, group++);
    p.anim.update(0.0f);
    p.anim.computeGlobals(p.anim.pose(), p.animGlobals);
    p.globals = p.animGlobals;
}

void Game::buildWorld() {
    if (footballMode_) { buildFootballWorld(); return; }
    VulkanEngine& e = *engine_;
    physics_.addGroundPlane(128.0f);
    // Quartier du port : dalle du quai (z 144..256), fond du canal et de la mer (sous l'eau)
    physics_.addStaticBox({0.0f, -1.0f, 200.0f}, {128.0f, 1.0f, 56.0f});
    physics_.addStaticBox({0.0f, -12.0f, 300.0f}, {800.0f, 1.0f, 800.0f});
    streamer_.buildCollision([&](const Model& m, const Mat4& world) { physics_.addStaticModel(m, world); });

    std::vector<ChunkDef> chunks;
    for (int cz = -1; cz <= 0; ++cz) {
        for (int cx = -1; cx <= 0; ++cx) {
            ChunkDef ch;
            ch.cx = cx;
            ch.cz = cz;
            EntitySpawn ground;
            ground.meshId = "ground_tile";
            ground.materialId = "mat_asphalt";
            ground.position = {cx * 128.0f + 64.0f, 0.0f, cz * 128.0f + 64.0f};
            ch.entities.push_back(ground);
            chunks.push_back(ch);
        }
    }
    if (!garage_.nodes.empty()) {
        EntitySpawn g;
        g.modelId = "garage";
        g.position = {12.0f, 0.0f, 10.0f};
        g.rotationEuler = {0.0f, -1.5708f, 0.0f};
        for (auto& ch : chunks) if (ch.cx == 0 && ch.cz == 0) ch.entities.push_back(g);
        physics_.addStaticModel(garage_, Mat4::fromTRS(g.position, g.rotationEuler, g.scale));
    }
    // Lampadaires : le noeud "light" du modele donne la position exacte de l'ampoule
    if (!streetLamp_.nodes.empty()) {
        std::vector<Mat4> bind;
        streetLamp_.computeBindGlobals(bind);
        int lightNode = streetLamp_.findNode("light");
        if (lightNode < 0) lightNode = streetLamp_.findNode("lamp_led");
        Vec3 localBulb = lightNode >= 0 ? bind[lightNode].getTranslation()
                                        : Vec3{(streetLamp_.boundsMin.x + streetLamp_.boundsMax.x) * 0.5f, streetLamp_.boundsMax.y - 0.3f,
                                               (streetLamp_.boundsMin.z + streetLamp_.boundsMax.z) * 0.5f};
        struct LampSpot { Vec3 pos; float yaw; };
        const LampSpot spots[] = {
            {{-18.0f, 0.0f, -36.0f}, 1.5708f}, {{-18.0f, 0.0f, -18.0f}, 1.5708f}, {{-18.0f, 0.0f, 0.0f}, 1.5708f},
            {{-18.0f, 0.0f, 18.0f}, 1.5708f}, {{-18.0f, 0.0f, 36.0f}, 1.5708f},
            {{0.0f, 0.0f, -28.0f}, 0.0f}, {{18.0f, 0.0f, -28.0f}, 0.0f}, {{36.0f, 0.0f, -28.0f}, 0.0f},
        };
        for (const LampSpot& s : spots) {
            EntitySpawn lamp;
            lamp.modelId = "street_lamp";
            lamp.position = s.pos;
            lamp.rotationEuler = {0.0f, s.yaw, 0.0f};
            int cx = static_cast<int>(std::floor(s.pos.x / 128.0f)), cz = static_cast<int>(std::floor(s.pos.z / 128.0f));
            for (auto& ch : chunks) if (ch.cx == cx && ch.cz == cz) ch.entities.push_back(lamp);
            Mat4 world = Mat4::fromTRS(lamp.position, lamp.rotationEuler, lamp.scale);
            if (!streetLamp_.collisionVertices.empty()) physics_.addStaticModel(streetLamp_, world);
            lampLights_.push_back(world.transformPoint(localBulb) - Vec3{0.0f, 0.15f, 0.0f});
        }
    }
    e.registerWorldChunks(chunks);

    // animatedDoors = false : modele dont les portieres sont inutilisables. C'est le cas des LOD2 de la
    // berline et de la police : la simplification a fondu la tole des portes dans la carrosserie et
    // reduit chaque portiere a quelques triangles de 2,3 m de long (les "pics" quand elles s'ouvraient).
    auto addCar = [&](Model& model, Vec3 pos, float yaw, bool animatedDoors) -> CarInstance* {
        if (model.nodes.empty()) return nullptr;
        auto car = std::make_unique<CarInstance>();
        car->model = &model;
        if (!car->vehicle.create(physics_, model, pos, yaw)) return nullptr;
        const char* doors[4] = {"door_FL", "door_FR", "door_RL", "door_RR"};
        const char* wheels[4] = {"steer_FL", "steer_FR", "wheel_RL", "wheel_RR"};
        for (int i = 0; i < 4; ++i) {
            car->doorNodes[i] = animatedDoors ? model.findNode(doors[i]) : -1;
            car->wheelNodes[i] = model.findNode(wheels[i]);
        }
        car->steeringWheelNode = model.findNode("steering_wheel");
        // Cote conducteur = cote du volant (le taxi est en conduite a droite). Les points sont
        // places par rapport a la charniere de la portiere (X) et au volant (Z), calibres sur la berline.
        if (car->steeringWheelNode >= 0) {
            Vec3 wheel = nodeWorldPos(model, car->steeringWheelNode);
            float side = wheel.x >= 0.0f ? 1.0f : -1.0f;
            car->driverSide = side;
            car->driverDoor = side > 0.0f ? 0 : 1;
            int hingeNode = model.findNode(doors[car->driverDoor]);
            float hingeX = hingeNode >= 0 ? std::fabs(nodeWorldPos(model, hingeNode).x) : 0.86f;
            car->seat = {wheel.x, 0.08f, wheel.z - 0.365f};
            car->doorIn = {side * (hingeX + 0.12f), 0.0f, car->seat.z + 0.13f};
            car->doorStand = {side * (hingeX + 0.46f), 0.0f, car->seat.z + 0.43f};
        }
        car->vehicle.setInput(0, 0, 0, true);
        cars_.push_back(std::move(car));
        return cars_.back().get();
    };
    // Le taxi (LOD1, vraies portieres) est la voiture du joueur. Berline et police : decor, portes fermees.
    playerCar_ = addCar(taxi_, {0.0f, 0.3f, 0.0f}, 0.0f, true);
    addCar(sedan_, {-6.5f, 0.3f, 5.0f}, 0.25f, false);
    if (CarInstance* cop = addCar(police_, {7.0f, 0.3f, -7.0f}, -0.5f, false)) cop->siren = true;

    // Mission parking : places de destination + voitures garees autour (obstacles physiques)
    mission_.init(e);
    for (const auto& lv : mission_.levels())
        for (const auto& n : lv.neighbors)
            addCar(n.police ? police_ : sedan_, n.pos + Vec3{0.0f, 0.3f, 0.0f}, n.yaw, false);

    // Joueur + pietons
    const Vec3 npcPaths[3][2] = {{{-12, 0, 14}, {12, 0, 14}}, {{-9, 0, -16}, {-9, 0, 16}}, {{16, 0, -12}, {3, 0, -12}}};
    for (size_t i = 0; i < avatars_.size(); ++i) {
        auto p = std::make_unique<Person>();
        if (i == 0) {
            // Le joueur part a pied, a une vingtaine de metres du taxi, tourne vers lui
            Vec3 spawn{6.0f, 0.0f, -18.0f};
            float spawnYaw = -0.32f;
            std::string view = debugView();
            if (view.rfind("port", 0) == 0) {
                spawn = {3.0f, 0.0f, 170.0f};  // sur la route du port, face aux grues
                spawnYaw = 0.0f;
                if (view == "port_night") timeOfDay_ = 22.0f;
            }
            setupPerson(*p, avatars_[i].get(), spawn, spawnYaw);
            player_ = p.get();
            playerController_.create(physics_, p->pos);
        } else {
            const Vec3* path = npcPaths[(i - 1) % 3];
            setupPerson(*p, avatars_[i].get(), path[0], 0.0f);
            p->npc = true;
            p->pathA = path[0];
            p->pathB = path[1];
            if (p->clips.walk >= 0) p->anim.play(p->clips.walk, 0.0f);
        }
        people_.push_back(std::move(p));
    }
    if (player_) {
        camYaw_ = player_->yaw;
        camPivot_ = player_->pos + Vec3{0, 1.48f, 0};
        safeFootPos_ = player_->pos;
    }
    if (playerCar_) {
        safeCarPos_ = playerCar_->vehicle.position();
        safeCarYaw_ = 0.0f;
    }
    LOGI("Monde construit: %zu voitures, %zu personnages", cars_.size(), people_.size());
}

void Game::shutdown() {
    streamer_.shutdown();  // avant le moteur : libere le decor streame
    audio_.shutdown();
    audioReady_ = false;
    people_.clear();
    player_ = nullptr;
    playerController_.destroy();
    cars_.clear();
    playerCar_ = nullptr;
    physics_.shutdown();
    if (engine_) engine_->shutdown();
    engine_.reset();
}

// ---------------------------------------------------------------------------
// Tactile
// ---------------------------------------------------------------------------
void Game::layoutButtons() {
    float W = engine_ ? static_cast<float>(engine_->width()) : 1920.0f;
    float H = engine_ ? static_cast<float>(engine_->height()) : 1080.0f;
    float r = H * 0.075f;
    bool driving = player_ && player_->state == PersonState::Driving;
    bool onFoot = player_ && player_->state == PersonState::OnFoot;
    buttons_.clear();
    if (driving) {
        buttons_.push_back({BTN_GAS, W - H * 0.14f, H - H * 0.17f, r * 1.35f, {0.2f, 0.85f, 0.35f, 0.55f}, true});
        buttons_.push_back({BTN_BRAKE, W - H * 0.40f, H - H * 0.13f, r, {0.9f, 0.25f, 0.2f, 0.55f}, true});
        buttons_.push_back({BTN_HANDBRAKE, W - H * 0.40f, H - H * 0.36f, r * 0.85f, {0.95f, 0.8f, 0.2f, 0.5f}, true});
        buttons_.push_back({BTN_ACTION, W - H * 0.14f, H - H * 0.45f, r * 0.85f, {0.25f, 0.55f, 1.0f, 0.6f}, true});
    } else if (onFoot) {
        buttons_.push_back({BTN_SPRINT, W - H * 0.14f, H - H * 0.15f, r, {0.95f, 0.8f, 0.2f, 0.5f}, true});
        buttons_.push_back({BTN_JUMP, W - H * 0.36f, H - H * 0.13f, r * 0.9f, {0.2f, 0.85f, 0.35f, 0.5f}, true});
        buttons_.push_back({BTN_RAGDOLL, W - H * 0.36f, H - H * 0.35f, r * 0.8f, {0.7f, 0.35f, 0.95f, 0.5f}, true});
        buttons_.push_back({BTN_ACTION, W - H * 0.14f, H - H * 0.38f, r * 0.9f, {0.25f, 0.55f, 1.0f, 0.65f}, footballMode_ || nearDriverDoor()});
    }
}

Game::Button Game::hitButton(float x, float y) const {
    for (const auto& b : buttons_) {
        if (!b.visible) continue;
        float dx = x - b.x, dy = y - b.y;
        if (dx * dx + dy * dy <= b.r * b.r * 1.3f) return b.id;
    }
    return BTN_NONE;
}

bool Game::held(Button b) const {
    for (const auto& t : touches_) if (t.role == b) return true;
    return false;
}

Vec3 Game::stickVector() const {
    float H = engine_ ? static_cast<float>(engine_->height()) : 1080.0f;
    float R = H * 0.12f;
    for (const auto& t : touches_) {
        if (t.role != BTN_STICK) continue;
        float dx = (t.x - t.sx) / R, dy = (t.sy - t.y) / R;
        float len = std::sqrt(dx * dx + dy * dy);
        if (len > 1.0f) { dx /= len; dy /= len; }
        if (len < 0.12f) return {};
        return {dx, dy, 0};
    }
    return {};
}

void Game::onTouchDown(int id, float x, float y) {
    float W = engine_ ? static_cast<float>(engine_->width()) : 1920.0f;
    TouchState t;
    t.id = id; t.x = t.sx = x; t.y = t.sy = y;
    Button b = hitButton(x, y);
    if (b != BTN_NONE) {
        t.role = b;
        if (b == BTN_ACTION) actionPressed_ = true;
        if (b == BTN_JUMP) jumpPressed_ = true;
        if (b == BTN_RAGDOLL) ragdollPressed_ = true;
    } else if (x < W * 0.42f && !held(BTN_STICK)) {
        t.role = BTN_STICK;
        stickCx_ = x; stickCy_ = y;
    } else {
        t.role = BTN_CAMERA;
    }
    touches_.push_back(t);
}

void Game::onTouchMove(int id, float x, float y) {
    for (auto& t : touches_) {
        if (t.id != id) continue;
        if (t.role == BTN_CAMERA) {
            camYaw_ -= (x - t.x) * 0.006f;
            camPitch_ = clampf(camPitch_ + (y - t.y) * 0.004f, -0.45f, 1.1f);
            camIdle_ = 0.0f;
        }
        t.x = x; t.y = y;
    }
}

void Game::onTouchUp(int id, float, float) {
    touches_.erase(std::remove_if(touches_.begin(), touches_.end(), [id](const TouchState& t) { return t.id == id; }), touches_.end());
}

// ---------------------------------------------------------------------------
// Logique
// ---------------------------------------------------------------------------
Mat4 Game::personWorld(const Person& p) const {
    bool inCar = p.state == PersonState::OpeningDoor || p.state == PersonState::GettingIn || p.state == PersonState::ClosingDoorIn ||
                 p.state == PersonState::Driving || p.state == PersonState::OpeningDoorOut || p.state == PersonState::GettingOut ||
                 p.state == PersonState::ClosingDoorOut;
    if (inCar && playerCar_) return playerCar_->vehicle.transform() * rigid(p.pos, p.yaw);
    return rigid(p.pos, p.yaw);
}

bool Game::nearDriverDoor() const {
    if (!player_ || !playerCar_ || player_->state != PersonState::OnFoot) return false;
    Vec3 door = playerCar_->vehicle.transform().transformPoint(playerCar_->doorStand);
    Vec3 d = door - player_->pos;
    d.y = 0;
    return length(d) < 3.0f;
}

void Game::update(float dt) {
    if (!engine_) return;
    time_ += dt;
    layoutButtons();
    if (footballMode_) { updateFootball(dt); updateCamera(dt); return; }
    updateDayNight(dt);

    if (player_) updatePlayer(dt);
    for (auto& p : people_) if (p->npc) updateNpc(*p, dt);
    for (auto& c : cars_) updateCar(*c, dt);

    physics_.step(dt);
    keepPlayerOnLand(dt);

    // Chocs voiture -> pietons (corps actif)
    for (auto& c : cars_) {
        Vec3 v = c->vehicle.velocity();
        float speed = length(v);
        if (speed < 2.0f) continue;
        Mat4 inv = Mat4::inverse(c->vehicle.transform());
        Vec3 bmin = c->model->boundsMin, bmax = c->model->boundsMax;
        for (auto& p : people_) {
            if (p->state != PersonState::OnFoot && p->state != PersonState::GettingUp && p->state != PersonState::WalkToCar) continue;
            if (p->hitCooldown > 0.0f) continue;
            Vec3 l = inv.transformPoint(p->pos + Vec3{0, 0.9f, 0});
            if (l.x > bmin.x - 0.3f && l.x < bmax.x + 0.3f && l.z > bmin.z - 0.3f && l.z < bmax.z + 0.3f && l.y < bmax.y + 0.5f) {
                Vec3 push = v * 1.05f + Vec3{0, 1.5f + speed * 0.12f, 0};
                startRagdoll(*p, push);
                if (audioReady_) audio_.bodyHit(speed / 15.0f);
            }
        }
    }

    for (auto& p : people_) {
        if (p->hitCooldown > 0) p->hitCooldown -= dt;
        if (p->state == PersonState::Ragdoll) updateRagdoll(*p, dt);
        updatePersonAnimation(*p, dt);
    }

    // Son
    if (audioReady_ && playerCar_) {
        CarInstance& c = *playerCar_;
        audio_.setEngine(c.vehicle.engineRpm(), c.throttle, c.engineOn);
        float skid = c.vehicle.speedKmh() > 8.0f ? c.vehicle.wheelSlip() : 0.0f;
        audio_.setTireSkid(skid > 0.35f ? (skid - 0.35f) * 1.5f : 0.0f);
        Vec3 v = c.vehicle.velocity();
        float dv = length(v - lastCarVel_);
        if (dv > 3.5f) audio_.impact(dv / 15.0f);
        lastCarVel_ = v;
    }

    // Mission parking
    if (playerCar_ && player_) {
        CarInstance& c = *playerCar_;
        Vec3 v = c.vehicle.velocity();
        if (player_->state == PersonState::Driving) mission_.notifyImpact(length(v - missionCarVel_));
        missionCarVel_ = v;
        const Vec3 bmin = c.model->boundsMin, bmax = c.model->boundsMax;
        ParkingMission::Input in;
        in.playerOnFoot = player_->state == PersonState::OnFoot;
        in.playerDriving = player_->state == PersonState::Driving;
        in.playerPos = player_->pos;
        in.carWorld = c.vehicle.transform();
        in.carSpeedKmh = c.vehicle.speedKmh();
        in.carDoorWorld = in.carWorld.transformPoint(c.doorStand);
        in.carHalfExtents = (bmax - bmin) * 0.5f;
        in.carCenterLocal = (bmax + bmin) * 0.5f;
        mission_.update(dt, in);
    }

    updateCamera(dt);

    // Streaming du decor autour de la camera (anticipation selon la vitesse du joueur)
    Vec3 vel{};
    if (player_ && player_->state == PersonState::Driving && playerCar_) vel = playerCar_->vehicle.velocity();
    else if (player_) vel = player_->velocity;
    streamer_.update(dt, camPos_, vel);
    streamLogTimer_ += dt;
    if (streamLogTimer_ > 5.0f) {
        streamLogTimer_ = 0.0f;
        const StreamStats& st = streamer_.stats();
        LOGI("Streaming: %d/%d instances dessinees, %d fichiers en memoire, %d en attente, %.1f Mo GPU",
             st.drawn, st.instances, st.resourcesLoaded, st.resourcesPending, st.gpuBytes / (1024.0f * 1024.0f));
    }
    actionPressed_ = jumpPressed_ = ragdollPressed_ = false;
}

void Game::keepPlayerOnLand(float dt) {
    safeTimer_ += dt;
    const bool sample = safeTimer_ > 0.5f;
    if (sample) safeTimer_ = 0.0f;

    // Voiture du joueur tombee a l'eau (conduite ou abandonnee) : remise a sa derniere position sure
    if (playerCar_) {
        auto& v = playerCar_->vehicle;
        Vec3 p = v.position();
        if (p.y < kWaterLevel - 1.5f) {
            v.teleport(safeCarPos_ + Vec3{0.0f, 0.4f, 0.0f}, safeCarYaw_);
            lastCarVel_ = missionCarVel_ = Vec3{};
        } else if (sample && p.y > -0.4f && v.speedKmh() < 70.0f) {
            Vec3 f = v.forward();
            if (std::fabs(f.y) < 0.25f) {
                safeCarPos_ = p;
                safeCarYaw_ = std::atan2(f.x, f.z);
            }
        }
    }
    // Joueur a pied tombe a l'eau : retour sur le quai
    if (player_ && player_->state == PersonState::OnFoot) {
        if (player_->pos.y < kWaterLevel - 1.0f) {
            player_->pos = safeFootPos_;
            player_->velocity = Vec3{};
            playerController_.teleport(safeFootPos_);
        } else if (sample && playerController_.onGround() && player_->pos.y > -0.4f) {
            safeFootPos_ = player_->pos;
        }
    }
}

void Game::updatePlayer(float dt) {
    Person& p = *player_;
    p.stateTime += dt;
    CarInstance* car = playerCar_;
    Mat4 carWorld = car ? car->vehicle.transform() : Mat4::identity();
    // Portiere conducteur : les angles sont ecrits pour une conduite a gauche (+X) et inverses (miroir X) sinon
    const int dd = car ? car->driverDoor : 0;
    const float sd = car ? car->driverSide : 1.0f;
    const Vec3 kDoorStand = car ? car->doorStand : Vec3{};
    const Vec3 kDoorIn = car ? car->doorIn : Vec3{};
    const Vec3 kSeat = car ? car->seat : Vec3{};

    switch (p.state) {
    case PersonState::OnFoot: {
        Vec3 stick = stickVector();
        Vec3 look = yawDir(camYaw_);
        Vec3 right = cross(look, Vec3{0, 1, 0});
        Vec3 move = look * stick.y + right * stick.x;
        float amount = std::min(1.0f, length(move));
        float speed = held(BTN_SPRINT) ? 5.0f : (amount > 0.85f ? 2.4f : 1.5f);
        Vec3 desired = amount > 0.01f ? normalize(move) * (speed * amount) : Vec3{};
        playerController_.update(physics_, dt, desired, jumpPressed_);
        p.pos = playerController_.position();
        p.velocity = playerController_.velocity();
        if (amount > 0.05f) p.yaw = wrapAngle(approachAngle(p.yaw, std::atan2(move.x, move.z), 10.0f * dt));

        if (actionPressed_ && nearDriverDoor()) { p.state = PersonState::WalkToCar; p.stateTime = 0; }
        if (ragdollPressed_) startRagdoll(p, p.velocity + yawDir(p.yaw) * 2.5f + Vec3{0, 1.0f, 0});
        break;
    }
    case PersonState::WalkToCar: {
        Vec3 target = carWorld.transformPoint(kDoorStand);
        Vec3 d = target - p.pos;
        d.y = 0;
        float dist = length(d);
        Vec3 desired = dist > 0.05f ? normalize(d) * std::min(1.6f, dist * 4.0f) : Vec3{};
        playerController_.update(physics_, dt, desired, false);
        p.pos = playerController_.position();
        p.velocity = playerController_.velocity();
        if (dist > 0.1f) p.yaw = approachAngle(p.yaw, std::atan2(d.x, d.z), 8.0f * dt);
        if (dist < 0.12f || p.stateTime > 4.0f) {
            // Passage en coordonnees voiture : face a la portiere (-X)
            p.state = PersonState::OpeningDoor;
            p.stateTime = 0;
            p.pos = kDoorStand;
            p.yaw = wrapAngle(p.yaw - yawOf(carWorld));
            car->doorTarget[dd] = kDoorOpenAngle;
            if (audioReady_) audio_.doorOpen();
        }
        break;
    }
    case PersonState::OpeningDoor:
        p.yaw = approachAngle(p.yaw, sd * -kPi * 0.5f, 6.0f * dt);
        if (p.stateTime > 0.55f) {
            p.state = PersonState::GettingIn;
            p.stateTime = 0;
            p.yaw = sd * -kPi * 0.5f;
        }
        break;
    case PersonState::GettingIn: {
        const float turn = 0.4f, total = 1.6f;
        float t = p.stateTime;
        if (t < turn) {
            float k = smoothstep01(t / turn);
            p.pos = lerp(kDoorStand, kDoorIn, k);
            p.yaw = sd * (-kPi * 0.5f - kPi * k);            // se retourne pour s'asseoir dos au siege
        } else {
            float k = smoothstep01((t - turn) / (total - turn));
            p.pos = lerp(kDoorIn, kSeat, k);
            p.yaw = sd * (-kPi * 1.5f - kPi * 0.5f * k);     // pivote les jambes vers l'avant
            if (p.anim.currentClip() != p.clips.sitDown && p.clips.sitDown >= 0) {
                float dur = clips_[3].duration > 0 ? clips_[3].duration : 1.0f;
                p.anim.play(p.clips.sitDown, 0.2f, dur / (total - turn), true);
            }
        }
        if (t >= total) {
            p.state = PersonState::ClosingDoorIn;
            p.stateTime = 0;
            p.pos = kSeat;
            p.yaw = 0.0f;
            car->doorTarget[dd] = 0.0f;
        }
        break;
    }
    case PersonState::ClosingDoorIn:
        if (car->doorAngle[dd] <= 0.001f) {
            if (audioReady_) audio_.doorClose();
            p.state = PersonState::Driving;
            p.stateTime = 0;
            car->engineOn = true;
        }
        break;
    case PersonState::Driving: {
        Vec3 stick = stickVector();
        float gas = held(BTN_GAS) ? 1.0f : std::max(0.0f, stick.y);
        float brake = held(BTN_BRAKE) ? 1.0f : std::max(0.0f, -stick.y);
        car->throttle = gas;
        car->vehicle.setInput(gas, stick.x, brake, held(BTN_HANDBRAKE));
        if (actionPressed_) {
            if (car->vehicle.speedKmh() > kBailOutKmh) {
                // Sortie en marche : la portiere s'ouvre et le corps est ejecte (ragdoll)
                car->doorAngle[dd] = car->doorTarget[dd] = kDoorOpenAngle;
                Vec3 out = carWorld.transformPoint(kDoorIn + Vec3{sd * 0.55f, 0.0f, 0.0f});
                Vec3 side = carWorld.transformDir({sd, 0, 0});
                p.pos = {out.x, 0.0f, out.z};
                p.yaw = yawOf(carWorld) + sd * kPi * 0.5f;
                p.state = PersonState::OnFoot;  // pour personWorld
                startRagdoll(p, car->vehicle.velocity() * 0.9f + side * 3.0f + Vec3{0, 1.5f, 0});
                car->throttle = 0.0f;
                car->vehicle.setInput(0, 0, 0, false);
                if (audioReady_) audio_.doorOpen();
            } else {
                p.state = PersonState::OpeningDoorOut;
                p.stateTime = 0;
            }
        }
        break;
    }
    case PersonState::OpeningDoorOut:
        car->throttle = 0.0f;
        car->vehicle.setInput(0, 0, 1.0f, true);
        if (car->vehicle.speedKmh() < 3.0f && car->doorTarget[dd] == 0.0f) {
            car->doorTarget[dd] = kDoorOpenAngle;
            if (audioReady_) audio_.doorOpen();
            p.stateTime = 0;
        }
        if (car->doorTarget[dd] > 0.0f && p.stateTime > 0.5f) {
            p.state = PersonState::GettingOut;
            p.stateTime = 0;
            if (p.clips.standUp >= 0) {
                float dur = clips_[5].duration > 0 ? clips_[5].duration : 1.0f;
                p.anim.play(p.clips.standUp, 0.2f, dur / 1.2f, true);
            }
        }
        break;
    case PersonState::GettingOut: {
        car->vehicle.setInput(0, 0, 0, true);
        const float stand = 1.2f, total = 1.7f;
        float t = p.stateTime;
        if (t < stand) {
            float k = smoothstep01(t / stand);
            p.pos = lerp(kSeat, kDoorIn, k);
            p.yaw = sd * kPi * 0.5f * k;                   // pivote vers la portiere
        } else {
            float k = smoothstep01((t - stand) / (total - stand));
            p.pos = lerp(kDoorIn, kDoorStand + Vec3{sd * 0.25f, 0, -0.3f}, k);
            p.yaw = sd * (kPi * 0.5f + 0.6f * k);
        }
        if (t >= total) {
            p.state = PersonState::ClosingDoorOut;
            p.stateTime = 0;
            car->doorTarget[dd] = 0.0f;
        }
        break;
    }
    case PersonState::ClosingDoorOut:
        if (car->doorAngle[dd] <= 0.001f) {
            if (audioReady_) audio_.doorClose();
            Vec3 w = carWorld.transformPoint(p.pos);
            p.yaw = wrapAngle(p.yaw + yawOf(carWorld));
            p.pos = {w.x, 0.0f, w.z};
            playerController_.teleport(p.pos);
            p.state = PersonState::OnFoot;
            p.stateTime = 0;
            car->engineOn = false;
        }
        break;
    case PersonState::Ragdoll:
    case PersonState::GettingUp:
        if (p.state == PersonState::GettingUp && (p.anim.finished() || p.stateTime > 3.0f)) {
            p.state = PersonState::OnFoot;
            p.stateTime = 0;
        }
        break;
    }

    // Pas
    if ((p.state == PersonState::OnFoot || p.state == PersonState::WalkToCar) && audioReady_) {
        float sp = length(Vec3{p.velocity.x, 0, p.velocity.z});
        if (sp > 0.3f && playerController_.onGround()) {
            p.stepTimer -= dt * sp / 1.4f;
            if (p.stepTimer <= 0.0f) { audio_.footstep(); p.stepTimer = 0.55f; }
        }
    }
}

void Game::updateNpc(Person& p, float dt) {
    p.stateTime += dt;
    if (p.state == PersonState::GettingUp) {
        if (p.anim.finished() || p.stateTime > 3.0f) { p.state = PersonState::OnFoot; p.stateTime = 0; }
        return;
    }
    if (p.state != PersonState::OnFoot) return;
    Vec3 target = p.toB ? p.pathB : p.pathA;
    Vec3 d = target - p.pos;
    d.y = 0;
    float dist = length(d);
    if (dist < 0.3f) { p.toB = !p.toB; return; }
    Vec3 dir = d * (1.0f / dist);
    p.yaw = approachAngle(p.yaw, std::atan2(dir.x, dir.z), 3.0f * dt);
    Vec3 fwd = yawDir(p.yaw);
    p.velocity = fwd * 1.25f;
    p.pos += p.velocity * dt;
    p.pos.y = 0.0f;
}

void Game::updatePersonAnimation(Person& p, float dt) {
    if (!p.model) return;
    switch (p.state) {
    case PersonState::OnFoot:
    case PersonState::WalkToCar: {
        float sp = length(Vec3{p.velocity.x, 0, p.velocity.z});
        if (sp < 0.15f && p.clips.idle >= 0) p.anim.play(p.clips.idle, 0.25f);
        else if (sp < 3.0f && p.clips.walk >= 0) p.anim.play(p.clips.walk, 0.25f, std::max(0.6f, sp / 1.35f));
        else if (p.clips.run >= 0) p.anim.play(p.clips.run, 0.25f, std::max(0.7f, sp / 3.8f));
        break;
    }
    case PersonState::OpeningDoor:
    case PersonState::OpeningDoorOut:
        if (p.state == PersonState::OpeningDoor && p.clips.idle >= 0) p.anim.play(p.clips.idle, 0.2f);
        if (p.state == PersonState::OpeningDoorOut && p.clips.sitIdle >= 0) p.anim.play(p.clips.sitIdle, 0.2f);
        break;
    case PersonState::GettingIn:
        if (p.anim.currentClip() != p.clips.sitDown && p.clips.walk >= 0) p.anim.play(p.clips.walk, 0.15f, 0.7f);
        break;
    case PersonState::ClosingDoorIn:
    case PersonState::Driving:
        if (p.clips.sitIdle >= 0 && (p.anim.finished() || p.anim.currentClip() != p.clips.sitDown)) p.anim.play(p.clips.sitIdle, 0.3f);
        break;
    case PersonState::GettingOut:
        if (p.stateTime > 1.2f && p.clips.walk >= 0) p.anim.play(p.clips.walk, 0.25f, 0.8f);
        break;
    case PersonState::ClosingDoorOut:
        if (p.clips.idle >= 0) p.anim.play(p.clips.idle, 0.3f);
        break;
    case PersonState::Ragdoll:
        if (p.clips.crouchIdle >= 0) p.anim.play(p.clips.crouchIdle, 0.3f);
        break;
    case PersonState::GettingUp:
        break;
    }
    p.anim.update(dt);
    p.anim.computeGlobals(p.anim.pose(), p.animGlobals);
    if (p.state == PersonState::Ragdoll) p.ragdoll.readPose(personWorld(p), *p.model, p.animGlobals, p.globals);
    else p.globals = p.animGlobals;
    p.palettes.resize(p.model->skins.size());
    for (size_t s = 0; s < p.model->skins.size(); ++s) p.anim.computeSkinPalette(p.globals, static_cast<int>(s), p.palettes[s]);
}

void Game::startRagdoll(Person& p, Vec3 velocity) {
    if (!p.ragdoll.active()) {
        if (p.animGlobals.empty()) p.anim.computeGlobals(p.anim.pose(), p.animGlobals);
        p.ragdoll.activate(personWorld(p), p.animGlobals, velocity);
    }
    p.state = PersonState::Ragdoll;
    p.stateTime = 0.0f;
    p.stillTime = 0.0f;
    p.velocity = {};
}

void Game::updateRagdoll(Person& p, float dt) {
    p.stateTime += (&p == player_) ? 0.0f : dt;  // le joueur avance deja son chrono dans updatePlayer
    float t = p.stateTime;
    // Reaction "Euphoria" : muscles tendus au choc (se protege), puis relachement progressif,
    // avec un tonus residuel pour que le corps ne soit jamais une poupee de chiffon inerte.
    float strength = 0.85f * std::exp(-3.0f * t) + 0.12f;
    p.ragdoll.drive(personWorld(p), p.animGlobals, strength);

    float sp = length(p.ragdoll.pelvisVelocity());
    p.stillTime = sp < 0.35f ? p.stillTime + dt : 0.0f;
    if ((p.stillTime > 0.8f && t > 1.5f) || t > 8.0f) {
        // Relevage : le personnage reprend le controle depuis la pose physique
        Mat4 oldWorld = personWorld(p);
        std::vector<Mat4> phys;
        p.ragdoll.readPose(oldWorld, *p.model, p.animGlobals, phys);
        Vec3 pelvis = p.ragdoll.pelvisPosition();
        Vec3 head = p.ragdoll.headPosition();
        Vec3 along = head - pelvis;
        along.y = 0;
        float yaw = length(along) > 0.05f ? std::atan2(along.x, along.z) : p.yaw;
        p.pos = {pelvis.x, 0.0f, pelvis.z};
        p.yaw = yaw;
        Mat4 rel = Mat4::inverse(personWorld(p)) * oldWorld;
        for (auto& g : phys) g = rel * g;
        p.ragdoll.deactivate();
        Pose frozen;
        p.anim.poseFromGlobals(phys, frozen);
        if (p.clips.crouchOut >= 0) p.anim.play(p.clips.crouchOut, 0.0f, 0.9f, true);
        p.anim.blendFromPose(frozen, 0.7f);
        p.state = PersonState::GettingUp;
        p.stateTime = 0.0f;
        p.hitCooldown = 1.5f;
        if (&p == player_) playerController_.teleport(p.pos);
    }
}

void Game::updateCar(CarInstance& car, float dt) {
    for (int i = 0; i < 4; ++i) {
        float d = car.doorTarget[i] - car.doorAngle[i];
        float step = car.doorSpeed * dt;
        car.doorAngle[i] += clampf(d, -step, step);
    }
    if (&car != playerCar_ || !player_ || player_->state != PersonState::Driving) {
        if (&car != playerCar_) car.vehicle.setInput(0, 0, 0, true);
        else if (player_ && player_->state == PersonState::OnFoot) car.vehicle.setInput(0, 0, 0, car.vehicle.speedKmh() < 5.0f);
    }
    // Referme la portiere apres une ejection
    if (&car == playerCar_ && player_ && (player_->state == PersonState::Ragdoll || player_->state == PersonState::GettingUp ||
                                          player_->state == PersonState::OnFoot) && car.doorTarget[car.driverDoor] > 0.0f &&
        player_->stateTime > 1.0f) {
        car.doorTarget[car.driverDoor] = 0.0f;
    }
}

void Game::computeCarGlobals(CarInstance& car) {
    const Model& m = *car.model;
    std::vector<Mat4> locals(m.nodes.size());
    for (size_t n = 0; n < m.nodes.size(); ++n) locals[n] = m.localMatrix(static_cast<int>(n));
    // Portieres : rotation autour de la charniere (origine du noeud), vers l'exterieur
    for (int i = 0; i < 4; ++i) {
        int n = car.doorNodes[i];
        if (n < 0 || car.doorAngle[i] <= 0.0f) continue;
        float sign = (i % 2 == 0) ? -1.0f : 1.0f;  // gauche (+X) : rotation negative
        const NodeDesc& nd = m.nodes[n];
        locals[n] = Mat4::fromTRS(nd.translation, nd.rotation * Quat::fromAxisAngle({0, 1, 0}, sign * car.doorAngle[i]), nd.scale);
    }
    if (car.steeringWheelNode >= 0) {
        const NodeDesc& nd = m.nodes[car.steeringWheelNode];
        locals[car.steeringWheelNode] = Mat4::fromTRS(nd.translation, nd.rotation * Quat::fromAxisAngle({0, 1, 0}, -car.vehicle.steerAngle() * 2.2f), nd.scale);
    }
    // Roues : transformation Jolt (suspension, braquage, rotation)
    std::vector<int> overrideIdx(m.nodes.size(), -1);
    std::vector<Mat4> overrides;
    for (int i = 0; i < 4; ++i) {
        int n = car.wheelNodes[i];
        if (n < 0) continue;
        const NodeDesc& nd = m.nodes[n];
        overrideIdx[n] = static_cast<int>(overrides.size());
        overrides.push_back(car.vehicle.wheelLocalTransform(i) * Mat4::fromTRS(Vec3{}, nd.rotation, nd.scale));
    }
    car.globals.assign(m.nodes.size(), Mat4::identity());
    std::vector<std::pair<int, Mat4>> work;
    for (int r : m.roots) work.push_back({r, Mat4::identity()});
    while (!work.empty()) {
        auto [n, parent] = work.back();
        work.pop_back();
        car.globals[n] = overrideIdx[n] >= 0 ? overrides[overrideIdx[n]] : parent * locals[n];
        for (int c : m.nodes[n].children) work.push_back({c, car.globals[n]});
    }
}

void Game::updateCamera(float dt) {
    // Camera inspiree de Rockstar (GTA IV / V) :
    //  - a pied : camera par-dessus l'epaule droite, perso decale a gauche de l'ecran, proche et basse ;
    //    elle recule et elargit le champ quand on sprinte, se recentre derriere le perso apres 1,5 s sans toucher.
    //  - en voiture : camera de poursuite avec du retard (inertie), qui anticipe la trajectoire,
    //    recule, monte et elargit le champ avec la vitesse ; leger tremblement a grande vitesse.
    //  - anti-collision : un rayon du pivot vers la camera raccourcit le bras s'il touche un mur ou une voiture
    //    (instantane), puis le bras se rallonge doucement.
    if (!player_) return;
    camIdle_ += dt;
    auto damp = [dt](float rate) { return 1.0f - std::exp(-rate * dt); };

    const bool inCar = playerCar_ && player_->state != PersonState::OnFoot && player_->state != PersonState::WalkToCar &&
                       player_->state != PersonState::GettingUp && player_->state != PersonState::Ragdoll;
    const bool driving = inCar && player_->state == PersonState::Driving;

    Vec3 pivotTarget;
    float wantDist, wantShoulder, wantFov, pivotRate;
    float pitch = camPitch_;
    uint32_t ignoreBody = 0xffffffff;

    if (player_->state == PersonState::Ragdoll) {
        pivotTarget = player_->ragdoll.pelvisPosition() + Vec3{0, 0.7f, 0};
        wantDist = 4.2f; wantShoulder = 0.0f; wantFov = 55.0f; pivotRate = 6.0f;
    } else if (inCar) {
        Mat4 cw = playerCar_->vehicle.transform();
        ignoreBody = playerCar_->vehicle.bodyId();
        float spd = playerCar_->vehicle.speedKmh();
        float t = clampf(spd / 140.0f, 0.0f, 1.0f);
        // Anticipation : on regarde un peu la ou va la voiture (vitesse laterale en virage)
        Vec3 vel = playerCar_->vehicle.velocity();
        vel.y = 0;
        camLookAhead_ = lerp(camLookAhead_, vel * 0.12f, damp(3.0f));
        pivotTarget = cw.transformPoint({0, 1.35f, 0.3f}) + camLookAhead_;
        wantDist = driving ? 6.2f + 2.0f * t : 5.0f;
        wantShoulder = 0.0f;
        wantFov = driving ? 55.0f + 17.0f * t : 52.0f;
        pivotRate = driving ? 7.0f : 10.0f;
        // Retour automatique derriere la voiture, d'autant plus vite qu'on roule vite
        if (driving && camIdle_ > 1.0f) {
            float carYaw = yawOf(cw);
            Vec3 fwd = playerCar_->vehicle.forward();
            float fwdSpeed = vel.x * fwd.x + vel.z * fwd.z;
            if (spd > 4.0f && fwdSpeed > -1.0f) camYaw_ = approachAngle(camYaw_, carYaw, (0.9f + spd * 0.025f) * dt);
            pitch = camPitch_ = camPitch_ + (0.16f - camPitch_) * damp(1.5f);
        }
        camCarPitch_ += (0.05f * t - camCarPitch_) * damp(2.0f);
        pitch += camCarPitch_;
    } else {
        pivotTarget = player_->pos + Vec3{0, 1.48f, 0};
        float sp = length(Vec3{player_->velocity.x, 0, player_->velocity.z});
        bool sprinting = held(BTN_SPRINT) && sp > 3.0f;
        wantDist = camDist_ + (sprinting ? 0.6f : 0.0f);
        wantShoulder = 0.45f;
        wantFov = sprinting ? 58.0f : 52.0f;
        pivotRate = 14.0f;
        if (camIdle_ > 1.5f && sp > 0.5f) camYaw_ = approachAngle(camYaw_, player_->yaw, 1.4f * dt);
        if (camIdle_ > 2.5f) camPitch_ += (0.18f - camPitch_) * damp(0.8f);
    }

    camPivot_ = lerp(camPivot_, pivotTarget, damp(pivotRate));
    camShoulder_ += (wantShoulder - camShoulder_) * damp(5.0f);
    camFov_ += (wantFov - camFov_) * damp(3.0f);

    Vec3 look = yawDir(camYaw_);
    Vec3 right = cross(look, Vec3{0, 1, 0});
    Vec3 pivot = camPivot_ + right * camShoulder_;
    Vec3 back = look * (-std::cos(pitch)) + Vec3{0, std::sin(pitch), 0};

    // Anti-collision (sphere approximee par une marge de 0,25 m)
    float allowed = wantDist;
    float frac = 1.0f;
    if (physics_.castRay(pivot, pivot + back * (wantDist + 0.25f), frac, ignoreBody))
        allowed = std::max(0.6f, frac * (wantDist + 0.25f) - 0.25f);
    if (allowed < camDistSmooth_) camDistSmooth_ = allowed;               // rentre tout de suite
    else camDistSmooth_ += (allowed - camDistSmooth_) * damp(2.5f);        // ressort doucement

    Vec3 pos = pivot + back * camDistSmooth_;
    pos.y = std::max(pos.y, 0.25f);

    // Tremblement leger a grande vitesse (voiture)
    if (driving) {
        float spd = playerCar_->vehicle.speedKmh();
        float shake = clampf((spd - 90.0f) / 80.0f, 0.0f, 1.0f) * 0.025f;
        pos.y += shake * std::sin(time_ * 37.0f);
        pos = pos + right * (shake * 0.7f * std::sin(time_ * 23.0f + 1.3f));
    }

    camPos_ = pos;
    // On vise devant le pivot pour que le perso reste decale a gauche (epaule) et l'horizon bien visible
    camTarget_ = pivot + look * (2.0f * std::cos(pitch)) + Vec3{0, -0.05f, 0};
}

// ---------------------------------------------------------------------------
// Rendu
// ---------------------------------------------------------------------------
void Game::render(float dt) {
    if (!engine_) return;
    if (footballMode_) { renderFootball(dt); return; }
    engine_->setCamera(camPos_, camTarget_, camFov_);

    // Quartier du port : sol, eau, puis decor streame (LOD selon la distance, hors champ ignore)
    engine_->drawMesh("port_ground", "mat_asphalt", Mat4::identity());
    Mat4 water = Mat4::fromTRS(Vec3{0.0f, kWaterLevel, 0.0f}, Quat::identity(), Vec3{1, 1, 1});
    engine_->drawMesh("water_canal", "mat_water", water);
    engine_->drawMesh("water_sea", "mat_water", water);
    streamer_.draw(*engine_);

    for (auto& c : cars_) {
        computeCarGlobals(*c);
        engine_->drawModel(*c->model, c->vehicle.transform(), &c->globals);
    }
    for (auto& p : people_) {
        if (!p->model || p->palettes.empty()) continue;
        engine_->drawModel(*p->model, personWorld(*p), &p->globals, &p->palettes);
    }

    // Mission parking : cadre au sol, balise, fleche de guidage, chrono, etoiles
    mission_.render(*engine_, camPos_, camTarget_, camFov_, time_);

    // Interface tactile
    float H = static_cast<float>(engine_->height());
    float W = static_cast<float>(engine_->width());
    float R = H * 0.12f;
    bool showStick = player_ && (player_->state == PersonState::OnFoot || player_->state == PersonState::Driving);
    if (showStick) {
        float cx = W * 0.15f, cy = H * 0.72f, kx = cx, ky = cy;
        for (const auto& t : touches_) {
            if (t.role != BTN_STICK) continue;
            cx = t.sx; cy = t.sy;
            float dx = t.x - t.sx, dy = t.y - t.sy, len = std::sqrt(dx * dx + dy * dy);
            if (len > R) { dx *= R / len; dy *= R / len; }
            kx = cx + dx; ky = cy + dy;
        }
        UIShape ring; ring.cx = cx; ring.cy = cy; ring.radius = R; ring.ring = 0.08f; ring.color = {1, 1, 1, 0.45f};
        engine_->drawUI(ring);
        UIShape knob; knob.cx = kx; knob.cy = ky; knob.radius = R * 0.42f; knob.color = {1, 1, 1, 0.5f};
        engine_->drawUI(knob);
    }
    for (const auto& b : buttons_) {
        if (!b.visible) continue;
        bool down = held(b.id);
        UIShape s; s.cx = b.x; s.cy = b.y; s.radius = b.r;
        s.color = b.color;
        if (down) s.color.w = std::min(1.0f, s.color.w + 0.3f);
        engine_->drawUI(s);
        UIShape ring = s; ring.ring = 0.12f; ring.color = {1, 1, 1, 0.6f};
        if (b.id == BTN_ACTION) ring.radius = b.r * (1.08f + 0.05f * std::sin(time_ * 6.0f));
        engine_->drawUI(ring);
    }
    // Compteur de vitesse (barre)
    if (playerCar_ && player_ && player_->state == PersonState::Driving) {
        float kmh = playerCar_->vehicle.speedKmh();
        float maxW = W * 0.25f, w = maxW * clampf(kmh / 180.0f, 0.0f, 1.0f);
        UIShape bg; bg.rect = true; bg.cx = W * 0.5f; bg.cy = H * 0.06f; bg.radius = maxW * 0.5f + 4; bg.ring = H * 0.012f + 4; bg.color = {0, 0, 0, 0.35f};
        engine_->drawUI(bg);
        UIShape bar; bar.rect = true; bar.cx = W * 0.5f - maxW * 0.5f + w * 0.5f; bar.cy = H * 0.06f; bar.radius = w * 0.5f; bar.ring = H * 0.012f;
        bar.color = {1.0f, 0.75f - 0.5f * kmh / 180.0f, 0.2f, 0.85f};
        if (w > 1.0f) engine_->drawUI(bar);
    }
    submitLights();
    engine_->renderFrame(dt);
}


void Game::buildFootballWorld() {
    physics_.addGroundPlane(70.0f);
    // Le stade est charge comme decor PBR. Limiter les textures a 512 px pour les telephones.
    GltfLoadOptions stadiumOptions;
    stadiumOptions.maxTextureSize = 512;
    if (loadGltfModel(engine_.get(), "football/stadium/football-stadium-synthetic-turf.glb",
                      "football_stadium", footballStadium_, stadiumOptions)) {
        const float scale = 0.5f; // modele source ~209 x 169 m -> decor mobile ~105 x 85 m
        const Vec3 center = (footballStadium_.boundsMin + footballStadium_.boundsMax) * 0.5f;
        footballStadiumWorld_ = Mat4::multiply(
            Mat4::scale({scale, scale, scale}),
            Mat4::translation({-center.x, -footballStadium_.boundsMin.y, -center.z}));
        LOGI("Stade GLB charge: %zu noeuds, echelle %.2f", footballStadium_.nodes.size(), scale);
    } else {
        LOGI("Stade GLB absent ou invalide : terrain de secours conserve");
    }
    footballMatch_.reset();
    auto spawn = [&](Model* model, Vec3 pos, float yaw) {
        auto person = std::make_unique<Person>();
        setupPerson(*person, model, pos, yaw);
        Person* raw = person.get();
        people_.push_back(std::move(person));
        return raw;
    };
    if (avatars_.size() >= 2) {
        const auto& state = footballMatch_.state();
        player_ = spawn(avatars_[0].get(), state.playerPosition, state.playerYaw);
        player_->state = PersonState::OnFoot;
        playerController_.create(physics_, state.playerPosition);
        Person* defender = spawn(avatars_[1].get(), state.defenderPosition, state.defenderYaw);
        defender->npc = true;
    }
    camYaw_ = 0.0f; camPitch_ = 0.22f; camDist_ = camDistSmooth_ = 7.0f;
    camPivot_ = footballMatch_.state().playerPosition + Vec3{0.0f, 1.45f, 0.0f};
    camPos_ = camPivot_ + Vec3{0.0f, 2.2f, -7.0f};
    camTarget_ = camPivot_ + Vec3{0.0f, 0.0f, 3.0f};
    LOGI("Prototype football initialise: terrain, ballon, deux avatars sportifs");
}

void Game::updateFootball(float dt) {
    Vec3 stick = stickVector(), look = yawDir(camYaw_);
    Vec3 right = cross(look, Vec3{0, 1, 0});
    football::MatchInput input;
    input.move = look * stick.y + right * stick.x;
    input.sprint = held(BTN_SPRINT);
    input.kick = actionPressed_;
    footballMatch_.update(dt, input);
    const football::MatchState& state = footballMatch_.state();
    if (player_) {
        player_->pos = state.playerPosition; player_->velocity = state.playerVelocity;
        player_->yaw = state.playerYaw; player_->state = PersonState::OnFoot;
    }
    if (people_.size() > 1) {
        Person& defender = *people_[1];
        defender.pos = state.defenderPosition; defender.velocity = state.defenderVelocity;
        defender.yaw = state.defenderYaw; defender.state = PersonState::OnFoot;
    }
    for (auto& p : people_) updatePersonAnimation(*p, dt);
    actionPressed_ = jumpPressed_ = ragdollPressed_ = false;
}

void Game::renderFootball(float dt) {
    engine_->setCamera(camPos_, camTarget_, camFov_);
    if (!footballStadium_.nodes.empty())
        engine_->drawModel(footballStadium_, footballStadiumWorld_);
    engine_->drawMesh("football_pitch", "football_turf", Mat4::identity());
    const char* markings[] = {"football_touch_top","football_touch_bottom","football_touch_left","football_touch_right",
                              "football_halfway","football_box_top","football_box_bottom",
                              "football_box_left_pos","football_box_right_pos","football_box_left_neg","football_box_right_neg",
                              "football_goalbox_front_pos","football_goalbox_front_neg","football_goalbox_left_pos","football_goalbox_right_pos",
                              "football_goalbox_left_neg","football_goalbox_right_neg","football_center_circle"};
    for (const char* id : markings) engine_->drawMesh(id, "football_chalk", Mat4::identity());
    for (int side : {-1, 1}) {
        float z = side * 51.8f;
        for (float x : {-3.66f, 3.66f})
            engine_->drawMesh("football_goal_post", "football_goal",
                Mat4::fromTRS({x, 0.0f, z}, Quat::identity(), {1,1,1}));
        engine_->drawMesh("football_goal_post", "football_goal",
            Mat4::fromTRS({0.0f, 2.44f, z}, Quat::fromAxisAngle({0,0,1}, 1.5707963f), {1,1,1}));
    }
    for (auto& p : people_) if (p->model && !p->palettes.empty())
        engine_->drawModel(*p->model, personWorld(*p), &p->globals, &p->palettes);
    const auto& state = footballMatch_.state();
    engine_->drawMesh("football_ball_mesh", "football_ball",
        Mat4::fromTRS(state.ballPosition, Quat::identity(), {1,1,1}));
    const float H = static_cast<float>(engine_->height()), W = static_cast<float>(engine_->width());
    const float R = H * 0.12f;
    float cx=W*0.15f, cy=H*0.72f, kx=cx, ky=cy;
    for (const auto& t : touches_) if (t.role == BTN_STICK) {
        cx=t.sx; cy=t.sy;
        float dx=t.x-t.sx, dy=t.y-t.sy, len=std::sqrt(dx*dx+dy*dy);
        if (len>R) { dx*=R/len; dy*=R/len; }
        kx=cx+dx; ky=cy+dy;
    }
    UIShape ring; ring.cx=cx; ring.cy=cy; ring.radius=R; ring.ring=0.08f; ring.color={1,1,1,0.45f}; engine_->drawUI(ring);
    UIShape knob; knob.cx=kx; knob.cy=ky; knob.radius=R*0.42f; knob.color={1,1,1,0.5f}; engine_->drawUI(knob);
    for (const auto& b : buttons_) if (b.visible) {
        UIShape shape; shape.cx=b.x; shape.cy=b.y; shape.radius=b.r; shape.color=b.color; engine_->drawUI(shape);
        UIShape edge=shape; edge.ring=0.12f; edge.color={1,1,1,0.65f}; engine_->drawUI(edge);
    }
    engine_->renderFrame(dt);
}

// ---------------------------------------------------------------------------
// Cycle jour/nuit et lumieres dynamiques
// ---------------------------------------------------------------------------
void Game::updateDayNight(float dt) {
    timeOfDay_ += dt * gameMinutesPerSecond_ / 60.0f;
    if (timeOfDay_ >= 24.0f) timeOfDay_ -= 24.0f;
    lighting_ = daynight::compute(timeOfDay_);
    engine_->setLighting(lighting_);
}

void Game::submitLights() {
    const float night = lighting_.night;

    // Balise de la mission (place de destination ou portiere de la voiture)
    PointLight beacon = mission_.beaconLight(time_);
    if (beacon.intensity > 0.0f) engine_->addLight(beacon);

    // Lampadaires, projecteurs et phare du port (decor streame)
    {
        std::vector<PointLight> portLights;
        streamer_.collectLights(night, camPos_, portLights);
        for (const PointLight& l : portLights) engine_->addLight(l);
    }

    // Lampadaires : s'allument au crepuscule (blanc chaud)
    if (night > 0.05f) {
        for (const Vec3& p : lampLights_) {
            PointLight l;
            l.position = p;
            l.radius = 20.0f;
            l.color = {1.0f, 0.82f, 0.58f};
            l.intensity = 70.0f * night;
            l.direction = {0.0f, -1.0f, 0.0f};
            l.cosOuter = std::cos(1.15f);  // large cone vers le sol
            l.cosInner = std::cos(0.6f);
            engine_->addLight(l);
        }
    }

    for (auto& c : cars_) {
        if (!c->model) continue;
        const Mat4 T = c->vehicle.transform();
        const Vec3 bmin = c->model->boundsMin, bmax = c->model->boundsMax;
        const float halfW = (bmax.x - bmin.x) * 0.5f, cxm = (bmax.x + bmin.x) * 0.5f;
        const float lampY = bmin.y + (bmax.y - bmin.y) * 0.38f;

        // Phares (spots) et feux arriere : voiture moteur allume, ou toute voiture conduite, a la tombee de la nuit
        const bool lightsOn = c->engineOn && night > 0.25f;
        if (lightsOn) {
            for (int side = -1; side <= 1; side += 2) {
                PointLight h;
                h.position = T.transformPoint({cxm + side * halfW * 0.62f, lampY, bmax.z + 0.15f});
                h.direction = T.transformDir({0.0f, -0.10f, 1.0f});
                h.radius = 38.0f;
                h.color = {1.0f, 0.95f, 0.85f};
                h.intensity = 260.0f;
                h.cosOuter = std::cos(0.48f);
                h.cosInner = std::cos(0.28f);
                engine_->addLight(h);
            }
            PointLight tail;
            tail.position = T.transformPoint({cxm, lampY + 0.1f, bmin.z - 0.25f});
            tail.radius = 5.0f;
            tail.color = {1.0f, 0.05f, 0.03f};
            tail.intensity = (c.get() == playerCar_ && held(BTN_BRAKE)) ? 9.0f : 3.0f;  // feux stop
            engine_->addLight(tail);
        }

        // Gyrophares de la police : rouge / bleu en alternance (toujours visibles la nuit)
        if (c->siren && night > 0.15f) {
            const bool phase = std::fmod(time_, 0.5f) < 0.25f;
            PointLight g;
            g.position = T.transformPoint({cxm + (phase ? -0.4f : 0.4f), bmax.y + 0.25f, (bmin.z + bmax.z) * 0.5f});
            g.radius = 14.0f;
            g.color = phase ? Vec3{1.0f, 0.08f, 0.05f} : Vec3{0.1f, 0.25f, 1.0f};
            g.intensity = 45.0f * night;
            engine_->addLight(g);
        }
    }
}

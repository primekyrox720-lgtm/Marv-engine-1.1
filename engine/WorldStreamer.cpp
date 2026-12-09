#include "WorldStreamer.h"
#include "FileSystem.h"
#include "VulkanEngine.h"
#include <algorithm>
#include <cmath>
#include <sstream>

#ifdef __ANDROID__
#include <android/log.h>
#define SLOGI(...) __android_log_print(ANDROID_LOG_INFO, "WorldStreamer", __VA_ARGS__)
#define SLOGE(...) __android_log_print(ANDROID_LOG_ERROR, "WorldStreamer", __VA_ARGS__)
#else
#include <cstdio>
#define SLOGI(...) (std::printf(__VA_ARGS__), std::printf("\n"))
#define SLOGE(...) (std::fprintf(stderr, __VA_ARGS__), std::fprintf(stderr, "\n"))
#endif

WorldStreamer::~WorldStreamer() {
    // Le moteur peut deja etre detruit ici : on arrete seulement le thread (shutdown libere le GPU).
    {
        std::lock_guard<std::mutex> lk(mutex_);
        stop_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

// ---------------------------------------------------------------------------
// Description du monde
// ---------------------------------------------------------------------------
// Format (une commande par ligne, # = commentaire) :
//   asset <nom> <distance_max_m> <collision 0|1> <fichier_lod0> [fichier_lod1] [fichier_lod2]
//   light <nom> <ox> <oy> <oz> <portee_m> <intensite> <r> <g> <b> <demi_angle_cone_deg | 0 = ponctuelle>
//   place <nom> <x> <y> <z> <cap_deg> [echelle]
bool WorldStreamer::parseLayout(const std::string& text) {
    std::istringstream in(text);
    std::string line;
    int lineNo = 0;
    auto findAsset = [&](const std::string& name) -> int {
        for (size_t i = 0; i < assets_.size(); ++i) if (assets_[i].name == name) return static_cast<int>(i);
        return -1;
    };
    while (std::getline(in, line)) {
        ++lineNo;
        size_t hash = line.find('#');
        if (hash != std::string::npos) line.resize(hash);
        std::istringstream ls(line);
        std::string cmd;
        if (!(ls >> cmd)) continue;
        if (cmd == "asset") {
            AssetDef a;
            int collide = 0;
            if (!(ls >> a.name >> a.maxDistance >> collide)) { SLOGE("world: ligne %d invalide", lineNo); continue; }
            a.collide = collide != 0;
            std::string f;
            while (a.files.size() < 3 && (ls >> f)) a.files.push_back(f);
            if (a.files.empty() || findAsset(a.name) >= 0) { SLOGE("world: asset %s invalide (ligne %d)", a.name.c_str(), lineNo); continue; }
            assets_.push_back(std::move(a));
        } else if (cmd == "light") {
            std::string name;
            LightDef l;
            float cone = 0.0f;
            if (!(ls >> name >> l.offset.x >> l.offset.y >> l.offset.z >> l.radius >> l.intensity >> l.color.x >> l.color.y >> l.color.z >> cone)) {
                SLOGE("world: lumiere invalide (ligne %d)", lineNo);
                continue;
            }
            int ai = findAsset(name);
            if (ai < 0) { SLOGE("world: lumiere pour un asset inconnu %s", name.c_str()); continue; }
            l.enabled = true;
            if (cone > 0.0f) {
                float rad = cone * kPi / 180.0f;
                l.cosOuter = std::cos(rad);
                l.cosInner = std::cos(rad * 0.55f);
            }
            assets_[ai].light = l;
        } else if (cmd == "place") {
            std::string name;
            Vec3 p;
            float yawDeg = 0.0f, scale = 1.0f;
            if (!(ls >> name >> p.x >> p.y >> p.z >> yawDeg)) { SLOGE("world: placement invalide (ligne %d)", lineNo); continue; }
            ls >> scale;
            int ai = findAsset(name);
            if (ai < 0) { SLOGE("world: placement d'un asset inconnu %s (ligne %d)", name.c_str(), lineNo); continue; }
            Instance inst;
            inst.asset = ai;
            inst.position = p;
            inst.scale = scale;
            inst.world = Mat4::fromTRS(p, Quat::fromAxisAngle({0, 1, 0}, yawDeg * kPi / 180.0f), Vec3{scale, scale, scale});
            instances_.push_back(inst);
        } else {
            SLOGE("world: commande inconnue '%s' (ligne %d)", cmd.c_str(), lineNo);
        }
    }
    return !instances_.empty();
}

bool WorldStreamer::init(VulkanEngine* engine, const std::string& layoutPath, const StreamingConfig& config) {
    shutdown();
    engine_ = engine;
    config_ = config;
    assets_.clear();
    instances_.clear();
    resources_.clear();
    gpuBytes_ = 0;
    stats_ = StreamStats{};

    std::vector<uint8_t> bytes;
    if (!fs::readFile(layoutPath, bytes)) {
        SLOGE("Description du monde introuvable: %s", layoutPath.c_str());
        return false;
    }
    if (!parseLayout(std::string(bytes.begin(), bytes.end()))) {
        SLOGE("Aucun placement dans %s", layoutPath.c_str());
        return false;
    }

    // Une ressource par fichier de LOD. Le tableau ne change plus de taille ensuite (le thread lit path).
    for (size_t ai = 0; ai < assets_.size(); ++ai) {
        AssetDef& a = assets_[ai];
        for (size_t l = 0; l < a.files.size(); ++l) {
            Resource r;
            r.asset = static_cast<int>(ai);
            r.level = static_cast<int>(l);
            r.path = a.files[l];
            r.modelId = "stream/" + a.name + "/l" + std::to_string(l);
            a.resource[l] = static_cast<int>(resources_.size());
            resources_.push_back(std::move(r));
        }
        // Bornes (et collision) mesurees sur le LOD le plus simple, sans textures : rapide.
        GltfCpuModel probe;
        GltfLoadOptions o;
        o.uploadToGpu = false;
        o.keepCollisionMesh = true;
        o.decodeTextures = false;
        if (parseGltfModel(a.files.back(), "probe/" + a.name, probe, o) && probe.model.boundsMin.x <= probe.model.boundsMax.x) {
            a.center = (probe.model.boundsMin + probe.model.boundsMax) * 0.5f;
            a.radius = length(probe.model.boundsMax - probe.model.boundsMin) * 0.5f;
            if (a.collide) a.collision = std::make_unique<Model>(std::move(probe.model));
        } else {
            SLOGE("Asset illisible: %s", a.files.back().c_str());
        }
    }

    stop_ = false;
    running_ = true;
    worker_ = std::thread(&WorldStreamer::workerLoop, this);
    SLOGI("Monde streame: %zu assets, %zu instances, %zu fichiers", assets_.size(), instances_.size(), resources_.size());
    return true;
}

void WorldStreamer::shutdown() {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        stop_ = true;
        queue_.clear();
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
    {
        std::lock_guard<std::mutex> lk(mutex_);
        done_.clear();
    }
    if (engine_) {
        for (Resource& r : resources_) if (r.state == ResState::Ready) release(r);
    }
    for (Resource& r : resources_) { r.cpu.reset(); r.state = ResState::Unloaded; }
    for (Instance& i : instances_) { i.wanted = -1; i.drawn = -1; i.fadeFrom = -1; i.fade = 1.0f; }
    engine_ = nullptr;
    running_ = false;
}

void WorldStreamer::buildCollision(const std::function<void(const Model&, const Mat4&)>& cb) {
    for (const Instance& inst : instances_) {
        const AssetDef& a = assets_[inst.asset];
        if (a.collide && a.collision) cb(*a.collision, inst.world);
    }
    for (AssetDef& a : assets_) a.collision.reset();
}

// ---------------------------------------------------------------------------
// Thread de chargement
// ---------------------------------------------------------------------------
void WorldStreamer::workerLoop() {
    for (;;) {
        int idx = -1;
        std::string path, id;
        {
            std::unique_lock<std::mutex> lk(mutex_);
            cv_.wait(lk, [&] { return stop_ || !queue_.empty(); });
            if (stop_) return;
            idx = queue_.front();
            queue_.pop_front();
            path = resources_[idx].path;
            id = resources_[idx].modelId;
        }
        auto cpu = std::make_unique<GltfCpuModel>();
        GltfLoadOptions o;
        o.maxTextureSize = config_.maxTextureSize;
        bool ok = parseGltfModel(path, id, *cpu, o);
        {
            std::lock_guard<std::mutex> lk(mutex_);
            done_.emplace_back(idx, ok ? std::move(cpu) : nullptr);
        }
    }
}

// ---------------------------------------------------------------------------
// Choix des LOD
// ---------------------------------------------------------------------------
// Niveau voulu pour une distance (a la surface de la sphere englobante), avec hysteresis :
// pour passer a un niveau plus simple il faut depasser le seuil + marge, pour revenir il faut passer sous seuil - marge.
int WorldStreamer::levelFor(const AssetDef& a, float dist, int current) const {
    const int n = static_cast<int>(a.files.size());
    const int cur = current < 0 ? n : current;  // hors de portee = plus simple que tout
    int level = 0;
    for (int k = 0; k < n; ++k) {
        float t = (k < n - 1) ? config_.lodDistance[std::min(k, 1)] : a.maxDistance;
        t += (cur <= k) ? config_.hysteresis : -config_.hysteresis;
        if (dist > t) level = k + 1;
        else break;
    }
    return level >= n ? -1 : level;
}

void WorldStreamer::release(Resource& r) {
    if (engine_) engine_->releaseModel(r.model);
    r.model = Model{};
    r.bind.clear();
    gpuBytes_ -= std::min(gpuBytes_, r.gpuBytes);
    r.gpuBytes = 0;
    r.idleTime = 0.0f;
    r.state = ResState::Unloaded;
}

void WorldStreamer::update(float dt, Vec3 focus, Vec3 velocity) {
    if (!running_ || !engine_) return;

    // 1. Resultats du thread de fond
    std::vector<std::pair<int, std::unique_ptr<GltfCpuModel>>> finished;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        finished.swap(done_);
    }
    for (auto& [idx, cpu] : finished) {
        Resource& r = resources_[idx];
        if (!cpu) {
            r.failed = true;
            r.state = ResState::Unloaded;
            SLOGE("Chargement impossible: %s", r.path.c_str());
            continue;
        }
        r.cpu = std::move(cpu);
        r.state = ResState::Parsed;
    }

    // 2. Niveau voulu par instance (anticipation : on regarde aussi 1,5 s devant le joueur)
    for (Resource& r : resources_) { r.users = 0; r.priority = 1e9f; }
    Vec3 ahead = focus + velocity * 1.5f;
    stats_.instances = static_cast<int>(instances_.size());
    stats_.fading = 0;
    for (Instance& inst : instances_) {
        const AssetDef& a = assets_[inst.asset];
        Vec3 c = inst.world.transformPoint(a.center);
        float rad = a.radius * inst.scale;
        float d = std::max(0.0f, length(c - focus) - rad);
        float dAhead = std::max(0.0f, length(c - ahead) - rad);
        // Niveau affiche : distance reelle seulement (avec hysteresis). L'anticipation en voiture ne sert
        // qu'a precharger : sinon le LOD (et ses textures) changeait selon la vitesse, puis revenait au freinage.
        inst.wanted = levelFor(a, d, inst.wanted);
        const int aheadLevel = levelFor(a, std::min(d, dAhead + 10.0f), inst.wanted);
        if (aheadLevel >= 0 && aheadLevel != inst.wanted) {
            Resource& pre = resources_[a.resource[aheadLevel]];
            if (!pre.failed) {
                pre.users++;
                pre.priority = std::min(pre.priority, dAhead + 35.0f);  // apres ce qui doit s'afficher maintenant
            }
        }

        // Ressource a dessiner cette frame (-1 = rien)
        int next = -1;
        if (inst.wanted >= 0) {
            int want = a.resource[inst.wanted];
            // Fichier illisible : on se rabat sur les autres niveaux
            if (resources_[want].failed) {
                for (int l = 0; l < static_cast<int>(a.files.size()); ++l)
                    if (!resources_[a.resource[l]].failed) { want = a.resource[l]; break; }
            }
            Resource& w = resources_[want];
            if (!w.failed) {
                w.users++;
                w.priority = std::min(w.priority, d);
                if (w.state == ResState::Ready) {
                    next = want;
                } else if (inst.drawn >= 0 && resources_[inst.drawn].state == ResState::Ready) {
                    // En attendant : on garde ce qui est deja affiche (pas de changement intermediaire)
                    next = inst.drawn;
                    resources_[next].users++;
                } else {
                    // Rien d'affiche : le niveau charge le plus proche (plus simple d'abord, sinon plus detaille)
                    const int n = static_cast<int>(a.files.size());
                    for (int step = 1; step < n && next < 0; ++step) {
                        for (int l : {w.level + step, w.level - step}) {
                            if (l < 0 || l >= n) continue;
                            int ri = a.resource[l];
                            if (resources_[ri].state == ResState::Ready) { next = ri; break; }
                        }
                    }
                    if (next >= 0) resources_[next].users++;
                }
            }
        }

        // Fondu : quand la ressource dessinee change, l'ancienne s'efface pendant que la nouvelle apparait.
        const int prev = (inst.drawn >= 0 && resources_[inst.drawn].state == ResState::Ready) ? inst.drawn : -1;
        if (next != inst.drawn) {
            if (config_.lodFadeTime <= 0.0f) {
                inst.fadeFrom = -1;
                inst.fade = 1.0f;
            } else if (inst.fade < 1.0f && inst.fadeFrom == next && next >= 0) {
                // Retour en arriere au milieu d'un fondu : on inverse, sans saut
                inst.fadeFrom = prev;
                inst.fade = 1.0f - inst.fade;
            } else {
                // Si un fondu etait deja en cours, on garde la ressource la plus visible des deux
                if (!(inst.fade < 0.5f && inst.fadeFrom >= 0)) inst.fadeFrom = prev;
                inst.fade = 0.0f;
            }
            inst.drawn = next;
        }
        if (inst.fade < 1.0f) inst.fade = std::min(1.0f, inst.fade + dt / std::max(config_.lodFadeTime, 1e-3f));
        if (inst.fadeFrom >= 0 && (inst.fade >= 1.0f || inst.fadeFrom == inst.drawn ||
                                   resources_[inst.fadeFrom].state != ResState::Ready)) inst.fadeFrom = -1;
        if (inst.drawn < 0 && inst.fadeFrom < 0) inst.fade = 1.0f;  // rien a dessiner : pas de fondu en cours
        if (inst.fadeFrom >= 0) resources_[inst.fadeFrom].users++;  // garde l'ancien LOD en memoire le temps du fondu
        if (inst.fade < 1.0f) stats_.fading++;
    }

    // 3. File de chargement, triee par urgence
    {
        std::lock_guard<std::mutex> lk(mutex_);
        std::vector<int> q;
        for (int idx : queue_) {
            Resource& r = resources_[idx];
            if (r.users > 0) q.push_back(idx);
            else r.state = ResState::Unloaded;  // plus demande : retire de la file avant d'etre lu
        }
        for (size_t i = 0; i < resources_.size(); ++i) {
            Resource& r = resources_[i];
            if (r.users > 0 && r.state == ResState::Unloaded && !r.failed) {
                r.state = ResState::Queued;
                q.push_back(static_cast<int>(i));
            }
        }
        std::sort(q.begin(), q.end(), [&](int a, int b) { return resources_[a].priority < resources_[b].priority; });
        queue_.assign(q.begin(), q.end());
    }
    cv_.notify_one();

    // 4. Envois GPU (budget par frame, les plus urgents d'abord)
    std::vector<int> parsed;
    for (size_t i = 0; i < resources_.size(); ++i) {
        Resource& r = resources_[i];
        if (r.state != ResState::Parsed) continue;
        if (r.users == 0) { r.cpu.reset(); r.state = ResState::Unloaded; continue; }
        parsed.push_back(static_cast<int>(i));
    }
    std::sort(parsed.begin(), parsed.end(), [&](int a, int b) { return resources_[a].priority < resources_[b].priority; });
    size_t uploaded = 0;
    for (int idx : parsed) {
        Resource& r = resources_[idx];
        if (uploaded > 0 && uploaded + r.cpu->gpuBytes > config_.uploadBytesPerFrame) break;
        uploaded += r.cpu->gpuBytes;
        r.gpuBytes = r.cpu->gpuBytes;
        uploadGltfModel(engine_, *r.cpu, r.model);
        r.cpu.reset();
        r.model.computeBindGlobals(r.bind);
        r.state = ResState::Ready;
        r.idleTime = 0.0f;
        gpuBytes_ += r.gpuBytes;
    }

    // 5. Liberations : inutilise depuis unloadDelay, ou tout de suite (le plus ancien d'abord) au-dela du budget
    std::vector<int> idle;
    for (size_t i = 0; i < resources_.size(); ++i) {
        Resource& r = resources_[i];
        if (r.state != ResState::Ready) continue;
        if (r.users > 0) { r.idleTime = 0.0f; continue; }
        r.idleTime += dt;
        if (r.idleTime > config_.unloadDelay) release(r);
        else idle.push_back(static_cast<int>(i));
    }
    if (gpuBytes_ > config_.gpuBudgetBytes) {
        std::sort(idle.begin(), idle.end(), [&](int a, int b) { return resources_[a].idleTime > resources_[b].idleTime; });
        for (int idx : idle) {
            if (gpuBytes_ <= config_.gpuBudgetBytes) break;
            release(resources_[idx]);
        }
    }

    stats_.resourcesLoaded = 0;
    stats_.resourcesPending = 0;
    for (const Resource& r : resources_) {
        if (r.state == ResState::Ready) stats_.resourcesLoaded++;
        else if (r.state == ResState::Queued || r.state == ResState::Parsed) stats_.resourcesPending++;
    }
    stats_.gpuBytes = gpuBytes_;
}

void WorldStreamer::draw(VulkanEngine& engine) {
    stats_.visible = 0;
    stats_.drawn = 0;
    for (const Instance& inst : instances_) {
        const bool hasNew = inst.drawn >= 0 && resources_[inst.drawn].state == ResState::Ready;
        const bool hasOld = inst.fadeFrom >= 0 && resources_[inst.fadeFrom].state == ResState::Ready;
        if (!hasNew && !hasOld) continue;
        const AssetDef& a = assets_[inst.asset];
        stats_.visible++;
        Vec3 c = inst.world.transformPoint(a.center);
        if (!engine.isSphereVisible(c, a.radius * inst.scale + 1.0f)) continue;
        const bool fading = inst.fade < 1.0f;
        // Nouveau LOD : part de pixels = fade. Ancien LOD : le motif complementaire (-fade).
        if (hasNew && (!fading || inst.fade > 0.0f)) {
            const Resource& r = resources_[inst.drawn];
            engine.drawModel(r.model, inst.world, &r.bind, nullptr, fading ? inst.fade : 0.0f);
            stats_.drawn++;
        }
        if (hasOld && fading) {
            const Resource& r = resources_[inst.fadeFrom];
            engine.drawModel(r.model, inst.world, &r.bind, nullptr, -inst.fade);
            stats_.drawn++;
        }
    }
}

void WorldStreamer::collectLights(float night, Vec3 focus, std::vector<PointLight>& out) const {
    if (night <= 0.05f) return;
    for (const Instance& inst : instances_) {
        const AssetDef& a = assets_[inst.asset];
        if (!a.light.enabled || inst.wanted < 0) continue;
        Vec3 p = inst.world.transformPoint(a.light.offset);
        Vec3 d = p - focus;
        if (dot(d, d) > 140.0f * 140.0f) continue;
        PointLight l;
        l.position = p;
        l.radius = a.light.radius;
        l.color = a.light.color;
        l.intensity = a.light.intensity * night;
        l.direction = {0.0f, -1.0f, 0.0f};
        l.cosOuter = a.light.cosOuter;
        l.cosInner = a.light.cosInner;
        out.push_back(l);
    }
}

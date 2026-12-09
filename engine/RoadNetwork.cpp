#include "RoadNetwork.h"
#include "FileSystem.h"
#include <algorithm>
#include <cmath>
#include <sstream>

#ifdef __ANDROID__
#include <android/log.h>
#define RLOGI(...) __android_log_print(ANDROID_LOG_INFO, "RoadNetwork", __VA_ARGS__)
#define RLOGE(...) __android_log_print(ANDROID_LOG_ERROR, "RoadNetwork", __VA_ARGS__)
#else
#include <cstdio>
#define RLOGI(...) (std::printf(__VA_ARGS__), std::printf("\n"))
#define RLOGE(...) (std::fprintf(stderr, __VA_ARGS__), std::fprintf(stderr, "\n"))
#endif

namespace {
constexpr float kPaintY = 0.025f;     // marquages juste au-dessus de l'asphalte (pas de z-fighting a 150 m)
constexpr float kLine = 0.12f;        // largeur d'une ligne
constexpr float kRoadUV = 4.0f;       // 1 repetition d'asphalte tous les 4 m (comme le reste du jeu)
constexpr float kSidewalkUV = 2.0f;
constexpr float kConcreteUV = 3.0f;

// Quadrilatere p0..p3 (dans l'ordre du contour), face avant tournee vers n. UV = coordonnees monde / uvScale
// projetees sur le plan de la face (sol : x,z ; murs : longueur, hauteur).
void addQuad(MeshData& m, Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, Vec3 n, float uvScale) {
    auto uvOf = [&](Vec3 p) -> Vec2 {
        if (std::fabs(n.y) > 0.5f) return {p.x / uvScale, p.z / uvScale};
        float along = std::fabs(n.x) > 0.5f ? p.z : p.x;
        return {along / uvScale, -p.y / uvScale};
    };
    uint32_t b = static_cast<uint32_t>(m.vertices.size());
    for (Vec3 p : {p0, p1, p2, p3}) {
        Vertex v;
        v.pos = p;
        v.normal = n;
        v.uv0 = uvOf(p);
        v.uv1 = {0.0f, 0.0f};
        m.vertices.push_back(v);
    }
    // Meme convention que les sols existants : (a, c, b) avec (c - a) x (b - a) dans le sens de n
    if (dot(cross(p2 - p0, p1 - p0), n) > 0.0f) m.indices.insert(m.indices.end(), {b, b + 2, b + 1, b, b + 3, b + 2});
    else m.indices.insert(m.indices.end(), {b, b + 1, b + 2, b, b + 2, b + 3});
}

void addFloor(MeshData& m, float x0, float z0, float x1, float z1, float y, float uvScale) {
    if (x1 - x0 < 1e-3f || z1 - z0 < 1e-3f) return;
    addQuad(m, {x0, y, z0}, {x1, y, z0}, {x1, y, z1}, {x0, y, z1}, {0, 1, 0}, uvScale);
}

// Anneau entre le rectangle exterieur o et le rectangle interieur i (4 bandes sans recouvrement)
void addRing(MeshData& m, const float o[4], const float i[4], float y, float uvScale) {
    addFloor(m, o[0], o[1], o[2], i[1], y, uvScale);  // sud (toute la largeur)
    addFloor(m, o[0], i[3], o[2], o[3], y, uvScale);  // nord
    addFloor(m, o[0], i[1], i[0], i[3], y, uvScale);  // ouest
    addFloor(m, i[2], i[1], o[2], i[3], y, uvScale);  // est
}
}  // namespace

// Format (une commande par ligne, # = commentaire) :
//   area <x0> <z0> <x1> <z1>
//   curb <hauteur_m>
//   street <x|z> <coord> <voies_par_sens> <largeur_voie> <stationnement_m> <trottoir_m> [ecart_lampadaires_m]
bool RoadNetwork::parse(const std::string& text) {
    streets_.clear();
    std::istringstream in(text);
    std::string line;
    int lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        size_t hash = line.find('#');
        if (hash != std::string::npos) line.resize(hash);
        std::istringstream ls(line);
        std::string cmd;
        if (!(ls >> cmd)) continue;
        if (cmd == "area") {
            if (!(ls >> x0_ >> z0_ >> x1_ >> z1_)) RLOGE("city: area invalide (ligne %d)", lineNo);
        } else if (cmd == "curb") {
            if (!(ls >> curbHeight_)) RLOGE("city: curb invalide (ligne %d)", lineNo);
        } else if (cmd == "street") {
            RoadStreet s;
            std::string axis;
            if (!(ls >> axis >> s.coord >> s.lanes >> s.laneWidth >> s.parking >> s.sidewalk) || (axis != "x" && axis != "z") || s.lanes < 1) {
                RLOGE("city: rue invalide (ligne %d)", lineNo);
                continue;
            }
            ls >> s.lampSpacing;
            s.axis = axis[0];
            streets_.push_back(s);
        } else {
            RLOGE("city: commande inconnue '%s' (ligne %d)", cmd.c_str(), lineNo);
        }
    }
    if (streets_.empty()) return false;
    build();
    return true;
}

bool RoadNetwork::load(const std::string& path) {
    std::vector<uint8_t> bytes;
    if (!fs::readFile(path, bytes)) {
        RLOGE("Description de la ville introuvable: %s", path.c_str());
        return false;
    }
    return parse(std::string(bytes.begin(), bytes.end()));
}

float RoadNetwork::groundHeight(float x, float z) const {
    for (const CityBlock& b : blocks_)
        if (x >= b.x0 && x <= b.x1 && z >= b.z0 && z <= b.z1) return curbHeight_;
    return 0.0f;
}

void RoadNetwork::build() {
    meshes_ = CityMeshes{};
    blocks_.clear();
    lamps_.clear();

    // Chaussee : une seule dalle sous tout le quartier (les ilots la recouvrent)
    addFloor(meshes_.road, x0_, z0_, x1_, z1_, 0.0f, kRoadUV);

    // Ilots : rectangles entre les bords de chaussee des rues consecutives (le trottoir fait partie de l'ilot)
    std::vector<const RoadStreet*> xs, zs;
    for (const RoadStreet& s : streets_) (s.axis == 'x' ? xs : zs).push_back(&s);
    auto byCoord = [](const RoadStreet* a, const RoadStreet* b) { return a->coord < b->coord; };
    std::sort(xs.begin(), xs.end(), byCoord);
    std::sort(zs.begin(), zs.end(), byCoord);
    // Intervalles libres sur un axe, avec la largeur de trottoir de chaque cote (0 = bord du quartier)
    struct Span { float a, b, sideA, sideB; };
    auto spans = [](const std::vector<const RoadStreet*>& v, float lo, float hi) {
        std::vector<Span> out;
        float cur = lo, curSide = 0.0f;
        for (const RoadStreet* s : v) {
            float a = s->coord - s->roadHalf();  // l'ilot commence au bord de la chaussee (trottoir compris)
            if (a - cur > 1.0f) out.push_back({cur, a, curSide, s->sidewalk});
            cur = s->coord + s->roadHalf();
            curSide = s->sidewalk;
        }
        if (hi - cur > 1.0f) out.push_back({cur, hi, curSide, 0.0f});
        return out;
    };
    for (const Span& sx : spans(xs, x0_, x1_)) {
        for (const Span& sz : spans(zs, z0_, z1_)) {
            CityBlock b{sx.a, sz.a, sx.b, sz.b};
            const float side[4] = {sx.sideA, sz.sideA, sx.sideB, sz.sideB};  // ouest, sud, est, nord
            blocks_.push_back(b);
            buildBlock(b, side);
        }
    }

    for (const RoadStreet& s : streets_) buildStreet(s);
    RLOGI("Ville: %zu rues, %zu ilots, %zu lampadaires", streets_.size(), blocks_.size(), lamps_.size());
}

// side[k] = largeur du trottoir cote ouest, sud, est, nord (0 = bord du quartier, pas de rue)
void RoadNetwork::buildBlock(const CityBlock& b, const float side[4]) {
    const float h = curbHeight_;
    const float o[4] = {b.x0, b.z0, b.x1, b.z1};
    float c[4], in[4];
    const float sign[4] = {1, 1, -1, -1};
    for (int k = 0; k < 4; ++k) {
        float band = side[k] > 0.0f ? std::min(curbBand_, side[k]) : 0.0f;
        c[k] = o[k] + sign[k] * band;
        in[k] = o[k] + sign[k] * side[k];
    }
    addRing(meshes_.curb, o, c, h, kConcreteUV);
    addRing(meshes_.sidewalk, c, in, h, kSidewalkUV);
    addFloor(meshes_.lot, in[0], in[1], in[2], in[3], h, kConcreteUV);

    // Faces verticales de la bordure (vers l'exterieur)
    MeshData& m = meshes_.curb;
    addQuad(m, {b.x0, 0, b.z0}, {b.x0, 0, b.z1}, {b.x0, h, b.z1}, {b.x0, h, b.z0}, {-1, 0, 0}, 1.0f);
    addQuad(m, {b.x1, 0, b.z0}, {b.x1, 0, b.z1}, {b.x1, h, b.z1}, {b.x1, h, b.z0}, {1, 0, 0}, 1.0f);
    addQuad(m, {b.x0, 0, b.z0}, {b.x1, 0, b.z0}, {b.x1, h, b.z0}, {b.x0, h, b.z0}, {0, 0, -1}, 1.0f);
    addQuad(m, {b.x0, 0, b.z1}, {b.x1, 0, b.z1}, {b.x1, h, b.z1}, {b.x0, h, b.z1}, {0, 0, 1}, 1.0f);
}

void RoadNetwork::buildStreet(const RoadStreet& s) {
    // Repere de la rue : s le long de la rue (u), o en travers (v). Point monde = s*u + (coord + o)*v.
    const bool ns = s.axis == 'x';
    auto P = [&](float along, float off, float y) -> Vec3 {
        return ns ? Vec3{s.coord + off, y, along} : Vec3{along, y, s.coord + off};
    };
    // Rectangle [s0,s1] x [o0,o1] au sol
    auto rect = [&](MeshData& m, float s0, float s1, float o0, float o1) {
        if (s1 - s0 < 1e-3f || o1 - o0 < 1e-3f) return;
        Vec3 a = P(s0, o0, kPaintY), b = P(s1, o0, kPaintY), c = P(s1, o1, kPaintY), d = P(s0, o1, kPaintY);
        addQuad(m, a, b, c, d, {0, 1, 0}, kRoadUV);
    };
    // Conduite a droite : en roulant vers +u, la droite est -v pour une rue nord-sud, +v pour une rue est-ouest
    const float right = ns ? -1.0f : 1.0f;
    const float lo = ns ? z0_ : x0_, hi = ns ? z1_ : x1_;
    const float R = s.roadHalf(), lanesHalf = s.lanes * s.laneWidth;

    // Troncons entre les carrefours (bords de chaussee des rues qui croisent)
    struct Cross { float a, b, walk; };  // chaussee croisee [a,b], largeur de trottoir (passage pieton)
    std::vector<Cross> crossings;
    for (const RoadStreet& t : streets_)
        if (t.axis != s.axis) crossings.push_back({t.coord - t.roadHalf(), t.coord + t.roadHalf(), t.sidewalk});
    std::sort(crossings.begin(), crossings.end(), [](const Cross& a, const Cross& b) { return a.a < b.a; });

    struct Seg { float s0, s1, walk0, walk1; };  // walk = largeur du passage pieton a chaque bout (0 = bord du quartier)
    std::vector<Seg> segs;
    float cur = lo, curWalk = 0.0f;
    for (const Cross& c : crossings) {
        if (c.a - cur > 1.0f) segs.push_back({cur, c.a, curWalk, c.walk});
        cur = c.b;
        curWalk = c.walk;
    }
    if (hi - cur > 1.0f) segs.push_back({cur, hi, curWalk, 0.0f});

    MeshData& W = meshes_.paintWhite;
    MeshData& Y = meshes_.paintYellow;
    for (const Seg& g : segs) {
        // Passage pieton (bandes paralleles a la circulation) dans l'axe des trottoirs de la rue croisee
        auto zebra = [&](float a, float b) {
            if (b - a < 1.5f) return;
            for (float o = -R + 0.5f; o + 0.5f <= R - 0.3f; o += 1.1f) rect(W, a + 0.4f, b - 0.4f, o, o + 0.55f);
        };
        float m0 = g.s0, m1 = g.s1;  // zone des lignes longitudinales
        if (g.walk0 > 0.0f) {
            zebra(g.s0, g.s0 + g.walk0);
            // Ligne d'arret des vehicules qui arrivent en roulant vers -u (voies a gauche de +u)
            float sl = g.s0 + g.walk0 + 0.6f;
            if (right < 0) rect(W, sl, sl + 0.45f, 0.2f, lanesHalf);
            else rect(W, sl, sl + 0.45f, -lanesHalf, -0.2f);
            m0 = sl + 1.6f;
        }
        if (g.walk1 > 0.0f) {
            zebra(g.s1 - g.walk1, g.s1);
            // Ligne d'arret des vehicules qui roulent vers +u (voies a droite)
            float sl = g.s1 - g.walk1 - 0.6f - 0.45f;
            if (right < 0) rect(W, sl, sl + 0.45f, -lanesHalf, -0.2f);
            else rect(W, sl, sl + 0.45f, 0.2f, lanesHalf);
            m1 = sl - 1.6f;
        }
        if (m1 - m0 < 2.0f) continue;

        // Double ligne jaune au centre
        rect(Y, m0, m1, -0.09f - kLine, -0.09f);
        rect(Y, m0, m1, 0.09f, 0.09f + kLine);
        // Tirets blancs entre les voies (3 m traces, 6 m vides)
        for (int k = 1; k < s.lanes; ++k) {
            float off = k * s.laneWidth;
            for (float a = m0; a < m1; a += 9.0f) {
                float b = std::min(a + 3.0f, m1);
                rect(W, a, b, off - kLine * 0.5f, off + kLine * 0.5f);
                rect(W, a, b, -off - kLine * 0.5f, -off + kLine * 0.5f);
            }
        }
        // Ligne continue entre la derniere voie et le stationnement
        if (s.parking > 0.0f) {
            rect(W, m0, m1, lanesHalf - kLine * 0.5f, lanesHalf + kLine * 0.5f);
            rect(W, m0, m1, -lanesHalf - kLine * 0.5f, -lanesHalf + kLine * 0.5f);
        }

        // Lampadaires en quinconce sur les deux trottoirs, a 0,7 m de la bordure, hors des carrefours
        if (s.lampSpacing > 1.0f) {
            float a0 = g.s0 + g.walk0 + 3.0f, a1 = g.s1 - g.walk1 - 3.0f;
            int idx = 0;
            for (float a = a0; a <= a1; a += s.lampSpacing * 0.5f, ++idx) {
                float sideSign = (idx & 1) ? 1.0f : -1.0f;
                float off = sideSign * (R + 0.7f);
                Vec3 pos = P(a, off, curbHeight_);
                Vec3 toRoad = ns ? Vec3{-sideSign, 0, 0} : Vec3{0, 0, -sideSign};
                lamps_.push_back({pos, std::atan2(toRoad.x, toRoad.z)});
            }
        }
    }
}

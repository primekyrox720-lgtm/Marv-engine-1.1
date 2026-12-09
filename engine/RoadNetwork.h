#pragma once
// Reseau de rues de la ville : chaussee, trottoirs, bordures et marquages generes a partir d'une description
// texte (ex: world/city.txt), pas de modeles a dessiner a la main.
//
//  - Rues droites nord-sud (axe x) ou est-ouest (axe z) qui traversent tout le quartier : les carrefours
//    et les ilots (pates de maisons) se deduisent de leurs croisements.
//  - Chaque ilot est une dalle surelevee (bordure de 15 cm) : bande de bordure en beton, trottoir en dalles,
//    puis interieur (futur emplacement des batiments, en beton pour l'instant).
//  - Marquages a l'americaine (Liberty City) : double ligne jaune au centre, tirets blancs entre les voies,
//    ligne de stationnement, ligne d'arret et passage pieton a chaque carrefour.
//  - UV en metres (coordonnees monde) : les textures se raccordent d'une dalle a l'autre, sans couture.
//  - Quelques draw calls seulement : un mesh fusionne par materiau pour tout le quartier.
#include "MathLib.h"
#include "WorldData.h"
#include <string>
#include <vector>

struct RoadStreet {
    char axis = 'x';          // 'x' = rue nord-sud situee en x = coord, 'z' = rue est-ouest en z = coord
    float coord = 0.0f;
    int lanes = 1;            // voies par sens
    float laneWidth = 3.5f;
    float parking = 0.0f;     // largeur de la file de stationnement de chaque cote (0 = aucune)
    float sidewalk = 4.0f;    // largeur du trottoir de chaque cote
    float lampSpacing = 0.0f; // ecart entre lampadaires (0 = aucun)
    float roadHalf() const { return lanes * laneWidth + parking; }
    float outerHalf() const { return roadHalf() + sidewalk; }
};

struct CityBlock { float x0, z0, x1, z1; };   // ilot (dalle a hauteur de trottoir)
struct CityLamp { Vec3 pos; float yaw; };      // lampadaire sur le trottoir, bras tourne vers la chaussee

struct CityMeshes {
    MeshData road;         // chaussee (asphalte), y = 0
    MeshData lot;          // interieur des ilots
    MeshData sidewalk;     // trottoirs
    MeshData curb;         // bordures (bande du dessus + face verticale)
    MeshData paintWhite;   // marquages blancs
    MeshData paintYellow;  // marquages jaunes
};

class RoadNetwork {
public:
    // Lit et construit le reseau. false si le fichier est absent ou ne contient aucune rue.
    bool load(const std::string& path);
    bool parse(const std::string& text);

    const CityMeshes& meshes() const { return meshes_; }
    const std::vector<CityBlock>& blocks() const { return blocks_; }
    const std::vector<CityLamp>& lamps() const { return lamps_; }
    const std::vector<RoadStreet>& streets() const { return streets_; }
    float curbHeight() const { return curbHeight_; }

    // Hauteur du sol (chaussee 0, ilots curbHeight) : pour poser pietons et objets.
    float groundHeight(float x, float z) const;

private:
    void build();
    void buildBlock(const CityBlock& b, const float side[4]);
    void buildStreet(const RoadStreet& s);

    float x0_ = -128.0f, z0_ = -128.0f, x1_ = 128.0f, z1_ = 128.0f;
    float curbHeight_ = 0.15f;
    float curbBand_ = 0.3f;
    std::vector<RoadStreet> streets_;
    std::vector<CityBlock> blocks_;
    std::vector<CityLamp> lamps_;
    CityMeshes meshes_;
};

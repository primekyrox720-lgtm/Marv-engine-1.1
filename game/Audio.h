#pragma once
// Son procedural (aucun fichier audio necessaire) : moteur, pneus, portieres, chocs, pas.
#include <atomic>
#include <memory>

class Audio {
public:
    Audio();
    ~Audio();
    bool init();
    void shutdown();

    // Parametres continus (appeles chaque frame)
    void setEngine(float rpm, float throttle, bool running);
    void setTireSkid(float amount);  // 0..1

    // Evenements
    void doorOpen();
    void doorClose();
    void impact(float strength);     // 0..1
    void footstep();
    void bodyHit(float strength);    // choc sur un corps (pieton)

    struct State;
private:
    std::unique_ptr<State> state_;
};

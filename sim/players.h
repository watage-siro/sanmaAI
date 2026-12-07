#pragma once

// Phase 3 simulator players: heuristic (bot v0 rules), EV (bot v1
// rules via engine/ev.h), and a randomized player for fuzzing.

#include <cstdint>
#include <random>

#include "ev.h"
#include "sim_types.h"

namespace sim {

class HeuristicPlayer : public Player {
public:
    const char* name() const override { return "heuristic"; }
    Action onDraw(const View& v) override;
    Action onDiscard(const View& v, int discarder, PhysTile tile,
                     bool riichiDeclaration) override;
    Action onKan(const View& v, int actor, KanWindow kind,
                 int tileType) override;
    Action onNuki(const View& v, int actor) override;
};

struct EvProfile {
    sanma::EvParams params;
    // SIM preset: root shanten >= 3 discards fall back to the
    // heuristic choice instead of running the DP.
    bool bypassHighShanten = false;
};

EvProfile evLiveProfile(); // shipped bot v1 defaults
EvProfile evSimProfile();  // tier caps 8/5 + high-shanten bypass

// EV horizon for a draw decision: how many of the acting player's
// own draws remain, derived from View::drawable (live-wall tiles
// left after this draw). Exposed for the regression test in
// tests/test_sim_engine.cpp (group S).
int evTurnsAhead(const View& v);

class EvPlayer : public Player {
public:
    explicit EvPlayer(EvProfile profile) : profile_(std::move(profile)) {}
    const char* name() const override {
        return profile_.bypassHighShanten ? "ev-sim" : "ev-live";
    }
    Action onDraw(const View& v) override;
    Action onDiscard(const View& v, int discarder, PhysTile tile,
                     bool riichiDeclaration) override;
    Action onKan(const View& v, int actor, KanWindow kind,
                 int tileType) override;
    Action onNuki(const View& v, int actor) override;

private:
    EvProfile profile_;
};

class RandomPlayer : public Player {
public:
    explicit RandomPlayer(uint64_t seed) : rng_(seed) {}
    const char* name() const override { return "random"; }
    Action onDraw(const View& v) override;
    Action onDiscard(const View& v, int discarder, PhysTile tile,
                     bool riichiDeclaration) override;
    Action onKan(const View& v, int actor, KanWindow kind,
                 int tileType) override;
    Action onNuki(const View& v, int actor) override;

private:
    std::mt19937_64 rng_;
    bool chance(double p);
    int pick(const std::vector<int>& xs);
};

} // namespace sim

#pragma once

#include <vector>

#include "score.h"
#include "shanten.h"

namespace sanma {

// One-player expected-value (EV) discard evaluation (Phase 2 core).
//
// Model (v1): the player is alone. Each turn they draw from the wall
// (probability proportional to remaining copies: 4 - hand - visible),
// win by tsumo if the draw completes the hand (scored menzen via
// scoreHand), otherwise discard so the resulting hand's shanten does
// not exceed the pre-draw hand's shanten, choosing the discard with
// the highest recursive EV. Memoized DP over (hand counts, turns).
// See README for the full list of simplifications.

struct EvParams {
    double ippatsuProb = 0.20;     // P(ippatsu | win) in riichi mode
    double uraDoraExpected = 0.9;  // expected ura-dora han in riichi mode
};

struct EvContext {
    int seatWind = 27;  // tile index: 27=E (dealer), 28=S, 29=W
    int roundWind = 27; // tile index
    std::vector<int> doraIndicators; // tile indices
    int nukidora = 0; // nukied Norths (each is 1 dora)
    int redFives = 0; // red fives in the initial hand (kept fixed, v1)
    // Riichi mode: the hand is (or becomes, after the evaluated
    // discard) riichi-locked: tsumogiri only, wins scored with
    // riichi + ippatsu/ura expectation (EvParams).
    bool riichi = false;
};

struct EvResult {
    double ev = 0.0;      // expected points won by tsumo within T draws
    double winProb = 0.0; // probability of winning within T draws
};

struct DiscardEv {
    int tile = -1;
    double ev = 0.0;
    double winProb = 0.0;
};

// Fast shanten for 13/14-tile hands (segment-memoized standard form
// + the engine's chiitoi/kokushi closed forms). Equivalent to
// shanten() there (validated in tests); other sizes fall back to
// shanten(). Used by the evaluator, whose inner loop is
// shanten-bound.
int shantenFast(const Counts& c);

// Value of a 3n+1 (waiting) hand over the next `turns` own draws.
// `visible` counts tiles known to be unavailable (pond, indicators).
EvResult evaluateHand(const Counts& hand, const Counts& visible,
                      const EvContext& ctx, const EvParams& params,
                      int turns);

// Value of every legal discard of a 3n+2 hand (the `turns` draws are
// still ahead after the discard). Sorted by ev desc, then winProb
// desc, then tile index asc (deterministic).
std::vector<DiscardEv> evaluateDiscardsEv(const Counts& hand,
                                          const Counts& visible,
                                          const EvContext& ctx,
                                          const EvParams& params,
                                          int turns);

} // namespace sanma

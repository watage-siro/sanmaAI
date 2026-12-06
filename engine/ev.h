#pragma once

#include <cstddef>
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
// See README for the full list of simplifications and the scaling
// approximations (Top-K discard pruning, root tier caps on T).

struct EvParams {
    double ippatsuProb = 0.20;     // P(ippatsu | win) in riichi mode
    double uraDoraExpected = 0.9;  // expected ura-dora han in riichi mode

    // Discard-side Top-K pruning (approximation): inside the DP, at
    // states whose shanten is >= topKFromShanten, only the topK
    // discards -- ranked by a keep-score (ukeire x100 plus dora /
    // yakuhai holding bonuses), ties by ukeire then lower tile
    // index -- among those achieving the minimum shanten are
    // expanded. topK <= 0 disables pruning.
    int topK = 3;
    int topKFromShanten = 2;

    // Root tier caps on the lookahead T (approximation), applied by
    // evaluateHand / evaluateDiscardsEv from the root hand's shanten:
    //   shanten 0 or less: T unchanged (closed form)
    //   shanten 1:         T <= tierCapShanten1
    //   shanten 2:         T <= tierCapShanten2
    //   shanten >= 3:      T <= shanten + tierHighSlack (shallow DP)
    // The 1-/2-shanten caps double as the fair comparison horizons
    // for root shanten-back candidates (see evaluateDiscardsEv):
    // 0-vs-1 compares at T <= 9, 1-vs-2 at T <= 6.
    int tierCapShanten1 = 9;
    int tierCapShanten2 = 6;
    int tierHighSlack = 2;

    // Bounded flat DP memo: 2^cachePow2 entries, ~32 B each
    // (128-bit key + two doubles). Evictions only cost recomputation;
    // results stay exact for a fixed (visible, ctx, params).
    int cachePow2 = 21;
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

// Optional diagnostics from one evaluate* call (filled only when a
// non-null EvStats* is passed). Counters are maintained inline by
// the cache, so requesting stats costs nothing measurable.
struct EvStats {
    std::size_t cacheCapacity = 0;    // flat memo entries allocated
    std::size_t cacheEntriesUsed = 0; // entries occupied at the end
    std::size_t cacheInserts = 0;     // insert calls (incl. overwrites)
    std::size_t cacheEvictions = 0;   // inserts that displaced an entry
};

// Fast shanten for 13/14-tile hands (table-driven standard form +
// the engine's chiitoi/kokushi closed forms). Equivalent to
// shanten() there (validated in tests); other sizes fall back to
// shanten(). Used by the evaluator, whose inner loop is
// shanten-bound.
int shantenFast(const Counts& c);

// Value of a 3n+1 (waiting) hand over the next `turns` own draws
// (subject to the EvParams tier cap for the hand's shanten).
// `visible` counts tiles known to be unavailable (pond, indicators).
EvResult evaluateHand(const Counts& hand, const Counts& visible,
                      const EvContext& ctx, const EvParams& params,
                      int turns, EvStats* stats = nullptr);

// Value of every legal discard of a 3n+2 hand (the `turns` draws are
// still ahead after the discard; each resulting hand is subject to
// the EvParams tier cap for its own shanten). Root-only shanten-back:
// when a discard landing one shanten above the minimum plausibly
// buys wait width or hand value (see the implementation), the
// minimum-shanten group and the back group are compared at one fair
// horizon (min(turns, 9) from tenpai, min(turns, 6) from 1-shanten)
// instead of their unequal tier caps. Sorted by ev desc, then
// winProb desc, then tile index asc (deterministic).
std::vector<DiscardEv> evaluateDiscardsEv(const Counts& hand,
                                          const Counts& visible,
                                          const EvContext& ctx,
                                          const EvParams& params,
                                          int turns,
                                          EvStats* stats = nullptr);

} // namespace sanma

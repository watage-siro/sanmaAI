#pragma once

#include <string>
#include <vector>

#include "shanten.h"

namespace sanma {

enum class MeldKind { Pon, Chi, Ankan, Daiminkan, Kakan };

// A meld outside the closed part. `tiles` holds tile indices (see
// shanten.h): 3 tiles for pon/chi, 4 for kan types. Red fives are
// indistinguishable here; report them via ScoreContext::redFives.
struct Meld {
    MeldKind kind;
    std::vector<int> tiles;
};

struct ScoreContext {
    int seatWind = 27;  // tile index: 27=E, 28=S, 29=W
    int roundWind = 27; // tile index
    bool tsumo = false;
    int riichi = 0; // 0/1 (double riichi is a later step)
    bool ippatsu = false;
    std::vector<int> doraIndicators; // tile indices
    std::vector<int> uraIndicators;  // counted only when riichi > 0
    int nukidora = 0; // nukied Norths; each is 1 dora
    int redFives = 0; // red fives in the whole hand (closed + melds)
};

struct YakuHan {
    std::string name;
    int han;
};

struct ScoreResult {
    bool win = false; // false when no decomposition yields a yaku
    int han = 0;      // total, including dora/akadora/nukidora
    int fu = 0;
    std::vector<YakuHan> yaku; // real yaku only (dora are separate)
    int dora = 0;              // from indicators (+ ura when riichi)
    int akadora = 0;           // red fives
    int nukidora = 0;
    int totalPoints = 0; // points the winner receives
    // Payments from the winner's perspective. Majsoul sanma tsumo is an
    // "all" payment: both opponents pay the same share (see score.cpp),
    // so the two tsumo fields are equal under the current ruleset.
    int ronPoints = 0;          // ron: amount paid by the discarder
    int tsumoFromDealer = 0;    // tsumo: amount the dealer pays
    int tsumoFromNonDealer = 0; // tsumo: amount a non-dealer pays
};

// Score a completed hand under Majsoul ranked sanma rules.
// `closed` is the closed part WITHOUT the winning tile (3n+1 tiles);
// `winTile` is the winning tile index. Meld tiles are separate.
// Nukied Norths are not part of the hand; pass them via ctx.nukidora.
ScoreResult scoreHand(const Counts& closed, const std::vector<Meld>& melds,
                      int winTile, const ScoreContext& ctx);

} // namespace sanma

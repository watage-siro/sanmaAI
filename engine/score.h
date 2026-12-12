#pragma once

#include <string>
#include <vector>

#include "shanten.h"

namespace sanma {
int scoreDoraTile(int ind);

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
    int riichi = 0; // 0 = none, 1 = riichi, 2 = double riichi
    bool ippatsu = false;
    bool tenhou = false;  // dealer first-draw tsumo (yakuman)
    bool chiihou = false; // non-dealer first-draw tsumo (yakuman)
    std::vector<int> doraIndicators; // tile indices
    std::vector<int> uraIndicators;  // counted only when riichi > 0
    int nukidora = 0; // nukied Norths; each is 1 dora
    int redFives = 0; // red fives in the whole hand (closed + melds)
};

struct YakuHan {
    std::string name;
    int han;
};

// All money for a (han, fu) win, from the winner's perspective.
// `total` is what the winner receives.
struct Payments {
    int total = 0;
    int ron = 0;             // ron: amount the discarder pays
    int tsumoFromDealer = 0; // tsumo: amount the dealer opponent pays
    int tsumoFromNonDealer = 0; // tsumo: amount a non-dealer opponent pays
};

// Single source of truth for payments (Majsoul ranked sanma).
// Base points B = fu * 2^(2+han), with tier overrides: han>=13 or
// yakumanCount>=1 -> B = 8000 * max(yakumanCount,1) (kazoe counts as
// one yakuman); 11-12 han -> 6000; 8-10 -> 4000; 6-7 -> 3000;
// 5 han or B>=2000 -> 2000.
// Ron: non-dealer ceil100(4B), dealer ceil100(6B).
// Tsumo (sanma tsumo-son: only two payers): non-dealer winner gets
// ceil100(B) from the non-dealer and ceil100(2B) from the dealer;
// dealer winner gets ceil100(2B) from each.
Payments paymentsFor(int han, int fu, bool dealer, bool tsumo,
                     int yakumanCount);

struct ScoreResult {
    bool win = false; // false when no decomposition yields a yaku
    int han = 0;      // total incl. dora; yakuman hands: 13 * yakuman
    int fu = 0;       // meaningless (0) for yakuman hands
    int yakuman = 0;  // yakuman count (pattern or kazoe), 0 if none
    std::vector<YakuHan> yaku; // real yaku only (dora are separate)
    int dora = 0;              // from indicators (+ ura when riichi)
    int akadora = 0;           // red fives
    int nukidora = 0;
    int totalPoints = 0; // points the winner receives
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

// Fu of a completed hand's best interpretation (highest fu among all
// decompositions / winning-group choices, chiitoi = 25), computed
// with the same decomposition enumeration and fu rules as scoreHand
// but WITHOUT requiring a yaku. Returns 0 when the hand is not
// complete. Callers that add a situational yaku on top of a hand
// scoreHand rejects (rinshan / haitei / houtei / chankan as the sole
// yaku) use this for the fu instead of a flat approximation.
int fuForCompleteHand(const Counts& closed, const std::vector<Meld>& melds,
                      int winTile, const ScoreContext& ctx);

} // namespace sanma

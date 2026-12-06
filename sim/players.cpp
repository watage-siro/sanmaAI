#include "players.h"

#include <algorithm>

#include "score.h"
#include "shanten.h"

namespace sim {
namespace {

using namespace sanma;

// Score context for player-side win *detection* (the engine re-scores
// authoritatively for payments). Ura indicators are not exposed to
// players; they never affect whether a hand has a yaku.
ScoreContext playerScoreCtx(const View& v, bool tsumo, int winReds) {
    ScoreContext c;
    c.seatWind = v.seatWind();
    c.roundWind = v.roundWind;
    c.tsumo = tsumo;
    c.riichi = v.riichi[v.self] ? (v.dblRiichi[v.self] ? 2 : 1) : 0;
    c.doraIndicators = v.doraIndicators;
    c.nukidora = v.nuki[v.self];
    c.redFives = redsOf(v.hand) + redsOfMelds(v.melds[v.self]) + winReds;
    return c;
}

// Tsumo win on the drawn tile, scoreHand-confirmed (mirrors the
// mjai bot's checkTsumoHora, including tenhou/chiihou on a clean
// first draw).
bool tsumoWin(const View& v) {
    if (!v.hasDrawn) return false;
    const Counts c = countsOf(v.hand);
    if (static_cast<int>(v.hand.size()) % 3 != 2 || shantenFast(c) != -1)
        return false;
    Counts closed = c;
    closed[v.drawn.type]--;
    ScoreContext ctx = playerScoreCtx(v, true, 0);
    if (v.liveDraws == 1 && v.callsMade == 0) {
        ctx.tenhou = (v.self == v.dealer);
        ctx.chiihou = (v.self != v.dealer);
    }
    ScoreResult r = scoreHand(closed, toScoreMelds(v.melds[v.self]),
                              v.drawn.type, ctx);
    return r.win;
}

// Ron win on `tile` (not yet in hand), scoreHand-confirmed.
bool ronWin(const View& v, PhysTile tile) {
    if (static_cast<int>(v.hand.size()) % 3 != 1) return false;
    ScoreContext ctx = playerScoreCtx(v, false, tile.red ? 1 : 0);
    ScoreResult r = scoreHand(countsOf(v.hand),
                              toScoreMelds(v.melds[v.self]), tile.type, ctx);
    return r.win && !r.yaku.empty();
}

Action discardAction(int type, bool red) {
    Action a;
    a.type = ActType::Discard;
    a.tileType = type;
    a.discardRed = red;
    return a;
}

Action tsumogiriAction(const View& v) {
    return discardAction(v.drawn.type, v.drawn.red);
}

// ------------------------------------------------------------------
// HeuristicPlayer (bot v0 rules; riichi rule per the Phase 3 spec)
// ------------------------------------------------------------------

// Fast mirrors of shanten.cpp's evaluateDiscards / bestDiscard on
// top of shantenFast (results verified identical on 420k random
// hands; the public versions run the slow DFS shanten and are far
// too slow for per-draw simulator use).
int fastUkeireTotal(const Counts& c) {
    const int base = shantenFast(c);
    int total = 0;
    Counts w = c;
    for (int t = 0; t < kTileTypes; ++t) {
        if (w[t] >= 4) continue;
        w[t]++;
        if (shantenFast(w) < base) total += 4 - c[t];
        w[t]--;
    }
    return total;
}

std::vector<DiscardEval> fastEvaluateDiscards(const Counts& c) {
    std::vector<DiscardEval> out;
    Counts w = c;
    for (int i = 0; i < kTileTypes; ++i) {
        if (w[i] == 0) continue;
        w[i]--;
        out.push_back({i, shantenFast(w), fastUkeireTotal(w)});
        w[i]++;
    }
    return out;
}

int fastBestDiscard(const Counts& c) {
    int best = -1, bestShanten = 99, bestUkeire = -1;
    for (const auto& e : fastEvaluateDiscards(c)) {
        if (e.shanten < bestShanten ||
            (e.shanten == bestShanten && e.ukeire > bestUkeire)) {
            bestShanten = e.shanten;
            bestUkeire = e.ukeire;
            best = e.tile;
        }
    }
    return best;
}

Action heuristicDiscard(const View& v) {
    return discardAction(fastBestDiscard(countsOf(v.hand)), false);
}

} // namespace

Action HeuristicPlayer::onDraw(const View& v) {
    if (!v.hasDrawn) return heuristicDiscard(v); // after a pon (never: we pass)
    if (tsumoWin(v)) {
        Action a;
        a.type = ActType::Tsumo;
        return a;
    }
    if (v.riichi[v.self]) return tsumogiriAction(v);
    const Counts c = countsOf(v.hand);
    // Nuki needs a replacement draw: illegal when the wall is empty.
    if (c[kNorth] > 0 && v.drawable > 0) {
        Action a;
        a.type = ActType::Nuki;
        return a;
    }
    // Riichi: tenpai discard where the hand has value (yakuhai pair/
    // triplet or a dora) or a good wait (>= 2 wait types or >= 4
    // winning copies left). Deterministic: best ukeire, then type.
    if (v.scores[v.self] >= 1000 && v.drawable >= 3 && v.menzen()) {
        const Counts visible = visibleCounts(v);
        int bestType = -1, bestUkeire = -1;
        for (const auto& e : fastEvaluateDiscards(c)) {
            if (e.shanten != 0) continue;
            Counts after = c;
            after[e.tile]--;
            const auto waits = shapeWaits(after, false);
            int copiesLeft = 0;
            for (int t : waits) copiesLeft += 4 - after[t] - visible[t];
            int valueTiles = 0; // dora + reds in the hand after discard
            for (int ind : v.doraIndicators) valueTiles += after[doraFromIndicator(ind)];
            {
                // Reds kept after discarding e.tile (the engine throws
                // a non-red copy when one exists).
                int nonRed = 0, red = 0;
                for (const auto& t : v.hand)
                    if (t.type == e.tile) (t.red ? red : nonRed)++;
                valueTiles += redsOf(v.hand) - ((nonRed == 0 && red > 0) ? 1 : 0);
            }
            valueTiles += v.nuki[v.self];
            bool yakuhai = false;
            for (int t = 31; t <= 33; ++t)
                if (after[t] >= 2) yakuhai = true;
            if (after[v.seatWind()] >= 2 || after[v.roundWind] >= 2)
                yakuhai = true;
            const bool goodWait = waits.size() >= 2 || copiesLeft >= 4;
            if ((yakuhai || valueTiles >= 1 || goodWait) &&
                e.ukeire > bestUkeire) {
                bestUkeire = e.ukeire;
                bestType = e.tile;
            }
        }
        if (bestType >= 0) {
            Action a;
            a.type = ActType::Riichi;
            a.tileType = bestType;
            return a;
        }
    }
    return heuristicDiscard(v);
}

Action HeuristicPlayer::onDiscard(const View& v, int, PhysTile tile, bool) {
    Action a;
    if (ronWin(v, tile) && !isFuriten(v)) a.type = ActType::Ron;
    return a;
}

Action HeuristicPlayer::onKan(const View&, int, KanWindow, int) {
    return Action{};
}

Action HeuristicPlayer::onNuki(const View&, int) { return Action{}; }

// ------------------------------------------------------------------
// EvPlayer (bot v1 rules via engine/ev.h)
// ------------------------------------------------------------------

EvProfile evLiveProfile() {
    EvProfile p;
    p.params = EvParams{};
    p.bypassHighShanten = false;
    return p;
}

EvProfile evSimProfile() {
    EvProfile p;
    p.params = EvParams{};
    p.params.tierCapShanten1 = 8;
    p.params.tierCapShanten2 = 5;
    p.bypassHighShanten = true;
    return p;
}

namespace {

EvContext makeEvCtx(const View& v) {
    EvContext c;
    c.seatWind = v.seatWind();
    c.roundWind = v.roundWind;
    c.doraIndicators = v.doraIndicators;
    c.nukidora = v.nuki[v.self];
    c.redFives = redsOf(v.hand) + redsOfMelds(v.melds[v.self]);
    c.furiten = v.selfTempFuriten || v.selfRiichiFuriten;
    c.ownDiscards = v.discardCounts[v.self];
    c.opponentPressure = false;
    for (int p = 0; p < 3; ++p)
        if (p != v.self && (v.riichi[p] || v.melds[p].size() >= 2))
            c.opponentPressure = true;
    c.junme = v.ownDraws;
    return c;
}

int turnsAhead(const View& v) {
    const int t = (v.drawable + 2) / 3;
    return std::max(1, std::min(12, t));
}

std::vector<int> handTypes(const View& v) {
    const Counts c = countsOf(v.hand);
    std::vector<int> types;
    for (int t = 0; t < kTileTypes; ++t)
        if (c[t] > 0) types.push_back(t);
    return types;
}

} // namespace

Action EvPlayer::onDraw(const View& v) {
    if (!v.hasDrawn) return heuristicDiscard(v); // unreachable: we never pon
    if (tsumoWin(v)) {
        Action a;
        a.type = ActType::Tsumo;
        return a;
    }
    if (v.riichi[v.self]) return tsumogiriAction(v);
    const Counts c = countsOf(v.hand);
    // Nuki needs a replacement draw: illegal when the wall is empty.
    if (c[kNorth] > 0 && v.drawable > 0) {
        Action a;
        a.type = ActType::Nuki;
        return a;
    }
    if (profile_.bypassHighShanten && shantenFast(c) >= 3)
        return heuristicDiscard(v);
    const int turns = turnsAhead(v);
    const EvParams& params = profile_.params;
    const EvContext ectx = makeEvCtx(v);
    const Counts visible = visibleCounts(v);
    std::vector<DiscardEv> evals;
    try {
        evals = evaluateDiscardsEv(c, visible, ectx, params, turns);
    } catch (const std::exception&) {
        evals.clear();
    }
    if (evals.empty()) return heuristicDiscard(v);

    // Riichi decision, mirroring the mjai bot (incl. the audit 8-2
    // guard: the riichi candidate must also beat the best overall
    // discard outcome).
    if (v.scores[v.self] >= 1000 && v.drawable >= 3) {
        int bestReachTile = -1;
        double bestReachEv = 0.0;
        for (const auto& e : evals) {
            Counts after = c;
            after[e.tile]--;
            if (shantenFast(after) != 0) continue;
            Counts visAfter = visible;
            visAfter[e.tile]++;
            EvContext hctx = ectx;
            const auto waits = shapeWaits(after, false);
            bool fur = hctx.furiten;
            for (int t : waits) {
                if (ectx.ownDiscards[t] > 0) fur = true;
                if (t == e.tile) fur = true;
            }
            hctx.furiten = fur;
            try {
                EvResult dama = evaluateHand(after, visAfter, hctx, params,
                                             turns);
                EvContext rctx = hctx;
                rctx.riichi = true;
                EvResult ri = evaluateHand(after, visAfter, rctx, params,
                                           turns);
                if (ri.ev > dama.ev &&
                    (bestReachTile < 0 || ri.ev > bestReachEv)) {
                    bestReachTile = e.tile;
                    bestReachEv = ri.ev;
                }
            } catch (const std::exception&) {
                continue;
            }
        }
        if (bestReachTile >= 0 &&
            (evals.front().tile == bestReachTile ||
             bestReachEv > evals.front().ev)) {
            Action a;
            a.type = ActType::Riichi;
            a.tileType = bestReachTile;
            return a;
        }
    }
    return discardAction(evals.front().tile, false);
}

Action EvPlayer::onDiscard(const View& v, int, PhysTile tile, bool) {
    Action a;
    if (static_cast<int>(v.hand.size()) % 3 == 1) {
        const Counts full = fullCounts(v.hand, v.melds[v.self]);
        const auto waits = shapeWaits(full, v.hasMelds());
        if (std::find(waits.begin(), waits.end(), tile.type) != waits.end() &&
            ronWin(v, tile) && !isFuriten(v))
            a.type = ActType::Ron;
    }
    return a;
}

Action EvPlayer::onKan(const View&, int, KanWindow, int) { return Action{}; }

Action EvPlayer::onNuki(const View&, int) { return Action{}; }

// ------------------------------------------------------------------
// RandomPlayer (fuzz driver)
// ------------------------------------------------------------------

bool RandomPlayer::chance(double p) {
    std::uniform_real_distribution<double> d(0.0, 1.0);
    return d(rng_) < p;
}

int RandomPlayer::pick(const std::vector<int>& xs) {
    std::uniform_int_distribution<size_t> d(0, xs.size() - 1);
    return xs[d(rng_)];
}

Action RandomPlayer::onDraw(const View& v) {
    if (!v.hasDrawn) {
        Action a;
        a.type = ActType::Discard;
        a.tileType = pick(handTypes(v));
        return a;
    }
    if (tsumoWin(v) && chance(0.9)) {
        Action a;
        a.type = ActType::Tsumo;
        return a;
    }
    const Counts c = countsOf(v.hand);
    if (v.liveDraws == 1 && v.callsMade == 0) {
        int kinds = 0;
        for (int t = 0; t < kTileTypes; ++t)
            if (c[t] > 0 && (t >= 27 || t % 9 == 0 || t % 9 == 8)) ++kinds;
        if (kinds >= 9 && chance(0.1)) {
            Action a;
            a.type = ActType::Kyushu;
            return a;
        }
    }
    if (v.riichi[v.self]) return tsumogiriAction(v);
    if (v.drawable > 0) {
        std::vector<int> ankans, kakans;
        for (int t = 0; t < kTileTypes; ++t)
            if (c[t] == 4) ankans.push_back(t);
        for (const auto& m : v.melds[v.self])
            if (m.kind == MeldKind::Pon && c[m.tiles[0].type] > 0)
                kakans.push_back(m.tiles[0].type);
        if (!ankans.empty() && chance(0.3)) {
            Action a;
            a.type = ActType::Ankan;
            a.tileType = pick(ankans);
            return a;
        }
        if (!kakans.empty() && chance(0.3)) {
            Action a;
            a.type = ActType::Kakan;
            a.tileType = pick(kakans);
            return a;
        }
        if (c[kNorth] > 0 && chance(0.5)) {
            Action a;
            a.type = ActType::Nuki;
            return a;
        }
    }
    if (v.scores[v.self] >= 1000 && v.drawable >= 3 && v.menzen() &&
        chance(0.3)) {
        std::vector<int> tenpaiDiscards;
        for (const auto& e : fastEvaluateDiscards(c))
            if (e.shanten == 0) tenpaiDiscards.push_back(e.tile);
        if (!tenpaiDiscards.empty()) {
            Action a;
            a.type = ActType::Riichi;
            a.tileType = pick(tenpaiDiscards);
            return a;
        }
    }
    Action a;
    a.type = ActType::Discard;
    a.tileType = pick(handTypes(v));
    // If both copies of a 5 are held, randomly throw the red one.
    if ((a.tileType == 13 || a.tileType == 22)) {
        int red = 0, plain = 0;
        for (const auto& t : v.hand)
            if (t.type == a.tileType) (t.red ? red : plain)++;
        if (red > 0 && plain > 0) a.discardRed = chance(0.5);
        else a.discardRed = (plain == 0);
    }
    return a;
}

Action RandomPlayer::onDiscard(const View& v, int, PhysTile tile, bool) {
    Action a;
    if (ronWin(v, tile) && !isFuriten(v) && chance(0.6)) {
        a.type = ActType::Ron;
        return a;
    }
    if (!v.riichi[v.self]) {
        const Counts c = countsOf(v.hand);
        if (c[tile.type] >= 3 && v.drawable > 0 && chance(0.2)) {
            a.type = ActType::Daiminkan;
            return a;
        }
        if (c[tile.type] >= 2 && chance(0.2)) {
            a.type = ActType::Pon;
            return a;
        }
    }
    return a;
}

Action RandomPlayer::onKan(const View& v, int, KanWindow kind, int tileType) {
    Action a;
    // The kan tile is not in hand; test the win with a synthetic tile.
    PhysTile t{tileType, false};
    if (isFuriten(v)) return a;
    if (kind == KanWindow::Kakan) {
        if (ronWin(v, t) && chance(0.6)) a.type = ActType::Ron;
    } else {
        // Ankan: kokushi only.
        if (static_cast<int>(v.hand.size()) % 3 == 1 && v.melds[v.self].empty()) {
            ScoreContext ctx = playerScoreCtx(v, false, 0);
            ScoreResult r = scoreHand(countsOf(v.hand), {}, tileType, ctx);
            bool kokushi = false;
            if (r.win && r.yakuman > 0)
                for (const auto& y : r.yaku)
                    if (y.name.rfind("kokushi", 0) == 0) kokushi = true;
            if (kokushi && chance(0.6)) a.type = ActType::Ron;
        }
    }
    return a;
}

Action RandomPlayer::onNuki(const View& v, int) {
    Action a;
    PhysTile north{kNorth, false};
    if (ronWin(v, north) && !isFuriten(v) && chance(0.6))
        a.type = ActType::Ron;
    return a;
}

} // namespace sim

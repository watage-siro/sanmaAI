// sanma-ai bot: speaks the mjai protocol on stdin/stdout.
//
// Input : one JSON array of mjai events per line.
// Output: one JSON action object per input line. When no real action is
//         required the bot answers {"type":"none"}.
//
// v1 strategy (menzen only, Majsoul sanma), default:
//   * tsumo agari when scoreHand confirms the win
//   * nukidora (kita) when holding North on our draw (not riichi),
//     unless the North is structural for the hand's live route
//     (nukiGuardOk: never strand kokushi's 13th type, never raise
//     the hand's gated shanten by removing it)
//   * discards chosen by the one-player EV evaluator (engine/ev.cpp);
//     falls back to the v0 shanten/ukeire heuristic if EV fails
//   * riichi when the EV of the tenpai hand in riichi mode beats its
//     dama EV (and our score is >= 1000); after riichi, tsumogiri only
//   * ron on opponents' discards whenever the hand has a yaku and is
//     not furiten (own-discard / riichi-pass / temporary furiten are
//     all tracked); no pon/chi/kan responses
//
// With --heuristic the bot runs the exact v0 logic instead (shanten +
// ukeire discards, riichi on tenpai with >= 2 winning copies left,
// ron only while riichi'd, no furiten check), for A/B comparisons.
//
// Wall tracking: sanma starts with 55 drawable tiles (108 total - 39
// dealt - 14 dead wall). Every tsumo event decrements the estimate,
// except a tsumo right after a kan/nukidora event, which is a rinshan
// draw from the dead wall and does not decrement (approximation: the
// flag is consumed by the next tsumo event, whoever it belongs to).

#include "ev.h"
#include "score.h"
#include "shanten.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

using nlohmann::json;
using namespace sanma;

namespace {

// Nukidora policy guard (developer review, close-out pack section
// 6): the old policy nukied any held North, which destroyed live
// routes -- most fatally kokushi, whose 13th tile type the North
// is. Nuki is allowed only when the North is not structural:
//   * Kokushi clause: while kokushi is a live route (its shanten
//     <= 1, or it is the hand's argmin route), never nuki down to
//     zero Norths -- that strands the 13th tile type.
//   * Structural clause: removing one North must not raise the
//     hand's gated (decision) shanten; a floating North passes.
// `hand` is the 3n+2 counts including the drawn tile. Identical
// to the simulator players' guard (sim/players.cpp, nukiGuardOk).
bool nukiGuardOk(const Counts& hand) {
    if (hand[kNorth] <= 0) return false;
    Counts after = hand;
    after[kNorth]--;
    const int kokushi = shantenKokushi(hand);
    if ((kokushi <= 1 || kokushi == shanten(hand)) &&
        after[kNorth] == 0)
        return false;
    return shantenGated(after) <= shantenGated(hand);
}

struct Bot {
    bool useEv = true;

    int id = -1;                       // our seat, from start_game
    std::vector<std::string> hand;     // our tiles, mjai strings (red kept)
    std::string drawn;                 // tile from the latest own tsumo
    bool riichi = false;               // riichi accepted
    bool riichiDeclared = false;       // we declared reach, awaiting acceptance
    bool pendingReach = false;         // must discard as the reach follow-up
    std::string reachDiscard;          // planned discard for the reach
    bool reachDiscardTsumogiri = false;
    int kita = 0;                      // nukidora count

    // Kyoku state (reset on start_kyoku).
    int oya = -1;
    int bakaze = 27, jikaze = 27;      // tile indices of round/seat wind
    std::vector<int> scores;           // scores at kyoku start
    std::vector<int> doraIndicators;   // tile indices, grows on kan dora
    Counts visible{};                  // face-up tiles (ponds, melds, nuki, indicators)
    Counts ownDiscards{};              // our discarded tile types
    int wallLeft = 55;                 // estimated drawable tiles left
    bool pendingRinshan = false;       // next tsumo is a dead-wall draw
    bool tempFuriten = false;          // passed a winning tile, until next draw
    bool riichiFuriten = false;        // passed a winning tile while riichi
    bool oppRiichi[3] = {};            // opponents' riichi (pressure)
    int oppMelds[3] = {};              // opponents' open meld counts
    int ownDahaiCount = 0;
    int ownDrawCount = 0;
    bool firstTurnClean = true;        // no calls yet this kyoku
    bool daburi = false;               // our riichi was a double riichi

    Counts counts() const { return countsFromTiles(hand); }

    int myScore() const {
        return (id >= 0 && id < (int)scores.size()) ? scores[id] : 0;
    }

    int redFivesInHand() const {
        int n = 0;
        for (const auto& t : hand) if (isRedFive(t)) n++;
        return n;
    }

    // Estimated own draws still ahead after the current one.
    int turnsAhead() const {
        int t = (wallLeft + 2) / 3;
        return std::max(1, std::min(12, t));
    }

    EvContext makeEvCtx() const {
        EvContext c;
        c.seatWind = jikaze;
        c.roundWind = bakaze;
        c.doraIndicators = doraIndicators;
        c.nukidora = kita;
        c.redFives = redFivesInHand();
        // Global part of furiten (the per-wait own-discard part is
        // refined per candidate hand in the riichi comparison).
        c.furiten = tempFuriten || riichiFuriten;
        // Per-tile furiten for the EV ron part: a wait we have
        // discarded gets no ron value inside evaluateDiscardsEv
        // either (audit 2026-12-06, finding 8-1).
        c.ownDiscards = ownDiscards;
        c.opponentPressure = false;
        for (int p = 0; p < 3; ++p)
            if (p != id && (oppRiichi[p] || oppMelds[p] >= 2))
                c.opponentPressure = true;
        // Own draws already taken (incl. the tile just drawn):
        // anchors the turn-dependent survival discount.
        c.junme = ownDrawCount;
        return c;
    }

    ScoreContext makeScoreCtx(bool tsumo) const {
        ScoreContext c;
        c.seatWind = jikaze;
        c.roundWind = bakaze;
        c.tsumo = tsumo;
        c.riichi = (riichi || riichiDeclared) ? (daburi ? 2 : 1) : 0;
        c.doraIndicators = doraIndicators;
        c.nukidora = kita;
        c.redFives = redFivesInHand();
        return c;
    }

    void removeFromHand(const std::string& tile) {
        // Prefer removing the exact string; fall back to same type
        // (e.g. event says "5p" but we hold "5pr").
        auto it = std::find(hand.begin(), hand.end(), tile);
        if (it == hand.end()) {
            int idx = tileIndex(tile);
            it = std::find_if(hand.begin(), hand.end(), [&](const std::string& t) {
                return tileIndex(t) == idx;
            });
        }
        if (it != hand.end()) hand.erase(it);
    }

    // Pick the concrete tile string to discard for a chosen tile type.
    // Keeps a red five when a normal copy of the same type exists.
    std::string pickTileString(int type) const {
        std::string red;
        for (const auto& t : hand) {
            if (tileIndex(t) != type) continue;
            if (!isRedFive(t)) return t;
            red = t;
        }
        return red;
    }

    // Dora tile for an indicator tile; mirrors sim/sim_types.h
    // doraFromIndicator (incl. the sanma manzu 1m <-> 9m cycle).
    static int doraTypeOf(int ind) {
        if (ind < 27) {
            const int suit = ind / 9, num = ind % 9;
            if (suit == 0 && num == 0) return 8; // 1m -> 9m
            return suit * 9 + (num + 1) % 9;
        }
        if (ind < 31) return 27 + (ind - 27 + 1) % 4; // E->S->W->N->E
        return 31 + (ind - 31 + 1) % 3;              // P->F->C->P
    }

    // Heuristic (v0) discard with the value-aware tie-break and full
    // context: seat / round wind, dora types from the indicators, and
    // protection for a 5-type whose only copy in hand is the red five
    // (pickTileString would have to throw the red one).
    int heuristicDiscardPick(const Counts& c) const {
        std::vector<int> doraTypes;
        for (int ind : doraIndicators) doraTypes.push_back(doraTypeOf(ind));
        std::vector<int> protectedTypes;
        for (int t : {4, 13, 22}) { // 5m / 5p / 5s
            const std::string base = tileName(t);
            bool hasRed = false, hasPlain = false;
            for (const auto& s : hand) {
                if (s == base) hasPlain = true;
                else if (s == base + "r") hasRed = true;
            }
            if (hasRed && !hasPlain) protectedTypes.push_back(t);
        }
        return bestDiscardRanked(c, jikaze, bakaze, doraTypes, protectedTypes);
    }

    // Tile types that complete this (3n+1) hand by shape, regardless
    // of yaku. Furiten is defined over these.
    std::vector<int> winningTiles(const Counts& c) const {
        std::vector<int> waits;
        for (int t = 0; t < kTileTypes; t++) {
            if (c[t] >= 4) continue;
            Counts c2 = c;
            c2[t]++;
            if (shanten(c2) == -1) waits.push_back(t);
        }
        return waits;
    }

    bool isFuriten(const std::vector<int>& waits) const {
        if (tempFuriten || riichiFuriten) return true;
        for (int t : waits) if (ownDiscards[t] > 0) return true;
        return false;
    }

    // ---- own draw ----

    // Returns true (and fills `out`) when the drawn tile wins by tsumo.
    bool checkTsumoHora(json& out) {
        Counts c = counts();
        if ((int)hand.size() % 3 != 2 || shanten(c) != -1) return false;
        int di = tileIndex(drawn);
        if (di < 0) return false;
        Counts closed = c;
        closed[di]--;
        ScoreContext ctx = makeScoreCtx(true);
        if (ownDrawCount == 1 && firstTurnClean) {
            ctx.tenhou = (id == oya);
            ctx.chiihou = (id != oya);
        }
        ScoreResult r = scoreHand(closed, {}, di, ctx);
        if (!r.win) return false;
        out = {{"type", "hora"}, {"actor", id}, {"target", id}, {"pai", drawn}};
        return true;
    }

    json dahaiJson(int type) {
        std::string pai = pickTileString(type);
        return {{"type", "dahai"},
                {"actor", id},
                {"pai", pai},
                {"tsumogiri", pai == drawn}};
    }

    json actOnTsumoEv() {
        json hora;
        if (checkTsumoHora(hora)) return hora;
        Counts c = counts();
        if (riichiDeclared || riichi) {
            // Riichi'd hand cannot change: tsumogiri (agari handled above).
            return {{"type", "dahai"}, {"actor", id}, {"pai", drawn}, {"tsumogiri", true}};
        }
        if (c[kNorth] > 0 && nukiGuardOk(c)) {
            return {{"type", "nukidora"}, {"actor", id}, {"pai", "N"}};
        }
        const int turns = turnsAhead();
        const EvParams params;
        EvContext ectx = makeEvCtx();
        std::vector<DiscardEv> evals;
        try {
            evals = evaluateDiscardsEv(c, visible, ectx, params, turns);
        } catch (const std::exception&) {
            evals.clear();
        }
        if (evals.empty()) return dahaiJson(heuristicDiscardPick(c));

        // Riichi decision: for discards that leave a tenpai hand,
        // compare the hand's EV locked in riichi vs staying dama.
        if (myScore() >= 1000) {
            int bestReachTile = -1;
            double bestReachEv = 0.0;
            for (const auto& e : evals) {
                Counts after = c;
                after[e.tile]--;
                if (shantenGated(after) != 0) continue;
                Counts visAfter = visible;
                visAfter[e.tile]++;
                // Furiten is defined over this candidate hand's
                // waits (plus the discarded tile itself, which we
                // could not ron after discarding it either).
                EvContext hctx = ectx;
                std::vector<int> waits = winningTiles(after);
                hctx.furiten =
                    isFuriten(waits) ||
                    std::find(waits.begin(), waits.end(), e.tile) !=
                        waits.end();
                try {
                    EvResult dama = evaluateHand(after, visAfter, hctx, params, turns);
                    EvContext rctx = hctx;
                    rctx.riichi = true;
                    EvResult ri = evaluateHand(after, visAfter, rctx, params, turns);
                    if (ri.ev > dama.ev && (bestReachTile < 0 || ri.ev > bestReachEv)) {
                        bestReachTile = e.tile;
                        bestReachEv = ri.ev;
                    }
                } catch (const std::exception&) {
                    continue;
                }
            }
            // Declare only if the riichi candidate also beats the
            // best overall discard outcome: evals.front() may be a
            // shanten-back whose dama EV exceeds the riichi EV, and
            // the riichi comparison must not silently override the
            // discard evaluation's pick (audit 2026-12-06, finding
            // 8-2). When the front pick IS the riichi candidate,
            // ri.ev > dama.ev above is the whole criterion.
            if (bestReachTile >= 0 &&
                (evals.front().tile == bestReachTile ||
                 bestReachEv > evals.front().ev)) {
                reachDiscard = pickTileString(bestReachTile);
                reachDiscardTsumogiri = (reachDiscard == drawn);
                pendingReach = true;
                riichiDeclared = true;
                daburi = firstTurnClean && ownDahaiCount == 0;
                return {{"type", "reach"}, {"actor", id}};
            }
        }
        return dahaiJson(evals.front().tile);
    }

    json actOnTsumoHeuristic() {
        Counts c = counts();
        if ((int)hand.size() % 3 == 2 && shanten(c) == -1) {
            return {{"type", "hora"}, {"actor", id}, {"target", id}, {"pai", drawn}};
        }
        if (riichiDeclared || riichi) {
            return {{"type", "dahai"}, {"actor", id}, {"pai", drawn}, {"tsumogiri", true}};
        }
        if (c[kNorth] > 0 && nukiGuardOk(c)) {
            return {{"type", "nukidora"}, {"actor", id}, {"pai", "N"}};
        }
        if (!riichi && !riichiDeclared) {
            int bestType = -1, bestUkeire = -1;
            for (const auto& e : evaluateDiscards(c)) {
                if (e.shanten == 0 && e.ukeire > bestUkeire) {
                    bestType = e.tile;
                    bestUkeire = e.ukeire;
                }
            }
            if (bestType >= 0 && bestUkeire >= 2) {
                reachDiscard = pickTileString(bestType);
                reachDiscardTsumogiri = (reachDiscard == drawn);
                pendingReach = true;
                riichiDeclared = true;
                daburi = firstTurnClean && ownDahaiCount == 0;
                return {{"type", "reach"}, {"actor", id}};
            }
        }
        return dahaiJson(heuristicDiscardPick(c));
    }

    json actOnTsumo() { return useEv ? actOnTsumoEv() : actOnTsumoHeuristic(); }

    json actOnReachFollowUp() {
        pendingReach = false;
        return {{"type", "dahai"},
                {"actor", id},
                {"pai", reachDiscard},
                {"tsumogiri", reachDiscardTsumogiri}};
    }

    // ---- responses to others' discards ----

    json actOnOthersDahaiEv(const json& ev) {
        if ((int)hand.size() % 3 != 1) return {{"type", "none"}};
        std::string pai = ev.value("pai", "");
        int idx = tileIndex(pai);
        if (idx < 0) return {{"type", "none"}};
        Counts c = counts();
        std::vector<int> waits = winningTiles(c);
        if (std::find(waits.begin(), waits.end(), idx) == waits.end())
            return {{"type", "none"}};
        // The tile completes our hand by shape. Ron only with a real
        // yaku and no furiten; otherwise this counts as a pass, which
        // sets (riichi / temporary) furiten.
        ScoreResult r = scoreHand(c, {}, idx, makeScoreCtx(false));
        if (r.win && !r.yaku.empty() && !isFuriten(waits)) {
            return {{"type", "hora"},
                    {"actor", id},
                    {"target", ev.value("actor", -1)},
                    {"pai", pai}};
        }
        if (riichi || riichiDeclared) riichiFuriten = true;
        else tempFuriten = true;
        return {{"type", "none"}};
    }

    json actOnOthersDahaiHeuristic(const json& ev) {
        if (riichi) {
            std::string pai = ev.value("pai", "");
            Counts c = counts();
            int idx = tileIndex(pai);
            if (idx >= 0 && c[idx] < 4) {
                c[idx]++;
                if (shanten(c) == -1) {
                    return {{"type", "hora"},
                            {"actor", id},
                            {"target", ev.value("actor", -1)},
                            {"pai", pai}};
                }
            }
        }
        return {{"type", "none"}};
    }

    json actOnOthersDahai(const json& ev) {
        return useEv ? actOnOthersDahaiEv(ev) : actOnOthersDahaiHeuristic(ev);
    }

    // ---- event application ----

    void addVisible(const std::string& tile) {
        int idx = tileIndex(tile);
        if (idx >= 0) visible[idx]++;
    }

    void apply(const json& ev) {
        const std::string type = ev.value("type", "");
        const int actor = ev.value("actor", -1);
        if (type == "start_game") {
            id = ev.value("id", -1);
        } else if (type == "start_kyoku") {
            hand.clear();
            drawn.clear();
            riichi = riichiDeclared = pendingReach = false;
            kita = 0;
            oya = ev.value("oya", -1);
            bakaze = tileIndex(ev.value("bakaze", "E"));
            jikaze = (id >= 0 && oya >= 0) ? 27 + ((id - oya + 3) % 3) : 27;
            scores.clear();
            if (ev.contains("scores") && ev["scores"].is_array())
                for (const auto& s : ev["scores"]) scores.push_back(s.get<int>());
            doraIndicators.clear();
            visible.fill(0);
            ownDiscards.fill(0);
            wallLeft = 55;
            pendingRinshan = false;
            tempFuriten = riichiFuriten = false;
            for (int p = 0; p < 3; ++p) oppRiichi[p] = false, oppMelds[p] = 0;
            ownDahaiCount = ownDrawCount = 0;
            firstTurnClean = true;
            daburi = false;
            std::string marker = ev.value("dora_marker", "");
            int mi = tileIndex(marker);
            if (mi >= 0) {
                doraIndicators.push_back(mi);
                visible[mi]++;
            }
            const auto& tehai = ev["tehai"];
            if (tehai.is_array() && id >= 0 && id < (int)tehai.size() &&
                tehai[id].is_array()) {
                for (const auto& t : tehai[id]) hand.push_back(t.get<std::string>());
            }
        } else if (type == "tsumo") {
            if (pendingRinshan) pendingRinshan = false;
            else if (wallLeft > 0) wallLeft--;
            if (actor == id) {
                drawn = ev.value("pai", "");
                hand.push_back(drawn);
                ownDrawCount++;
                tempFuriten = false; // temporary furiten ends at our draw
            }
        } else if (type == "dahai") {
            addVisible(ev.value("pai", ""));
            if (actor == id) {
                removeFromHand(ev.value("pai", ""));
                int idx = tileIndex(ev.value("pai", ""));
                if (idx >= 0) ownDiscards[idx]++;
                ownDahaiCount++;
            }
        } else if (type == "reach") {
            if (actor == id) riichiDeclared = true;
            else if (actor >= 0 && actor < 3) oppRiichi[actor] = true;
        } else if (type == "reach_accepted") {
            if (actor == id) riichi = true;
        } else if (type == "nukidora") {
            addVisible("N");
            pendingRinshan = true;
            firstTurnClean = false;
            if (actor == id) {
                removeFromHand("N");
                kita++;
            }
        } else if (type == "pon" || type == "chi") {
            // The called tile was already counted in `visible` at
            // its dahai event; counting it again here would count
            // one physical tile twice. Only the consumed tiles (from
            // the caller's closed hand) are newly visible.
            if (ev.contains("consumed"))
                for (const auto& t : ev["consumed"]) addVisible(t.get<std::string>());
            if (actor >= 0 && actor < 3 && actor != id) oppMelds[actor]++;
            firstTurnClean = false;
        } else if (type == "daiminkan") {
            // Same as pon: the called tile is already in `visible`
            // from its dahai event; only consumed tiles are new.
            if (ev.contains("consumed"))
                for (const auto& t : ev["consumed"]) addVisible(t.get<std::string>());
            if (actor >= 0 && actor < 3 && actor != id) oppMelds[actor]++;
            pendingRinshan = true;
            firstTurnClean = false;
        } else if (type == "ankan") {
            if (ev.contains("consumed"))
                for (const auto& t : ev["consumed"]) addVisible(t.get<std::string>());
            pendingRinshan = true;
            firstTurnClean = false;
        } else if (type == "kakan") {
            addVisible(ev.value("pai", ""));
            pendingRinshan = true;
            firstTurnClean = false;
        } else if (type == "dora") {
            std::string pai = ev.value("pai", "");
            int idx = tileIndex(pai);
            if (idx >= 0) {
                doraIndicators.push_back(idx);
                visible[idx]++;
            }
        }
    }

    // Decide the response for a batch, based on its last event.
    json respond(const json& events) {
        if (!events.is_array() || events.empty()) return {{"type", "none"}};
        const json& last = events.back();
        const std::string type = last.value("type", "");
        const int actor = last.value("actor", -1);
        if (type == "tsumo" && actor == id) return actOnTsumo();
        if (type == "reach" && actor == id && pendingReach) return actOnReachFollowUp();
        if (type == "dahai" && actor != id) return actOnOthersDahai(last);
        return {{"type", "none"}};
    }
};

} // namespace

int main(int argc, char** argv) {
    Bot bot;
    for (int i = 1; i < argc; i++)
        if (std::string(argv[i]) == "--heuristic") bot.useEv = false;
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) continue;
        json events;
        try {
            events = json::parse(line);
        } catch (const std::exception&) {
            std::cout << "{\"type\":\"none\"}" << std::endl;
            continue;
        }
        if (events.is_array()) {
            for (const auto& ev : events) bot.apply(ev);
        }
        std::cout << bot.respond(events).dump() << std::endl;
    }
    return 0;
}

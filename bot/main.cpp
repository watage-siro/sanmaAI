// sanma-ai bot: speaks the mjai protocol on stdin/stdout.
//
// Input : one JSON array of mjai events per line.
// Output: one JSON action object per input line. When no real action is
//         required the bot answers {"type":"none"}.
//
// Legality checks use the shared API in engine/legal.h.
//
// v1 strategy (menzen only, Majsoul sanma), default:
//   * tsumo agari when the legal API confirms the win
//   * nukidora (kita) when holding North on our draw (not riichi),
//     unless the North is structural for the hand's live route
//     (nukiGuardOk: never strand kokushi's 13th type, never raise
//     the hand's gated shanten by removing it)
//   * discards chosen by the one-player EV evaluator (engine/ev.cpp);
//     falls back to the v0 shanten/ukeire heuristic if EV fails
//   * riichi when the EV of the tenpai hand in riichi mode beats its
//     dama EV (and our score is >= 1000); after riichi, tsumogiri only
//   * kyushu kyuhai on the first draw when the hand fails the root
//     kokushi screen badly, and the root kokushi entry screen on
//     every discard (batch C1; ev.h kokushiRootScreenBlocks /
//     kyushuKyuhaiPolicy, same policies as the sim's EvPlayer)
//   * ron on opponents' discards whenever the hand has a yaku and is
//     not furiten (own-discard / riichi-pass / temporary furiten are
//     all tracked); the same ron test also answers the kan and
//     nukidora windows: chankan on a kakan (situational-only wins
//     included), kokushi-only ron on an ankan, plain ron on a
//     nukied North, and houtei ron on the final discard; no
//     pon/chi responses
//
// With --heuristic the bot runs the exact v0 logic instead (shanten +
// ukeire discards, riichi on tenpai with >= 2 winning copies left,
// ron only while riichi'd, no furiten check), for A/B comparisons.
//
// Wall tracking: sanma starts with 55 drawable tiles (108 total - 39
// dealt - 14 dead wall). Every tsumo event decrements the estimate,
// rinshan draws included: they are carved out of the live wall's
// tail (the sim's drawable() shrinks on them too), so the count
// reaches zero exactly at the haitei draw/discard. The rinshan flag
// is consumed by the next tsumo event, whoever it belongs to (the
// draw right after a kan/nukidora event is always that player's
// rinshan draw).

#include "defense.h"
#include "defense_select.h"
#include "ev.h"
#include "legal.h"
#include "shanten.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

using nlohmann::json;
using namespace sanma;

namespace {

bool integerInRange(const json& value, int min, int max) {
    if (value.is_number_unsigned())
        return value.get<json::number_unsigned_t>() <= static_cast<unsigned>(max);
    if (!value.is_number_integer()) return false;
    const auto number = value.get<json::number_integer_t>();
    return number >= min && number <= max;
}

bool isSeat(const json& value) {
    return integerInRange(value, 0, 2);
}

bool isTile(const json& value) {
    if (!value.is_string()) return false;
    const auto& tile = value.get_ref<const std::string&>();
    if (tile.size() == 3) return tile == "5pr" || tile == "5sr";
    const int index = tileIndex(tile);
    return index >= 0 && !isSanmaPhantom(index);
}

bool countPhysicalTile(const std::string& name, Counts& normal, Counts& red) {
    const int index = tileIndex(name);
    if (isRedFive(name)) return ++red[index] <= 1;
    const int limit = (name == "5p" || name == "5s") ? 3 : 4;
    return ++normal[index] <= limit;
}

bool initialMarkerFits(const json& marker, Counts& normal, Counts& red) {
    const auto& name = marker.get_ref<const std::string&>();
    // Simulator logs can omit the red suffix on the initial marker.
    if (name == "5p" || name == "5s") {
        const int index = tileIndex(name);
        return normal[index] < 3 || red[index] < 1;
    }
    return countPhysicalTile(name, normal, red);
}

bool validTileFields(const json& ev, const std::string& type, int seat) {
    if (ev.contains("pai") && !isTile(ev["pai"])) {
        // Opponent draws may hide the physical tile.
        if (!(type == "tsumo" && ev.contains("actor") &&
              ev["actor"] != seat && ev["pai"] == "?"))
            return false;
    }
    if (ev.contains("dora_marker") && !isTile(ev["dora_marker"])) return false;
    if (ev.contains("bakaze") && ev["bakaze"] != "E" && ev["bakaze"] != "S" &&
        ev["bakaze"] != "W" && ev["bakaze"] != "N")
        return false;

    for (const char* key : {"consumed", "dora_markers", "ura_markers",
                            "uradora_markers", "hora_tehais"}) {
        if (!ev.contains(key)) continue;
        const auto& tiles = ev[key];
        if (!tiles.is_array() || !std::all_of(tiles.begin(), tiles.end(), isTile))
            return false;
    }

    // Validate both aliases, including any hands the bot does not load.
    for (const char* key : {"tehai", "tehais"}) {
        if (!ev.contains(key)) continue;
        const auto& hands = ev[key];
        if (!hands.is_array()) return false;
        Counts normal{}, red{};
        for (size_t player = 0; player < hands.size(); ++player) {
            const auto& hand = hands[player];
            if (!hand.is_array()) return false;
            const bool allowHidden = seat < 0 || player != static_cast<size_t>(seat);
            for (const auto& tile : hand) {
                if (allowHidden && tile == "?") continue;
                if (!isTile(tile)) return false;
                // Converters may append a dummy fourth seat. Each alias
                // represents the same deal and has its own count.
                if (type == "start_kyoku" && player < 3 &&
                    !countPhysicalTile(tile.get_ref<const std::string&>(), normal, red))
                    return false;
            }
        }
        if (type == "start_kyoku" && ev.contains("dora_marker") &&
            !initialMarkerFits(ev["dora_marker"], normal, red))
            return false;
    }
    return true;
}

const json& aliasedField(const json& ev, const char* primary, const char* alternate) {
    if (ev.contains(primary)) return ev.at(primary);
    if (ev.contains(alternate)) return ev.at(alternate);
    static const json missing;
    return missing;
}

// Tile fields have already been validated. tileIndex ignores the red suffix.
bool sameMeldType(const json& ev) {
    const auto& consumed = ev["consumed"];
    const auto& reference = ev.contains("pai") ? ev["pai"] : consumed.front();
    const int index = tileIndex(reference.get_ref<const std::string&>());
    return std::all_of(consumed.begin(), consumed.end(), [index](const json& tile) {
        return tileIndex(tile.get_ref<const std::string&>()) == index;
    });
}

bool validEvent(const json& ev, int seat) {
    if (!ev.is_object() || !ev.contains("type") || !ev["type"].is_string())
        return false;
    const auto& type = ev["type"].get_ref<const std::string&>();
    if (type == "hora_scores") return true; // Simulator score summary.
    const bool hasActor = ev.contains("actor");
    if (hasActor && !isSeat(ev["actor"])) return false;
    if (ev.contains("target") && !isSeat(ev["target"])) return false;
    if (!validTileFields(ev, type, seat)) return false;

    if (type == "start_game") return ev.contains("id") && isSeat(ev["id"]);
    if (type == "start_kyoku") {
        const auto& hands = aliasedField(ev, "tehai", "tehais");
        if (seat < 0 || !hands.is_array() || hands.size() <= static_cast<size_t>(seat))
            return false;
        const auto& hand = hands[seat];
        if (hand.size() != 13) return false;
        if (!ev.contains("oya") || !isSeat(ev["oya"])) return false;
        if (ev.contains("scores")) {
            const auto& scores = ev["scores"];
            if (!scores.is_array() || !std::all_of(scores.begin(), scores.end(),
                [](const json& score) {
                    return integerInRange(score, std::numeric_limits<int>::min(),
                                          std::numeric_limits<int>::max());
                }))
                return false;
        }
        return true;
    }
    if (type == "dora") return ev.contains("pai") || ev.contains("dora_marker");
    const bool hasPai = ev.contains("pai");
    const bool hasTarget = ev.contains("target");
    const size_t consumed = ev.contains("consumed") ? ev["consumed"].size() : 0;
    // Replay hora records may omit pai. Any supplied tile was checked above.
    if (type == "hora") return hasActor && hasTarget;
    if (type == "tsumo" || type == "dahai") return hasActor && hasPai;
    if (type == "kakan") {
        // MJAI lists the original pon. The simulator lists the full kan.
        return hasActor && hasPai && (consumed == 3 || consumed == 4) &&
               sameMeldType(ev);
    }
    if (type == "pon" || type == "chi" || type == "daiminkan") {
        const size_t count = type == "daiminkan" ? 3 : 2;
        return hasActor && hasTarget && hasPai && consumed == count &&
               (type == "chi" || sameMeldType(ev));
    }
    if (type == "ankan") return hasActor && consumed == 4 && sameMeldType(ev);
    if (type == "nukidora") return hasActor && (!hasPai || ev["pai"] == "N");
    if (type == "reach" || type == "reach_accepted") return hasActor;
    return type == "none" || type == "ryukyoku" ||
           type == "end_kyoku" || type == "end_game";
}

enum class KyokuPhase { BetweenRounds, Playing, Settling };

// Public turn order, independent of the bot's private hand and response.
struct TurnOrder {
    enum class Step { Draw, AfterDraw, AfterCall, DiscardWindow, Replacement };
    int actor = -1; // active player, or discarder while the call window is open
    Step step = Step::Draw;
    std::string discarded;
    std::array<bool, 3> winners{};

    bool advance(const json& ev) {
        const auto& type = ev["type"];
        const int seat = ev.value("actor", -1);
        if (type == "tsumo") {
            const int expected = step == Step::DiscardWindow ? (actor + 1) % 3 : actor;
            if (seat != expected || (step != Step::Draw && step != Step::Replacement &&
                                     step != Step::DiscardWindow))
                return false;
            actor = seat;
            step = Step::AfterDraw;
        } else if (type == "dahai") {
            if (seat != actor || (step != Step::AfterDraw && step != Step::AfterCall))
                return false;
            discarded = ev["pai"].get<std::string>();
            step = Step::DiscardWindow;
        } else if (type == "pon" || type == "chi" || type == "daiminkan") {
            if (step != Step::DiscardWindow || ev["target"] != actor || seat == actor ||
                ev["pai"] != discarded)
                return false;
            actor = seat;
            step = type == "daiminkan" ? Step::Replacement : Step::AfterCall;
        } else if (type == "ankan" || type == "kakan" || type == "nukidora") {
            if (step != Step::AfterDraw || seat != actor) return false;
            step = Step::Replacement;
        } else if (type == "reach") {
            return step == Step::AfterDraw && seat == actor;
        } else if (type == "hora") {
            // A win may close a discard or kan/nuki window, or follow a draw.
            const bool selfDraw = seat == actor;
            if (winners[seat] || ev["target"] != actor ||
                !(selfDraw ? step == Step::AfterDraw :
                  step == Step::DiscardWindow || step == Step::Replacement))
                return false;
            winners[seat] = true;
        }
        return true;
    }
};

bool removeHeldTile(std::vector<std::string>& hand, const std::string& tile, std::string* removed = nullptr) {
    // Some replay streams omit the red suffix on a discard.
    auto it = std::find(hand.begin(), hand.end(), tile);
    if (it == hand.end()) {
        const int index = tileIndex(tile);
        it = std::find_if(hand.begin(), hand.end(), [index](const std::string& held) {
            return tileIndex(held) == index;
        });
    }
    if (it == hand.end()) return false;
    if (removed) *removed = *it;
    hand.erase(it);
    return true;
}

struct OwnMelds {
    std::vector<Meld> sets;
    int redFives = 0;
};

// Mutates only the provisional hand and melds until the full batch is accepted.
bool updateOwnHand(std::vector<std::string>& hand, OwnMelds& melds, const json& ev) {
    const auto& type = ev["type"];
    const bool readyToDraw = hand.size() % 3 == 1;
    const bool readyToDiscard = hand.size() % 3 == 2;
    if (type == "tsumo") {
        if (!readyToDraw) return false;
        const auto& tile = ev["pai"].get_ref<const std::string&>();
        Counts normal{}, red{};
        for (const auto& held : hand)
            if (!countPhysicalTile(held, normal, red)) return false;
        if (!countPhysicalTile(tile, normal, red)) return false;
        hand.push_back(tile);
    } else if (type == "kakan") {
        const auto& pai = ev["pai"].get_ref<const std::string&>();
        const int index = tileIndex(pai);
        const auto pon = std::find_if(melds.sets.begin(), melds.sets.end(), [index](const Meld& m) {
            return m.kind == MeldKind::Pon && m.tiles.front() == index;
        });
        std::string added;
        if (!readyToDiscard || pon == melds.sets.end() || !removeHeldTile(hand, pai, &added))
            return false;
        pon->kind = MeldKind::Kakan;
        pon->tiles.push_back(index);
        melds.redFives += isRedFive(added);
    } else if (type == "dahai") {
        return readyToDiscard && removeHeldTile(hand, ev["pai"].get_ref<const std::string&>());
    } else if (type == "nukidora") {
        return readyToDiscard && removeHeldTile(hand, "N");
    } else if (type == "pon" || type == "chi" || type == "daiminkan" ||
               type == "ankan") {
        if (type == "ankan" ? !readyToDiscard : !readyToDraw) return false;
        Meld meld{MeldKind::Ankan, {}};
        if (type != "ankan") {
            meld.kind = type == "pon" ? MeldKind::Pon :
                        type == "chi" ? MeldKind::Chi : MeldKind::Daiminkan;
            const auto& pai = ev["pai"].get_ref<const std::string&>();
            meld.tiles.push_back(tileIndex(pai));
            melds.redFives += isRedFive(pai);
        }
        for (const auto& tile : ev["consumed"]) {
            std::string removed;
            if (!removeHeldTile(hand, tile.get_ref<const std::string&>(), &removed)) return false;
            meld.tiles.push_back(tileIndex(removed));
            melds.redFives += isRedFive(removed);
        }
        melds.sets.push_back(std::move(meld));
    }
    return true;
}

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
    // Defense D1 phase 4 (experimental, default OFF; --defense):
    // the EV discard/riichi decisions run through the shared
    // selector / riichi V scan (engine/defense_select.h), the
    // same code as the sim's EvPlayer. --defense-trace writes
    // the JSONL decision traces to stderr (stdout is the mjai
    // channel). Counters accumulate regardless of tracing and
    // are dumped to stderr at EOF.
    bool defense = false;
    bool defenseTrace = false;
    EvParams evParams;
    DefenseCounters defCounters;
    long defDecisionIndex = 0;

    KyokuPhase phase = KyokuPhase::BetweenRounds;
    TurnOrder turn;
    OwnMelds ownMelds;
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
    // Honba count, read from every start_kyoku event (phase
    // 4.1a supply, contract section 5.3-2): each kyoku opens
    // with a start_kyoku carrying the current honba, so the
    // per-kyoku reset is automatic. Consulted only by the
    // defense path (expectedRonPayment adds 200 x honba
    // itself; never add it at a call site).
    int honba = 0;
    // Whether the current kyoku's start_kyoku actually carried
    // a valid honba (phase 4 verify, must-fix 1): the baseline
    // bot ignored the field entirely, so a missing / malformed
    // value must never change OFF behavior (and a JSON null
    // must never abort the bot). With defense ON, an invalid
    // honba is a missing supply field: the decision falls back
    // to A0 (addendum 6.4).
    bool honbaValid = false;
    int bakaze = 27, jikaze = 27;      // tile indices of round/seat wind
    std::vector<int> scores;           // scores at kyoku start
    std::vector<int> doraIndicators;   // tile indices, grows on kan dora
    Counts visible{};                  // face-up tiles (ponds, melds, nuki, indicators)
    Counts ownDiscards{};              // our discarded tile types
    // Defense D1 phase 1: per-seat public information (discard
    // histories, riichi declaration + acceptance, passed tiles),
    // tracked from the same event stream via the shared tracker
    // (engine/defense.h). NOT consulted by any decision yet.
    PublicTracker pub;
    int wallLeft = 55;                 // estimated drawable tiles left
    bool pendingRinshan = false;       // next tsumo is a dead-wall draw
    bool lastDrawRinshan = false;      // our latest draw was a rinshan draw
    bool tempFuriten = false;          // passed a winning tile, until next draw
    bool riichiFuriten = false;        // passed a winning tile while riichi
    bool oppRiichi[3] = {};            // opponents' riichi (pressure)
    int kansBy[3] = {};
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
        // Same conversion as the sim's evTurnsAhead (players.cpp):
        // wallLeft counts drawable tiles after this draw, and own
        // draws sit at positions 3, 6, 9, ... of the remainder --
        // exactly wallLeft / 3 (floor). The old ceiling form
        // overcounted by one whenever wallLeft % 3 != 0 (bug 7 /
        // GPT P1-7). The [1, 12] clamp mirrors the sim: 1 is the
        // DP minimum horizon, 12 the horizon cap (approximation,
        // see README).
        int t = wallLeft / 3;
        return std::max(1, std::min(12, t));
    }

    EvContext makeEvCtx() const {
        EvContext c;
        c.seatWind = jikaze;
        c.roundWind = bakaze;
        c.doraIndicators = doraIndicators;
        c.nukidora = kita;
        c.redFives = redFivesInHand();
        // Global part of furiten (temporary / riichi); the
        // river part is carried separately in ownDiscards below
        // and refined per candidate hand in the riichi comparison.
        c.furiten = tempFuriten || riichiFuriten;
        // River furiten for the EV ron part is whole-hand since
        // bug 1: if ANY wait is among our own discards, ron is
        // blocked on every wait, so the evaluator suppresses the
        // entire ron part (it tests ownDiscards against the
        // hand's waits). The earlier per-tile reading -- only the
        // discarded wait loses its ron value -- was bug 1 itself.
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

    LegalState legalState(bool hasDrawn) const {
        LegalState state;
        state.hand = counts();
        // Intentional replay behavior change: observed own calls move tiles
        // out of the closed hand. Legality and scoring use those fixed sets
        // so open wins and menzen restrictions follow the actual hand.
        state.melds = ownMelds.sets;
        state.kansBy = {kansBy[0], kansBy[1], kansBy[2]};
        state.seatWind = jikaze;
        state.roundWind = bakaze;
        state.riichi = riichi || riichiDeclared;
        state.dblRiichi = daburi && state.riichi;
        state.score = myScore();
        state.drawable = wallLeft;
        state.ownDiscardCounts = ownDiscards;
        state.tempFuriten = tempFuriten;
        state.riichiFuriten = riichiFuriten;
        state.doraIndicators = doraIndicators;
        state.nukidora = kita;
        state.redFives = redFivesInHand() + ownMelds.redFives;
        state.hasDrawn = hasDrawn;
        state.drawnType = hasDrawn ? tileIndex(drawn) : -1;
        state.drawnRed = hasDrawn && isRedFive(drawn);
        state.drawnFromRinshan = lastDrawRinshan;
        state.liveDraws = ownDrawCount;
        // Kyushu and tenhou/chiihou only test whether callsMade is zero.
        state.callsMade = firstTurnClean ? 0 : 1;
        state.ponCalledType = turn.step == TurnOrder::Step::AfterCall &&
                             turn.actor == id && !ownMelds.sets.empty() &&
                             ownMelds.sets.back().kind == MeldKind::Pon
                                 ? ownMelds.sets.back().tiles.front() : -1;
        state.isDealer = (id == oya);
        return state;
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

    // Both helpers below are for the frozen v0 heuristic only (plan §4-9).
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
        if ((int)hand.size() % 3 != 2 || tileIndex(drawn) < 0) return false;
        // On this draw, rinshan || drawable == 0 matches the old
        // lastDrawRinshan || lastDrawHaitei (haitei = !rinshan && wallLeft == 0).
        // liveDraws == 1 && callsMade == 0 preserves tenhou/chiihou.
        if (!isLegal(legalState(true), {DecisionWindow::Draw},
                     {LegalActionKind::Tsumo})) return false;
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
        // Kyushu kyuhai (batch C1): on our first draw, with no
        // calls made by anyone yet (firstTurnClean), declare the
        // abort when the hand fails the kokushi root screen badly
        // (ev.h: kyushuKyuhaiPolicy). In mjai the declaration is
        // the ryukyoku action answering our own tsumo. Declared
        // before the nukidora decision below: nukidora is a call
        // and would void the abort. The --heuristic mode is the
        // frozen v0 baseline and does not declare.
        // Policy still requires exactly nine types within the API's >= 9.
        if (isLegal(legalState(true), {DecisionWindow::Draw}, {LegalActionKind::Kyushu}) &&
            kyushuKyuhaiPolicy(c)) {
            return {{"type", "ryukyoku"}};
        }
        if (riichiDeclared || riichi) {
            // Riichi'd hand cannot change: tsumogiri (agari handled above).
            if (defense) ++defCounters.tsumogiriDecisions; // counted only
            return {{"type", "dahai"}, {"actor", id}, {"pai", drawn}, {"tsumogiri", true}};
        }
        // Nukidora needs a rinshan tile: with the wall exhausted
        // (wallLeft == 0 after this draw) there is none, and the
        // sim engine rejects the action outright (bug 12 / Codex
        // trial finding: the bot nukied on the haitei draw).
        // Riichi already returned above, so the API uses the same wall and North gates.
        if (isLegal(legalState(true), {DecisionWindow::Draw}, {LegalActionKind::Nuki}) &&
            nukiGuardOk(c)) {
            if (defense) ++defCounters.nukiDecisions; // counted only (phase 5)
            return {{"type", "nukidora"}, {"actor", id}, {"pai", "N"}};
        }
        const int turns = turnsAhead();
        const EvParams& params = evParams;
        EvContext ectx = makeEvCtx();
        std::vector<DiscardEv> evals;
        std::array<int, kTileTypes> effTurns;
        effTurns.fill(-1);
        // Addendum 6.4 failure channel (delta re-verification
        // of must-fix 2): only the defense-ON path opts in, so
        // the OFF path keeps the evaluator's historical
        // behavior unconditionally.
        bool rootInvalid = false;
        try {
            evals = evaluateDiscardsEv(c, visible, ectx, params, turns,
                                       nullptr,
                                       defense ? &effTurns : nullptr,
                                       defense ? &rootInvalid : nullptr);
        } catch (const std::exception&) {
            evals.clear();
        }
        if (evals.empty()) {
            if (defense && rootInvalid) {
                // Every root candidate was invalid: no usable
                // A0 exists (addendum section 10), so the
                // legacy heuristic exit IS the action --
                // recorded as a whole-decision fallback
                // (counters + FALLBACK trace, addendum 6.4),
                // not as a plain evaluator fallback.
                const int pick = heuristicDiscardPick(c);
                SelectorInput sin;
                sin.a0Tile = -1;
                const SelectionResult fb = defenseInvalidInputFallback(
                    sin, "root candidate non-finite");
                defCounters.addSelection(fb);
                if (defenseTrace) {
                    SelectionResult tr = fb;
                    tr.selectedTile = pick;
                    DefenseTraceContext tc;
                    tc.source = "bot";
                    tc.decisionIndex = defDecisionIndex;
                    tc.seat = id;
                    tc.dealer = oya;
                    tc.honba = honba;
                    tc.remainingDraws = wallLeft;
                    std::cerr << selectionTraceJson(tc, tr, nullptr,
                                                    "dahai")
                              << "\n";
                }
                ++defDecisionIndex;
                return dahaiJson(pick);
            }
            if (defense) ++defCounters.evFallbacks; // counted only (phase 5)
            return dahaiJson(heuristicDiscardPick(c));
        }
        // Root kokushi entry screen (batch C1, ev.h): the dama
        // discard we would actually play is the first unblocked
        // entry; the riichi comparison below must beat THAT
        // discard (the audit 8-2 guard applied to the screened
        // pick), exactly as in EvPlayer. Riichi candidates are
        // tenpai discards and are never blocked.
        const DiscardEv& front = evals[kokushiScreenPick(c, evals)];

        // Defense D1 phase 4 (--defense, default OFF): the shared
        // selector re-ranks the same evals by V = A - L and the
        // riichi decision runs the addendum section-4 scan, the
        // identical code path as the sim's EvPlayer. A whole-
        // decision selector fallback falls through to the OFF
        // selection below on the same evals (the recorded A0
        // decision, 8-2 guard included).
        // Must-fix 2 (Codex phase-4 verification): on a fallback
        // the trace must record the legacy action ACTUALLY taken
        // -- the legacy riichi decision below can declare on a
        // different tile than the recorded A0 pick -- so the
        // fallback trace is owed until that action is known.
        bool defFallbackTraceOwed = false;
        SelectionResult defFallbackSel;
        if (defense) {
            const PublicInfo& info = pub.info();
            int totalNuki = 0;
            for (int p = 0; p < 3; ++p)
                totalNuki += info.seats[p].nukiCount;
            LossContext lctx;
            lctx.info = &info;
            lctx.self = id;
            lctx.dealer = oya;
            lctx.pub = visible;
            lctx.ownHand = c;
            lctx.remainingDraws = wallLeft;
            // Invalid honba supply -> -1 sentinel: the shared
            // validator rejects it and the whole decision falls
            // back to the recorded A0 pick (addendum 6.4).
            lctx.honba = honbaValid ? honba : -1;
            lctx.doraBand =
                publicDoraBand(visible, doraIndicators, totalNuki);
            SelectorInput sin;
            sin.loss = lctx;
            sin.a0Tile = front.tile;
            sin.cands.reserve(evals.size());
            for (size_t i = 0; i < evals.size(); ++i) {
                SelectorCandidate sc;
                sc.tile = evals[i].tile;
                sc.A = evals[i].ev;
                sc.winProb = evals[i].winProb;
                sc.actionId = static_cast<int>(i);
                sin.cands.push_back(sc);
            }
            // A non-finite root candidate is a global failure
            // (addendum 6.4): the selector never runs -- the
            // whole decision takes the recorded fallback
            // below, exactly as a selectDiscard fallback does.
            // The fallback action is A0' as defined in
            // addendum section 10: `front` above and the
            // legacy riichi decision below both operate on
            // this same filtered vector, i.e. the legacy
            // pipeline run over the finite survivors only.
            const SelectionResult sel =
                rootInvalid ? defenseInvalidInputFallback(
                                  sin, "root candidate non-finite")
                            : selectDiscard(sin);
            defCounters.addSelection(sel);
            RiichiScanResult scan;
            bool scanRan = false;
            // The wall gate (wallLeft >= 3) applies BEFORE the
            // scan, exactly as in the sim (must-fix 3): with
            // fewer draws left the scan must not run at all --
            // otherwise candidates are evaluated and counted
            // (and a shadow mode change traced) for a declaration
            // the emission-side gate would then refuse.
            if (!sel.fallback && myScore() >= 1000 && wallLeft >= 3) {
                // Chiitoi is always included at tenpai or better, so
                // shantenGated(after) == 0 iff shanten(after) == 0.
                const LegalState state = legalState(true);
                std::vector<RiichiCandidateEval> rc;
                for (size_t i = 0; i < evals.size(); ++i) {
                    if (!isLegal(state, {DecisionWindow::Draw},
                                 {LegalActionKind::Riichi, evals[i].tile})) continue;
                    Counts after = c;
                    after[evals[i].tile]--;
                    RiichiCandidateEval rce;
                    rce.tile = evals[i].tile;
                    rce.actionId = static_cast<int>(i);
                    rce.A_dama = evals[i].ev; // root A(t), addendum 4
                    rce.L = sel.cands[i].risk.L;
                    rce.pAny = sel.cands[i].risk.pAny;
                    rce.safeCount = sel.cands[i].safeCount;
                    // Unavailable until the evaluation succeeds
                    // (must-fix 4): a failed candidate traces
                    // nulls + a reason, never default zeroes.
                    rce.A_reach =
                        std::numeric_limits<double>::quiet_NaN();
                    rce.q = std::numeric_limits<double>::quiet_NaN();
                    Counts visAfter = visible;
                    visAfter[evals[i].tile]++;
                    EvContext rctx = ectx;
                    rctx.ownDiscards[evals[i].tile]++;
                    rctx.riichi = true;
                    try {
                        const EvResult ri =
                            evaluateHand(after, visAfter, rctx, params,
                                         effTurns[evals[i].tile]);
                        if (!std::isfinite(ri.ev)) {
                            rce.evalOk = false;
                            rce.failReason = "riichi ev non-finite";
                        } else if (!std::isfinite(ri.winProb) ||
                                   ri.winProb < 0.0 || ri.winProb > 1.0) {
                            rce.evalOk = false;
                            rce.failReason = "riichi winProb invalid";
                        } else {
                            rce.A_reach = ri.ev;
                            rce.q = ri.winProb;
                        }
                    } catch (const std::exception&) {
                        rce.evalOk = false; // this candidate only (6.4)
                        rce.failReason = "evaluateHand threw";
                    }
                    rc.push_back(rce);
                }
                const SelectorCandidate& selCand =
                    sel.cands[sel.selectedIndex];
                scan = scanRiichi(rc, selCand.V, selCand.V1,
                                  sel.selectedTile, sel.shadowTile);
                defCounters.addRiichiScan(scan);
                scanRan = true;
            }
            if (!sel.fallback) {
                if (defenseTrace) {
                    DefenseTraceContext tc;
                    tc.source = "bot";
                    tc.decisionIndex = defDecisionIndex;
                    tc.seat = id;
                    tc.dealer = oya;
                    tc.honba = honba;
                    tc.remainingDraws = wallLeft;
                    std::cerr << selectionTraceJson(
                                     tc, sel, scanRan ? &scan : nullptr)
                              << "\n";
                }
                ++defDecisionIndex;
                if (scanRan && scan.declare && wallLeft >= 3) {
                    reachDiscard = pickTileString(scan.tile);
                    reachDiscardTsumogiri = (reachDiscard == drawn);
                    pendingReach = true;
                    riichiDeclared = true;
                    daburi = firstTurnClean && ownDahaiCount == 0;
                    return {{"type", "reach"}, {"actor", id}};
                }
                return dahaiJson(sel.selectedTile);
            }
            // Selector fallback: the OFF selection below IS the
            // action; its trace is emitted once it is known.
            defFallbackSel = sel;
            defFallbackTraceOwed = true;
        }

        // Riichi decision: for discards that leave a tenpai hand,
        // compare the hand's EV locked in riichi vs staying dama.
        // The action is composed into legacyAction (rather than
        // returned inline) so a selector-fallback trace owed from
        // the defense block above can record the actual tile and
        // mode before the single return (must-fix 2).
        json legacyAction;
        int legacyTile = front.tile;
        bool legacyReach = false;
        if (myScore() >= 1000) {
            // Same chiitoi exception as in the defense scan: gated tenpai
            // equals API tenpai. The API rejects candidates below the wall
            // threshold, where the emission gate already prevented reach.
            const LegalState state = legalState(true);
            int bestReachTile = -1;
            double bestReachEv = 0.0;
            for (const auto& e : evals) {
                if (!isLegal(state, {DecisionWindow::Draw},
                             {LegalActionKind::Riichi, e.tile})) continue;
                Counts after = c;
                after[e.tile]--;
                Counts visAfter = visible;
                visAfter[e.tile]++;
                // The candidate discard joins our river for this
                // evaluation: the evaluator recomputes river
                // furiten per state from ownDiscards, so a dama
                // line whose waits swap away from the discarded
                // tile regains its ron, while a line landing back
                // on it stays furiten. (The previous encoding
                // stamped the global furiten flag whenever the
                // candidate hand's own waits touched the river,
                // suppressing ron on every later state too --
                // redesign stage 2, 2026-12-08.)
                EvContext hctx = ectx;
                hctx.ownDiscards[e.tile]++;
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
            // best overall discard outcome: the screened front pick
            // may be a shanten-back whose dama EV exceeds the riichi
            // EV, and the riichi comparison must not silently
            // override the discard evaluation's pick (audit
            // 2026-12-06, finding 8-2). When the front pick IS the
            // riichi candidate, ri.ev > dama.ev above is the whole
            // criterion.
            // The sim engine rejects a reach declaration when
            // fewer than 3 drawable tiles remain after this draw;
            // wallLeft is exactly that count here, so the bot
            // applies the same rule instead of declaring a riichi
            // the engine would refuse (redesign stage 4,
            // 2026-12-08).
            if (bestReachTile >= 0 && wallLeft >= 3 &&
                (front.tile == bestReachTile ||
                 bestReachEv > front.ev)) {
                reachDiscard = pickTileString(bestReachTile);
                reachDiscardTsumogiri = (reachDiscard == drawn);
                pendingReach = true;
                riichiDeclared = true;
                daburi = firstTurnClean && ownDahaiCount == 0;
                legacyAction = {{"type", "reach"}, {"actor", id}};
                legacyTile = bestReachTile;
                legacyReach = true;
            }
        }
        if (legacyAction.is_null()) legacyAction = dahaiJson(front.tile);
        if (defFallbackTraceOwed) {
            if (defenseTrace) {
                SelectionResult tr = defFallbackSel;
                tr.selectedTile = legacyTile;
                DefenseTraceContext tc;
                tc.source = "bot";
                tc.decisionIndex = defDecisionIndex;
                tc.seat = id;
                tc.dealer = oya;
                tc.honba = honba;
                tc.remainingDraws = wallLeft;
                std::cerr << selectionTraceJson(
                                 tc, tr, nullptr,
                                 legacyReach ? "reach" : "dahai")
                          << "\n";
            }
            ++defDecisionIndex;
        }
        return legacyAction;
    }

    json actOnTsumoHeuristic() {
        Counts c = counts();
        // The frozen heuristic exceptions cover riichi without a score gate
        // and shape-only ron. Tsumo uses the shared check.
        json hora;
        if (checkTsumoHora(hora)) return hora;
        if (riichiDeclared || riichi) {
            return {{"type", "dahai"}, {"actor", id}, {"pai", drawn}, {"tsumogiri", true}};
        }
        // Riichi already returned above, so the API uses the same wall and North gates.
        if (isLegal(legalState(true), {DecisionWindow::Draw}, {LegalActionKind::Nuki}) &&
            nukiGuardOk(c)) {
            return {{"type", "nukidora"}, {"actor", id}, {"pai", "N"}};
        }
        const bool menzen = std::all_of(ownMelds.sets.begin(), ownMelds.sets.end(),
                                        [](const Meld& m) { return m.kind == MeldKind::Ankan; });
        if (!riichi && !riichiDeclared && menzen) {
            int bestType = -1, bestUkeire = -1;
            for (const auto& e : evaluateDiscards(c)) {
                if (e.shanten == 0 && e.ukeire > bestUkeire) {
                    bestType = e.tile;
                    bestUkeire = e.ukeire;
                }
            }
            // Same wall guard as the EV path: no reach declaration
            // with fewer than 3 drawable tiles left (stage 4).
            // Frozen v0 riichi policy has no score gate (plan §4-8).
            if (bestType >= 0 && bestUkeire >= 2 && wallLeft >= 3) {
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

    // wasRonnable ignores furiten for the pass-furiten bookkeeping.
    bool evalRon(int idx, DecisionWindow window, KanKind kan, bool& wasRonnable) {
        wasRonnable = false;
        if ((int)hand.size() % 3 != 1) return false;
        // A fifth copy cannot exist in a consistent stream; the old
        // winningTiles scan excluded types already held four times,
        // and the API/score path does not re-check the copy limit.
        if (idx >= 0 && idx < kTileTypes && counts()[idx] >= 4) return false;
        // Red fives only add dora, so tileRed=false preserves legality
        // with the bot's previous input of red fives in hand only.
        WindowContext w{window, idx, false};
        w.kan = kan;
        const LegalState state = legalState(false);
        LegalState withoutFuriten = state;
        withoutFuriten.tempFuriten = withoutFuriten.riichiFuriten = false;
        withoutFuriten.ownDiscardCounts.fill(0);
        wasRonnable = isLegal(withoutFuriten, w, {LegalActionKind::Ron});
        return wasRonnable && isLegal(state, w, {LegalActionKind::Ron});
    }

    json actOnOthersDahaiEv(const json& ev) {
        std::string pai = ev.value("pai", "");
        int idx = tileIndex(pai);
        if (idx < 0) return {{"type", "none"}};
        // A discard made from the last drawable tile is the haitei
        // discard: a ron on it carries houtei (the sim's
        // handleResponses picks the same Sit from drawable() == 0).
        bool wasRonnable = false;
        if (evalRon(idx, DecisionWindow::DiscardResponse, KanKind::Kakan, wasRonnable)) {
            return {{"type", "hora"},
                    {"actor", id},
                    {"target", ev.value("actor", -1)},
                    {"pai", pai}};
        }
        // Pass furiten only when the tile was actually ronnable --
        // a complete hand with a yaku (the houtei-only completion
        // included, as in the sim's legalRon), declined here only
        // because furiten already blocked the ron. A yaku-less
        // completion is not a ron opportunity, so passing it sets
        // nothing (bug 4 / GPT P1-6; the old code set the flags on
        // any shape-completing pass).
        if (wasRonnable) {
            if (riichi || riichiDeclared) riichiFuriten = true;
            else tempFuriten = true;
        }
        return {{"type", "none"}};
    }

    // Ron window on an opponent's kan: a kakan may be ronned by
    // any winning hand (chankan; the situational-only case is
    // included via evalRon), an ankan only by kokushi. Passing
    // sets no furiten here: the bot notes pass furiten only on
    // dahai windows, a frozen divergence from the sim (which
    // also notes it on kan/nuki windows; plan section 4-10).
    // The v0 heuristic bot never used these windows and stays frozen.
    json actOnKanRon(const json& ev, bool kakan) {
        if (!useEv) return {{"type", "none"}};
        std::string pai;
        if (kakan) {
            pai = ev.value("pai", "");
        } else if (ev.contains("consumed") && ev["consumed"].is_array() &&
                   !ev["consumed"].empty() &&
                   ev["consumed"][0].is_string()) {
            pai = ev["consumed"][0].get<std::string>();
        }
        int idx = tileIndex(pai);
        if (idx < 0) return {{"type", "none"}};
        bool wasRonnable = false;
        if (evalRon(idx, DecisionWindow::KanResponse,
                    kakan ? KanKind::Kakan : KanKind::Ankan, wasRonnable)) {
            return {{"type", "hora"},
                    {"actor", id},
                    {"target", ev.value("actor", -1)},
                    {"pai", pai}};
        }
        return {{"type", "none"}};
    }

    // Ron window on an opponent's nukied North: a plain ron, no
    // chankan yaku (rules-notes 2026-12-06). Ippatsu for a riichi
    // player in whose ippatsu turn the North was nukied is part of
    // the referee's scoring (the sim likewise evaluates the window
    // before clearing ippatsu); the win itself already stands on
    // the hand's own yaku. No pass furiten here either (frozen
    // divergence from the sim; plan section 4-10).
    json actOnNukiRon(const json& ev) {
        if (!useEv) return {{"type", "none"}};
        bool wasRonnable = false;
        if (evalRon(kNorth, DecisionWindow::NukiResponse, KanKind::Kakan, wasRonnable)) {
            return {{"type", "hora"},
                    {"actor", id},
                    {"target", ev.value("actor", -1)},
                    {"pai", "N"}};
        }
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
                    // Furiten binds the heuristic bot exactly as
                    // it binds the EV bot: a hand that has discarded
                    // any of its waits (or passed a win) may not
                    // ron. v0's shape-only looseness about yaku is
                    // frozen baseline behavior, but legality is not
                    // a heuristic choice (bug 9 / Codex trial
                    // finding 2: this path used to hora on a tile
                    // already in the bot's own river).
                    if (isFuriten(winningTiles(counts()))) {
                        return {{"type", "none"}};
                    }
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
        } else if (type == "end_game") {
            id = -1;
        } else if (type == "start_kyoku") {
            drawn.clear();
            riichi = riichiDeclared = pendingReach = false;
            kita = 0;
            oya = ev.value("oya", -1);
            // Defensive honba read (must-fix 1): json::value
            // would throw on a null field and abort the bot
            // before it could respond, where the baseline
            // ignored the field. Parse only a present,
            // non-negative integer; anything else leaves the
            // supply invalid (tracked, not fatal).
            honba = 0;
            honbaValid = false;
            if (ev.contains("honba") && ev["honba"].is_number_integer()) {
                const long long h = ev["honba"].get<long long>();
                if (h >= 0 && h <= 1000000) {
                    honba = static_cast<int>(h);
                    honbaValid = true;
                }
            }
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
            lastDrawRinshan = false;
            tempFuriten = riichiFuriten = false;
            for (int p = 0; p < 3; ++p) oppRiichi[p] = false, oppMelds[p] = 0;
            for (int& kans : kansBy) kans = 0;
            ownDahaiCount = ownDrawCount = 0;
            firstTurnClean = true;
            daburi = false;
            std::string marker = ev.value("dora_marker", "");
            int mi = tileIndex(marker);
            if (mi >= 0) {
                doraIndicators.push_back(mi);
                visible[mi]++;
            }
        } else if (type == "tsumo") {
            // Every draw consumes the shared wall pool: rinshan
            // draws are carved out of the live wall's tail (the
            // sim's drawable() shrinks on them too), so they
            // decrement wallLeft as well -- otherwise the
            // haitei/houtei boundary drifts one tile per kan or
            // nukidora (GPT P1-7, bot side).
            const bool wasRinshan = pendingRinshan;
            pendingRinshan = false;
            if (wallLeft > 0) wallLeft--;
            if (actor == id) {
                drawn = ev.value("pai", "");
                ownDrawCount++;
                lastDrawRinshan = wasRinshan;
                tempFuriten = false; // temporary furiten ends at our draw
            }
        } else if (type == "dahai") {
            addVisible(ev.value("pai", ""));
            if (actor == id) {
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
            if (actor >= 0 && actor < 3) ++kansBy[actor];
            // Same as pon: the called tile is already in `visible`
            // from its dahai event; only consumed tiles are new.
            if (ev.contains("consumed"))
                for (const auto& t : ev["consumed"]) addVisible(t.get<std::string>());
            if (actor >= 0 && actor < 3 && actor != id) oppMelds[actor]++;
            pendingRinshan = true;
            firstTurnClean = false;
        } else if (type == "ankan") {
            if (actor >= 0 && actor < 3) ++kansBy[actor];
            if (ev.contains("consumed"))
                for (const auto& t : ev["consumed"]) addVisible(t.get<std::string>());
            pendingRinshan = true;
            firstTurnClean = false;
        } else if (type == "kakan") {
            if (actor >= 0 && actor < 3) ++kansBy[actor];
            addVisible(ev.value("pai", ""));
            pendingRinshan = true;
            firstTurnClean = false;
        } else if (type == "dora") {
            const auto& marker = aliasedField(ev, "pai", "dora_marker");
            int idx = tileIndex(marker.get_ref<const std::string&>());
            if (idx >= 0) {
                doraIndicators.push_back(idx);
                visible[idx]++;
            }
        }
    }

    // Forward one event to the phase-1 public-information tracker.
    // Runs after apply() has consumed the event for the bot's own
    // state; the tracker is a pure observer in this phase. The
    // simulator emits reach_accepted only after the declaration
    // discard's ron window resolves without a ron (Majsoul order;
    // GPT audit P1-01), the same point at which a stream consumer
    // learns acceptance; either way the tracker never closes a
    // dahai window on reach_accepted, so a ron recorded later in
    // the stream still suppresses the pass. `dora` events are
    // transparent to the tracker and are not forwarded.
    void trackEvent(const json& ev) {
        const std::string type = ev.value("type", "");
        const int actor = ev.value("actor", -1);
        if (type == "start_kyoku") {
            pub.resetKyoku();
        } else if (type == "tsumo") {
            pub.onTsumo(actor);
        } else if (type == "dahai") {
            pub.onDahai(actor, tileIndex(ev.value("pai", "")));
        } else if (type == "reach") {
            pub.onReach(actor);
        } else if (type == "reach_accepted") {
            pub.onReachAccepted(actor);
        } else if (type == "nukidora") {
            pub.onNukidora(actor);
        } else if (type == "pon" || type == "chi" ||
                   type == "daiminkan") {
            pub.onCall(actor, CallKind::Open);
        } else if (type == "ankan") {
            pub.onCall(actor, CallKind::Ankan);
        } else if (type == "kakan") {
            pub.onCall(actor, CallKind::Kakan);
        } else if (type == "hora") {
            pub.onHora(actor, ev.value("target", -1));
        } else if (type == "ryukyoku" || type == "end_kyoku") {
            pub.onKyokuEnd();
        }
    }

    // A trailing dora announcement does not close a discard response window.
    json respond(const json& events) {
        if (id < 0) return {{"type", "none"}};
        auto lastEvent = events.rbegin();
        while (lastEvent != events.rend() && (*lastEvent)["type"] == "hora_scores")
            ++lastEvent;
        if (lastEvent == events.rend()) return {{"type", "none"}};
        auto window = lastEvent;
        while (window != events.rend() &&
               ((*window)["type"] == "dora" || (*window)["type"] == "hora_scores"))
            ++window;
        if (window != events.rend() && (*window)["type"] == "dahai" &&
            (*window)["actor"] != id)
            return actOnOthersDahai(*window);

        const json& last = *lastEvent;
        const std::string type = last.value("type", "");
        const int actor = last.value("actor", -1);
        if (type == "tsumo" && actor == id) return actOnTsumo();
        if (type == "reach" && actor == id && pendingReach) return actOnReachFollowUp();
        if (type == "kakan" && actor != id) return actOnKanRon(last, true);
        if (type == "ankan" && actor != id) return actOnKanRon(last, false);
        if (type == "nukidora" && actor != id) return actOnNukiRon(last);
        return {{"type", "none"}};
    }

    bool validateBatch(const json& events, KyokuPhase& nextPhase,
                       std::vector<std::string>& nextHand, TurnOrder& nextTurn,
                       OwnMelds& nextMelds) const {
        int seat = id;
        for (const auto& ev : events) {
            if (!validEvent(ev, seat)) return false;
            const auto& type = ev["type"];
            if (type == "none" || type == "hora_scores") continue;
            if (type == "start_game") {
                seat = ev["id"].get<int>();
                nextPhase = KyokuPhase::BetweenRounds;
            } else if (type == "start_kyoku") {
                // A new deal also resets replays that omit end_kyoku.
                const auto& hands = aliasedField(ev, "tehai", "tehais");
                nextHand = hands[seat].get<std::vector<std::string>>();
                nextPhase = KyokuPhase::Playing;
                nextTurn = {};
                nextTurn.actor = ev["oya"].get<int>();
                nextMelds = {};
            } else if (type == "end_game" || type == "end_kyoku") {
                if (type == "end_kyoku" && nextPhase == KyokuPhase::BetweenRounds)
                    return false;
                if (type == "end_game") seat = -1;
                nextPhase = KyokuPhase::BetweenRounds;
            } else if (type == "hora") {
                // Multiple ron records can settle the same round.
                if (nextPhase == KyokuPhase::BetweenRounds ||
                    (nextPhase == KyokuPhase::Settling &&
                     std::none_of(nextTurn.winners.begin(), nextTurn.winners.end(),
                                  [](bool won) { return won; })) ||
                    !nextTurn.advance(ev))
                    return false;
                nextPhase = KyokuPhase::Settling;
            } else {
                if (nextPhase != KyokuPhase::Playing || !nextTurn.advance(ev)) return false;
                if (type == "ryukyoku") nextPhase = KyokuPhase::Settling;
                if (ev.contains("actor") && ev["actor"] == seat &&
                    !updateOwnHand(nextHand, nextMelds, ev)) return false;
            }
        }
        return true;
    }

    json processBatch(const json& events) {
        auto nextPhase = phase;
        auto nextHand = hand;
        auto nextTurn = turn;
        auto nextMelds = ownMelds;
        if (!events.is_array() || !validateBatch(events, nextPhase, nextHand, nextTurn, nextMelds))
            return {{"type", "none"}};
        phase = nextPhase;
        turn = nextTurn;
        hand = std::move(nextHand);
        ownMelds = std::move(nextMelds);
        for (const auto& ev : events) {
            if (ev["type"] == "hora_scores") continue;
            apply(ev);
            trackEvent(ev);
        }
        return respond(events);
    }
};

} // namespace

int main(int argc, char** argv) {
    Bot bot;
    for (int i = 1; i < argc; i++) {
        if (std::string(argv[i]) == "--heuristic")
            bot.useEv = false;
        else if (std::string(argv[i]) == "--defense")
            bot.defense = true;
        else if (std::string(argv[i]) == "--defense-trace") {
            bot.defense = true;
            bot.defenseTrace = true;
        } else if (std::string(argv[i]) == "--common-turn-cap")
            bot.evParams.commonTurnCapEnabled = true;
        else if (std::string(argv[i]) == "--no-common-turn-cap")
            bot.evParams.commonTurnCapEnabled = false;
    }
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
        std::cout << bot.processBatch(events).dump() << std::endl;
    }
    if (bot.defense) {
        const DefenseCounters& dc = bot.defCounters;
        std::fprintf(
            stderr,
            "{\"type\":\"defense_counters\",\"decisions\":%ld,"
            "\"fallbacks\":%ld,\"changed_vs_a0\":%ld,"
            "\"changed_vs_raw_attack\":%ld,\"push\":%ld,"
            "\"safe_natural\":%ld,\"mawashi\":%ld,\"fold_like\":%ld,"
            "\"other_change\":%ld,\"shadow_changed\":%ld,"
            "\"top_ties\":%ld,\"invariant_violations\":%ld,"
            "\"riichi_scans\":%ld,\"riichi_declares\":%ld,"
            "\"riichi_candidate_eval_failures\":%ld,"
            "\"riichi_shadow_mode_changes\":%ld,"
            "\"riichi_shadow_tile_changes\":%ld,"
            "\"bypass_high_shanten\":%ld,\"ev_fallbacks\":%ld,"
            "\"nuki_decisions\":%ld,\"tsumogiri_decisions\":%ld}\n",
            dc.decisions, dc.fallbacks, dc.changedVsA0,
            dc.changedVsRawAttack, dc.labelPushUnchanged,
            dc.labelSafeNatural, dc.labelMawashi, dc.labelFoldLike,
            dc.labelOtherChange, dc.shadowChanged, dc.topTies,
            dc.invariantViolations, dc.riichiScans, dc.riichiDeclares,
            dc.riichiCandidateEvalFailures, dc.riichiShadowModeChanges,
            dc.riichiShadowTileChanges, dc.bypassHighShanten,
            dc.evFallbacks, dc.nukiDecisions, dc.tsumogiriDecisions);
    }
    return 0;
}

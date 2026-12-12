// Defense D1 phase 2 (docs/defense-v0-plan-2026-12-08.md section 4
// phase 2, spec V0.2): all-seats log replay, teacher-data (label)
// generation, and legality audit over the real mjai logs in
// ~/workspace/gokujan/logs.
//
// tools/calibrate.cpp is deliberately NOT reused: it tracks only
// the reviewed seat, keeps melds as tile counts without
// composition, samples post-discard states, and tracks furiten for
// the target seat only (plan section 2.3). This tool replays every
// seat with physical tiles (red fives separated) and full meld
// composition, snapshots the public state BEFORE every discard,
// and emits one teacher row per (discard decision x physical
// candidate tile), with per-opponent ground truth: was that
// opponent tenpai, would they legally ron this candidate (river /
// temporary / riichi furiten, yaku incl. situational yaku, both
// opponents evaluated independently so double ron is covered),
// and what they would be paid.
//
// Legality mirrors the simulator's authoritative paths
// (sim/engine.cpp evalWin / legalRon / kanRonLegal /
// notePassFuriten):
//   * ron legality = !furiten && scoreHand win; a situational
//     yaku (houtei on the last discard, chankan on a kakan) adds
//     +1 han on top of a scored win, or makes a bare win via
//     fuForCompleteHand when it is the only yaku.
//   * furiten = river (any shape wait in the seat's own discard
//     history) / temporary / riichi. Pass furiten is set only
//     when a ron window resolves with NO ron, for seats that
//     could legally have ronned (bug 4 semantics). Windows are
//     dahai, nukidora (plain ron; nuking North does NOT itself
//     create furiten -- developer ruling 2026-12-08) and
//     kakan/ankan (chankan / kokushi-only).
//   * ippatsu mirrors the sim: set at the declaration discard,
//     cleared for everyone on any pon/kan/nuki, cleared for the
//     declarer once their next discard's window has resolved.
// Public features come from the phase-1 PublicTracker
// (engine/defense.h) fed the same stream; the snapshot is taken
// before the dahai event is applied. Rows of one decision are
// buffered until its ron window resolves so the realized outcome
// (who actually ronned the actual discard) can be written into
// them; a window always resolves before the next decision point.
//
// Payment convention for ROWS: ron_points = paymentsFor().ron +
// honba_rate * honba (200 ranked / Gold room, 1000 tournament --
// the corpus logs' own deltas prove both rates), existing
// kyotaku EXCLUDED (spec section 4), ura dora NOT counted
// (unknowable counterfactually; plan 5(b)4 leaves the ura
// treatment to phase 3). The AUDIT of actual rons recomputes the
// payment WITH the hora record's ura_markers and compares
// against the recorded deltas exactly.
//
// Majsoul-truth adjustments: the phase-2 audit over the 48-log
// corpus (200 ron records) proved three scoring facts the
// then-current scoreHand did not implement, each pinned by
// exact payment deltas (docs/defense-phase2-labels-2026-12-09.md):
//   * ikkitsuukan and shousangen are missing yaku in score.cpp
//     (sanshoku doukou likewise; no corpus instance), and
//   * a nukied North ALSO counts as a dora tile whenever a
//     regular or ura indicator points at North (Majsoul scans
//     the nukied Norths for indicator dora, on top of the flat
//     nukidora bonus).
// In phase 2 the labeler added both on top of scoreHand so the
// labels carry the real game's payments. score.cpp has since
// been fixed (commit cf69e11), so evalRon now takes ordinary
// wins from scoreHand as-is; the labeler-side helpers
// (missingYakuBonus, nukiIndicatorDora via countDoraAll) remain
// ONLY for the situational-only fallback -- hands scoreHand
// rejects whose sole yaku is situational -- where the han is
// assembled by hand. (Codex verification of cf69e11, must-fix
// 1: the ordinary path double-counted both adjustments.)
//
// Usage:
//   defense_labels <logs-dir> <corpus-index.csv> <out-dir>
// Outputs in <out-dir>:
//   labels.jsonl   teacher rows (schema in
//                  docs/defense-phase2-labels-2026-12-09.md)
//   manifest.csv   game-level train/validation split manifest
// The audit report is printed to stdout. Exit status is nonzero
// when any audit gate fails (unexplained ron illegality, payment
// mismatch, score discontinuity, exactly-safe false positive,
// tile-conservation break, replay anomaly).

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "defense.h"
#include "ev.h"
#include "score.h"
#include "shanten.h"

using nlohmann::json;
using namespace sanma;

namespace {

// ---------------- small helpers ----------------

int tileOf(const json& e, const char* key) {
    return tileIndex(e.value(key, ""));
}
bool redOf(const json& e, const char* key) {
    return isRedFive(e.value(key, ""));
}

// Dora tile for an indicator tile (mirrors sim_types.h /
// score.cpp, incl. the sanma manzu 1m <-> 9m cycle).
int doraFromIndicator(int ind) {
    if (ind < 27) {
        const int suit = ind / 9, num = ind % 9;
        if (suit == 0 && num == 0) return 8; // 1m -> 9m
        return suit * 9 + (num + 1) % 9;
    }
    if (ind < 31) return 27 + (ind - 27 + 1) % 4;
    return 31 + (ind - 31 + 1) % 3;
}

// Shape waits of a closed part with melds fixed (mirrors
// sim_types.h shapeWaits; chiitoi/kokushi included when meldless).
std::vector<int> shapeWaitsLocal(const Counts& closed, int meldSets) {
    std::vector<int> waits;
    for (int t = 0; t < kTileTypes; ++t) {
        if (closed[t] >= 4) continue;
        Counts c = closed;
        c[t]++;
        const int s = meldSets == 0
                          ? shantenFast(c)
                          : shantenStandardFor(c, 4 - meldSets);
        if (s == -1) waits.push_back(t);
    }
    return waits;
}

uint64_t fnv1a(const std::string& s) {
    uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

std::string namesJson(const std::vector<std::string>& names) {
    std::string out = "[";
    for (size_t i = 0; i < names.size(); ++i) {
        if (i) out += ",";
        out += "\"" + names[i] + "\"";
    }
    return out + "]";
}
std::string typeNamesJson(const std::vector<int>& types) {
    std::vector<std::string> n;
    for (int t : types) n.push_back(tileName(t));
    return namesJson(n);
}

// ---------------- replay state ----------------

struct PTile {
    int type = -1;
    bool red = false;
    int uid = -1;
};

struct MeldSt {
    MeldKind kind = MeldKind::Pon;
    std::vector<PTile> tiles; // called tile first for pon/daiminkan
    int fromHand = 0;         // tiles that came out of the hand
};

struct SeatSt {
    std::vector<PTile> hand; // closed physical tiles
    std::vector<MeldSt> melds;
    std::vector<std::string> riverHist; // tile names, in order,
                                        // called-away tiles included
    Counts riverCur{}; // tiles currently in the river (conservation)
    bool tempFuriten = false;
    bool riichiFuriten = false;
    bool riichiDeclared = false; // declaration discard made
    bool dblRiichi = false;
    bool ippatsuOpen = false;
    bool ippatsuClearPending = false; // drew while ippatsuOpen
    int draws = 0;
    int drawnUid = -1;   // physical tile of the latest draw
    int kuikaeType = -1; // ponned tile type barred from the next cut
};

struct Anomaly {
    std::string review;
    int eventIndex;
    std::string kind;
    std::string detail;
};

struct RonEval {
    bool legal = false;
    int han = 0;
    int fu = 0;
    int ronPoints = 0; // incl. honba, excl. kyotaku
};

enum class Sit { None, Houtei, Chankan };

struct Window {
    bool open = false;
    int source = -1; // discarder / nukier / kan declarer
    int tileType = -1;
    bool tileRed = false;
    Sit sit = Sit::None;
    enum Kind { Dahai, Nuki, Kakan, Ankan } kind = Dahai;
    int eventIndex = -1;
    long decisionId = -1; // Dahai windows only
    std::vector<int> winners;
};

struct KyokuSt {
    int oya = 0;
    int roundWind = 27;
    int honba = 0;
    int pool = 0; // kyotaku sticks currently on the table
    std::array<int, 3> scores{};
    std::array<SeatSt, 3> seats{};
    std::vector<int> indicators; // dora indicator tile types
    Counts pubCounts{};          // every publicly known tile
    int tsumoCount = 0;
    int callsMade = 0;
    bool reachPending[3] = {};
    int nextUid = 0;
    Window window;
};

struct Stats {
    long decisions = 0;
    long rows = 0;
    long decisionsTenpaiOpp = 0;
    long decisionsThreat = 0;
    long decisionsOppRiichi = 0;
    long decisionsOppRiichiDecl = 0;
    long oppSlots = 0;       // decision x opponent
    long oppTenpaiSlots = 0; // of those, opponent tenpai
    long labelPositives = 0; // row x opponent with legal_ron
    long rowOppSlots = 0;    // row x opponent total
    long ronHoraRecords = 0;
    long ronnedDecisions = 0;
    long doubleRonWindows = 0;
    long tsumoHoraRecords = 0;
    long exactSafePositives = 0; // legal_ron && exactly_safe (gate: 0)
    long kyokus = 0;
    // Closure-2 direct meld audit (GPT reaudit item 6): at every
    // decision snapshot, the meld list this replay writes into
    // the label rows is cross-checked against the PublicTracker
    // fed the same stream (see emitDecision).
    long meldChecks = 0;          // decision x opponent snapshots
    long meldMismatches = 0;      // count or open-count disagreements
    long meldChecksWithMelds = 0; // of the checks, tracker meldCount > 0
    long meldChecksWithNuki = 0;  // of the checks, tracker nukiCount > 0
};

struct Replay {
    std::string review;
    int honbaRate = 200; // ron honba charge per honba; tournament
                         // games in the corpus play 1000 (plan 2.4)
    KyokuSt k;
    PublicTracker tracker;
    Stats* stats = nullptr;
    std::vector<Anomaly>* anomalies = nullptr;
    std::ofstream* rowsOut = nullptr;
    std::ofstream* featsOut = nullptr;
    long nextDecisionId = 0;
    int kyokuIndex = -1;
    bool scoresInit = false;
    // Rows of the decision whose window is still open (at most
    // one decision is ever buffered: its window resolves before
    // the next decision point).
    std::vector<std::string> rowBuffer;
    long bufferedDecision = -1;
    // Phase-3 sidecar: the pubCounts snapshot of the buffered
    // decision, formatted as one features.jsonl line and written
    // when the rows flush (the snapshot is taken at exactly the
    // program point where the rows are built, so the two outputs
    // cannot disagree). labels.jsonl itself is untouched by this.
    std::string bufferedFeat;

    void anomaly(int eventIndex, const std::string& kind,
                 const std::string& detail) {
        anomalies->push_back({review, eventIndex, kind, detail});
    }

    // ---------- hand accessors ----------
    Counts closedCounts(int q) const {
        Counts c{};
        for (const auto& t : k.seats[q].hand) c[t.type]++;
        return c;
    }
    int redsClosed(int q) const {
        int n = 0;
        for (const auto& t : k.seats[q].hand) n += t.red ? 1 : 0;
        return n;
    }
    int redsMelds(int q) const {
        int n = 0;
        for (const auto& m : k.seats[q].melds)
            for (const auto& t : m.tiles) n += t.red ? 1 : 0;
        return n;
    }
    std::vector<Meld> scoreMelds(int q) const {
        std::vector<Meld> out;
        for (const auto& m : k.seats[q].melds) {
            Meld sm;
            sm.kind = m.kind;
            for (const auto& t : m.tiles) sm.tiles.push_back(t.type);
            out.push_back(sm);
        }
        return out;
    }
    bool tenpaiShape(int q) const {
        return !shapeWaitsLocal(closedCounts(q),
                                (int)k.seats[q].melds.size())
                    .empty();
    }

    // ---------- furiten / ron legality (sim mirrors) ----------
    bool furiten(int q) const {
        const SeatSt& s = k.seats[q];
        if (s.tempFuriten || s.riichiFuriten) return true;
        const auto waits =
            shapeWaitsLocal(closedCounts(q), (int)s.melds.size());
        const Counts& river = tracker.info().seats[q].discardCounts;
        for (int t : waits)
            if (river[t] > 0) return true;
        return false;
    }

    ScoreContext ronCtx(int q, bool useUra,
                        const std::vector<int>& uraInds) const {
        ScoreContext ctx;
        ctx.seatWind = 27 + ((q - k.oya + 3) % 3);
        ctx.roundWind = k.roundWind;
        ctx.tsumo = false;
        ctx.riichi = k.seats[q].riichiDeclared
                         ? (k.seats[q].dblRiichi ? 2 : 1)
                         : 0;
        ctx.ippatsu = k.seats[q].ippatsuOpen;
        ctx.doraIndicators = k.indicators;
        if (useUra) ctx.uraIndicators = uraInds;
        ctx.nukidora = tracker.info().seats[q].nukiCount;
        ctx.redFives = redsClosed(q) + redsMelds(q);
        return ctx;
    }

    int countDoraAll(int q, const Counts& full, int redFives,
                     bool useUra,
                     const std::vector<int>& uraInds) const {
        int n = 0;
        for (int ind : k.indicators) n += full[doraFromIndicator(ind)];
        if (useUra && k.seats[q].riichiDeclared)
            for (int ind : uraInds) n += full[doraFromIndicator(ind)];
        return n + redFives + tracker.info().seats[q].nukiCount +
               nukiIndicatorDora(q, useUra, uraInds);
    }

    // Extra dora from nukied Norths under indicators pointing at
    // North (regular indicators always; ura only when the winner
    // declared riichi and ura are revealed for this evaluation).
    // Corpus-proven Majsoul behavior. Used by countDoraAll for
    // the situational-only fallback; scoreHand's countDora now
    // implements the same stacking for scored wins (cf69e11).
    int nukiIndicatorDora(int q, bool useUra,
                          const std::vector<int>& uraInds) const {
        int per = 0;
        for (int ind : k.indicators)
            if (doraFromIndicator(ind) == 30) ++per;
        if (useUra && k.seats[q].riichiDeclared)
            for (int ind : uraInds)
                if (doraFromIndicator(ind) == 30) ++per;
        return per * tracker.info().seats[q].nukiCount;
    }

    // Han from ikkitsuukan, shousangen, sanshoku doukou, taken
    // as the maximum over all decompositions of the completed
    // hand (Majsoul scores the best decomposition). 0 when the
    // hand is not complete or no decomposition carries one.
    // Meld groups are triplet-family in sanma (no chi) and enter
    // as fixed sets; the straight of an ittsu therefore always
    // lies in the closed part. Since cf69e11 scoreHand scores
    // these yaku itself; this helper now feeds only the
    // situational-only fallback in evalRon (and its > 0 test
    // there), never the ordinary scoreHand-success path.
    int missingYakuBonus(const Counts& closed, int winTile,
                         const std::vector<Meld>& melds) const {
        Counts full = closed;
        full[winTile]++;
        std::vector<std::pair<int, bool>> sets; // (base, isTriplet)
        bool menzen = true;
        for (const auto& m : melds) {
            if (m.tiles.empty()) continue;
            sets.push_back({m.tiles[0], true});
            if (m.kind != MeldKind::Ankan) menzen = false;
        }
        int best = 0;
        std::function<void(Counts&, int)> rec = [&](Counts& c,
                                                    int pairTile) {
            int t = -1;
            for (int i = 0; i < kTileTypes; ++i)
                if (c[i] > 0) {
                    t = i;
                    break;
                }
            if (t < 0) {
                if (pairTile < 0 || (int)sets.size() != 4) return;
                int bonus = 0;
                for (int base : {9, 18}) { // ittsu: pinzu / souzu
                    bool ok = true;
                    for (int off : {0, 3, 6}) {
                        bool found = false;
                        for (const auto& s : sets)
                            if (!s.second && s.first == base + off)
                                found = true;
                        if (!found) ok = false;
                    }
                    if (ok) bonus += menzen ? 2 : 1;
                }
                int dragTrip = 0;
                for (const auto& s : sets)
                    if (s.second && s.first >= 31) ++dragTrip;
                if (dragTrip == 2 && pairTile >= 31)
                    bonus += 2; // shousangen
                for (int r : {0, 8}) { // sanshoku doukou (1m / 9m)
                    bool ok = true;
                    for (int tile : {r, 9 + r, 18 + r}) {
                        bool found = false;
                        for (const auto& s : sets)
                            if (s.second && s.first == tile)
                                found = true;
                        if (!found) ok = false;
                    }
                    if (ok) bonus += 2;
                }
                if (bonus > best) best = bonus;
                return;
            }
            if (pairTile < 0 && c[t] >= 2) { // pair
                c[t] -= 2;
                rec(c, t);
                c[t] += 2;
            }
            if (c[t] >= 3) { // triplet
                c[t] -= 3;
                sets.push_back({t, true});
                rec(c, pairTile);
                sets.pop_back();
                c[t] += 3;
            }
            if (t < 27 && t % 9 <= 6 && c[t + 1] > 0 && c[t + 2] > 0) {
                c[t]--;
                c[t + 1]--;
                c[t + 2]--;
                sets.push_back({t, false});
                rec(c, pairTile);
                sets.pop_back();
                c[t]++;
                c[t + 1]++;
                c[t + 2]++;
            }
        };
        Counts c = full;
        rec(c, -1);
        return best;
    }

    // Mirrors sim evalWin's ron path (+ legalRon furiten gate).
    RonEval evalRon(int q, int tileType, bool tileRed, Sit sit,
                    bool useUra,
                    const std::vector<int>& uraInds) const {
        RonEval re;
        if (furiten(q)) return re;
        ScoreContext ctx = ronCtx(q, useUra, uraInds);
        ctx.redFives += tileRed ? 1 : 0;
        const Counts closed = closedCounts(q);
        const std::vector<Meld> melds = scoreMelds(q);
        const bool dealer = (q == k.oya);
        ScoreResult sr = scoreHand(closed, melds, tileType, ctx);
        const int bonus = missingYakuBonus(closed, tileType, melds);
        if (sr.win) {
            re.legal = true;
            re.fu = sr.fu;
            if (sr.yakuman > 0) {
                // Pattern yakuman: dora adjustments do not stack;
                // payment is fixed by the pattern.
                re.han = sr.han;
                Payments pay = paymentsFor(sr.han, sr.fu, dealer,
                                           false, sr.yakuman);
                re.ronPoints = pay.ron + honbaRate * k.honba;
                return re;
            }
            // scoreHand (fixed in cf69e11) already carries the
            // ittsu / shousangen / doukou han and the nukied-North
            // indicator stacking; adding the labeler's legacy
            // bonus / nukiInd here again would double-count them
            // (Codex verification of cf69e11, must-fix 1). The
            // helpers below remain only for the situational-only
            // fallback, where scoreHand rejects the hand.
            re.han = sr.han;
            if (sit != Sit::None) re.han += 1;
            Payments pay =
                paymentsFor(re.han, sr.fu, dealer, false, 0);
            re.ronPoints = pay.ron + honbaRate * k.honba;
            return re;
        }
        if (sit != Sit::None || bonus > 0) {
            const int fu =
                fuForCompleteHand(closed, melds, tileType, ctx);
            if (fu > 0) {
                Counts full = closed;
                for (const auto& m : melds)
                    for (int t : m.tiles) full[t]++;
                full[tileType]++;
                re.legal = true;
                re.fu = fu;
                re.han = bonus + (sit != Sit::None ? 1 : 0) +
                         countDoraAll(q, full, ctx.redFives,
                                      useUra, uraInds);
                Payments pay =
                    paymentsFor(re.han, fu, dealer, false, 0);
                re.ronPoints = pay.ron + honbaRate * k.honba;
            }
        }
        return re;
    }

    // Ankan chankan: kokushi only (mirrors sim kanRonLegal).
    RonEval evalAnkanRon(int q, int tileType, bool tileRed) const {
        RonEval re;
        if (furiten(q)) return re;
        ScoreContext ctx = ronCtx(q, false, {});
        ctx.ippatsu = false; // ippatsu never applies to a yakuman
        ctx.redFives += tileRed ? 1 : 0;
        ScoreResult sr = scoreHand(closedCounts(q), scoreMelds(q),
                                    tileType, ctx);
        if (sr.win && sr.yakuman > 0)
            for (const auto& y : sr.yaku)
                if (y.name.rfind("kokushi", 0) == 0) {
                    re.legal = true;
                    re.han = sr.han;
                    re.fu = sr.fu;
                    Payments pay = paymentsFor(sr.han, sr.fu,
                                               q == k.oya, false,
                                               sr.yakuman);
                    re.ronPoints = pay.ron + honbaRate * k.honba;
                    return re;
                }
        return re;
    }

    RonEval evalWindowRon(int q, const Window& w, bool useUra = false,
                          const std::vector<int>& uraInds = {}) const {
        if (w.kind == Window::Ankan)
            return evalAnkanRon(q, w.tileType, w.tileRed);
        return evalRon(q, w.tileType, w.tileRed, w.sit, useUra,
                       uraInds);
    }

    // Diagnostic breakdown of a ron evaluation (audit anomalies):
    // yaku names + dora split as scoreHand saw them.
    std::string ronBreakdown(int q, int tileType, bool tileRed,
                             bool useUra,
                             const std::vector<int>& uraInds) const {
        ScoreContext ctx = ronCtx(q, useUra, uraInds);
        ctx.redFives += tileRed ? 1 : 0;
        ScoreResult sr = scoreHand(closedCounts(q), scoreMelds(q),
                                    tileType, ctx);
        std::ostringstream s;
        s << "win=" << (sr.win ? 1 : 0) << " han=" << sr.han
          << " fu=" << sr.fu << " yaku=[";
        for (size_t i = 0; i < sr.yaku.size(); ++i) {
            if (i) s << ",";
            s << sr.yaku[i].name << ":" << sr.yaku[i].han;
        }
        s << "] dora=" << sr.dora << " aka=" << sr.akadora
          << " nuki=" << sr.nukidora
          << " hand_nuki=" << tracker.info().seats[q].nukiCount
          << " indicators=" << k.indicators.size()
          << " ura=" << (useUra ? uraInds.size() : 0)
          << " riichi_ctx=" << ctx.riichi
          << " ippatsu=" << (ctx.ippatsu ? 1 : 0)
          << " dealer=" << (q == k.oya ? 1 : 0)
          << " win_tile=" << tileName(tileType) << " inds=[";
        for (size_t i = 0; i < k.indicators.size(); ++i) {
            if (i) s << ",";
            s << tileName(k.indicators[i]) << "->"
              << tileName(doraFromIndicator(k.indicators[i]));
        }
        s << "] closed=[";
        const Counts cc = closedCounts(q);
        bool first = true;
        for (int t = 0; t < kTileTypes; ++t)
            for (int n = 0; n < cc[t]; ++n) {
                if (!first) s << ",";
                first = false;
                s << tileName(t);
            }
        s << "] melds=[";
        first = true;
        for (const auto& m : k.seats[q].melds) {
            if (!first) s << ";";
            first = false;
            s << (m.kind == MeldKind::Pon        ? "pon:"
                  : m.kind == MeldKind::Ankan    ? "ankan:"
                  : m.kind == MeldKind::Kakan    ? "kakan:"
                                                  : "daiminkan:");
            for (size_t i = 0; i < m.tiles.size(); ++i) {
                if (i) s << ",";
                s << tileName(m.tiles[i].type)
                  << (m.tiles[i].red ? "r" : "");
            }
        }
        s << "] adj_bonus="
          << missingYakuBonus(closedCounts(q), tileType, scoreMelds(q))
          << " nuki_ind_dora="
          << nukiIndicatorDora(q, useUra, uraInds);
        return s.str();
    }

    // ---------- row buffer ----------
    void flushRows(const std::vector<int>& winners) {
        if (rowBuffer.empty()) return;
        std::string out = "[";
        for (size_t i = 0; i < winners.size(); ++i) {
            if (i) out += ",";
            out += std::to_string(winners[i]);
        }
        out += "]";
        for (auto& row : rowBuffer) {
            const size_t pos = row.find("__OUTCOME__");
            if (pos != std::string::npos)
                row.replace(pos, std::strlen("__OUTCOME__"), out);
            (*rowsOut) << row << "\n";
        }
        rowBuffer.clear();
        bufferedDecision = -1;
        if (featsOut && !bufferedFeat.empty())
            (*featsOut) << bufferedFeat << "\n";
        bufferedFeat.clear();
    }

    // ---------- window handling ----------
    // Close the open ron window. When it resolved with no ron,
    // seats that could legally have ronned take pass furiten
    // (sim notePassFuriten semantics, all window kinds). Must be
    // called BEFORE the resolving event's own state changes are
    // applied (a draw clears the drawer's temporary furiten only
    // after the pass has been recorded, exactly as in the sim).
    void closeWindow() {
        Window& w = k.window;
        if (!w.open) return;
        if (w.winners.empty()) {
            for (int d = 1; d <= 2; ++d) {
                const int q = (w.source + d) % 3;
                if (evalWindowRon(q, w).legal) {
                    if (k.seats[q].riichiDeclared)
                        k.seats[q].riichiFuriten = true;
                    else
                        k.seats[q].tempFuriten = true;
                }
            }
        }
        if (w.kind == Window::Dahai) {
            if (bufferedDecision == w.decisionId)
                flushRows(w.winners);
            if (k.seats[w.source].ippatsuClearPending) {
                k.seats[w.source].ippatsuOpen = false;
                k.seats[w.source].ippatsuClearPending = false;
            }
        }
        w.open = false;
        w.winners.clear();
    }

    void clearAllIppatsu() {
        for (auto& s : k.seats) {
            s.ippatsuOpen = false;
            s.ippatsuClearPending = false;
        }
    }

    void openWindow(Window::Kind kind, int source, int tileType,
                    bool tileRed, Sit sit, int eventIndex,
                    long decisionId = -1) {
        if (k.window.open)
            anomaly(eventIndex, "window_overlap",
                    "new window opened while one was open");
        k.window = Window{};
        k.window.open = true;
        k.window.kind = kind;
        k.window.source = source;
        k.window.tileType = tileType;
        k.window.tileRed = tileRed;
        k.window.sit = sit;
        k.window.eventIndex = eventIndex;
        k.window.decisionId = decisionId;
    }

    // ---------- tile removal ----------
    // Remove one tile matching type+red (preferring uid when >= 0).
    // Returns the removed tile's uid, or -1 (anomaly recorded).
    int removeFromHand(int q, int type, bool red, int uid,
                       int eventIndex, const char* what) {
        auto& hand = k.seats[q].hand;
        int fallback = -1;
        for (int i = 0; i < (int)hand.size(); ++i) {
            if (hand[i].type != type) continue;
            if (uid >= 0 && hand[i].uid == uid) {
                const int u = hand[i].uid;
                hand.erase(hand.begin() + i);
                return u;
            }
            if (hand[i].red == red && fallback < 0) fallback = i;
        }
        if (fallback >= 0) {
            const int u = hand[fallback].uid;
            hand.erase(hand.begin() + fallback);
            return u;
        }
        anomaly(eventIndex, "tile_not_in_hand",
                std::string(what) + ": seat " + std::to_string(q) +
                    " tile " + tileName(type));
        return -1;
    }

    // ---------- decision point ----------
    void emitDecision(int actor, const json& ev, int eventIndex) {
        const PublicInfo& info = tracker.info();
        const SeatSt& self = k.seats[actor];
        const long decisionId = nextDecisionId++;
        stats->decisions++;
        const int remaining = 54 - k.tsumoCount;
        const Sit sit = remaining == 0 ? Sit::Houtei : Sit::None;
        const bool isDecl = k.reachPending[actor];
        const bool tsumogiriActual = ev.value("tsumogiri", false);
        const int actualType = tileOf(ev, "pai");
        const bool actualRed = redOf(ev, "pai");

        // Per-opponent state shared by all candidate rows.
        struct OppSnap {
            int seat;
            bool tenpai;
            std::string jsonHead; // everything except the labels
        };
        std::vector<OppSnap> opps;
        int tenpaiOpps = 0;
        bool threat = false, oppRiichi = false, oppRiichiDecl = false;
        for (int d = 1; d <= 2; ++d) {
            const int q = (actor + d) % 3;
            const SeatPublicInfo& pi = info.seats[q];
            // Closure-2 direct meld audit (GPT reaudit item 6):
            // the meld list serialized into the label rows below
            // is this replay's OWN seat state, while the phase-3
            // fit also trusts the PublicTracker's counts of the
            // same stream. Bind the two representations at
            // exactly this snapshot: list size == tracker
            // meldCount, and the open-kind count (pon / chi /
            // daiminkan / kakan -- a kakan entry IS the converted
            // pon; ankan is closed; nukidora is a meld in
            // neither representation) == tracker openMeldCount.
            // A disagreement is an anomaly and fails the run.
            {
                const auto& ownMelds = k.seats[q].melds;
                int openKinds = 0;
                for (const auto& m : ownMelds)
                    if (m.kind != MeldKind::Ankan) ++openKinds;
                stats->meldChecks++;
                if (pi.meldCount > 0) stats->meldChecksWithMelds++;
                if (pi.nukiCount > 0) stats->meldChecksWithNuki++;
                if ((int)ownMelds.size() != pi.meldCount) {
                    stats->meldMismatches++;
                    anomaly(eventIndex, "meld_count_mismatch",
                            "seat " + std::to_string(q) +
                                ": label melds " +
                                std::to_string(ownMelds.size()) +
                                " vs tracker meldCount " +
                                std::to_string(pi.meldCount));
                }
                if (openKinds != pi.openMeldCount) {
                    stats->meldMismatches++;
                    anomaly(eventIndex, "open_meld_count_mismatch",
                            "seat " + std::to_string(q) +
                                ": label open melds " +
                                std::to_string(openKinds) +
                                " vs tracker openMeldCount " +
                                std::to_string(pi.openMeldCount));
                }
            }
            OppSnap os;
            os.seat = q;
            os.tenpai = tenpaiShape(q);
            if (os.tenpai) tenpaiOpps++;
            stats->oppSlots++;
            if (os.tenpai) stats->oppTenpaiSlots++;
            if (pi.riichi || pi.meldCount >= 2) threat = true;
            if (pi.riichi) oppRiichi = true;
            if (pi.riichiDeclared) oppRiichiDecl = true;
            std::ostringstream h;
            h << "{\"seat\":" << q << ",\"draws\":" << k.seats[q].draws
              << ",\"dahai_count\":" << pi.dahaiCount << ",\"riichi\":"
              << (pi.riichi ? "true" : "false") << ",\"dbl_riichi\":"
              << (k.seats[q].dblRiichi ? "true" : "false")
              << ",\"decl_tile\":";
            if (pi.riichiDeclTile >= 0)
                h << "\"" << tileName(pi.riichiDeclTile) << "\"";
            else
                h << "null";
            h << ",\"decl_ordinal\":" << pi.riichiDeclOrdinal
              << ",\"nuki_count\":" << pi.nukiCount << ",\"melds\":[";
            bool firstM = true;
            for (const auto& m : k.seats[q].melds) {
                if (!firstM) h << ",";
                firstM = false;
                const char* kn = m.kind == MeldKind::Pon      ? "pon"
                                 : m.kind == MeldKind::Chi    ? "chi"
                                 : m.kind == MeldKind::Ankan  ? "ankan"
                                 : m.kind == MeldKind::Kakan  ? "kakan"
                                                              : "daiminkan";
                h << "{\"kind\":\"" << kn << "\",\"tiles\":[";
                for (size_t i = 0; i < m.tiles.size(); ++i) {
                    if (i) h << ",";
                    h << "\""
                      << (m.tiles[i].red
                              ? tileName(m.tiles[i].type) + "r"
                              : tileName(m.tiles[i].type))
                      << "\"";
                }
                h << "]}";
            }
            h << "],\"river\":" << namesJson(k.seats[q].riverHist)
              << ",\"passed\":[";
            bool firstP = true;
            for (int t = 0; t < kTileTypes; ++t)
                if (pi.passedAfterRiichi[t]) {
                    if (!firstP) h << ",";
                    firstP = false;
                    h << "\"" << tileName(t) << "\"";
                }
            h << "],\"tenpai\":" << (os.tenpai ? "true" : "false");
            os.jsonHead = h.str();
            opps.push_back(os);
        }
        if (tenpaiOpps > 0) stats->decisionsTenpaiOpp++;
        if (threat) stats->decisionsThreat++;
        if (oppRiichi) stats->decisionsOppRiichi++;
        if (oppRiichiDecl) stats->decisionsOppRiichiDecl++;

        // Candidate physical tiles.
        std::vector<PTile> cands;
        if (info.seats[actor].riichi) {
            // Post-riichi: only the drawn physical tile (tsumogiri).
            for (const auto& t : self.hand)
                if (t.uid == self.drawnUid) cands.push_back(t);
            if (cands.empty())
                anomaly(eventIndex, "riichi_no_drawn_tile",
                        "seat " + std::to_string(actor));
        } else {
            for (const auto& t : self.hand) {
                if (self.kuikaeType >= 0 && t.type == self.kuikaeType)
                    continue; // kuikae prohibition
                cands.push_back(t);
            }
        }
        // Mark the actual discard: the drawn tile when tsumogiri,
        // else the first candidate matching type+red.
        int actualIdx = -1;
        for (int i = 0; i < (int)cands.size(); ++i) {
            const bool match =
                tsumogiriActual
                    ? (cands[i].uid == self.drawnUid)
                    : (cands[i].type == actualType &&
                       cands[i].red == actualRed);
            if (match) {
                actualIdx = i;
                break;
            }
        }
        if (actualIdx < 0)
            anomaly(eventIndex, "actual_not_in_candidates",
                    "seat " + std::to_string(actor) + " tile " +
                        tileName(actualType));

        const Counts selfCounts = closedCounts(actor);
        std::ostringstream head;
        head << "{\"review_id\":\"" << review
             << "\",\"decision_id\":" << decisionId
             << ",\"kyoku_index\":" << kyokuIndex
             << ",\"event_index\":" << eventIndex << ",\"honba\":"
             << k.honba << ",\"oya\":" << k.oya
             << ",\"round_wind\":" << k.roundWind
             << ",\"discarder\":" << actor << ",\"scores\":["
             << k.scores[0] << "," << k.scores[1] << "," << k.scores[2]
             << "],\"kyotaku_pool\":" << k.pool
             << ",\"remaining_draws\":" << remaining << ",\"draws\":["
             << k.seats[0].draws << "," << k.seats[1].draws << ","
             << k.seats[2].draws << "],\"dora_indicators\":"
             << typeNamesJson(k.indicators) << ",\"discarder_riichi\":"
             << (info.seats[actor].riichi ? "true" : "false")
             << ",\"discarder_melds\":" << (int)self.melds.size()
             << ",\"is_riichi_declaration\":"
             << (isDecl ? "true" : "false") << ",\"tsumogiri\":"
             << (tsumogiriActual ? "true" : "false")
             << ",\"outcome_ron_by\":__OUTCOME__";
        const std::string headStr = head.str();

        if (!rowBuffer.empty())
            anomaly(eventIndex, "row_buffer_not_flushed",
                    "previous decision rows still buffered");
        bufferedDecision = decisionId;
        {
            std::ostringstream f;
            f << "{\"review_id\":\"" << review
              << "\",\"decision_id\":" << decisionId
              << ",\"honba_rate\":" << honbaRate << ",\"nuki\":["
              << tracker.info().seats[0].nukiCount << ","
              << tracker.info().seats[1].nukiCount << ","
              << tracker.info().seats[2].nukiCount << "],\"pub\":[";
            for (int t = 0; t < kTileTypes; ++t) {
                if (t) f << ",";
                f << k.pubCounts[t];
            }
            f << "],\"self\":[";
            for (int t = 0; t < kTileTypes; ++t) {
                if (t) f << ",";
                f << selfCounts[t];
            }
            f << "]}";
            bufferedFeat = f.str();
        }
        for (int ci = 0; ci < (int)cands.size(); ++ci) {
            const PTile& c = cands[ci];
            std::ostringstream row;
            row << headStr << ",\"tile\":\""
                << (c.red ? tileName(c.type) + "r" : tileName(c.type))
                << "\",\"tile_type\":" << c.type
                << ",\"red\":" << (c.red ? "true" : "false")
                << ",\"actual\":" << (ci == actualIdx ? "true" : "false")
                << ",\"opponents\":[";
            for (size_t oi = 0; oi < opps.size(); ++oi) {
                if (oi) row << ",";
                const int q = opps[oi].seat;
                const RonEval re =
                    evalRon(q, c.type, c.red, sit, false, {});
                const bool safe =
                    exactlySafeAgainst(info.seats[q], c.type);
                const int unseen =
                    4 - k.pubCounts[c.type] - selfCounts[c.type];
                if (re.legal) {
                    stats->labelPositives++;
                    if (safe) {
                        stats->exactSafePositives++;
                        anomaly(eventIndex, "exact_safe_positive",
                                "seat " + std::to_string(q) +
                                    " could ron exactly-safe tile " +
                                    tileName(c.type));
                    }
                }
                stats->rowOppSlots++;
                row << opps[oi].jsonHead << ",\"legal_ron\":"
                    << (re.legal ? "true" : "false")
                    << ",\"ron_points\":" << re.ronPoints
                    << ",\"ron_han\":" << re.han
                    << ",\"ron_fu\":" << re.fu << ",\"exactly_safe\":"
                    << (safe ? "true" : "false")
                    << ",\"unseen\":" << unseen << "}";
            }
            row << "]}";
            rowBuffer.push_back(row.str());
            stats->rows++;
        }
    }

    // ---------- kyoku lifecycle ----------
    void onStartKyoku(const json& ev, int eventIndex) {
        // Score / kyotaku continuity against the tracked state.
        if (scoresInit) {
            const auto& sc = ev["scores"];
            for (int q = 0; q < 3; ++q)
                if (sc[q].get<int>() != k.scores[q])
                    anomaly(eventIndex, "score_discontinuity",
                            "seat " + std::to_string(q) + " tracked " +
                                std::to_string(k.scores[q]) +
                                " recorded " +
                                std::to_string(sc[q].get<int>()));
            if (ev.value("kyotaku", 0) != k.pool)
                anomaly(eventIndex, "kyotaku_discontinuity",
                        "tracked pool " + std::to_string(k.pool) +
                            " recorded " +
                            std::to_string(ev.value("kyotaku", 0)));
        }
        if (k.window.open) closeWindow();
        flushRows({});
        k = KyokuSt{};
        tracker.resetKyoku();
        kyokuIndex++;
        stats->kyokus++;
        k.oya = ev.value("oya", 0);
        const std::string bakaze = ev.value("bakaze", "E");
        k.roundWind = bakaze == "S" ? 28 : bakaze == "W" ? 29 : 27;
        k.honba = ev.value("honba", 0);
        k.pool = ev.value("kyotaku", 0);
        const auto& sc = ev["scores"];
        for (int q = 0; q < 3; ++q) k.scores[q] = sc[q].get<int>();
        scoresInit = true;
        const int dm = tileIndex(ev.value("dora_marker", "?"));
        if (dm >= 0) {
            k.indicators.push_back(dm);
            k.pubCounts[dm]++;
        } else {
            anomaly(eventIndex, "bad_dora_marker", "start_kyoku");
        }
        // Majsoul-converted logs use "tehais"; sim-generated logs
        // (sim/engine.cpp) use "tehai". Accept both.
        const auto& tehais =
            ev.contains("tehais") ? ev["tehais"] : ev["tehai"];
        for (int q = 0; q < 3 && q < (int)tehais.size(); ++q) {
            for (const auto& ts : tehais[q]) {
                const std::string t = ts.get<std::string>();
                const int idx = tileIndex(t);
                if (idx < 0) {
                    anomaly(eventIndex, "bad_tehai_tile", t);
                    continue;
                }
                k.seats[q].hand.push_back(
                    PTile{idx, isRedFive(t), k.nextUid++});
            }
        }
    }

    void conservationCheck(int eventIndex) {
        long total = 0;
        for (int q = 0; q < 3; ++q) {
            total += (long)k.seats[q].hand.size();
            for (const auto& m : k.seats[q].melds)
                total += (long)m.tiles.size();
            for (int t = 0; t < kTileTypes; ++t)
                total += k.seats[q].riverCur[t];
            total += tracker.info().seats[q].nukiCount;
        }
        const long expect = 39 + k.tsumoCount;
        if (total != expect)
            anomaly(eventIndex, "tile_conservation",
                    "accounted " + std::to_string(total) +
                        " expected " + std::to_string(expect));
    }

    void applyDeltas(const json& ev) {
        if (!ev.contains("deltas")) return;
        const auto& d = ev["deltas"];
        for (int q = 0; q < 3 && q < (int)d.size(); ++q)
            k.scores[q] += d[q].get<int>();
    }

    // ---------- events ----------
    // Returns the number of EXTRA events consumed (double-ron
    // lookahead in hora handling).
    int onEvent(const std::vector<json>& events, int i) {
        const json& ev = events[i];
        const std::string type = ev.value("type", "");
        const int actor = ev.value("actor", -1);
        if (type == "start_kyoku") {
            onStartKyoku(ev, i);
            return 0;
        }
        if (type == "start_game" || type == "end_game") return 0;
        if (type == "tsumo") {
            if (k.window.open) {
                if (!k.window.winners.empty())
                    anomaly(i, "tsumo_after_ron",
                            "window ronned but a draw follows");
                closeWindow();
            }
            if (actor < 0 || actor >= 3) {
                anomaly(i, "bad_actor", "tsumo");
                return 0;
            }
            const int idx = tileOf(ev, "pai");
            if (idx < 0) {
                anomaly(i, "bad_tsumo_tile", ev.value("pai", ""));
                return 0;
            }
            SeatSt& s = k.seats[actor];
            const PTile pt{idx, redOf(ev, "pai"), k.nextUid++};
            s.hand.push_back(pt);
            s.drawnUid = pt.uid;
            s.draws++;
            k.tsumoCount++;
            s.tempFuriten = false;
            if (s.ippatsuOpen) s.ippatsuClearPending = true;
            tracker.onTsumo(actor);
            return 0;
        }
        if (type == "dahai") {
            if (actor < 0 || actor >= 3) {
                anomaly(i, "bad_actor", "dahai");
                return 0;
            }
            if (k.window.open) {
                anomaly(i, "dahai_with_open_window",
                        "previous window never resolved");
                closeWindow();
            }
            const int idx = tileOf(ev, "pai");
            if (idx < 0) {
                anomaly(i, "bad_dahai_tile", ev.value("pai", ""));
                return 0;
            }
            const bool red = redOf(ev, "pai");
            emitDecision(actor, ev, i);
            SeatSt& s = k.seats[actor];
            removeFromHand(actor, idx, red,
                           ev.value("tsumogiri", false) ? s.drawnUid
                                                         : -1,
                           i, "dahai");
            s.riverHist.push_back(ev.value("pai", ""));
            s.riverCur[idx]++;
            k.pubCounts[idx]++;
            tracker.onDahai(actor, idx);
            if (k.reachPending[actor]) {
                k.reachPending[actor] = false;
                s.riichiDeclared = true;
                s.dblRiichi =
                    tracker.info().seats[actor].dahaiCount == 1 &&
                    k.callsMade == 0;
                s.ippatsuOpen = true;
            }
            const int remaining = 54 - k.tsumoCount;
            openWindow(Window::Dahai, actor, idx, red,
                       remaining == 0 ? Sit::Houtei : Sit::None, i,
                       bufferedDecision);
            s.kuikaeType = -1;
            return 0;
        }
        if (type == "reach") {
            if (actor >= 0 && actor < 3) {
                k.reachPending[actor] = true;
                tracker.onReach(actor);
            }
            return 0;
        }
        if (type == "reach_accepted") {
            if (actor >= 0 && actor < 3) {
                tracker.onReachAccepted(actor);
                k.scores[actor] -= 1000;
                k.pool++;
            }
            return 0;
        }
        if (type == "pon" || type == "daiminkan") {
            if (actor < 0 || actor >= 3) {
                anomaly(i, "bad_actor", type);
                return 0;
            }
            if (k.window.open) closeWindow(); // resolved as passed
            const int target = ev.value("target", -1);
            const int idx = tileOf(ev, "pai");
            SeatSt& s = k.seats[actor];
            MeldSt m;
            m.kind = type == "pon" ? MeldKind::Pon
                                   : MeldKind::Daiminkan;
            m.tiles.push_back(PTile{idx, redOf(ev, "pai"), -1});
            if (target >= 0 && target < 3 && idx >= 0)
                k.seats[target].riverCur[idx]--;
            if (ev.contains("consumed"))
                for (const auto& cs : ev["consumed"]) {
                    const std::string t = cs.get<std::string>();
                    const int cidx = tileIndex(t);
                    if (cidx < 0) continue;
                    removeFromHand(actor, cidx, isRedFive(t), -1, i,
                                   type.c_str());
                    // Re-find the removed tile's red flag: consumed
                    // strings carry it directly.
                    m.tiles.push_back(PTile{cidx, isRedFive(t), -1});
                    k.pubCounts[cidx]++;
                    m.fromHand++;
                }
            s.melds.push_back(m);
            clearAllIppatsu();
            k.callsMade++;
            if (type == "pon") s.kuikaeType = idx;
            tracker.onCall(actor, CallKind::Open);
            return 0;
        }
        if (type == "ankan" || type == "kakan") {
            if (actor < 0 || actor >= 3) {
                anomaly(i, "bad_actor", type);
                return 0;
            }
            if (k.window.open) {
                anomaly(i, "kan_with_open_window", type);
                closeWindow();
            }
            SeatSt& s = k.seats[actor];
            int tileType = -1;
            bool anyRed = false;
            if (type == "ankan") {
                MeldSt m;
                m.kind = MeldKind::Ankan;
                if (ev.contains("consumed"))
                    for (const auto& cs : ev["consumed"]) {
                        const std::string t = cs.get<std::string>();
                        const int cidx = tileIndex(t);
                        if (cidx < 0) continue;
                        if (tileType < 0) tileType = cidx;
                        anyRed = anyRed || isRedFive(t);
                        removeFromHand(actor, cidx, isRedFive(t), -1,
                                       i, "ankan");
                        m.tiles.push_back(
                            PTile{cidx, isRedFive(t), -1});
                        k.pubCounts[cidx]++;
                        m.fromHand++;
                    }
                s.melds.push_back(m);
                tracker.onCall(actor, CallKind::Ankan);
            } else {
                tileType = tileOf(ev, "pai");
                anyRed = redOf(ev, "pai");
                removeFromHand(actor, tileType, anyRed, -1, i,
                               "kakan");
                bool found = false;
                for (auto& m : s.melds)
                    if (m.kind == MeldKind::Pon &&
                        !m.tiles.empty() &&
                        m.tiles[0].type == tileType) {
                        m.kind = MeldKind::Kakan;
                        m.tiles.push_back(
                            PTile{tileType, anyRed, -1});
                        m.fromHand++;
                        found = true;
                        break;
                    }
                if (!found)
                    anomaly(i, "kakan_without_pon",
                            "seat " + std::to_string(actor));
                if (tileType >= 0) k.pubCounts[tileType]++;
                tracker.onCall(actor, CallKind::Kakan);
            }
            clearAllIppatsu();
            k.callsMade++;
            if (tileType >= 0)
                openWindow(type == "ankan" ? Window::Ankan
                                           : Window::Kakan,
                           actor, tileType, anyRed,
                           type == "ankan" ? Sit::None : Sit::Chankan,
                           i);
            return 0;
        }
        if (type == "nukidora") {
            if (actor < 0 || actor >= 3) {
                anomaly(i, "bad_actor", "nukidora");
                return 0;
            }
            if (k.window.open) {
                anomaly(i, "nuki_with_open_window", "nukidora");
                closeWindow();
            }
            removeFromHand(actor, kNorth, false, -1, i, "nukidora");
            k.pubCounts[kNorth]++;
            tracker.onNukidora(actor);
            clearAllIppatsu();
            k.callsMade++;
            openWindow(Window::Nuki, actor, kNorth, false, Sit::None,
                       i);
            return 0;
        }
        if (type == "dora") {
            const int dm = tileIndex(ev.value("dora_marker", "?"));
            if (dm >= 0) {
                k.indicators.push_back(dm);
                k.pubCounts[dm]++;
            } else {
                anomaly(i, "bad_dora_marker", "dora");
            }
            return 0;
        }
        if (type == "hora") {
            const int target = ev.value("target", -1);
            if (actor == target) {
                stats->tsumoHoraRecords++;
                if (k.window.open)
                    anomaly(i, "tsumo_hora_with_open_window", "");
                applyDeltas(ev);
                k.pool = 0;
                return 0;
            }
            // Ron: group consecutive hora records on the same
            // target (double ron) and audit them together.
            int extra = 0;
            std::vector<const json*> group{&ev};
            while (i + extra + 1 < (int)events.size()) {
                const json& nx = events[i + extra + 1];
                if (nx.value("type", "") == "hora" &&
                    nx.value("actor", -1) !=
                        nx.value("target", -2) &&
                    nx.value("target", -1) == target) {
                    group.push_back(&nx);
                    ++extra;
                } else
                    break;
            }
            auditRonGroup(group, target, i);
            for (const json* h : group) applyDeltas(*h);
            k.pool = 0;
            return (int)group.size() - 1;
        }
        if (type == "ryukyoku") {
            if (k.window.open) closeWindow();
            applyDeltas(ev);
            tracker.onKyokuEnd();
            return 0;
        }
        if (type == "end_kyoku") {
            if (k.window.open) closeWindow();
            flushRows({});
            conservationCheck(i);
            tracker.onKyokuEnd();
            return 0;
        }
        return 0;
    }

    // Audit one ron group (1 or 2 hora records sharing a target)
    // against the open window: legality + exact payments.
    void auditRonGroup(const std::vector<const json*>& group,
                       int target, int eventIndex) {
        stats->ronHoraRecords += (long)group.size();
        Window& w = k.window;
        if (!w.open || w.source != target) {
            anomaly(eventIndex, "ron_without_window",
                    "target " + std::to_string(target));
            return;
        }
        if (w.kind == Window::Dahai) stats->ronnedDecisions++;
        if (group.size() > 1) stats->doubleRonWindows++;
        // Kyotaku taker: nearest winner in turn order.
        int taker = -1;
        for (int d = 1; d <= 2 && taker < 0; ++d) {
            const int cand = (target + d) % 3;
            for (const json* h : group)
                if (h->value("actor", -1) == cand) taker = cand;
        }
        const int poolBefore = k.pool;
        for (const json* h : group) {
            const int winner = h->value("actor", -1);
            std::vector<int> ura;
            if (h->contains("ura_markers"))
                for (const auto& um : (*h)["ura_markers"]) {
                    const int uidx = tileIndex(um.get<std::string>());
                    if (uidx >= 0) ura.push_back(uidx);
                }
            const RonEval re =
                evalWindowRon(winner, w, true, ura);
            if (std::getenv("DL_DEBUG_HORA")) {
                std::string ds;
                if (h->contains("deltas"))
                    for (const auto& dv : (*h)["deltas"])
                        ds += std::to_string(dv.get<int>()) + ",";
                std::fprintf(
                    stderr, "HORA %s @%d w=%d pts=%d deltas=%s %s\n",
                    review.c_str(), eventIndex, winner, re.ronPoints,
                    ds.c_str(),
                    ronBreakdown(winner, w.tileType, w.tileRed, true,
                                 ura)
                        .c_str());
            }
            if (!re.legal) {
                anomaly(eventIndex, "ron_not_predicted_legal",
                        "winner " + std::to_string(winner) +
                            " tile " + tileName(w.tileType) + " " +
                            ronBreakdown(winner, w.tileType,
                                         w.tileRed, true, ura));
                continue;
            }
            w.winners.push_back(winner);
            if (!h->contains("deltas")) {
                anomaly(eventIndex, "hora_without_deltas", "");
                continue;
            }
            const auto& d = (*h)["deltas"];
            const int expectWinner =
                re.ronPoints + (winner == taker ? 1000 * poolBefore
                                                : 0);
            if (d[winner].get<int>() != expectWinner)
                anomaly(eventIndex, "ron_payment_mismatch",
                        "winner " + std::to_string(winner) +
                            " predicted " +
                            std::to_string(expectWinner) +
                            " recorded " +
                            std::to_string(d[winner].get<int>()) +
                            " honba=" + std::to_string(k.honba) +
                            " pool=" + std::to_string(poolBefore) +
                            " " +
                            ronBreakdown(winner, w.tileType,
                                         w.tileRed, true, ura));
            if (d[target].get<int>() != -re.ronPoints)
                anomaly(eventIndex, "ron_payment_mismatch",
                        "discarder " + std::to_string(target) +
                            " predicted " +
                            std::to_string(-re.ronPoints) + " recorded " +
                            std::to_string(d[target].get<int>()));
            for (int q = 0; q < 3; ++q) {
                if (q == winner || q == target) continue;
                if (d[q].get<int>() != 0)
                    anomaly(eventIndex, "ron_payment_mismatch",
                            "bystander " + std::to_string(q) +
                                " delta " +
                                std::to_string(d[q].get<int>()));
            }
        }
    }
};

// ---------------- file driver ----------------

struct IndexEntry {
    std::string rulesTag;
    std::string platform;
};

struct FileOutcome {
    std::string review;
    long decisions = 0;
    long kyokus = 0;
    long decisionsTenpaiOpp = 0;
    long decisionsThreat = 0;
    long rows = 0;
    long labelPositives = 0;
    long ronHoraRecords = 0;
    long meldChecks = 0;     // closure-2 meld audit (delta of Stats)
    long meldMismatches = 0; // closure-2 meld audit (delta of Stats)
    int honbaRate = 200; // ron honba charge used for this file
    std::string streamHash; // hex, event stream excl. review_meta
};

FileOutcome runFile(const std::string& path,
                    const std::string& reviewFallback, int honbaRate,
                    Stats& stats, std::vector<Anomaly>& anomalies,
                    std::ofstream& rowsOut, std::ofstream& featsOut) {
    FileOutcome fo;
    fo.review = reviewFallback;
    fo.honbaRate = honbaRate;
    std::ifstream in(path);
    if (!in) {
        anomalies.push_back({reviewFallback, -1, "cannot_open", path});
        return fo;
    }
    std::vector<json> events;
    std::string line, hashInput;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        json e;
        try {
            e = json::parse(line);
        } catch (const std::exception&) {
            anomalies.push_back(
                {reviewFallback, -1, "json_parse_error", line.substr(0, 60)});
            continue;
        }
        if (e.value("type", "") == "review_meta") {
            fo.review = e.value("review_id", reviewFallback);
            if (e.value("nplayer", 3) != 3)
                anomalies.push_back(
                    {fo.review, -1, "nplayer_not_3",
                     std::to_string(e.value("nplayer", 0))});
            continue;
        }
        json normalized = e;
        normalized.erase("review_id");
        hashInput += normalized.dump();
        hashInput += '\n';
        events.push_back(e);
    }
    char hbuf[17];
    std::snprintf(hbuf, sizeof hbuf, "%016llx",
                  (unsigned long long)fnv1a(hashInput));
    fo.streamHash = hbuf;

    Replay rp;
    rp.review = fo.review;
    rp.honbaRate = honbaRate;
    rp.stats = &stats;
    rp.anomalies = &anomalies;
    rp.rowsOut = &rowsOut;
    rp.featsOut = &featsOut;
    const Stats before = stats;
    for (int i = 0; i < (int)events.size();) {
        const int extra = rp.onEvent(events, i);
        i += 1 + extra;
    }
    if (rp.k.window.open) rp.closeWindow();
    rp.flushRows({});
    fo.decisions = stats.decisions - before.decisions;
    fo.kyokus = stats.kyokus - before.kyokus;
    fo.decisionsTenpaiOpp =
        stats.decisionsTenpaiOpp - before.decisionsTenpaiOpp;
    fo.decisionsThreat = stats.decisionsThreat - before.decisionsThreat;
    fo.rows = stats.rows - before.rows;
    fo.labelPositives = stats.labelPositives - before.labelPositives;
    fo.ronHoraRecords = stats.ronHoraRecords - before.ronHoraRecords;
    fo.meldChecks = stats.meldChecks - before.meldChecks;
    fo.meldMismatches = stats.meldMismatches - before.meldMismatches;
    return fo;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 4) {
        std::fprintf(stderr,
                     "usage: defense_labels <logs-dir> "
                     "<corpus-index.csv> <out-dir>\n");
        return 2;
    }
    const std::string logsDir = argv[1];
    const std::string indexPath = argv[2];
    const std::string outDir = argv[3];

    // Corpus index: review id -> (rules_tag, platform).
    std::map<std::string, IndexEntry> index;
    {
        std::ifstream in(indexPath);
        if (!in) {
            std::fprintf(stderr, "cannot open index %s\n",
                         indexPath.c_str());
            return 2;
        }
        std::string line;
        std::getline(in, line); // header
        while (std::getline(in, line)) {
            if (line.empty()) continue;
            std::vector<std::string> cols;
            std::string cur;
            bool inQuote = false;
            for (size_t i = 0; i < line.size(); ++i) {
                const char c = line[i];
                if (c == '"') {
                    if (inQuote && i + 1 < line.size() &&
                        line[i + 1] == '"') {
                        cur += '"';
                        ++i;
                    } else
                        inQuote = !inQuote;
                } else if (c == ',' && !inQuote) {
                    cols.push_back(cur);
                    cur.clear();
                } else
                    cur += c;
            }
            cols.push_back(cur);
            if (cols.size() >= 9)
                index[cols[0]] = IndexEntry{cols[8], cols[2]};
        }
    }

    // Enumerate log files (sorted for determinism).
    std::vector<std::string> files;
    {
        std::string cmd = "ls " + logsDir + "/*.jsonl";
        FILE* p = popen(cmd.c_str(), "r");
        if (!p) {
            std::fprintf(stderr, "cannot list %s\n", logsDir.c_str());
            return 2;
        }
        char buf[4096];
        while (std::fgets(buf, sizeof buf, p)) {
            std::string s = buf;
            while (!s.empty() &&
                   (s.back() == '\n' || s.back() == '\r'))
                s.pop_back();
            if (!s.empty()) files.push_back(s);
        }
        pclose(p);
        std::sort(files.begin(), files.end());
    }
    if (files.empty()) {
        std::fprintf(stderr, "no .jsonl files in %s\n",
                     logsDir.c_str());
        return 2;
    }

    std::string mkdirCmd = "mkdir -p " + outDir;
    if (std::system(mkdirCmd.c_str()) != 0) return 2;
    std::ofstream rowsOut(outDir + "/labels.jsonl");
    if (!rowsOut) return 2;
    std::ofstream featsOut(outDir + "/features.jsonl");
    if (!featsOut) return 2;

    Stats stats;
    std::vector<Anomaly> anomalies;
    std::vector<FileOutcome> outcomes;
    for (const auto& path : files) {
        std::string stem = path;
        const size_t slash = stem.find_last_of('/');
        if (slash != std::string::npos) stem = stem.substr(slash + 1);
        if (stem.size() > 6 &&
            stem.substr(stem.size() - 6) == ".jsonl")
            stem = stem.substr(0, stem.size() - 6);
        const auto iit = index.find(stem);
        const int honbaRate =
            (iit != index.end() && iit->second.rulesTag == "tournament")
                ? 1000
                : 200;
        outcomes.push_back(runFile(path, stem, honbaRate, stats,
                                   anomalies, rowsOut, featsOut));
    }
    rowsOut.close();

    // ---- duplicate groups + split manifest ----
    std::map<std::string, std::vector<std::string>> byHash;
    for (const auto& fo : outcomes)
        byHash[fo.streamHash].push_back(fo.review);
    std::map<std::string, std::string> groupOf;
    std::map<std::string, long> groupDecisions;
    int dupGroups = 0;
    for (const auto& [hash, members] : byHash) {
        if (members.size() > 1) dupGroups++;
        std::string gid = members[0];
        for (const auto& m : members) gid = std::min(gid, m);
        for (const auto& m : members) groupOf[m] = gid;
    }
    for (const auto& fo : outcomes)
        groupDecisions[groupOf[fo.review]] += fo.decisions;

    long rankedDecisions = 0;
    std::map<std::string, long> rankedGroupDecisions;
    for (const auto& [gid, dec] : groupDecisions) {
        // A group's tag: the tag of its (lexicographically first)
        // member; groups are singletons unless duplicated.
        const auto it = index.find(gid);
        const std::string tag =
            it != index.end() ? it->second.rulesTag : "";
        if (tag == "ranked") {
            rankedGroupDecisions[gid] = dec;
            rankedDecisions += dec;
        }
    }
    // Order ranked groups by FNV-1a of the group id; fill the
    // validation split until >= 20% of ranked decisions is covered.
    std::vector<std::string> rankedGroups;
    for (const auto& [gid, dec] : rankedGroupDecisions)
        rankedGroups.push_back(gid);
    std::sort(rankedGroups.begin(), rankedGroups.end(),
              [](const std::string& a, const std::string& b) {
                  const uint64_t ha = fnv1a(a), hb = fnv1a(b);
                  return ha != hb ? ha < hb : a < b;
              });
    std::map<std::string, std::string> splitOf;
    {
        long acc = 0;
        const long target = (rankedDecisions * 20 + 99) / 100; // ceil 20%
        for (const auto& gid : rankedGroups) {
            if (acc < target) {
                splitOf[gid] = "validation";
                acc += rankedGroupDecisions[gid];
            } else {
                splitOf[gid] = "train";
            }
        }
    }
    long trainDec = 0, valDec = 0, exclDec = 0, goldDec = 0;
    int trainGames = 0, valGames = 0, exclGames = 0, goldGames = 0;
    {
        std::ofstream mf(outDir + "/manifest.csv");
        mf << "review_id,rules_tag,platform,split,group_id,kyoku_"
              "count,decision_points,honba_rate\n";
        std::vector<FileOutcome> sorted = outcomes;
        std::sort(sorted.begin(), sorted.end(),
                  [](const FileOutcome& a, const FileOutcome& b) {
                      return a.review < b.review;
                  });
        for (const auto& fo : sorted) {
            const auto it = index.find(fo.review);
            const std::string tag =
                it != index.end() ? it->second.rulesTag : "unknown";
            const std::string platform =
                it != index.end() ? it->second.platform : "unknown";
            std::string split;
            if (tag == "tournament") {
                split = "excluded";
                exclDec += fo.decisions;
                exclGames++;
            } else if (tag == "ranked-gold") {
                split = "auxiliary";
                goldDec += fo.decisions;
                goldGames++;
            } else if (tag == "ranked") {
                split = splitOf[groupOf[fo.review]];
                if (split == "train") {
                    trainDec += fo.decisions;
                    trainGames++;
                } else {
                    valDec += fo.decisions;
                    valGames++;
                }
            } else {
                split = "excluded";
                exclDec += fo.decisions;
                exclGames++;
            }
            mf << fo.review << "," << tag << "," << platform << ","
               << split << "," << groupOf[fo.review] << ","
               << fo.kyokus << "," << fo.decisions << ","
               << fo.honbaRate << "\n";
        }
    }

    // ---- audit report ----
    std::printf("# defense_labels audit report\n\n");
    std::printf("files: %zu  kyokus: %ld\n", outcomes.size(),
                stats.kyokus);
    {
        // Per-pool headline counts (pools stay distinct: ranked =
        // Jade primary, ranked-gold = Gold-room auxiliary,
        // tournament = excluded from training).
        struct PoolAgg {
            int games = 0;
            long kyokus = 0, decisions = 0, tenpaiOpp = 0, threat = 0,
                 rows = 0, positives = 0, rons = 0;
            long meldChecks = 0, meldMismatches = 0;
        };
        std::map<std::string, PoolAgg> pools;
        for (const auto& fo : outcomes) {
            const auto it = index.find(fo.review);
            const std::string tag =
                it != index.end() ? it->second.rulesTag : "unknown";
            PoolAgg& p = pools[tag];
            p.games++;
            p.kyokus += fo.kyokus;
            p.decisions += fo.decisions;
            p.tenpaiOpp += fo.decisionsTenpaiOpp;
            p.threat += fo.decisionsThreat;
            p.rows += fo.rows;
            p.positives += fo.labelPositives;
            p.rons += fo.ronHoraRecords;
            p.meldChecks += fo.meldChecks;
            p.meldMismatches += fo.meldMismatches;
        }
        std::printf("per-pool headline counts:\n");
        for (const auto& [tag, p] : pools)
            std::printf(
                "  pool %-12s games %d, kyokus %ld, decisions %ld, "
                "tenpai-opp decisions %ld (%.1f%%), threat %ld "
                "(%.1f%%), rows %ld, label positives %ld, ron "
                "records %ld\n",
                tag.c_str(), p.games, p.kyokus, p.decisions,
                p.tenpaiOpp,
                p.decisions ? 100.0 * p.tenpaiOpp / p.decisions : 0.0,
                p.threat,
                p.decisions ? 100.0 * p.threat / p.decisions : 0.0,
                p.rows, p.positives, p.rons);
    }
    {
        // Closure-2 meld audit summary: the model pools are
        // ranked + ranked-gold; the corpus-wide line adds the
        // excluded tournament games for completeness.
        long modelChecks = 0, modelMismatch = 0;
        for (const auto& fo : outcomes) {
            const auto it = index.find(fo.review);
            const std::string tag =
                it != index.end() ? it->second.rulesTag : "unknown";
            if (tag == "ranked" || tag == "ranked-gold") {
                modelChecks += fo.meldChecks;
                modelMismatch += fo.meldMismatches;
            }
        }
        std::printf("meld audit (label meld list vs tracker, per "
                    "decision x opponent): model pools (ranked + "
                    "ranked-gold): %ld compared, %ld mismatches "
                    "(gate: 0); corpus-wide: %ld compared, %ld "
                    "mismatches; coverage: %ld checks with melds "
                    "present, %ld with nukidora present\n",
                    modelChecks, modelMismatch, stats.meldChecks,
                    stats.meldMismatches, stats.meldChecksWithMelds,
                    stats.meldChecksWithNuki);
    }
    std::printf("decision points (all seats): %ld\n", stats.decisions);
    std::printf("candidate rows: %ld\n", stats.rows);
    std::printf(
        "decision points with >= 1 tenpai opponent: %ld (%.1f%%)\n",
        stats.decisionsTenpaiOpp,
        stats.decisions
            ? 100.0 * stats.decisionsTenpaiOpp / stats.decisions
            : 0.0);
    std::printf("decision x opponent slots: %ld, tenpai slots: %ld "
                "(%.1f%%)\n",
                stats.oppSlots, stats.oppTenpaiSlots,
                stats.oppSlots
                    ? 100.0 * stats.oppTenpaiSlots / stats.oppSlots
                    : 0.0);
    std::printf("decisions under threat (opp riichi accepted or "
                ">= 2 melds): %ld (%.1f%%)\n",
                stats.decisionsThreat,
                stats.decisions
                    ? 100.0 * stats.decisionsThreat / stats.decisions
                    : 0.0);
    std::printf("decisions under an accepted opponent riichi: %ld; "
                "under a declared (incl. unaccepted) one: %ld\n",
                stats.decisionsOppRiichi, stats.decisionsOppRiichiDecl);
    std::printf("label positives (row x opponent legal ron): %ld / "
                "%ld (%.2f%%)\n",
                stats.labelPositives, stats.rowOppSlots,
                stats.rowOppSlots
                    ? 100.0 * stats.labelPositives / stats.rowOppSlots
                    : 0.0);
    std::printf("actual ron hora records: %ld; ronned decisions: "
                "%ld; double-ron windows: %ld; tsumo hora records: "
                "%ld\n",
                stats.ronHoraRecords, stats.ronnedDecisions,
                stats.doubleRonWindows, stats.tsumoHoraRecords);
    std::printf("exactly-safe false positives: %ld (gate: 0)\n",
                stats.exactSafePositives);
    std::printf("duplicate groups (identical event stream): %d\n",
                dupGroups);
    for (const auto& [hash, members] : byHash)
        if (members.size() > 1) {
            std::printf("  duplicate group %s:", hash.c_str());
            for (const auto& m : members) std::printf(" %s", m.c_str());
            std::printf("\n");
        }
    std::printf("split: train %d games / %ld decisions; validation "
                "%d games / %ld decisions; auxiliary (ranked-gold) "
                "%d games / %ld decisions; excluded %d games / %ld "
                "decisions (ranked pool: %ld decisions)\n",
                trainGames, trainDec, valGames, valDec, goldGames,
                goldDec, exclGames, exclDec, rankedDecisions);
    std::printf("anomalies: %zu\n", anomalies.size());
    std::map<std::string, long> byKind;
    for (const auto& a : anomalies) byKind[a.kind]++;
    for (const auto& [kind, n] : byKind)
        std::printf("  %-28s %ld\n", kind.c_str(), n);
    const long kPrintMax = 40;
    long printed = 0;
    for (const auto& a : anomalies) {
        if (printed++ >= kPrintMax) {
            std::printf("  ... (%zu more)\n",
                        anomalies.size() - kPrintMax);
            break;
        }
        std::printf("  [%s @%d] %s: %s\n", a.review.c_str(),
                    a.eventIndex, a.kind.c_str(), a.detail.c_str());
    }
    const bool ok = anomalies.empty();
    std::printf("AUDIT: %s\n", ok ? "CLEAN" : "ANOMALIES PRESENT");
    return ok ? 0 : 1;
}

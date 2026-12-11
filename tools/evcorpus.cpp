// Equivalence corpus for the EV evaluator (post-redesign batch
// C3, 2026-12-08; protocol from docs/consult-codex-perf-2026-12-08.md).
//
// The corpus pins COMPLETE evaluator inputs and their outputs
// bit-for-bit, so that decision-preserving changes (DP cache
// sizing, cache/layout work, compiler flags) can be gated on
// exact equality:
//
//   capture: build the corpus. Positions come from (a) replaying
//     simulator mjai logs -- every EV-seat closed-hand draw
//     decision, with the input reconstructed exactly as
//     tools/handbuild.cpp reconstructs it (furiten = false: the
//     flags are not in the logs; the targeted fixtures cover the
//     furiten variants) -- stride-sampled to a bounded count, in
//     both the SIM and LIVE parameter profiles; and (b) a set of
//     targeted fixtures (route-depth shapes, swaps, dead waits,
//     furiten variants, dora/red/North contexts, an exact mirror
//     tie). Expected outputs are computed with the CURRENT
//     EvParams::cachePow2 default and stored as binary64 bit
//     patterns (hex).
//   check: re-evaluate selected positions and compare every stored
//     double bitwise. --pow2 N overrides EvParams::cachePow2 for
//     the whole run (the cache-size sweep). Aggregated EvStats
//     (DP memo probes / hits / misses / inserts / evictions /
//     entries used) and process rusage are printed for the sweep
//     report. Exit code is nonzero iff any value differs.
//   dump: re-evaluate selected positions and write capture-format
//     blocks to stdout, without the capture header.
//   Both modes accept --shard I/N to select zero-based positions
//   whose index modulo N is I (0 <= I < N).
//
// Stored per position: the full discard vector of
// evaluateDiscardsEv in returned order (tile, ev, winProb and
// its tsumo/ron split, all as bit patterns), the chosen tile
// (front of the vector), and -- for every discard leaving a
// gated-tenpai hand -- the dama and riichi evaluateHand values
// of the reflected inputs, i.e. the exact quantities
// EvPlayer::onDraw compares for its riichi decision.
//
// Usage:
//   evcorpus capture <out.corpus> [--sim-max N] [--live-max N]
//                    <log.jsonl> [more logs...]
//   evcorpus check <in.corpus> [--pow2 N] [--repeat K] [--shard I/N]
//   evcorpus dump <in.corpus> [--pow2 N] [--shard I/N]

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <sys/resource.h>

#include "nlohmann/json.hpp"

#include "ev.h"
#include "score.h"
#include "shanten.h"

using namespace sanma;
using json = nlohmann::json;

namespace {

// ---------------- bit-exact double IO ----------------
uint64_t bitsOf(double v) {
    uint64_t u;
    std::memcpy(&u, &v, 8);
    return u;
}
std::string hexBits(double v) {
    std::ostringstream os;
    os << std::hex << std::setw(16) << std::setfill('0') << bitsOf(v);
    return os.str();
}

// ---------------- positions ----------------
struct Position {
    std::string id;
    std::string tag; // sim | live | nocap | plain | neutral
    Counts hand{};
    Counts vis{};
    EvContext ctx;
    int turns = 10;
};

EvParams paramsFor(const std::string& tag, int pow2Override) {
    EvParams p;
    p.commonTurnCapEnabled = false; // Stored bitwise reference predates the cap.
    if (tag == "sim") {
        p.tierCapShanten1 = 8;
        p.tierCapShanten2 = 5;
    } else if (tag == "live") {
        // defaults
    } else if (tag == "nocap") {
        p.tierCapsEnabled = false;
    } else if (tag == "plain") {
        p.tierCapsEnabled = false;
        p.enableShantenBack = false;
    } else if (tag == "neutral") {
        p.gamma = 1.0;
        p.gammaPressure = 1.0;
        p.gammaLate = 1.0;
        p.gammaPressureLate = 1.0;
        p.tierCapsEnabled = false;
        p.enableShantenBack = false;
    }
    if (pow2Override >= 0) p.cachePow2 = pow2Override;
    return p;
}

// Evaluate one position and either write its corpus block to captureOut
// or compare against expectLines and record mismatches in oc.
// Stats accumulate across every evaluator call.
struct EvalOutcome {
    long mismatches = 0;
    size_t comparedValues = 0;
    std::vector<std::string> notes;
};

void evalPosition(const Position& pos, int pow2Override,
                  EvStats& agg, bool& aggInit,
                  std::ostringstream* captureOut,
                  const std::vector<std::string>* expectLines,
                  EvalOutcome& oc) {
    const EvParams params = paramsFor(pos.tag, pow2Override);
    EvStats st;
    auto evals = evaluateDiscardsEv(pos.hand, pos.vis, pos.ctx, params,
                                    pos.turns, &st);
    auto accum = [&](const EvStats& one) {
        if (!aggInit) {
            agg = one;
            aggInit = true;
        } else {
            agg.cacheEntriesUsed += one.cacheEntriesUsed;
            agg.cacheInserts += one.cacheInserts;
            agg.cacheEvictions += one.cacheEvictions;
            agg.cacheProbes += one.cacheProbes;
            agg.cacheHits += one.cacheHits;
        }
    };
    accum(st);
    // Expected-line cursor for check mode.
    size_t cur = 0;
    auto expectTok = [&](const std::string& kind) -> std::vector<std::string> {
        if (!expectLines) return {};
        if (cur >= expectLines->size()) {
            oc.mismatches++;
            oc.notes.push_back("corpus truncated at " + kind);
            return {};
        }
        const std::string& ln = (*expectLines)[cur++];
        std::istringstream is(ln);
        std::vector<std::string> tok;
        std::string w;
        while (is >> w) tok.push_back(w);
        if (tok.empty() || tok[0] != kind) {
            oc.mismatches++;
            oc.notes.push_back("expected " + kind + " line, got: " + ln);
            return {};
        }
        return tok;
    };
    auto cmpBits = [&](const std::string& what, double got,
                       const std::string& hexTok) {
        if (!expectLines) return;
        uint64_t want = std::stoull(hexTok, nullptr, 16);
        ++oc.comparedValues;
        if (bitsOf(got) != want) {
            oc.mismatches++;
            if (oc.notes.size() < 12) {
                std::ostringstream ns;
                ns << what << ": got " << hexBits(got) << " want "
                   << hexTok;
                oc.notes.push_back(ns.str());
            }
        }
    };

    if (captureOut) {
        *captureOut << "POS " << pos.id << " " << pos.tag << " "
                    << pos.turns << "\n";
        *captureOut << "HAND";
        for (int t = 0; t < kTileTypes; ++t) *captureOut << " " << pos.hand[t];
        *captureOut << "\nVIS";
        for (int t = 0; t < kTileTypes; ++t) *captureOut << " " << pos.vis[t];
        *captureOut << "\nCTX " << pos.ctx.seatWind << " "
                    << pos.ctx.roundWind << " " << pos.ctx.nukidora
                    << " " << pos.ctx.redFives << " "
                    << (pos.ctx.riichi ? 1 : 0) << " "
                    << (pos.ctx.furiten ? 1 : 0) << " "
                    << (pos.ctx.opponentPressure ? 1 : 0) << " "
                    << pos.ctx.junme << " "
                    << pos.ctx.doraIndicators.size();
        for (int d : pos.ctx.doraIndicators) *captureOut << " " << d;
        *captureOut << "\nOD";
        for (int t = 0; t < kTileTypes; ++t)
            *captureOut << " " << pos.ctx.ownDiscards[t];
        *captureOut << "\n";
    } else {
        // POS/HAND/VIS/CTX/OD lines are consumed by the parser
        // before evalPosition is called; nothing to do here.
    }

    // CHOOSE + DISC lines.
    {
        int chosen = evals.empty() ? -1 : evals.front().tile;
        if (captureOut) {
            *captureOut << "CHOOSE " << chosen << "\n";
            for (const auto& e : evals)
                *captureOut << "DISC " << e.tile << " " << hexBits(e.ev)
                            << " " << hexBits(e.winProb) << " "
                            << hexBits(e.winProbTsumo) << " "
                            << hexBits(e.winProbRon) << "\n";
        } else {
            auto tok = expectTok("CHOOSE");
            if (!tok.empty() && std::stoi(tok[1]) != chosen) {
                oc.mismatches++;
                oc.notes.push_back("chosen tile differs");
            }
            for (const auto& e : evals) {
                auto tk = expectTok("DISC");
                if (tk.empty()) break;
                if (std::stoi(tk[1]) != e.tile) {
                    oc.mismatches++;
                    oc.notes.push_back("discard order differs");
                    break;
                }
                cmpBits("disc ev", e.ev, tk[2]);
                cmpBits("disc wp", e.winProb, tk[3]);
                cmpBits("disc wpT", e.winProbTsumo, tk[4]);
                cmpBits("disc wpR", e.winProbRon, tk[5]);
            }
        }
    }
    // CMP lines: dama / riichi evaluateHand for tenpai discards,
    // with the candidate reflected (mirrors EvPlayer::onDraw).
    for (int d = 0; d < kTileTypes; ++d) {
        if (pos.hand[d] == 0) continue;
        Counts after = pos.hand;
        after[d]--;
        if (shantenGated(after) != 0) continue;
        Counts visAfter = pos.vis;
        visAfter[d]++;
        EvContext hctx = pos.ctx;
        hctx.ownDiscards[d]++;
        EvStats s1, s2;
        EvResult dama = evaluateHand(after, visAfter, hctx, params,
                                     pos.turns, &s1);
        EvContext rctx = hctx;
        rctx.riichi = true;
        EvResult ri = evaluateHand(after, visAfter, rctx, params,
                                   pos.turns, &s2);
        accum(s1);
        accum(s2);
        if (captureOut) {
            *captureOut << "CMP " << d << " " << hexBits(dama.ev)
                        << " " << hexBits(dama.winProb) << " "
                        << hexBits(ri.ev) << " " << hexBits(ri.winProb)
                        << "\n";
        } else {
            auto tk = expectTok("CMP");
            if (tk.empty()) break;
            if (std::stoi(tk[1]) != d) {
                oc.mismatches++;
                oc.notes.push_back("cmp tile differs");
                break;
            }
            cmpBits("cmp dama ev", dama.ev, tk[2]);
            cmpBits("cmp dama wp", dama.winProb, tk[3]);
            cmpBits("cmp riichi ev", ri.ev, tk[4]);
            cmpBits("cmp riichi wp", ri.winProb, tk[5]);
        }
    }
    if (captureOut) *captureOut << "END\n";
    else if (expectLines && cur != expectLines->size()) {
        oc.mismatches++;
        oc.notes.push_back("extra stored lines for position");
    }
}

// ---------------- log replay for capture ----------------
struct MeldRec {
    std::vector<int> tiles;
};

struct Replay {
    long gamesInFile = 0;
    int evSeat = -1;
    Counts hand[3]{};
    int reds[3]{};
    std::vector<MeldRec> melds[3];
    int meldReds[3]{};
    Counts riverUnclaimed[3]{};
    Counts discardCounts[3]{};
    int nuki[3]{};
    bool riichi[3]{};
    std::vector<int> doraInd;
    int oya = 0;
    int roundWind = 27;
    int tsumoCount = 0;
    int ownDraws[3]{};

    std::vector<Position> candidates; // every EV decision, in order
    long posSeq = 0;

    Counts visibleNow() const {
        Counts vis{};
        for (int p = 0; p < 3; ++p) {
            for (const auto& m : melds[p])
                for (int t : m.tiles) vis[t]++;
            for (int t = 0; t < kTileTypes; ++t)
                vis[t] += riverUnclaimed[p][t];
            vis[kNorth] += nuki[p];
        }
        for (int ind : doraInd) vis[ind]++;
        return vis;
    }
    bool menzen(int p) const {
        // The EV seat in these logs never calls (EvPlayer passes
        // every pon/kan), so it never has melds; capture only
        // takes decisions while that holds.
        return melds[p].empty();
    }
    int drawable() const { return 55 - tsumoCount; }
    int turnsAhead() const {
        int t = drawable() / 3;
        return std::max(1, std::min(12, t));
    }
    EvContext makeCtx() const {
        EvContext c;
        c.seatWind = 27 + ((evSeat - oya + 3) % 3);
        c.roundWind = roundWind;
        c.doraIndicators = doraInd;
        c.nukidora = nuki[evSeat];
        c.redFives = reds[evSeat] + meldReds[evSeat];
        c.furiten = false; // not reconstructible; see header
        c.ownDiscards = discardCounts[evSeat];
        c.opponentPressure = false;
        for (int p = 0; p < 3; ++p)
            if (p != evSeat && (riichi[p] || (int)melds[p].size() >= 2))
                c.opponentPressure = true;
        c.junme = ownDraws[evSeat];
        return c;
    }
    void onStartKyoku(const json& ev) {
        for (int p = 0; p < 3; ++p) {
            hand[p].fill(0);
            reds[p] = 0;
            melds[p].clear();
            meldReds[p] = 0;
            riverUnclaimed[p].fill(0);
            discardCounts[p].fill(0);
            nuki[p] = 0;
            riichi[p] = false;
            ownDraws[p] = 0;
        }
        doraInd.clear();
        tsumoCount = 0;
        oya = ev.value("oya", 0);
        std::string bakaze = ev.value("bakaze", "E");
        roundWind = bakaze == "S" ? 28 : bakaze == "W" ? 29 : 27;
        int dm = tileIndex(ev.value("dora_marker", "?"));
        if (dm >= 0) doraInd.push_back(dm);
        const json& tehais = ev["tehai"];
        for (int p = 0; p < 3 && p < (int)tehais.size(); ++p)
            for (const auto& ts : tehais[p]) {
                std::string t = ts.get<std::string>();
                int idx = tileIndex(t);
                if (idx < 0) continue;
                hand[p][idx]++;
                if (isRedFive(t)) reds[p]++;
            }
    }
    void removeTile(int p, const std::string& t) {
        int idx = tileIndex(t);
        if (idx < 0) return;
        hand[p][idx]--;
        if (isRedFive(t)) reds[p]--;
    }
    void addTile(int p, const std::string& t) {
        int idx = tileIndex(t);
        if (idx < 0) return;
        hand[p][idx]++;
        if (isRedFive(t)) reds[p]++;
    }
    void onEvent(const json& ev) {
        const std::string type = ev.value("type", "");
        const int actor = ev.value("actor", -1);
        if (type == "start_game") {
            evSeat = (int)(gamesInFile % 3);
            gamesInFile++;
        } else if (type == "start_kyoku") {
            onStartKyoku(ev);
        } else if (type == "tsumo") {
            if (actor < 0 || actor >= 3) return;
            tsumoCount++;
            ownDraws[actor]++;
            addTile(actor, ev.value("pai", "?"));
            if (actor == evSeat && menzen(evSeat) &&
                !riichi[evSeat]) {
                int total = 0;
                for (int v : hand[evSeat]) total += v;
                if (total % 3 == 2 && shanten(hand[evSeat]) != -1) {
                    Position pos;
                    pos.id = "log" + std::to_string(posSeq++);
                    pos.tag = "sim";
                    pos.hand = hand[evSeat];
                    pos.vis = visibleNow();
                    pos.ctx = makeCtx();
                    pos.turns = turnsAhead();
                    candidates.push_back(pos);
                }
            }
        } else if (type == "dahai") {
            if (actor < 0 || actor >= 3) return;
            std::string pai = ev.value("pai", "?");
            int idx = tileIndex(pai);
            removeTile(actor, pai);
            if (idx >= 0) {
                riverUnclaimed[actor][idx]++;
                discardCounts[actor][idx]++;
            }
        } else if (type == "reach_accepted") {
            if (actor >= 0 && actor < 3) riichi[actor] = true;
        } else if (type == "pon" || type == "daiminkan") {
            if (actor < 0 || actor >= 3) return;
            int target = ev.value("target", -1);
            int pidx = tileIndex(ev.value("pai", "?"));
            MeldRec m;
            if (pidx >= 0) m.tiles.push_back(pidx);
            if (ev.contains("consumed"))
                for (const auto& cs : ev["consumed"]) {
                    std::string t = cs.get<std::string>();
                    int ci2 = tileIndex(t);
                    if (ci2 >= 0) m.tiles.push_back(ci2);
                    if (isRedFive(t)) meldReds[actor]++;
                    removeTile(actor, t);
                }
            melds[actor].push_back(m);
            if (target >= 0 && target < 3 && pidx >= 0 &&
                riverUnclaimed[target][pidx] > 0)
                riverUnclaimed[target][pidx]--;
        } else if (type == "ankan") {
            if (actor < 0 || actor >= 3) return;
            MeldRec m;
            if (ev.contains("consumed"))
                for (const auto& cs : ev["consumed"]) {
                    std::string t = cs.get<std::string>();
                    int ci2 = tileIndex(t);
                    if (ci2 >= 0) m.tiles.push_back(ci2);
                    if (isRedFive(t)) meldReds[actor]++;
                    removeTile(actor, t);
                }
            melds[actor].push_back(m);
        } else if (type == "kakan") {
            if (actor < 0 || actor >= 3) return;
            removeTile(actor, ev.value("pai", "?"));
        } else if (type == "nukidora") {
            if (actor < 0 || actor >= 3) return;
            removeTile(actor, "N");
            nuki[actor]++;
        } else if (type == "dora") {
            int dm = tileIndex(ev.value("pai", "?"));
            if (dm >= 0) doraInd.push_back(dm);
        }
    }
};

// ---------------- targeted fixtures ----------------
Counts tilesOf(std::vector<std::string> ts) {
    return countsFromTiles(ts);
}

std::vector<Position> fixtures() {
    std::vector<Position> out;
    auto base = [](const char* id, const char* tag, int turns,
                   std::vector<std::string> hand) {
        Position p;
        p.id = id;
        p.tag = tag;
        p.turns = turns;
        p.hand = tilesOf(hand);
        p.ctx.seatWind = 28;
        p.ctx.roundWind = 27;
        return p;
    };
    // Tenpai ryanmen (bench fixture): waits 5s/8s after the 1m cut.
    out.push_back(base("fx-tenpai-ryanmen", "live", 10,
                       {"2p", "3p", "4p", "5p", "6p", "7p", "3s", "4s",
                        "5s", "6s", "7s", "9s", "9s", "1m"}));
    // Tenpai tanki with a dead wait: after the 9m cut the hand is
    // 111p 222p 333s 444s + 5s tanki; all other 5s are visible.
    {
        Position p = base("fx-tenpai-dead-wait", "sim", 10,
                          {"1p", "1p", "1p", "2p", "2p", "2p", "3s",
                           "3s", "3s", "4s", "4s", "4s", "5s", "9m"});
        p.vis[tileIndex("5s")] = 3;
        out.push_back(p);
    }
    // Swap / shanpon shape (the P1-2 fixture hand): discarding 5s
    // leaves the 2s/5s/8s tenpai and creates river furiten on 5s.
    {
        Position p = base("fx-swap-shanpon", "neutral", 4,
                          {"2p", "3p", "4p", "5p", "6p", "7p", "3s",
                           "4s", "5s", "5s", "6s", "7s", "9s", "9s"});
        p.vis[tileIndex("E")] = 2;
        p.vis[tileIndex("1m")] = 1;
        p.ctx.ownDiscards[tileIndex("9p")] = 1;
        out.push_back(p);
    }
    // River furiten already in the river: a previous 5s discard
    // blocks ron on the tenpai the extra 5s creates.
    {
        Position p = base("fx-furiten-ownriver", "neutral", 4,
                          {"2p", "3p", "4p", "5p", "6p", "7p", "3s",
                           "4s", "5s", "5s", "6s", "7s", "9s", "9s"});
        p.ctx.ownDiscards[tileIndex("5s")] = 1;
        out.push_back(p);
    }
    // Temporary/riichi furiten flag on a tenpai hand.
    {
        Position p = out[0];
        p.id = "fx-furiten-flag";
        p.tag = "live";
        p.ctx.furiten = true;
        out.push_back(p);
    }
    // Route-depth: the stage-3 re-pairing fixture (+ a drawn 3s).
    // SIM tag on purpose: as a 14-tile LIVE position this shape is
    // one of the evaluator's worst cases (minutes); the SIM tier
    // caps keep the corpus re-checkable while exercising the same
    // route-arbitration code.
    {
        Position p = base("fx-chiitoi-route", "sim", 6,
                          {"7s", "8s", "9s", "2p", "2p", "9p", "9p",
                           "P", "P", "F", "F", "1m", "9m", "3s"});
        p.vis[tileIndex("7s")] = 3;
        p.vis[tileIndex("8s")] = 3;
        p.vis[tileIndex("9s")] = 3;
        p.vis[tileIndex("2p")] = 2;
        p.vis[tileIndex("9p")] = 2;
        p.vis[tileIndex("P")] = 2;
        p.vis[tileIndex("F")] = 2;
        out.push_back(p);
    }
    // Kokushi-led, 11 yaochu types.
    out.push_back(base("fx-kokushi-11", "sim", 10,
                       {"1m", "9m", "1p", "9p", "1s", "9s", "E", "S",
                        "W", "N", "P", "2p", "3p", "4p"}));
    // Kokushi-weak, 9 yaochu types (the C1 probe fixture).
    out.push_back(base("fx-kokushi-9", "sim", 10,
                       {"1m", "9m", "1p", "9p", "1s", "9s", "E", "S",
                        "W", "2p", "3p", "4p", "5s", "6s"}));
    // Honitsu-leaning with a North pair.
    out.push_back(base("fx-honitsu-north", "sim", 10,
                       {"2p", "3p", "4p", "4p", "5p", "6p", "7p", "8p",
                        "9p", "9p", "N", "N", "3s", "5p"}));
    // Dora-heavy: indicators 4p (-> 5p) and 7s (-> 8s), one red.
    {
        Position p = base("fx-dora-red", "live", 10,
                          {"3p", "4p", "5p", "5p", "6p", "7p", "2s",
                           "3s", "4s", "6s", "7s", "8s", "E", "5s"});
        p.ctx.doraIndicators = {tileIndex("4p"), tileIndex("7s")};
        p.ctx.redFives = 1;
        out.push_back(p);
    }
    // Riichi-mode context on the tenpai fixture.
    {
        Position p = out[0];
        p.id = "fx-riichi-ctx";
        p.ctx.riichi = true;
        out.push_back(p);
    }
    // Opponent pressure + late junme (turn-dependent gamma path).
    {
        Position p = base("fx-pressure-late", "sim", 6,
                          {"2p", "3p", "4p", "6p", "7p", "3s", "4s",
                           "5s", "6s", "7s", "8s", "9s", "E", "E"});
        p.ctx.opponentPressure = true;
        p.ctx.junme = 9;
        out.push_back(p);
    }
    // Early wide hand (standard 4-shanten, scattered floaters;
    // a 5+-shanten version of this shape is the evaluator's
    // known pathological class -- minutes for one position --
    // so the corpus keeps the wide class at 4 shanten, where
    // the tier cap gives an effective T of 6).
    out.push_back(base("fx-early-wide", "sim", 10,
                       {"1m", "9m", "2p", "3p", "4p", "6p", "7p", "3s",
                        "4s", "9s", "E", "W", "5s", "8p"}));
    // Exact mirror tie: pinzu/souzu symmetric, no dora context.
    out.push_back(base("fx-tie-symmetric", "live", 10,
                       {"3p", "4p", "5p", "3s", "4s", "5s", "6p", "7p",
                        "8p", "6s", "7s", "8s", "E", "E"}));
    // Single North with two already extracted (ctx nukidora = 2).
    {
        Position p = base("fx-nuki-context", "sim", 10,
                          {"2p", "3p", "4p", "5p", "6p", "7p", "3s",
                           "4s", "9s", "9s", "9s", "N", "6s", "1m"});
        p.ctx.nukidora = 2;
        out.push_back(p);
    }
    // Shanpon tenpai with live waits.
    out.push_back(base("fx-shanpon-live", "live", 12,
                       {"1p", "1p", "1p", "9p", "9p", "9p", "2s", "2s",
                        "2s", "8s", "8s", "5s", "5s", "3p"}));
    // Chiitoi tenpai one discard away (six pairs + two floaters).
    out.push_back(base("fx-chiitoi-tenpai", "live", 10,
                       {"1m", "1m", "9p", "9p", "2s", "2s", "5s", "5s",
                        "7s", "7s", "E", "E", "9m", "3p"}));
    // Kokushi tenpai after the 3s cut (13-wait shape).
    out.push_back(base("fx-kokushi-tenpai", "sim", 10,
                       {"1m", "9m", "1p", "9p", "1s", "9s", "E", "S",
                        "W", "N", "P", "F", "1m", "3s"}));
    return out;
}

// Stride-sample `all` down to at most `want` entries, evenly.
std::vector<Position> strideSample(const std::vector<Position>& all,
                                   size_t want) {
    if (want == 0 || all.size() <= want) return all;
    std::vector<Position> out;
    double step = (double)all.size() / (double)want;
    for (size_t i = 0; i < want; ++i)
        out.push_back(all[(size_t)(i * step)]);
    return out;
}

// Cheapest discard's gated shanten for a 14-tile hand: the root
// cost class of the position (the evaluator's expensive tail is
// the wide classes, whose tier-capped horizon grows with it).
int minAfterGated(const Counts& hand) {
    int best = 99;
    for (int d = 0; d < kTileTypes; ++d) {
        if (hand[d] == 0) continue;
        Counts after = hand;
        after[d]--;
        best = std::min(best, shantenGated(after));
    }
    return best;
}

void printRusage(const char* label) {
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    double ut = ru.ru_utime.tv_sec + ru.ru_utime.tv_usec / 1e6;
    double st = ru.ru_stime.tv_sec + ru.ru_stime.tv_usec / 1e6;
    std::cout << label << ": user " << ut << " s, sys " << st
              << " s, maxrss " << (ru.ru_maxrss / 1024.0)
              << " MiB, minor faults " << ru.ru_minflt
              << ", major faults " << ru.ru_majflt << "\n";
}

template <typename Integer>
bool parseInteger(std::string_view value, Integer& out) {
    const char* end = value.data() + value.size();
    const auto parsed = std::from_chars(value.data(), end, out);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

bool parseShard(const std::string& arg, size_t& index, size_t& count) {
    const auto slash = arg.find('/');
    if (slash == std::string::npos) return false;
    const char* begin = arg.data();
    const char* separator = begin + slash;
    const char* end = begin + arg.size();
    const auto i = std::from_chars(begin, separator, index);
    const auto n = std::from_chars(separator + 1, end, count);
    return i.ec == std::errc{} && i.ptr == separator &&
           n.ec == std::errc{} && n.ptr == end && count > 0 && index < count;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "usage: evcorpus capture <out> [--sim-max N] "
                     "[--live-max N] [--mid-max N] [--wide-max N]\n"
                     "                    <log.jsonl> [more logs...]\n"
                     "       evcorpus check <in> [--pow2 N] "
                     "[--repeat K] [--shard I/N]\n"
                     "       evcorpus dump <in> [--pow2 N] [--shard I/N]\n";
        return 1;
    }
    const std::string mode = argv[1];
    if (argv[2][0] == '-') {
        std::cerr << mode << ": unexpected argument " << argv[2] << "\n";
        return 1;
    }
    if (mode == "capture") {
        const std::string outPath = argv[2];
        size_t simMax = 500, liveMax = 24, midMax = 40, wideMax = 6;
        std::vector<std::string> logs;
        for (int i = 3; i < argc; ++i) {
            std::string a = argv[i];
            size_t* limit = nullptr;
            if (a == "--sim-max") limit = &simMax;
            else if (a == "--live-max") limit = &liveMax;
            else if (a == "--mid-max") limit = &midMax;
            else if (a == "--wide-max") limit = &wideMax;
            if (limit) {
                if (i + 1 == argc || !parseInteger(argv[++i], *limit)) {
                    std::cerr << "capture: " << a << " requires a nonnegative integer\n";
                    return 1;
                }
            } else if (!a.empty() && a.front() == '-') {
                std::cerr << "capture: unexpected argument " << a << "\n";
                return 1;
            } else {
                logs.push_back(a);
            }
        }
        if (logs.empty()) {
            std::cerr << "capture: no logs given\n";
            return 1;
        }
        Replay rep;
        for (const auto& path : logs) {
            std::ifstream in(path);
            if (!in) {
                std::cerr << "cannot open " << path << "\n";
                return 1;
            }
            rep.gamesInFile = 0;
            std::string line;
            while (std::getline(in, line)) {
                if (line.empty()) continue;
                rep.onEvent(json::parse(line));
            }
        }
        if (rep.candidates.empty()) {
            std::cerr << "capture: no positions captured from logs\n";
            return 1;
        }
        std::vector<Position> positions = fixtures();
        // SIM positions: stride samples per root cost class. The
        // wide classes are the evaluator's pathological tail
        // (minutes for a single position), so they are represented
        // by a bounded sample instead of the full stride share;
        // the class counts are printed for the record.
        std::vector<Position> classA, classB, classC;
        for (const auto& p : rep.candidates) {
            int g = minAfterGated(p.hand);
            if (g <= 2) classA.push_back(p);
            else if (g == 3) classB.push_back(p);
            else classC.push_back(p);
        }
        std::vector<Position> simSel = strideSample(classA, simMax);
        auto midSel = strideSample(classB, midMax);
        auto wideSel = strideSample(classC, wideMax);
        simSel.insert(simSel.end(), midSel.begin(), midSel.end());
        simSel.insert(simSel.end(), wideSel.begin(), wideSel.end());
        for (auto& p : simSel) positions.push_back(p);
        // LIVE positions: stride sample of the low-shanten subset.
        auto liveSel = strideSample(classA, liveMax);
        for (auto& p : liveSel) {
            p.tag = "live";
            p.id += "-live";
            positions.push_back(p);
        }
        std::cout << "capture: " << rep.candidates.size()
                  << " replayed decisions (cost classes: <=2: "
                  << classA.size() << ", 3: " << classB.size()
                  << ", >=4: " << classC.size() << "); writing "
                  << positions.size() << " positions\n";
        std::ofstream out(outPath);
        if (!out) {
            std::cerr << "cannot write " << outPath << "\n";
            return 1;
        }
        out << "# sanma-ai EV equivalence corpus v1\n"
               "# reference cachePow2 = "
            << EvParams{}.cachePow2 << "\n";
        EvStats agg;
        bool aggInit = false;
        auto t0 = std::chrono::steady_clock::now();
        for (const auto& p : positions) {
            std::ostringstream block;
            EvalOutcome oc;
            evalPosition(p, -1, agg, aggInit, &block, nullptr, oc);
            out << block.str();
            out.flush();
            std::cerr << "captured " << p.id << "\n";
        }
        auto t1 = std::chrono::steady_clock::now();
        std::cout << "capture eval time: "
                  << std::chrono::duration<double>(t1 - t0).count()
                  << " s\n";
        printRusage("capture rusage");
        return 0;
    }
    if (mode == "check" || mode == "dump") {
        const bool dump = mode == "dump";
        const std::string inPath = argv[2];
        int pow2 = -1, repeat = 1;
        size_t shardIndex = 0, shardCount = 1;
        for (int i = 3; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "--pow2") {
                // Match the supported FlatEvCache exponent range.
                if (i + 1 == argc || !parseInteger(argv[++i], pow2) ||
                    pow2 < 4 || pow2 > 30) {
                    std::cerr << mode << ": --pow2 requires an integer in [4, 30]\n";
                    return 1;
                }
            } else if (!dump && a == "--repeat") {
                if (i + 1 == argc || !parseInteger(argv[++i], repeat) || repeat < 1) {
                    std::cerr << "check: --repeat must be a positive integer\n";
                    return 1;
                }
            } else if (a == "--shard") {
                if (i + 1 == argc ||
                    !parseShard(argv[++i], shardIndex, shardCount)) {
                    std::cerr << mode << ": expected --shard I/N with 0 <= I < N\n";
                    return 1;
                }
            } else {
                std::cerr << mode << ": unexpected argument " << a << "\n";
                return 1;
            }
        }
        // Parse the corpus into position blocks.
        struct Stored {
            Position pos;
            std::vector<std::string> lines; // CHOOSE/DISC/CMP lines
        };
        std::vector<Stored> stored;
        {
            std::ifstream in(inPath);
            if (!in) {
                std::cerr << "cannot open " << inPath << "\n";
                return 1;
            }
            size_t lineNumber = 0, posIndex = 0;
            auto badLine = [&] {
                std::cerr << inPath << ':' << lineNumber << ": invalid corpus line\n";
                return 1;
            };
            int field = 0;
            bool inBlock = false, selected = false;
            std::string line;
            while (std::getline(in, line)) {
                ++lineNumber;
                std::istringstream is(line);
                std::string kind, extra;
                if (!(is >> kind) || kind.front() == '#') continue;
                if (kind == "POS") {
                    if (inBlock) return badLine();
                    inBlock = true;
                    selected = posIndex++ % shardCount == shardIndex;
                    field = 0;
                    Position pos;
                    if (!(is >> pos.id >> pos.tag >> pos.turns) ||
                        pos.turns < 0 || (is >> extra))
                        return badLine();
                    if (pos.tag != "sim" && pos.tag != "live" && pos.tag != "nocap" &&
                        pos.tag != "plain" && pos.tag != "neutral") {
                        std::cerr << inPath << ':' << lineNumber
                                  << ": unknown profile: " << pos.tag << '\n';
                        return 1;
                    }
                    if (selected) {
                        stored.emplace_back();
                        stored.back().pos = std::move(pos);
                    }
                    continue;
                }
                if (!inBlock) return badLine();
                if (!selected) {
                    if (kind == "END") inBlock = false;
                    continue;
                }
                Stored& cur = stored.back();
                auto readCounts = [&](Counts& counts) {
                    for (int& count : counts)
                        if (!(is >> count) || count < 0 || count > 4) return false;
                    return true;
                };
                if (field == 0 && kind == "HAND") {
                    if (!readCounts(cur.pos.hand)) return badLine();
                } else if (field == 1 && kind == "VIS") {
                    if (!readCounts(cur.pos.vis)) return badLine();
                } else if (field == 2 && kind == "CTX") {
                    auto& ctx = cur.pos.ctx;
                    int ri, fu, op, nd;
                    if (!(is >> ctx.seatWind >> ctx.roundWind >> ctx.nukidora >>
                          ctx.redFives >> ri >> fu >> op >> ctx.junme >> nd))
                        return badLine();
                    if (ctx.seatWind < 27 || ctx.seatWind >= kNorth ||
                        ctx.roundWind < 27 || ctx.roundWind > kNorth ||
                        ctx.nukidora < 0 || ctx.nukidora > 4 ||
                        ctx.redFives < 0 || ctx.redFives > 2 ||
                        ri < 0 || ri > 1 || fu < 0 || fu > 1 || op < 0 || op > 1 ||
                        ctx.junme < 0 || ctx.junme > 55 || nd < 0 || nd > 5)
                        return badLine();
                    ctx.riichi = ri != 0;
                    ctx.furiten = fu != 0;
                    ctx.opponentPressure = op != 0;
                    for (int k = 0; k < nd; ++k) {
                        int d;
                        if (!(is >> d) || d < 0 || d >= kTileTypes || isSanmaPhantom(d))
                            return badLine();
                        ctx.doraIndicators.push_back(d);
                    }
                } else if (field == 3 && kind == "OD") {
                    if (!readCounts(cur.pos.ctx.ownDiscards)) return badLine();
                } else if ((field == 4 && kind == "CHOOSE") ||
                           (field >= 5 && (kind == "DISC" || kind == "CMP"))) {
                    int tile;
                    if (!(is >> tile) || tile < (kind == "CHOOSE" ? -1 : 0) ||
                        tile >= kTileTypes)
                        return badLine();
                    if (kind != "CHOOSE") {
                        for (int k = 0; k < 4; ++k) {
                            std::string bits;
                            if (!(is >> bits)) return badLine();
                            uint64_t value;
                            const char* end = bits.data() + bits.size();
                            const auto parsed = std::from_chars(bits.data(), end, value, 16);
                            if (parsed.ec != std::errc{} || parsed.ptr != end) return badLine();
                        }
                    }
                    cur.lines.push_back(line);
                } else if (field >= 5 && kind == "END") {
                    inBlock = false;
                } else {
                    return badLine();
                }
                if (is >> extra) return badLine();
                if (field < 5) ++field;
            }
            if (inBlock || !in.eof()) return badLine();
        }
        if (stored.empty()) {
            std::cerr << mode << ": no positions selected\n";
            return 1;
        }
        if (dump) {
            EvStats agg;
            bool aggInit = false;
            for (const auto& s : stored) {
                std::ostringstream block;
                EvalOutcome oc;
                evalPosition(s.pos, pow2, agg, aggInit, &block, nullptr, oc);
                std::cout << block.str();
            }
            std::cout.flush();
            if (!std::cout) {
                std::cerr << "dump: cannot write to stdout\n";
                return 1;
            }
            return 0;
        }
        std::cout << "check: " << stored.size() << " positions, pow2 "
                  << (pow2 >= 0 ? std::to_string(pow2)
                                : std::string("(default)"))
                  << ", repeat " << repeat << "\n";
        long totalMismatch = 0;
        size_t totalCompared = 0;
        for (int r = 0; r < repeat; ++r) {
            EvStats agg;
            bool aggInit = false;
            auto t0 = std::chrono::steady_clock::now();
            std::clock_t c0 = std::clock();
            long mism = 0;
            bool printedNotes = false;
            size_t posIdx = 0;
            for (const auto& s : stored) {
                EvalOutcome oc;
                evalPosition(s.pos, pow2, agg, aggInit, nullptr,
                             &s.lines, oc);
                if (++posIdx % 50 == 0)
                    std::cerr << "checked " << posIdx << " / "
                              << stored.size() << "\n";
                mism += oc.mismatches;
                totalCompared += oc.comparedValues;
                if (oc.mismatches > 0 && !printedNotes) {
                    printedNotes = true;
                    std::cout << "position " << s.pos.id << ":\n";
                    for (const auto& n : oc.notes)
                        std::cout << "  " << n << "\n";
                }
            }
            auto t1 = std::chrono::steady_clock::now();
            double wall = std::chrono::duration<double>(t1 - t0).count();
            double cpu = (double)(std::clock() - c0) / CLOCKS_PER_SEC;
            std::cout << "pass " << r << ": mismatches " << mism
                      << ", wall " << wall << " s, cpu " << cpu
                      << " s\n";
            std::cout << "  DP memo (summed over calls): capacity "
                      << agg.cacheCapacity << ", probes "
                      << agg.cacheProbes << ", hits " << agg.cacheHits
                      << ", misses " << (agg.cacheProbes - agg.cacheHits)
                      << ", inserts " << agg.cacheInserts
                      << ", evictions " << agg.cacheEvictions
                      << ", entriesUsed " << agg.cacheEntriesUsed
                      << "\n";
            totalMismatch += mism;
        }
        printRusage("check rusage");
        if (totalMismatch > 0) {
            std::cout << "RESULT: FAIL (" << totalMismatch
                      << " mismatched values)\n";
            return 1;
        }
        if (totalCompared == 0) {
            std::cerr << "check: no EV values compared\n";
            return 1;
        }
        std::cout << "RESULT: PASS (bitwise identical)\n";
        return 0;
    }
    std::cerr << "unknown mode: " << mode << "\n";
    return 1;
}

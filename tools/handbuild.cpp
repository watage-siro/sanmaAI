// Hand-building quantification (post-redesign batch B, 2026-12-08):
// replay simulator mjai logs and measure, for the EV seat only,
// the three hand-building questions from the Codex hand-building
// consult (docs/consult-codex-handbuilding-2026-12-08.md). No
// gameplay code is touched; this is measurement tooling.
//
// EV seat identification: the measurement runs use sim/run_main
// with CRN, which plays each set as 3 hanchan with the EV seat
// rotating 0,1,2 in log order, and each chunk file is a separate
// process starting at rotation 0 -- so the EV seat of a hanchan is
// (hanchan index within its file) % 3.
//
// B1 kokushi: an "observable commitment" (Codex's definition) is
// the first discard of a kyoku where the chosen discard leaves a
// hand whose SOLE decision-shanten leader is kokushi (kokushi
// strictly below standard and below gate-effective chiitoi) while
// an alternative discard left a strictly better competing-route
// shanten (min(standard, gate-effective chiitoi)) than the chosen
// discard did. An "opportunity" is the first discard of a kyoku
// where some discard would have been such a commitment. Buckets
// are the post-discard distinct yaochu type counts of the
// kokushi-led hand. The evaluator's implied win probability at
// those states (SIM profile, the evaluator that played the logs;
// kokushi leading the competing route by >= 2 shanten, so the
// value is kokushi-dominated) is compared with the developer's
// benchmarks (8 types 4.9%, 9: 9.4%, 10: 17.7%, 11: 32.3%).
//
// B2 North: at every EV-seat draw decision holding a North with
// drawable tiles left and no riichi (the exact point where
// EvPlayer applies nukiGuardOk), classify the guard outcome with
// the sim's own guard logic: pass (nuki taken), last-North
// kokushi veto, gated-shanten veto. The classification is
// cross-checked against the log (a pass must be followed by a
// nukidora event, a veto must not); mismatches are reported.
// Stratified by North multiplicity and by a honitsu-lean cohort
// (off-suit tiles vs the dominant suit, honors excluded).
//
// B3 flexibility (early closed-hand decisions, own draws <= 6;
// routes = standard and chiitoi, raw route shantens): a route is
// "in play" when its best achievable post-discard shanten is
// within 1 of the other route's. "Avoidable route loss": the
// chosen discard leaves an in-play route with zero live improving
// copies (unseen copies of tiles that lower that route's shanten)
// while an alternative kept both routes' live copies > 0 without
// worsening either route's shanten vs the chosen discard.
// "Route setback": the chosen discard leaves one route above its
// best achievable shanten while matching the best on the other
// route (a route trade-off). Live copies use the decision-time
// visible set (melds, unclaimed rivers, nukied Norths, dora
// indicators) plus the candidate discard itself removed.
//
// Caveats: temporary / riichi furiten is not reconstructed from
// logs (ctx.furiten = false); it can only affect the ron part of
// the rare tenpai-state evaluations in B1, not the commitment /
// opportunity classification. Red fives for B1 evaluations are
// counted from the 14-tile hand, mirroring the sim's ctx.
//
// C2 shadow mode (--shadow; post-redesign batch C2, 2026-12-08):
// at every gated-shanten-veto decision of B2, shadow-score the
// nuki the guard refused, WITHOUT changing any behaviour. Both
// branches are valued by the same "line value": the best root
// discard/riichi line of a 14-tile hand -- the best dama discard
// EV from evaluateDiscardsEv, raised to the best riichi-line EV
// when a tenpai discard's riichi value beats its own dama value
// (mirroring EvPlayer::onDraw's riichi comparison, minus the
// 1000-point score gate, which replay cannot see; the drawable
// >= 3 gate IS applied). The hold value is the line value of
// the 14-tile hand as-is; the nuki value averages, over the
// immediate replacement draw (pool = unseen copies after
// removing one North into the nuki pile, nukidora +1), the line
// value of the drawn hand -- or the tsumo score when the draw
// completes the hand with a yaku. Both branches use the SIM
// profile and the decision-time turns-ahead (the nuki branch
// recomputes it after the replacement draw consumes a wall
// tile, and its junme advances by one) -- with two practical
// caps, both applied symmetrically to the two branches: the
// horizon is capped at 3 turns (measured on the screening
// corpus, deeper line values on the wide hands that collect
// vetoes are impractical: a full-horizon gated-4 hold branch
// alone costs 38 s, single drawn hands over 120 s, and even
// T=6 stalls on single positions for tens of minutes), and a
// position is abandoned (counted separately) when its draw
// evaluations pass 30 s in total. Replacement draws of
// 5p/5s are valued as plain tiles (the red copy's extra dora is
// missed with weight 1/4 on those types; a small
// one-directional undervaluation of nuki).
// Reports how often nuki would have won the comparison.
//
// Usage: handbuild [--shadow] <log.jsonl> [more logs...]
// (report on stdout)

#include <algorithm>
#include <chrono>
#include <array>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "nlohmann/json.hpp"

#include "ev.h"
#include "score.h"
#include "shanten.h"

using namespace sanma;
using json = nlohmann::json;

namespace {

bool isYaochu(int t) {
    if (t >= 27) return true;
    int r = t % 9;
    return r == 0 || r == 8;
}

int yaochuTypes(const Counts& c) {
    int n = 0;
    for (int t = 0; t < kTileTypes; ++t)
        if (c[t] > 0 && isYaochu(t)) ++n;
    return n;
}

// Gate-effective chiitoi shanten: chiitoi counts as a decision
// route only under the project's gate (chiitoi <= 0 always counts).
int chiitoiEff(const Counts& after, int stdSh) {
    int c = shantenChiitoi(after);
    if (c <= 0 || (pairCount(after) >= 4 && stdSh >= 3)) return c;
    return 99;
}

// ---- small memos for route shantens (hands repeat across
// candidate discards) ----
using Key128 = unsigned __int128;
Key128 packC(const Counts& c) {
    Key128 k = 0;
    for (int t = kTileTypes - 1; t >= 0; --t)
        k = (k << 3) | (unsigned)(c[t] & 7);
    return k;
}
struct KeyHash {
    size_t operator()(const Key128& k) const {
        uint64_t lo = (uint64_t)k, hi = (uint64_t)(k >> 64);
        uint64_t x = lo ^ (hi * 0x9e3779b97f4a7c15ULL);
        x ^= x >> 30;
        x *= 0xbf58476d1ce4e5b9ULL;
        x ^= x >> 27;
        return (size_t)x;
    }
};
std::unordered_map<Key128, int, KeyHash> memoStd, memoChii;
int stdSh(const Counts& c) {
    Key128 k = packC(c);
    auto it = memoStd.find(k);
    if (it != memoStd.end()) return it->second;
    int v = shantenStandard(c);
    memoStd.emplace(k, v);
    return v;
}
int chiiSh(const Counts& c) {
    Key128 k = packC(c);
    auto it = memoChii.find(k);
    if (it != memoChii.end()) return it->second;
    int v = shantenChiitoi(c);
    memoChii.emplace(k, v);
    return v;
}

struct MeldRec {
    int kind = 0; // 0 pon, 1 daiminkan, 2 ankan, 3 kakan (meld kind unused beyond openness)
    bool open = false;
    std::vector<int> tiles;
    int calledType = -1;
};

struct Replay {
    // config
    EvParams simParams;
    EvParams noCapParams; // tierCapsEnabled = false, for B1's
                          // full-horizon implied-wp comparison

    // per-file / per-hanchan
    long gamesInFile = 0;
    int evSeat = -1;

    // per-kyoku state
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
    long kyokuIdx = -1;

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
        for (const auto& m : melds[p])
            if (m.open) return false;
        return true;
    }
    int drawable() const { return 55 - tsumoCount; }
    int turnsAhead() const {
        int t = drawable() / 3;
        return std::max(1, std::min(12, t));
    }
    EvContext makeCtx(const Counts& hand14) const {
        EvContext c;
        c.seatWind = 27 + ((evSeat - oya + 3) % 3);
        c.roundWind = roundWind;
        c.doraIndicators = doraInd;
        c.nukidora = nuki[evSeat];
        c.redFives = reds[evSeat] + meldReds[evSeat];
        (void)hand14;
        c.furiten = false; // not reconstructible; see header
        c.ownDiscards = discardCounts[evSeat];
        c.opponentPressure = false;
        for (int p = 0; p < 3; ++p)
            if (p != evSeat && (riichi[p] || (int)melds[p].size() >= 2))
                c.opponentPressure = true;
        c.junme = ownDraws[evSeat];
        return c;
    }

    // ---------- B1 per-kyoku accumulators ----------
    bool kHasDecision = false;
    bool kFirstDecSoleLed = false;
    bool kAnyTied = false;
    bool kHasOpportunity = false;
    int kOppBucket = -1;
    int kOppBucketsSeen = 0; // bitset over buckets with an opportunity
    bool kHasCommitment = false;
    int kCommitBucket = -1;
    // implied-wp records: (yaochu types, wp) at first opportunity /
    // first commitment of the kyoku, SIM params and no-cap T=12.
    std::vector<std::pair<int, double>> wpAtOpportunity, wpAtCommitment,
        wpAtOpportunityNC, wpAtCommitmentNC;

    // ---------- B2 per-kyoku accumulators ----------
    int kEligible = 0;
    int kVetoesBeforeNuki = 0;
    bool kNukiTaken = false;
    int kVetoesTotal = 0;

    // ---------- global stats ----------
    long hanchan = 0, kyoku = 0;
    long decisions = 0;          // captured EV discard decisions
    long decSoleLedChosen = 0;   // decision-level chosen sole-led
    long decCommitments = 0;     // decision-level commitments
    long kyokuWithDecisions = 0;
    long kyokuFirstSole = 0, kyokuTied = 0;
    // buckets: 0: <=8, 1: 9, 2: 10, 3: 11+
    auto bucketOf(int y) {
        return y <= 8 ? 0 : y == 9 ? 1 : y == 10 ? 2 : 3;
    }
    long oppKyokuByBucket[4]{};
    long commitKyokuByBucket[4]{};
    long oppKyokuPresence[4]{};
    long oppDecByBucket[4]{};
    long commitDecByBucket[4]{};
    std::map<int, std::vector<double>> wpOppByY, wpCommitByY,
        wpOppByYnc, wpCommitByYnc;

    // B2 globals
    long nukiDecisions = 0, nukiTaken = 0, vetoKokushi = 0,
         vetoShanten = 0, nukiMismatch = 0;
    // ---------- C2 shadow accumulators ----------
    bool shadowMode = false;
    struct ShadowAgg {
        long n = 0, evWins = 0, wpWins = 0, completions = 0;
        double sumHold = 0, sumNuki = 0, sumDiff = 0;
    };
    ShadowAgg shAll, shNorth[3], shHon[3], shGated[3];
    long shadowSkipped = 0;
    long shadowBudgetSkipped = 0; // positions abandoned over the
                                   // per-position time budget
    int nukiExpect = -1; // 0 none, 1 expect nuki, 2 expect no-nuki
    std::map<int, long> vetoBeforeHist; // vetoes before first nuki
    long kyokuNorthHeldNoNuki = 0, noNukiVetoSum = 0;
    // strata: [northCount 1,2,3+] x [pass, vetoK, vetoS]
    long strataN[3][3]{};
    // strata: [offSuit <=2, 3-4, >=5] x [pass, vetoK, vetoS]
    long strataH[3][3]{};

    // B3 globals (junme buckets: 0: <=6, 1: 7-9, 2: >=10)
    long flexDec[3]{}, flexBoth[3]{}, flexLoss[3]{}, flexSetback[3]{},
        flexBothWorse[3]{}, flexDead[3]{};

    void flushKyoku() {
        if (kyokuIdx < 0) return;
        if (kHasDecision) {
            kyokuWithDecisions++;
            if (kFirstDecSoleLed) kyokuFirstSole++;
            if (kAnyTied) kyokuTied++;
            if (kHasOpportunity) oppKyokuByBucket[kOppBucket]++;
            if (kHasCommitment) commitKyokuByBucket[kCommitBucket]++;
            for (int b = 0; b < 4; ++b)
                if (kOppBucketsSeen & (1 << b)) oppKyokuPresence[b]++;
            for (auto& pr : wpAtOpportunity) wpOppByY[pr.first].push_back(pr.second);
            for (auto& pr : wpAtCommitment) wpCommitByY[pr.first].push_back(pr.second);
            for (auto& pr : wpAtOpportunityNC) wpOppByYnc[pr.first].push_back(pr.second);
            for (auto& pr : wpAtCommitmentNC) wpCommitByYnc[pr.first].push_back(pr.second);
        }
        if (kEligible > 0 && !kNukiTaken) {
            kyokuNorthHeldNoNuki++;
            noNukiVetoSum += kVetoesTotal;
        }
        if (kNukiTaken) vetoBeforeHist[kVetoesBeforeNuki]++;
        // reset
        kHasDecision = false;
        kFirstDecSoleLed = false;
        kAnyTied = false;
        kHasOpportunity = false;
        kOppBucket = -1;
        kOppBucketsSeen = 0;
        kHasCommitment = false;
        kCommitBucket = -1;
        wpAtOpportunity.clear();
        wpAtCommitment.clear();
        wpAtOpportunityNC.clear();
        wpAtCommitmentNC.clear();
        kEligible = 0;
        kVetoesBeforeNuki = 0;
        kNukiTaken = false;
        kVetoesTotal = 0;
    }

    void onStartKyoku(const json& ev) {
        flushKyoku();
        kyoku++;
        kyokuIdx++;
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
        nukiExpect = -1;
        oya = ev.value("oya", 0);
        std::string bakaze = ev.value("bakaze", "E");
        roundWind = bakaze == "S" ? 28 : bakaze == "W" ? 29 : 27;
        int dm = tileIndex(ev.value("dora_marker", "?"));
        if (dm >= 0) doraInd.push_back(dm);
        const json& tehais = ev["tehai"];
        for (int p = 0; p < 3 && p < (int)tehais.size(); ++p) {
            for (const auto& ts : tehais[p]) {
                std::string t = ts.get<std::string>();
                int idx = tileIndex(t);
                if (idx < 0) continue;
                hand[p][idx]++;
                if (isRedFive(t)) reds[p]++;
            }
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

    // ----- C2: line value of a 14-tile hand (best discard/riichi)
    // Mirrors EvPlayer::onDraw's decision value without the
    // kokushi screen and without the score gate (scores are not
    // reconstructed in replay); the drawable >= 3 riichi gate is
    // the caller's `drawableNow`.
    bool lineValue(const Counts& h14, const Counts& vis,
                   const EvContext& ctx, int T, int drawableNow,
                   double& evOut, double& wpOut) {
        auto evals = evaluateDiscardsEv(h14, vis, ctx, simParams, T);
        if (evals.empty()) return false;
        evOut = evals.front().ev;
        wpOut = evals.front().winProb;
        if (drawableNow >= 3) {
            double bestRiEv = 0.0, bestRiWp = 0.0;
            bool haveRi = false;
            for (const auto& e : evals) {
                Counts after = h14;
                after[e.tile]--;
                if (shantenGated(after) != 0) continue;
                Counts visAfter = vis;
                visAfter[e.tile]++;
                EvContext hctx = ctx;
                hctx.ownDiscards[e.tile]++;
                EvResult dama =
                    evaluateHand(after, visAfter, hctx, simParams, T);
                EvContext rctx = hctx;
                rctx.riichi = true;
                EvResult ri =
                    evaluateHand(after, visAfter, rctx, simParams, T);
                if (ri.ev > dama.ev && (!haveRi || ri.ev > bestRiEv)) {
                    haveRi = true;
                    bestRiEv = ri.ev;
                    bestRiWp = ri.winProb;
                }
            }
            if (haveRi && bestRiEv > evOut) {
                evOut = bestRiEv;
                wpOut = bestRiWp;
            }
        }
        return true;
    }

    // ----- C2: shadow-score a gated-shanten veto (see header) --
    void shadowCompare(const Counts& h14, int nIdx, int hIdx) {
        try {
            const Counts vis = visibleNow();
            const EvContext ctx = makeCtx(h14);
            const int gated = shantenGated(h14);
            // Horizon (see header): both branches use the
            // decision-time turns-ahead capped at 3 turns --
            // deeper line values on the wide hands that collect
            // vetoes proved impractical in the nuki branch
            // (single positions stalling a corpus run for tens
            // of minutes at T=6 and beyond).
            const int T = std::min(turnsAhead(), 3);
            const auto clkStart = std::chrono::steady_clock::now();
            double holdEv, holdWp;
            if (!lineValue(h14, vis, ctx, T, drawable(), holdEv,
                           holdWp)) {
                shadowSkipped++;
                return;
            }
            Counts hand13 = h14;
            hand13[kNorth]--;
            Counts vis2 = vis;
            vis2[kNorth]++; // the nukied North joins the visible set
            EvContext ctx2 = ctx;
            ctx2.nukidora++;
            ctx2.junme++; // the replacement draw is a new own draw
            const int T2 =
                std::min(T, std::max(1, std::min(12, (drawable() - 1) / 3)));
            double wsum = 0, evSum = 0, wpSum = 0;
            long completions = 0;
            for (int t = 0; t < kTileTypes; ++t) {
                if (t >= 1 && t <= 7) continue; // phantom manzu
                const int copies = 4 - hand13[t] - vis2[t];
                if (copies <= 0) continue;
                // Per-position budget: abandon the position when
                // the draw evaluations pass 30 s in total (counted
                // as budget-skipped, reported separately). A
                // single evaluation cannot be interrupted, but
                // the run as a whole stays bounded.
                if (std::chrono::duration<double>(
                        std::chrono::steady_clock::now() - clkStart)
                        .count() > 30.0) {
                    shadowBudgetSkipped++;
                    return;
                }
                Counts h14b = hand13;
                h14b[t]++;
                double vEv, vWp;
                bool valued = false;
                if (shanten(h14b) == -1) {
                    ScoreContext sc;
                    sc.seatWind = ctx.seatWind;
                    sc.roundWind = ctx.roundWind;
                    sc.tsumo = true;
                    sc.doraIndicators = ctx.doraIndicators;
                    sc.nukidora = ctx2.nukidora;
                    sc.redFives = ctx.redFives;
                    const ScoreResult sr =
                        scoreHand(hand13, {}, t, sc);
                    if (sr.win) {
                        vEv = sr.totalPoints;
                        vWp = 1.0;
                        completions++;
                        valued = true;
                    }
                }
                if (!valued) {
                    if (!lineValue(h14b, vis2, ctx2, T2,
                                   drawable() - 1, vEv, vWp))
                        continue;
                }
                wsum += copies;
                evSum += copies * vEv;
                wpSum += copies * vWp;
            }
            if (wsum <= 0) {
                shadowSkipped++;
                return;
            }
            const double nukiEv = evSum / wsum;
            const double nukiWp = wpSum / wsum;
            auto upd = [&](ShadowAgg& a) {
                a.n++;
                a.sumHold += holdEv;
                a.sumNuki += nukiEv;
                a.sumDiff += nukiEv - holdEv;
                if (nukiEv > holdEv) a.evWins++;
                if (nukiWp > holdWp) a.wpWins++;
                a.completions += completions;
            };
            upd(shAll);
            upd(shNorth[nIdx]);
            upd(shHon[hIdx]);
            upd(shGated[gated <= 1 ? 0 : gated == 2 ? 1 : 2]);
        } catch (const std::exception&) {
            shadowSkipped++;
        }
    }

    // ----- B2: classify the nuki decision at an EV-seat draw -----
    void nukiDecision(const Counts& h14) {
        if (riichi[evSeat]) return;
        if (h14[kNorth] <= 0) return;
        if (drawable() <= 0) return;
        if (shanten(h14) == -1) return; // tsumo win instead
        kEligible++;
        nukiDecisions++;
        // honitsu cohort from full possession (closed + melds)
        Counts full = h14;
        for (const auto& m : melds[evSeat])
            for (int t : m.tiles) full[t]++;
        int suitCnt[3] = {0, 0, 0};
        for (int t = 0; t < 27; ++t) suitCnt[t / 9] += full[t];
        int dom = 0;
        for (int s = 1; s < 3; ++s)
            if (suitCnt[s] > suitCnt[dom]) dom = s;
        int offSuit = 0;
        for (int s = 0; s < 3; ++s)
            if (s != dom) offSuit += suitCnt[s];
        int hIdx = offSuit <= 2 ? 0 : offSuit <= 4 ? 1 : 2;
        int nIdx = h14[kNorth] >= 3 ? 2 : h14[kNorth] - 1;
        // guard, mirroring sim nukiGuardOk with reason codes
        Counts after = h14;
        after[kNorth]--;
        const int kokushi = shantenKokushi(h14);
        int cls; // 0 pass, 1 kokushi veto, 2 shanten veto
        if ((kokushi <= 1 || kokushi == shanten(h14)) &&
            after[kNorth] == 0)
            cls = 1;
        else if (shantenGated(after) > shantenGated(h14))
            cls = 2;
        else
            cls = 0;
        strataN[nIdx][cls]++;
        strataH[hIdx][cls]++;
        if (shadowMode && cls == 2) shadowCompare(h14, nIdx, hIdx);
        if (cls == 0) {
            nukiTaken++;
            if (!kNukiTaken) {
                kNukiTaken = true;
                // vetoes so far stay in kVetoesBeforeNuki
            }
            nukiExpect = 1;
        } else {
            if (cls == 1) vetoKokushi++; else vetoShanten++;
            kVetoesTotal++;
            if (!kNukiTaken) kVetoesBeforeNuki++;
            nukiExpect = 2;
        }
    }

    // ----- B1/B3: analyse an EV-seat discard decision -----
    void discardDecision(const Counts& h14, int chosen) {
        decisions++;
        const bool firstOfKyoku = !kHasDecision;
        kHasDecision = true;
        const Counts vis = visibleNow();
        struct Cand {
            int tile;
            Counts after;
            int k, s, ce, comp, y;
            bool sole;
        };
        std::vector<Cand> cands;
        for (int d = 0; d < kTileTypes; ++d) {
            if (h14[d] == 0) continue;
            Cand c;
            c.tile = d;
            c.after = h14;
            c.after[d]--;
            c.k = shantenKokushi(c.after);
            c.s = shantenStandard(c.after);
            c.ce = chiitoiEff(c.after, c.s);
            c.comp = std::min(c.s, c.ce);
            c.y = yaochuTypes(c.after);
            c.sole = c.k < c.s && c.k < c.ce;
            cands.push_back(c);
        }
        const Cand* ch = nullptr;
        for (const auto& c : cands)
            if (c.tile == chosen) ch = &c;
        if (!ch) return;
        // tied-leader note: kokushi shares the decision lead
        int g = shantenGated(ch->after);
        if (ch->k == g && !ch->sole) kAnyTied = true;
        if (ch->sole) {
            decSoleLedChosen++;
            if (firstOfKyoku) kFirstDecSoleLed = true;
        }
        // Opportunity at this decision: some candidate is sole-led
        // and an alternative improves the competing route vs that
        // candidate. The representative candidate is the one with
        // the smallest kokushi shanten (deepest pull), ties by the
        // largest type count.
        {
            const Cand* rep = nullptr;
            for (const auto& c : cands) {
                if (!c.sole) continue;
                bool alt = false;
                for (const auto& o : cands)
                    if (o.tile != c.tile && o.comp < c.comp) alt = true;
                if (!alt) continue;
                if (!rep || c.k < rep->k ||
                    (c.k == rep->k && c.y > rep->y))
                    rep = &c;
            }
            if (rep) {
                oppDecByBucket[bucketOf(rep->y)]++;
                kOppBucketsSeen |= 1 << bucketOf(rep->y);
                if (!kHasOpportunity) {
                    kHasOpportunity = true;
                    kOppBucket = bucketOf(rep->y);
                    if (rep->comp - rep->k >= 2) {
                        Counts visA = vis;
                        visA[rep->tile]++;
                        EvContext ctx = makeCtx(h14);
                        ctx.ownDiscards[rep->tile]++;
                        try {
                            EvResult r = evaluateHand(rep->after, visA, ctx,
                                                      simParams,
                                                      turnsAhead());
                            wpAtOpportunity.push_back({rep->y, r.winProb});
                            EvResult rn = evaluateHand(rep->after, visA,
                                                       ctx, noCapParams,
                                                       12);
                            wpAtOpportunityNC.push_back(
                                {rep->y, rn.winProb});
                        } catch (const std::exception&) {
                        }
                    }
                }
            }
        }
        // commitment: the CHOSEN discard is such a candidate
        if (ch->sole) {
            bool alt = false;
            for (const auto& o : cands)
                if (o.tile != chosen && o.comp < ch->comp) alt = true;
            if (alt) {
                decCommitments++;
                commitDecByBucket[bucketOf(ch->y)]++;
                if (!kHasCommitment) {
                    kHasCommitment = true;
                    kCommitBucket = bucketOf(ch->y);
                    if (ch->comp - ch->k >= 2) {
                        Counts visA = vis;
                        visA[chosen]++;
                        EvContext ctx = makeCtx(h14);
                        ctx.ownDiscards[chosen]++;
                        try {
                            EvResult r = evaluateHand(ch->after, visA, ctx,
                                                      simParams,
                                                      turnsAhead());
                            wpAtCommitment.push_back({ch->y, r.winProb});
                            EvResult rn = evaluateHand(ch->after, visA,
                                                       ctx, noCapParams,
                                                       12);
                            wpAtCommitmentNC.push_back(
                                {ch->y, rn.winProb});
                        } catch (const std::exception&) {
                        }
                    }
                }
            }
        }
        // ----- B3 flexibility -----
        const int jb = ownDraws[evSeat] <= 6 ? 0
                       : ownDraws[evSeat] <= 9 ? 1
                                                   : 2;
        flexDec[jb]++;
        // route data per candidate
        struct RC {
            int s, c;
            int sCopies, cCopies;
        };
        std::vector<RC> rc(cands.size());
        int minS = 99, minC = 99;
        for (size_t i = 0; i < cands.size(); ++i) {
            rc[i].s = stdSh(cands[i].after);
            rc[i].c = chiiSh(cands[i].after);
            minS = std::min(minS, rc[i].s);
            minC = std::min(minC, rc[i].c);
        }
        const bool bothInPlay =
            std::abs(minS - minC) <= 1;
        if (!bothInPlay) return;
        flexBoth[jb]++;
        auto liveCopies = [&](const Counts& after, bool chiitoiRoute,
                              int routeSh, int selfTile) {
            int total = 0;
            Counts w = after;
            for (int t = 0; t < kTileTypes; ++t) {
                if (isSanmaPhantom(t)) continue;
                int rem = 4 - after[t] - vis[t] - (t == selfTile ? 1 : 0);
                if (rem <= 0) continue;
                w[t]++;
                int ns = chiitoiRoute ? chiiSh(w) : stdSh(w);
                w[t]--;
                if (ns < routeSh) total += rem;
            }
            return total;
        };
        size_t ci = 0;
        for (size_t i = 0; i < cands.size(); ++i)
            if (cands[i].tile == chosen) ci = i;
        for (size_t i = 0; i < cands.size(); ++i) {
            rc[i].sCopies =
                liveCopies(cands[i].after, false, rc[i].s, cands[i].tile);
            rc[i].cCopies =
                liveCopies(cands[i].after, true, rc[i].c, cands[i].tile);
        }
        const RC& chc = rc[ci];
        if (chc.sCopies == 0 || chc.cCopies == 0) flexDead[jb]++;
        const bool lossHere =
            (chc.sCopies == 0 || chc.cCopies == 0) &&
            [&] {
                for (size_t i = 0; i < cands.size(); ++i) {
                    if ((int)i == (int)ci) continue;
                    if (rc[i].sCopies > 0 && rc[i].cCopies > 0 &&
                        rc[i].s <= chc.s && rc[i].c <= chc.c)
                        return true;
                }
                return false;
            }();
        if (lossHere) flexLoss[jb]++;
        const bool setback =
            (chc.s > minS && chc.c == minC) ||
            (chc.c > minC && chc.s == minS);
        if (setback) flexSetback[jb]++;
        if (chc.s > minS && chc.c > minC) flexBothWorse[jb]++;
    }

    void onEvent(const json& ev) {
        const std::string type = ev.value("type", "");
        const int actor = ev.value("actor", -1);
        // nuki cross-check: first EV-seat event after a classified
        // decision decides whether the log agrees with the guard.
        if (actor == evSeat && nukiExpect > 0 &&
            type != "tsumo" /* the classifying event itself is past */) {
            // (the expectation is set inside nukiDecision, which runs
            // while processing the tsumo event; any later EV event
            // reaches here)
            if (nukiExpect == 1 && type != "nukidora") nukiMismatch++;
            if (nukiExpect == 2 && type == "nukidora") nukiMismatch++;
            nukiExpect = -1;
        }
        if (type == "start_game") {
            evSeat = (int)(gamesInFile % 3);
            gamesInFile++;
            hanchan++;
        } else if (type == "start_kyoku") {
            onStartKyoku(ev);
        } else if (type == "tsumo") {
            if (actor < 0 || actor >= 3) return;
            tsumoCount++;
            ownDraws[actor]++;
            addTile(actor, ev.value("pai", "?"));
            if (actor == evSeat) nukiDecision(hand[evSeat]);
        } else if (type == "dahai") {
            if (actor < 0 || actor >= 3) return;
            std::string pai = ev.value("pai", "?");
            int idx = tileIndex(pai);
            if (actor == evSeat && menzen(evSeat) && !riichi[evSeat]) {
                int total = 0;
                for (int v : hand[evSeat]) total += v;
                if (total % 3 == 2 && idx >= 0)
                    discardDecision(hand[evSeat], idx);
            }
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
            std::string pai = ev.value("pai", "?");
            int pidx = tileIndex(pai);
            MeldRec m;
            m.open = true;
            m.kind = type == "pon" ? 0 : 1;
            m.calledType = pidx;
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
            m.open = false;
            m.kind = 2;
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
            std::string pai = ev.value("pai", "?");
            int pidx = tileIndex(pai);
            removeTile(actor, pai);
            for (auto& m : melds[actor])
                if (m.kind == 0 && m.calledType == pidx) {
                    m.kind = 3;
                    if (pidx >= 0) m.tiles.push_back(pidx);
                    break;
                }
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

std::string f1(double v) {
    std::ostringstream os;
    os.setf(std::ios::fixed);
    os.precision(1);
    os << v;
    return os.str();
}
std::string f2(double v) {
    std::ostringstream os;
    os.setf(std::ios::fixed);
    os.precision(2);
    os << v;
    return os.str();
}
std::string pct(double num, double den) {
    if (den <= 0) return "-";
    return f1(100.0 * num / den) + "%";
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: handbuild [--shadow] <log.jsonl> [more...]\n";
        return 1;
    }
    Replay rep;
    rep.simParams = EvParams{};
    rep.simParams.commonTurnCapEnabled = false; // Replay historical logs with pre-cap SIM parameters.
    rep.simParams.commonTurnEnabled = false; // Stored reference predates common T.
    rep.simParams.tierCapShanten1 = 8;
    rep.simParams.tierCapShanten2 = 5;
    rep.noCapParams = EvParams{};
    rep.noCapParams.commonTurnCapEnabled = false; // Preserve the full-horizon comparison.
    rep.noCapParams.commonTurnEnabled = false; // Stored reference predates common T.
    rep.noCapParams.tierCapsEnabled = false;
    int files = 0;
    for (int fi = 1; fi < argc; ++fi) {
        if (std::string(argv[fi]) == "--shadow") {
            rep.shadowMode = true;
            continue;
        }
        files++;
        std::ifstream in(argv[fi]);
        if (!in) {
            std::cerr << "cannot open " << argv[fi] << "\n";
            return 1;
        }
        rep.gamesInFile = 0;
        std::string line;
        while (std::getline(in, line)) {
            if (line.empty()) continue;
            json ev = json::parse(line);
            rep.onEvent(ev);
        }
        rep.flushKyoku();
        rep.kyokuIdx = -1;
    }

    std::ostringstream os;
    os << "# Hand-building quantification (batch B)\n\n";
    os << "Corpus: " << files << " log files, " << rep.hanchan
       << " hanchan, " << rep.kyoku << " kyoku. EV-seat closed-hand "
          "discard decisions captured: "
       << rep.decisions << " over " << rep.kyokuWithDecisions
       << " kyoku.\n\n";

    os << "## B1 kokushi commitments\n\n";
    long oppTot = 0, comTot = 0;
    for (int b = 0; b < 4; ++b) {
        oppTot += rep.oppKyokuByBucket[b];
        comTot += rep.commitKyokuByBucket[b];
    }
    os << "Kyoku with an opportunity: " << oppTot << " / "
       << rep.kyokuWithDecisions << " (" << pct(oppTot, rep.kyokuWithDecisions)
       << "); kyoku with a commitment: " << comTot << " ("
       << pct(comTot, rep.kyokuWithDecisions) << " of kyoku, "
       << pct(comTot, oppTot) << " of opportunities).\n";
    os << "Decision level: chosen sole-kokushi-led discards "
       << rep.decSoleLedChosen << " / " << rep.decisions << " ("
       << pct(rep.decSoleLedChosen, rep.decisions)
       << "); commitments " << rep.decCommitments << ".\n";
    os << "First decision of the kyoku already sole-kokushi-led: "
       << rep.kyokuFirstSole << " kyoku; kokushi co-led (tied) at "
          "the chosen discard in "
       << rep.kyokuTied << " kyoku.\n\n";
    os << "| post-discard yaochu types | opportunity decisions | "
          "commitment decisions | commit rate | kyoku with an "
          "opportunity | kyoku committed (first) |\n"
          "|---|---|---|---|---|---|\n";
    const char* bname[4] = {"<=8", "9", "10", "11+"};
    for (int b = 0; b < 4; ++b) {
        os << "| " << bname[b] << " | " << rep.oppDecByBucket[b]
           << " | " << rep.commitDecByBucket[b] << " | "
           << pct(rep.commitDecByBucket[b], rep.oppDecByBucket[b])
           << " | " << rep.oppKyokuPresence[b] << " | "
           << rep.commitKyokuByBucket[b] << " |\n";
    }
    os << "\nEvaluator-implied win probability at kokushi-led "
          "states (first opportunity / first commitment of the "
          "kyoku; kokushi lead >= 2 over the competing route). "
          "The SIM column is the evaluator that played the logs "
          "(tier caps on: a far hand's horizon is capped at "
          "shanten + 2 turns); the no-cap column removes the tier "
          "caps at T = 12, closer to the full-kyoku terms of the "
          "developer's benchmarks (which also ignore opponent "
          "wins, i.e. carry no gamma discount):\n\n";
    os << "| yaochu types | opp n | implied wp (SIM) | implied wp "
          "(no caps) | developer benchmark | commit n | implied wp "
          "(SIM) | implied wp (no caps) |\n"
          "|---|---|---|---|---|---|---|---|\n";
    const double bench[14] = {0, 0, 0, 0, 0, 0, 0, 0, 4.9, 9.4, 17.7,
                              32.3, 0, 0};
    for (int y = 7; y <= 13; ++y) {
        auto io = rep.wpOppByY.find(y);
        auto ic = rep.wpCommitByY.find(y);
        auto ion = rep.wpOppByYnc.find(y);
        auto icn = rep.wpCommitByYnc.find(y);
        if (io == rep.wpOppByY.end() && ic == rep.wpCommitByY.end())
            continue;
        auto mean = [](const std::vector<double>& v) {
            double s = 0;
            for (double x : v) s += x;
            return v.empty() ? 0.0 : 100.0 * s / (double)v.size();
        };
        auto cell = [&](std::map<int, std::vector<double>>::iterator it,
                        std::map<int, std::vector<double>>& m) {
            return it == m.end() ? std::string("-")
                                 : f1(mean(it->second)) + "%";
        };
        os << "| " << y << " | "
           << (io == rep.wpOppByY.end() ? 0 : (long)io->second.size())
           << " | " << cell(io, rep.wpOppByY) << " | "
           << cell(ion, rep.wpOppByYnc) << " | "
           << (bench[y] > 0 ? f1(bench[y]) + "%" : "-") << " | "
           << (ic == rep.wpCommitByY.end() ? 0 : (long)ic->second.size())
           << " | " << cell(ic, rep.wpCommitByY) << " | "
           << cell(icn, rep.wpCommitByYnc) << " |\n";
    }

    os << "\n## B2 North holding\n\n";
    os << "Eligible decisions (EV seat draws holding North, wall "
          "left, no riichi): "
       << rep.nukiDecisions << ". Nukis taken: " << rep.nukiTaken
       << " (" << pct(rep.nukiTaken, rep.nukiDecisions)
       << "); vetoes: kokushi clause " << rep.vetoKokushi
       << ", gated-shanten " << rep.vetoShanten
       << ". Guard-vs-log mismatches: " << rep.nukiMismatch << ".\n\n";
    os << "Vetoes before the first nuki of a kyoku (kyoku with a "
          "nuki):\n\n| vetoes before | kyoku |\n|---|---|\n";
    for (auto& kv : rep.vetoBeforeHist)
        os << "| " << kv.first << " | " << kv.second << " |\n";
    os << "\nKyoku where North was held (eligible decision) but "
          "never extracted: "
       << rep.kyokuNorthHeldNoNuki << ", mean eligible decisions "
          "in them: "
       << (rep.kyokuNorthHeldNoNuki
               ? f2((double)rep.noNukiVetoSum / rep.kyokuNorthHeldNoNuki)
               : std::string("-"))
       << " (all vetoed by construction).\n\n";
    os << "By North multiplicity at the decision:\n\n";
    os << "| Norths held | decisions | nuki | kokushi veto | "
          "shanten veto | veto rate |\n|---|---|---|---|---|---|\n";
    const char* nname[3] = {"1", "2", "3+"};
    for (int i = 0; i < 3; ++i) {
        long tot = rep.strataN[i][0] + rep.strataN[i][1] + rep.strataN[i][2];
        os << "| " << nname[i] << " | " << tot << " | "
           << rep.strataN[i][0] << " | " << rep.strataN[i][1] << " | "
           << rep.strataN[i][2] << " | "
           << pct(rep.strataN[i][1] + rep.strataN[i][2], tot) << " |\n";
    }
    os << "\nBy honitsu lean (off-suit tiles vs dominant suit, "
          "honors excluded):\n\n";
    os << "| off-suit tiles | decisions | nuki | kokushi veto | "
          "shanten veto | veto rate |\n|---|---|---|---|---|---|\n";
    const char* hname[3] = {"<=2 (leaning)", "3-4", ">=5"};
    for (int i = 0; i < 3; ++i) {
        long tot = rep.strataH[i][0] + rep.strataH[i][1] + rep.strataH[i][2];
        os << "| " << hname[i] << " | " << tot << " | "
           << rep.strataH[i][0] << " | " << rep.strataH[i][1] << " | "
           << rep.strataH[i][2] << " | "
           << pct(rep.strataH[i][1] + rep.strataH[i][2], tot) << " |\n";
    }

    os << "\n## B3 flexibility (standard vs chiitoi routes)\n\n";
    os << "| own draws | decisions | both routes in play | "
          "chosen leaves a route dead | avoidable route loss | "
          "route setback | both routes worsened |\n"
          "|---|---|---|---|---|---|---|\n";
    const char* jname[3] = {"<=6 (early)", "7-9", ">=10"};
    for (int b = 0; b < 3; ++b) {
        os << "| " << jname[b] << " | " << rep.flexDec[b] << " | "
           << rep.flexBoth[b] << " (" << pct(rep.flexBoth[b], rep.flexDec[b])
           << ") | " << rep.flexDead[b] << " ("
           << pct(rep.flexDead[b], rep.flexBoth[b]) << ") | "
           << rep.flexLoss[b] << " ("
           << pct(rep.flexLoss[b], rep.flexBoth[b]) << ") | "
           << rep.flexSetback[b] << " ("
           << pct(rep.flexSetback[b], rep.flexBoth[b]) << ") | "
           << rep.flexBothWorse[b] << " |\n";
    }
    os << "\nRates in the last four columns are over the "
          "both-routes-in-play decisions of the row. \"Chosen "
          "leaves a route dead\" counts the chosen discard leaving "
          "an in-play route with zero live improving copies "
          "(regardless of alternatives); \"avoidable route loss\" "
          "is the subset where an alternative kept both routes "
          "live without worsening either route's shanten.\n";

    if (rep.shadowMode) {
        os << "\n## C2 North shadow-scoring (gated-shanten vetoes "
              "only)\n\n";
        os << "At each gated-shanten veto the guard refused, the "
              "nuki branch was shadow-scored offline (see the tool "
              "header for the exact comparison; both branches "
              "use the decision-time horizon capped at 3 turns, "
              "and a position is abandoned when its draw "
              "evaluations pass 30 s). "
              "Positions scored: "
           << rep.shAll.n << "; skipped (evaluation failed): "
           << rep.shadowSkipped << "; abandoned over the time "
              "budget: "
           << rep.shadowBudgetSkipped << ". Completing replacement "
              "draws valued at their tsumo score: "
           << rep.shAll.completions << " draw-instances across "
              "all positions.\n\n";
        auto row = [&](const char* label, const Replay::ShadowAgg& a) {
            os << "| " << label << " | " << a.n << " | "
               << pct(a.evWins, a.n) << " | "
               << (a.n ? f1(a.sumHold / a.n) : "-") << " | "
               << (a.n ? f1(a.sumNuki / a.n) : "-") << " | "
               << (a.n ? f1(a.sumDiff / a.n) : "-") << " | "
               << pct(a.wpWins, a.n) << " |\n";
        };
        os << "| stratum | positions | nuki wins (EV) | mean hold "
              "EV | mean nuki EV | mean diff | nuki wins (wp) |\n"
              "|---|---|---|---|---|---|---|\n";
        row("all shanten vetoes", rep.shAll);
        const char* nname[3] = {"North x1", "North x2", "North x3+"};
        for (int i = 0; i < 3; ++i) row(nname[i], rep.shNorth[i]);
        const char* hhname[3] = {"off-suit <=2 (leaning)",
                                 "off-suit 3-4", "off-suit >=5"};
        for (int i = 0; i < 3; ++i) row(hhname[i], rep.shHon[i]);
        const char* gname[3] = {"gated shanten <=1", "gated shanten 2",
                                "gated shanten >=3"};
        for (int i = 0; i < 3; ++i) row(gname[i], rep.shGated[i]);
        // Machine-readable raw aggregates (exact recombination
        // across per-chunk runs): RAW <stratum> <n> <evWins>
        // <wpWins> <completions> <sumHold> <sumNuki> <sumDiff>
        auto raw = [&](const char* label, const Replay::ShadowAgg& a) {
            os << "RAW " << label << ' ' << a.n << ' ' << a.evWins
               << ' ' << a.wpWins << ' ' << a.completions << ' '
               << std::setprecision(17) << a.sumHold << ' ' << a.sumNuki
               << ' ' << a.sumDiff << "\n";
        };
        raw("all", rep.shAll);
        for (int i = 0; i < 3; ++i) raw(nname[i], rep.shNorth[i]);
        for (int i = 0; i < 3; ++i) raw(hhname[i], rep.shHon[i]);
        for (int i = 0; i < 3; ++i) raw(gname[i], rep.shGated[i]);
    }

    std::cout << os.str();
    return 0;
}

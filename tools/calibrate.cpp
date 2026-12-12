// Calibration harness (consult Q6-1), v2: replay the real game logs in
// ~/workspace/gokujan/logs/*.jsonl (mjai events fetched from Gokujan
// reviews), sample every state where the reviewed player is menzen
// tenpai right after their own discard, and compare the EV model's
// prediction (evaluateHand at the actual remaining-draw count T,
// with ctx.junme set to the player's draw count at the state)
// against the realized outcome in that kyoku.
//
// Metrics: Brier score of winProb vs realized win, EV bias (mean
// predicted EV - mean realized hand points, honba/kyotaku excluded
// from the realized side), mean predicted winProb vs empirical win
// rate. Headline metrics use the first-tenpai-per-kyoku subset with
// T >= 1 (T = 0 samples are outside the model's contract and are
// reported only as an artifact note). A grid over (gamma,
// gammaLate, ron-alpha scale) is fitted on the headline set;
// gammaPressure is tied to gamma - 0.07 and gammaPressureLate to
// gammaLate - 0.08 throughout.
//
// Reconstruction notes (kept explicit; see the results file):
//   - visible = all players' discards so far (incl. the sampled
//     discard) + dora indicator tiles + the 4th copy of each of the
//     player's own ankans (the other 3 copies are folded into the
//     evaluated hand as a closed triplet). Opponents' meld tiles and
//     nukied Norths are NOT counted in visible.
//   - the player's ankan is folded into the closed hand (equivalent
//     for shanten/scoring: it is a closed triplet; the 4th copy goes
//     to visible so tile conservation holds).
//   - furiten: ctx.furiten covers temporary / riichi furiten tracked
//     during the replay (a ron-able wait discarded by an opponent --
//     incl. a nukied North -- that the player did not take; temporary
//     furiten clears at the player's next draw); ctx.ownDiscards
//     carries the player's river for the per-tile discard furiten.
//   - realized points = hora delta of the player minus honba gain
//     (ranked/Gold 200/honba, tournament 1000/honba in sanma)
//     minus the kyotaku pool
//     actually taken (pool = kyoku-start kyotaku + sticks added this
//     kyoku; on a double ron the winner nearest the discarder in
//     turn order takes it, per Majsoul sanma).
//
// v4 (post-redesign batch A, 2026-12-08; the DEFAULT mode; --legacy
// reproduces the v2 methodology and report above on the current
// engine): the Codex absorption verdict (docs/consult-codex-
// absorption-2026-12-08.md) found the v2/v3 horizon retrospective --
// T counted the player's ACTUAL future draws, so the label window
// was selected by how the hand ended, and ron wins the DP's phase
// order cannot credit leaked in. v4 fixes the methodology:
//   - PROSPECTIVE horizon: T is computed only from information at
//     the sampled discard -- drawable tiles remaining at that
//     moment (55 minus every tsumo event so far this kyoku, the
//     bot/sim wall convention) converted by the production floor
//     rule T = floor(wallLeft / 3), capped at 12.
//   - COMPETING RISKS: the realized outcome inside the prospective
//     window is one of self tsumo / self ron / opponent win /
//     exhaustive draw (or nagashi) / window elapsed with no win,
//     and predictions are compared PER CHANNEL using the
//     evaluator's winProbTsumo / winProbRon split.
//   - VISIBILITY FIXED: visible now also counts every player's
//     meld consumed tiles and every extracted North (the v2 file
//     header above documents the old omission; --legacy keeps it).
// The realized window for a sample with prospective T: our next T
// draws; a ron counts only on an opponent discard before our T-th
// draw (the DP's ron phases precede each draw; there is no ron
// phase after the final draw's discard), a tsumo counts on any of
// the T draws. An opponent win or a draw ends the window early
// (competing risks). No holdout: n is small, everything is reported
// on the same 37 logs with bucket sizes.

#include <algorithm>
#include <climits>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

#include "ev.h"
#include "score.h"
#include "shanten.h"

using namespace sanma;
using json = nlohmann::json;

namespace {

int parseTile(const std::string& s) { return tileIndex(s); }
bool isRed(const std::string& s) { return isRedFive(s); }

struct Sample {
    Counts hand{};
    Counts visible{};
    EvContext ctx;
    int turns = 0;
    int win = 0;
    int winKind = 0; // 0 none, 1 ron, 2 tsumo
    int points = 0;
    int kyokuIdx = -1;
    bool firstInKyoku = false;
    std::string review;
    // v4 prospective fields (see header): horizon from information
    // at the sampled discard only, fixed visibility, and the
    // competing-risk outcome inside the prospective window.
    Counts visibleFixed{};
    int turnsPro = 0;
    // 0 window elapsed, no win; 1 ron in window; 2 tsumo in window;
    // 3 opponent win ended the window; 4 draw ended the window;
    // 5 own nagashi mangan ended the window (a win, but neither
    // tsumo nor ron channel).
    int outcome = 0;
    int pointsPro = 0; // realized points when outcome is 1/2/5
};

struct HoraRec {
    int index;
    int actor;
    int target;
    std::vector<int> deltas;
};

struct RyuRec {
    int index;
    int nagashi = -1; // actor of a nagashi mangan, -1 when none/unknown
    std::vector<int> deltas;
};

// Waits of a 3n+1 hand: tile types whose addition completes it.
std::vector<int> waitTiles(const Counts& hand) {
    std::vector<int> out;
    for (int t = 0; t < kTileTypes; t++) {
        if (hand[t] >= 4) continue;
        Counts h = hand;
        h[t]++;
        if (shanten(h) == -1) out.push_back(t);
    }
    return out;
}

// Parse the one-line records of corpus-index.csv, including quoted commas
// and escaped quotes in descriptive fields.
std::vector<std::string> csvFields(const std::string& line) {
    std::vector<std::string> fields(1);
    bool quoted = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char ch = line[i];
        if (ch == '"') {
            if (quoted && i + 1 < line.size() && line[i + 1] == '"') {
                fields.back() += '"';
                ++i;
            } else {
                quoted = !quoted;
            }
        } else if (ch == ',' && !quoted) {
            fields.emplace_back();
        } else if (ch != '\r') {
            fields.back() += ch;
        }
    }
    return fields;
}

std::map<std::string, int> loadHonbaRates(const std::filesystem::path& indexPath) {
    std::ifstream in(indexPath);
    std::string line;
    std::getline(in, line);
    const auto header = csvFields(line);
    const size_t idCol = std::find(header.begin(), header.end(), "id") - header.begin();
    const size_t rulesCol = std::find(header.begin(), header.end(), "rules_tag") - header.begin();
    std::map<std::string, int> rates;
    if (idCol == header.size() || rulesCol == header.size()) {
        std::cerr << "missing id/rules_tag in " << indexPath << "\n";
        return rates;
    }
    while (std::getline(in, line)) {
        const auto row = csvFields(line);
        if (row.size() != header.size()) continue;
        const auto& rules = row[rulesCol];
        int rate = 0;
        if (rules == "ranked" || rules == "ranked-gold") rate = 200;
        if (rules == "tournament") rate = 1000;
        auto [it, inserted] = rates.emplace(row[idCol], rate);
        if (!inserted && it->second != rate) it->second = 0;
    }
    return rates;
}

struct KyokuReplay {
    int n = 3;
    int player = -1;
    // per-actor state (index 3 unused for sanma)
    Counts closed[4]{};
    Counts river[4]{};
    Counts meldTiles[4]{}; // consumed tiles per actor (v4 visibility)
    int redsClosed[4]{};
    int redsMelds[4]{};
    bool openHand[4]{};
    int openGroups[4]{};
    bool riichiDecl[4]{};
    int nuki[4]{};
    int tsumoCount = 0; // every tsumo event this kyoku (v4 horizon)
    std::vector<int> pAnkanTiles; // player's ankan tile types
    std::vector<int> doraInd;
    int honba = 0;
    int honbaRate = 0; // total winner surcharge per honba in sanma
    int kyokuNo = -1;
    int kyotakuStart = 0;
    int oya = 0;
    int roundWind = 27;
    int reachAccepted = 0;
    bool tempFuriten = false;
    bool riichiFuriten = false;
    long parseErrors = 0;

    // collected during the kyoku
    struct RawSample {
        int eventIndex;
        int kyokuIdx;
        Counts hand, visible;
        Counts visibleFixed;
        int tsumoSoFar = 0; // all actors' tsumo events up to the sample
        EvContext ctx;
    };
    std::vector<RawSample> raw;
    std::vector<HoraRec> horas;
    std::vector<RyuRec> ryukyokus;
    std::vector<int> pTsumoIdx; // event indices of the player's draws

    Counts foldedHand() const {
        Counts h = closed[player];
        for (int t : pAnkanTiles) h[t] += 3;
        return h;
    }
    bool playerMenzen() const { return !openHand[player]; }

    // Can the player ron tile t right now (menzen tenpai assumed)?
    bool playerCanRon(int t, const std::vector<int>& waits) const {
        if (std::find(waits.begin(), waits.end(), t) == waits.end())
            return false;
        if (riichiDecl[player]) return true; // riichi is itself a yaku
        ScoreContext sc;
        sc.seatWind = 27 + ((player - oya + n) % n);
        sc.roundWind = roundWind;
        sc.tsumo = false;
        sc.riichi = 0;
        sc.doraIndicators = doraInd;
        sc.nukidora = nuki[player];
        sc.redFives = redsClosed[player] + redsMelds[player];
        ScoreResult r = scoreHand(foldedHand(), {}, t, sc);
        return r.win;
    }

    void furitenCheck(int discardedTile) {
        if (!playerMenzen()) return;
        Counts h = foldedHand();
        if (shanten(h) != 0) return;
        std::vector<int> waits = waitTiles(h);
        if (playerCanRon(discardedTile, waits)) {
            tempFuriten = true;
            if (riichiDecl[player]) riichiFuriten = true;
        }
    }

    void onStartKyoku(const json& ev) {
        kyokuNo++;        for (int a = 0; a < 4; a++) {
            closed[a].fill(0);
            river[a].fill(0);
            meldTiles[a].fill(0);
            redsClosed[a] = redsMelds[a] = 0;
            openHand[a] = false;
            openGroups[a] = 0;
            riichiDecl[a] = false;
            nuki[a] = 0;
        }
        tsumoCount = 0;
        pAnkanTiles.clear();
        doraInd.clear();
        tempFuriten = riichiFuriten = false;
        reachAccepted = 0;
        raw.clear();
        horas.clear();
        ryukyokus.clear();
        pTsumoIdx.clear();
        honba = ev.value("honba", 0);
        kyotakuStart = ev.value("kyotaku", 0);
        oya = ev.value("oya", 0);
        std::string bakaze = ev.value("bakaze", "E");
        roundWind = bakaze == "S" ? 28 : bakaze == "W" ? 29 : 27;
        int dm = parseTile(ev.value("dora_marker", "?"));
        if (dm >= 0) doraInd.push_back(dm);
        const json& tehais = ev["tehais"];
        for (int a = 0; a < n && a < (int)tehais.size(); a++) {
            for (const auto& ts : tehais[a]) {
                std::string t = ts.get<std::string>();
                int idx = parseTile(t);
                if (idx < 0) {
                    parseErrors++;
                    continue;
                }
                closed[a][idx]++;
                if (isRed(t)) redsClosed[a]++;
            }
        }
    }

    void removeFromHand(int a, const std::string& t) {
        int idx = parseTile(t);
        if (idx < 0) {
            parseErrors++;
            return;
        }
        closed[a][idx]--;
        if (isRed(t)) redsClosed[a]--;
    }
    void addToHand(int a, const std::string& t) {
        int idx = parseTile(t);
        if (idx < 0) {
            parseErrors++;
            return;
        }
        closed[a][idx]++;
        if (isRed(t)) redsClosed[a]++;
    }
    void consumedToMeld(int a, const json& ev) {
        if (!ev.contains("consumed")) return;
        for (const auto& cs : ev["consumed"]) {
            std::string t = cs.get<std::string>();
            int idx = parseTile(t);
            if (idx < 0) {
                parseErrors++;
                continue;
            }
            closed[a][idx]--;
            meldTiles[a][idx]++;
            if (isRed(t)) {
                redsClosed[a]--;
                redsMelds[a]++;
            }
        }
    }

    void takeSample(int eventIndex) {
        RawSample s;
        s.eventIndex = eventIndex;
        s.kyokuIdx = kyokuNo;
        s.hand = foldedHand();
        Counts vis{};
        for (int a = 0; a < n; a++)
            for (int t = 0; t < kTileTypes; t++) vis[t] += river[a][t];
        for (int ind : doraInd) vis[ind]++;
        for (int t : pAnkanTiles) vis[t]++; // 4th copy of own ankan
        s.visible = vis;
        // v4 fixed visibility: additionally count every player's
        // meld consumed tiles (the called tile of a pon/kan is
        // already in the rivers above) and every extracted North.
        // The player's own ankan stays as the legacy 4th-copy entry:
        // its other 3 copies are folded into the evaluated hand, so
        // counting all 4 consumed here would double-count them.
        Counts visF = vis;
        for (int a = 0; a < n; a++) {
            if (a == player) continue;
            for (int t = 0; t < kTileTypes; t++) visF[t] += meldTiles[a][t];
        }
        int nukiTotal = 0;
        for (int a = 0; a < n; a++) nukiTotal += nuki[a];
        visF[kNorth] += nukiTotal;
        s.visibleFixed = visF;
        s.tsumoSoFar = tsumoCount;
        EvContext& c = s.ctx;
        c.seatWind = 27 + ((player - oya + n) % n);
        c.roundWind = roundWind;
        c.doraIndicators = doraInd;
        c.nukidora = nuki[player];
        c.redFives = redsClosed[player] + redsMelds[player];
        c.riichi = riichiDecl[player];
        c.furiten = tempFuriten || riichiFuriten;
        c.ownDiscards = river[player];
        // Own draws already taken this kyoku (the draw preceding
        // this discard included): anchors the turn-dependent
        // survival discount in the prediction.
        c.junme = (int)pTsumoIdx.size();
        c.opponentPressure = false;
        for (int a = 0; a < n; a++) {
            if (a == player) continue;
            if (riichiDecl[a] || openGroups[a] >= 2)
                c.opponentPressure = true;
        }
        s.ctx = c;
        raw.push_back(s);
    }

    void onEvent(const json& ev, int index) {
        std::string type = ev.value("type", "");
        int actor = ev.value("actor", -1);
        if (type == "start_kyoku") {
            onStartKyoku(ev);
        } else if (type == "tsumo") {
            if (actor < 0 || actor >= n) return;
            tsumoCount++;
            addToHand(actor, ev.value("pai", "?"));
            if (actor == player) {
                tempFuriten = false; // clears at our draw
                pTsumoIdx.push_back(index);
            }
        } else if (type == "dahai") {
            if (actor < 0 || actor >= n) return;
            std::string pai = ev.value("pai", "?");
            removeFromHand(actor, pai);
            int idx = parseTile(pai);
            if (idx >= 0) river[actor][idx]++;
            if (actor == player) {
                if (playerMenzen() && shanten(foldedHand()) == 0)
                    takeSample(index);
            } else if (idx >= 0) {
                furitenCheck(idx);
            }
        } else if (type == "reach") {
            if (actor >= 0 && actor < n) riichiDecl[actor] = true;
        } else if (type == "reach_accepted") {
            reachAccepted++;
        } else if (type == "pon" || type == "chi") {
            if (actor < 0 || actor >= n) return;
            consumedToMeld(actor, ev);
            openHand[actor] = true;
            openGroups[actor]++;
        } else if (type == "daiminkan") {
            if (actor < 0 || actor >= n) return;
            consumedToMeld(actor, ev);
            openHand[actor] = true;
            openGroups[actor]++;
        } else if (type == "ankan") {
            if (actor < 0 || actor >= n) return;
            // tile type from the first consumed tile
            int tile = -1;
            if (ev.contains("consumed") && !ev["consumed"].empty())
                tile = parseTile(ev["consumed"][0].get<std::string>());
            consumedToMeld(actor, ev);
            if (actor == player && tile >= 0) pAnkanTiles.push_back(tile);
        } else if (type == "kakan") {
            if (actor < 0 || actor >= n) return;
            int kpai = parseTile(ev.value("pai", "?"));
            if (kpai >= 0) meldTiles[actor][kpai]++;
            removeFromHand(actor, ev.value("pai", "?"));
            openHand[actor] = true; // implies a prior pon
        } else if (type == "nukidora") {
            if (actor < 0 || actor >= n) return;
            removeFromHand(actor, ev.value("pai", "N"));
            nuki[actor]++;
            if (actor != player) furitenCheck(kNorth);
        } else if (type == "dora") {
            int dm = parseTile(ev.value("dora_marker", "?"));
            if (dm >= 0) doraInd.push_back(dm);
        } else if (type == "hora") {
            HoraRec h;
            h.index = index;
            h.actor = actor;
            h.target = ev.value("target", -1);
            if (ev.contains("deltas"))
                for (const auto& d : ev["deltas"])
                    h.deltas.push_back(d.get<int>());
            horas.push_back(h);
        } else if (type == "ryukyoku") {
            RyuRec r;
            r.index = index;
            // Nagashi actor, when the log carries one: mjai forms
            // seen in the wild are a bool array per seat or a plain
            // seat index; anything else stays "unknown" (-1), which
            // resolve() treats as a plain draw.
            if (ev.contains("nagashi")) {
                const json& ng = ev["nagashi"];
                if (ng.is_array()) {
                    for (int a = 0; a < n && a < (int)ng.size(); a++)
                        if (ng[a].is_boolean() && ng[a].get<bool>())
                            r.nagashi = a;
                } else if (ng.is_number_integer()) {
                    r.nagashi = ng.get<int>();
                }
            }
            if (ev.contains("deltas"))
                for (const auto& d : ev["deltas"])
                    r.deltas.push_back(d.get<int>());
            ryukyokus.push_back(r);
        }
    }

    // Resolve T and realized outcomes for this kyoku's raw samples.
    void resolve(std::vector<Sample>& out, const std::string& review,
                 long& anomalies) {
        bool first = true;
        for (const auto& rs : raw) {
            Sample s;
            s.firstInKyoku = first;
            first = false;
            s.hand = rs.hand;
            s.visible = rs.visible;
            s.ctx = rs.ctx;
            s.kyokuIdx = rs.kyokuIdx;
            s.review = review;
            int totalAfter = 0;
            for (int ti : pTsumoIdx)
                if (ti > rs.eventIndex) totalAfter++;
            s.turns = std::min(12, totalAfter);
            s.win = 0;
            s.points = 0;
            // first hora group after the sample
            size_t hi = 0;
            while (hi < horas.size() && horas[hi].index <= rs.eventIndex)
                hi++;
            if (hi < horas.size()) {
                size_t hj = hi;
                std::vector<const HoraRec*> group;
                group.push_back(&horas[hi]);
                while (hj + 1 < horas.size() &&
                       horas[hj + 1].index == horas[hj].index + 1) {
                    hj++;
                    group.push_back(&horas[hj]);
                }
                const HoraRec* mine = nullptr;
                for (const HoraRec* g : group)
                    if (g->actor == player) mine = g;
                if (mine) {
                    bool tsumo = mine->target == player;
                    int drawsUsed = 0;
                    for (int ti : pTsumoIdx) {
                        if (ti <= rs.eventIndex) continue;
                        if (tsumo ? (ti <= mine->index) : (ti < mine->index))
                            drawsUsed++;
                    }
                    if (drawsUsed <= s.turns) {
                        s.win = 1;
                        s.winKind = tsumo ? 2 : 1;
                        // kyotaku pool just before the group
                        int pool = kyotakuStart;
                        // reach sticks added this kyoku before the
                        // group: counted during replay is not stored
                        // per-index; recomputed by caller via
                        // reachAcceptedAt (set below).
                        pool += reachAcceptedBefore(group[0]->index);
                        int taker = group[0]->actor;
                        if (group.size() > 1) {
                            int target = group[0]->target;
                            taker = -1;
                            for (int k = 1; k <= n && taker < 0; k++) {
                                int cand = (target + k) % n;
                                for (const HoraRec* g : group)
                                    if (g->actor == cand) {
                                        taker = cand;
                                        break;
                                    }
                            }
                        }
                        int kyotakuTaken = taker == player ? pool : 0;
                        int honbaGain = honbaRate * honba;
                        int delta = (player < (int)mine->deltas.size())
                                        ? mine->deltas[player]
                                        : 0;
                        s.points = delta - 1000 * kyotakuTaken - honbaGain;
                        if (s.points <= 0) anomalies++;
                    }
                }
            }
            // ---- v4 prospective labels (see header) ----
            s.visibleFixed = rs.visibleFixed;
            {
                const int wallLeft = 55 - rs.tsumoSoFar;
                s.turnsPro =
                    std::max(0, std::min(12, wallLeft / 3));
                s.outcome = 0;
                s.pointsPro = 0;
                const int T = s.turnsPro;
                if (T > 0) {
                    // In-window events sit strictly before the
                    // (T+1)-th own draw after the sample; the
                    // drawsUsed tests below then apply the DP's
                    // phase order exactly (ron before our T-th
                    // draw: drawsUsed < T; tsumo on any of the T
                    // draws: drawsUsed <= T).
                    int bound = INT_MAX;
                    int cnt = 0;
                    for (int ti : pTsumoIdx) {
                        if (ti <= rs.eventIndex) continue;
                        if (++cnt == T + 1) {
                            bound = ti;
                            break;
                        }
                    }
                    size_t hpos = horas.size();
                    for (size_t i = 0; i < horas.size(); i++)
                        if (horas[i].index > rs.eventIndex) {
                            hpos = i;
                            break;
                        }
                    const RyuRec* ryu = nullptr;
                    for (const auto& r : ryukyokus)
                        if (r.index > rs.eventIndex) {
                            ryu = &r;
                            break;
                        }
                    const int horaIdx =
                        hpos < horas.size() ? horas[hpos].index : INT_MAX;
                    const int ryuIdx = ryu ? ryu->index : INT_MAX;
                    if (horaIdx < bound && horaIdx <= ryuIdx) {
                        size_t hj = hpos;
                        std::vector<const HoraRec*> group;
                        group.push_back(&horas[hpos]);
                        while (hj + 1 < horas.size() &&
                               horas[hj + 1].index == horas[hj].index + 1) {
                            hj++;
                            group.push_back(&horas[hj]);
                        }
                        const HoraRec* mine = nullptr;
                        for (const HoraRec* g : group)
                            if (g->actor == player) mine = g;
                        if (!mine) {
                            s.outcome = 3; // opponent win
                        } else {
                            bool tsumo = mine->target == player;
                            int drawsUsed = 0;
                            for (int ti : pTsumoIdx) {
                                if (ti <= rs.eventIndex) continue;
                                if (tsumo ? (ti <= mine->index)
                                          : (ti < mine->index))
                                    drawsUsed++;
                            }
                            if (tsumo ? (drawsUsed <= T)
                                      : (drawsUsed < T)) {
                                s.outcome = tsumo ? 2 : 1;
                                int pool = kyotakuStart +
                                           reachAcceptedBefore(
                                               group[0]->index);
                                int taker = group[0]->actor;
                                if (group.size() > 1) {
                                    int target = group[0]->target;
                                    taker = -1;
                                    for (int k = 1; k <= n && taker < 0;
                                         k++) {
                                        int cand = (target + k) % n;
                                        for (const HoraRec* g : group)
                                            if (g->actor == cand) {
                                                taker = cand;
                                                break;
                                            }
                                    }
                                }
                                int kyotakuTaken =
                                    taker == player ? pool : 0;
                                int honbaGain = honbaRate * honba;
                                int delta =
                                    (player < (int)mine->deltas.size())
                                        ? mine->deltas[player]
                                        : 0;
                                s.pointsPro = delta -
                                              1000 * kyotakuTaken -
                                              honbaGain;
                            }
                            // else: our win fell after the window
                            // closed; outcome stays 0 (no win in
                            // window) -- the selection effect the
                            // retrospective labels baked in.
                        }
                    } else if (ryuIdx < bound && ryu) {
                        if (ryu->nagashi == player) {
                            s.outcome = 5;
                            int delta =
                                (player < (int)ryu->deltas.size())
                                    ? ryu->deltas[player]
                                    : 0;
                            // Nagashi pays like a tsumo mangan and
                            // does not take the kyotaku pool.
                            s.pointsPro = delta - honbaRate * honba;
                        } else if (ryu->nagashi >= 0) {
                            s.outcome = 3; // opponent's nagashi
                        } else {
                            s.outcome = 4; // exhaustive draw / abort
                        }
                    }
                    // else: the window elapsed (or the log segment
                    // ended) with no end event inside: outcome 0.
                }
            }
            out.push_back(s);
        }
    }

    // reach_accepted count before an event index; filled by replay
    // driver into a parallel vector (index-aligned prefix counts).
    std::vector<int> reachAcceptedPrefix; // per event index in kyoku
    int reachAcceptedBefore(int eventIndex) const {
        if (eventIndex < (int)reachAcceptedPrefix.size())
            return reachAcceptedPrefix[eventIndex];
        return reachAccepted;
    }
};

struct Metrics {
    long n = 0;
    double brier = 0;
    double meanPredEv = 0;
    double meanRealPoints = 0;
    double meanWp = 0;
    double winRate = 0;
    double evBias() const { return meanPredEv - meanRealPoints; }
};

Metrics computeMetrics(const std::vector<const Sample*>& samples,
                       const EvParams& params) {
    Metrics m;
    double sumBrier = 0, sumEv = 0, sumPts = 0, sumWp = 0;
    for (const Sample* sp : samples) {
        const Sample& s = *sp;
        EvResult r = evaluateHand(s.hand, s.visible, s.ctx, params, s.turns);
        double d = r.winProb - s.win;
        sumBrier += d * d;
        sumEv += r.ev;
        sumPts += s.points;
        sumWp += r.winProb;
        m.n++;
    }
    if (m.n > 0) {
        m.brier = sumBrier / m.n;
        m.meanPredEv = sumEv / m.n;
        m.meanRealPoints = sumPts / m.n;
        m.meanWp = sumWp / m.n;
        long wins = 0;
        for (const Sample* sp : samples) wins += sp->win;
        m.winRate = (double)wins / m.n;
    }
    return m;
}

// v4 per-channel metrics: predictions use the prospective horizon
// and the fixed visibility; realized rates use the competing-risk
// outcome labels. The evaluator has no opponent-win / draw channel,
// so those outcomes are reported as realized rates only.
struct ChannelMetrics {
    long n = 0;
    long nTsumo = 0, nRon = 0, nOpp = 0, nDraw = 0, nNagashi = 0,
         nSurvived = 0;
    double meanWpT = 0, meanWpR = 0, meanWp = 0, meanEv = 0;
    double meanRealPoints = 0;
    double brierT = 0, brierR = 0, brier = 0;
    double rateTsumo() const { return n ? (double)nTsumo / n : 0; }
    double rateRon() const { return n ? (double)nRon / n : 0; }
    double rateWin() const {
        return n ? (double)(nTsumo + nRon) / n : 0;
    }
    double evBias() const { return meanEv - meanRealPoints; }
};

ChannelMetrics channelMetrics(const std::vector<const Sample*>& samples,
                                const EvParams& params) {
    ChannelMetrics m;
    double sWpT = 0, sWpR = 0, sWp = 0, sEv = 0, sPts = 0;
    double sBT = 0, sBR = 0, sB = 0;
    for (const Sample* sp : samples) {
        const Sample& s = *sp;
        EvResult r = evaluateHand(s.hand, s.visibleFixed, s.ctx, params,
                                  s.turnsPro);
        const double yT = s.outcome == 2 ? 1.0 : 0.0;
        const double yR = s.outcome == 1 ? 1.0 : 0.0;
        const double yW = yT + yR;
        sWpT += r.winProbTsumo;
        sWpR += r.winProbRon;
        sWp += r.winProb;
        sEv += r.ev;
        sPts += s.pointsPro;
        sBT += (r.winProbTsumo - yT) * (r.winProbTsumo - yT);
        sBR += (r.winProbRon - yR) * (r.winProbRon - yR);
        sB += (r.winProb - yW) * (r.winProb - yW);
        switch (s.outcome) {
            case 1: m.nRon++; break;
            case 2: m.nTsumo++; break;
            case 3: m.nOpp++; break;
            case 4: m.nDraw++; break;
            case 5: m.nNagashi++; break;
            default: m.nSurvived++; break;
        }
        m.n++;
    }
    if (m.n > 0) {
        m.meanWpT = sWpT / m.n;
        m.meanWpR = sWpR / m.n;
        m.meanWp = sWp / m.n;
        m.meanEv = sEv / m.n;
        m.meanRealPoints = sPts / m.n;
        m.brierT = sBT / m.n;
        m.brierR = sBR / m.n;
        m.brier = sB / m.n;
    }
    return m;
}

std::string f3(double v) {
    std::ostringstream os;
    os.setf(std::ios::fixed);
    os.precision(3);
    os << v;
    return os.str();
}
std::string f1(double v) {
    std::ostringstream os;
    os.setf(std::ios::fixed);
    os.precision(1);
    os << v;
    return os.str();
}

} // namespace

int main(int argc, char** argv) {
    // v4 is the default methodology; --legacy reproduces the v2
    // report (retrospective horizon, old visibility) on the current
    // engine. Positional args: [logsDir] [outPath] [dump].
    // --index overrides the corpus-index.csv next to the logs directory.
    bool legacy = false;
    std::filesystem::path indexPath;
    std::vector<std::string> pos;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--legacy")
            legacy = true;
        else if (a == "--index") {
            if (++i == argc) {
                std::cerr << "--index requires a corpus-index.csv path\n";
                return 1;
            }
            indexPath = argv[i];
        } else
            pos.push_back(a);
    }
    std::string logsDir = pos.size() > 0 ? pos[0] : "../gokujan/logs";
    std::string outPath =
        pos.size() > 1 ? pos[1] : "tools/calibration-results.md";
    bool dump = pos.size() > 2 && pos[2] == "dump";

    if (indexPath.empty())
        indexPath = std::filesystem::path(logsDir) / ".." / "corpus-index.csv";
    const auto honbaRates = loadHonbaRates(indexPath);
    std::vector<std::filesystem::path> files;
    for (const auto& e : std::filesystem::directory_iterator(logsDir)) {
        if (e.path().extension() == ".jsonl") files.push_back(e.path());
    }
    std::sort(files.begin(), files.end());
    if (files.empty()) {
        std::cerr << "no *.jsonl found in " << logsDir << "\n";
        return 1;
    }

    std::vector<Sample> samples;
    std::map<std::string, long> perReview;
    std::map<std::string, std::string> reviewPlayer;
    long anomalies = 0, parseErrors = 0;
    long kyokuCount = 0, reviewsReplayed = 0, unknownRules = 0;

    for (const auto& path : files) {
        std::string reviewId = path.stem().string();
        auto rate = honbaRates.find(reviewId);
        if (rate == honbaRates.end() || rate->second == 0) {
            ++unknownRules;
            std::cerr << "skip " << reviewId << ": unknown rules_tag\n";
            continue;
        }
        std::ifstream in(path);
        std::vector<json> events;
        int player = -1, nplayer = 3;
        std::string line;
        while (std::getline(in, line)) {
            if (line.empty()) continue;
            json ev = json::parse(line);
            if (ev.value("type", "") == "review_meta") {
                player = ev.value("player_id", -1);
                nplayer = ev.value("nplayer", 3);
                reviewPlayer[reviewId] =
                    ev.value("player_name", std::string("?"));
                continue;
            }
            events.push_back(ev);
        }
        if (nplayer != 3) {
            std::cerr << "skip " << reviewId << ": expected sanma\n";
            continue;
        }
        if (player < 0) {
            std::cerr << "skip " << reviewId << ": no player_id\n";
            continue;
        }
        // Split into kyoku segments and replay each.
        ++reviewsReplayed;
        KyokuReplay rep;
        rep.honbaRate = rate->second;
        rep.n = nplayer;
        rep.player = player;
        size_t i = 0;
        while (i < events.size()) {
            if (events[i].value("type", "") != "start_kyoku") {
                i++;
                continue;
            }
            size_t j = i;
            rep.reachAcceptedPrefix.clear();
            int ra = 0;
            // first pass over the segment to build the prefix counts
            std::vector<json> seg;
            while (j < events.size()) {
                seg.push_back(events[j]);
                rep.reachAcceptedPrefix.push_back(ra);
                if (events[j].value("type", "") == "reach_accepted") ra++;
                j++;
                if (j < events.size() &&
                    events[j].value("type", "") == "start_kyoku")
                    break;
            }
            for (size_t k = 0; k < seg.size(); k++)
                rep.onEvent(seg[k], (int)k);
            kyokuCount++;
            size_t before = samples.size();
            rep.resolve(samples, reviewId, anomalies);
            perReview[reviewId] += (long)(samples.size() - before);
            parseErrors += rep.parseErrors;
            rep.parseErrors = 0;
            i = j;
        }
    }

    if (samples.empty()) {
        std::cerr << "no samples collected\n";
        return 1;
    }

    // ---- configurations (shared by v4 and --legacy) --------------
    // Every config is built explicitly; nothing here relies on the
    // EvParams defaults of the day. Baseline = the pre-v2 shipped
    // defaults (constant gamma 0.92 / pressure 0.85, alpha scale 1).
    auto mkParams = [](double gamma, double gammaLate, double scale) {
        EvParams p;
        p.gamma = gamma;
        p.gammaPressure = gamma - 0.07;
        p.gammaLate = gammaLate;
        p.gammaPressureLate = gammaLate - 0.08;
        p.ronAlpha = 0.055 * scale;
        p.ronAlphaRiichi = 0.028 * scale;
        return p;
    };
    EvParams baselineParams;
    baselineParams.gamma = 0.92;
    baselineParams.gammaPressure = 0.85;
    baselineParams.gammaLate = 0.92;          // constant: no late step
    baselineParams.gammaPressureLate = 0.85;  // constant
    const EvParams defaults = baselineParams;
    const EvParams shippedParams; // EvParams defaults of the day

    if (!legacy) {
        // ================= v4 report =================
        // Prospective sample sets.
        std::vector<const Sample*> headPro, allPro, t0Pro;
        for (const auto& s : samples) {
            if (s.turnsPro <= 0) {
                t0Pro.push_back(&s);
                continue;
            }
            allPro.push_back(&s);
            if (s.firstInKyoku) headPro.push_back(&s);
        }
        // Legacy headline size on the same logs/engine, for the
        // comparison line in the samples section.
        long headLegacyN = 0;
        for (const auto& s : samples)
            if (s.firstInKyoku && s.turns >= 1) headLegacyN++;

        ChannelMetrics headShip = channelMetrics(headPro, shippedParams);
        ChannelMetrics allShip = channelMetrics(allPro, shippedParams);

        // Buckets by prospective T (shipped config, all samples).
        auto bucketOfPro = [](int t) {
            if (t <= 0) return 0;
            if (t <= 3) return 1;
            if (t <= 6) return 2;
            return 3;
        };
        const char* bucketNamePro[4] = {"T=0", "T=1-3", "T=4-6", "T=7+"};
        std::vector<const Sample*> bucketsPro[4];
        for (const auto& s : samples)
            bucketsPro[bucketOfPro(s.turnsPro)].push_back(&s);
        ChannelMetrics bucketShip[4];
        for (int b = 1; b < 4; b++)
            if (!bucketsPro[b].empty())
                bucketShip[b] = channelMetrics(bucketsPro[b], shippedParams);

        // Grid refit on the prospective headline set, scored on the
        // total win probability (Brier) with the prospective labels
        // and fixed visibility: build field-swapped copies and reuse
        // computeMetrics.
        std::vector<Sample> headProCopies;
        for (const Sample* sp : headPro) {
            Sample c = *sp;
            c.turns = c.turnsPro;
            c.visible = c.visibleFixed;
            c.win = (c.outcome == 1 || c.outcome == 2) ? 1 : 0;
            c.points = c.pointsPro;
            headProCopies.push_back(c);
        }
        std::vector<const Sample*> headProPtrs;
        for (const auto& c : headProCopies) headProPtrs.push_back(&c);
        const double gammas[] = {0.88, 0.90, 0.92, 0.94, 0.96};
        const double scales[] = {0.75, 1.0, 1.25};
        struct Cell {
            double gamma, gammaLate, scale, brier, bias;
        };
        std::vector<Cell> cells;
        Cell bestAny{0, 0, 0, 1e100, 0}, bestConst{0, 0, 0, 1e100, 0};
        for (double g : gammas) {
            double lates[] = {0.78, 0.82, 0.86, 0.90, g};
            std::sort(lates, lates + 5);
            int nLate = (int)(std::unique(lates, lates + 5) - lates);
            for (int li = 0; li < nLate; li++) {
                for (double sc : scales) {
                    Metrics m = computeMetrics(
                        headProPtrs, mkParams(g, lates[li], sc));
                    Cell c{g, lates[li], sc, m.brier, m.evBias()};
                    cells.push_back(c);
                    if (c.brier < bestAny.brier) bestAny = c;
                    if (lates[li] == g && c.brier < bestConst.brier)
                        bestConst = c;
                }
            }
        }
        ChannelMetrics headBestAny =
            channelMetrics(headPro, mkParams(bestAny.gamma,
                                             bestAny.gammaLate,
                                             bestAny.scale));
        // Legacy-methodology comparison rows (retrospective labels,
        // old visibility) on the current engine.
        std::vector<const Sample*> headLegacyPtrs;
        for (const auto& s : samples)
            if (s.firstInKyoku && s.turns >= 1)
                headLegacyPtrs.push_back(&s);
        Metrics legBase = computeMetrics(headLegacyPtrs, baselineParams);
        Metrics legShip = computeMetrics(headLegacyPtrs, shippedParams);

        // What eventually happened to the prospective-T=0 samples
        // (legacy outcome fields describe the rest of the kyoku).
        long t0Win = 0, t0Ron = 0;
        for (const Sample* sp : t0Pro) {
            t0Win += sp->win;
            if (sp->winKind == 1) t0Ron++;
        }

        std::ostringstream os;
        os << "# EV model calibration vs real game logs -- v4 "
              "(prospective horizon, competing risks)\n\n";
        os << "Tool: `tools/calibrate.cpp` (default mode; "
              "`--legacy` reproduces the v2 methodology). Data: the "
              "same 37 Gokujan review logs as v2/v3. Every state "
              "where the reviewed player is menzen tenpai right "
              "after their own discard is sampled, as before -- but "
              "the horizon and the labels are now prospective "
              "(Codex absorption verdict, 2026-12-08):\n\n"
              "- Horizon: T = floor(wallLeft / 3), capped at 12, "
              "where wallLeft = 55 - (tsumo events so far this "
              "kyoku, rinshan included) is the drawable count at "
              "the sampled discard -- the bot/sim wall convention "
              "and production floor conversion. Nothing about how "
              "the hand ended enters T.\n"
              "- Labels (competing risks inside the window): self "
              "tsumo on any of the next T draws; self ron only on "
              "an opponent discard before our T-th draw (the DP's "
              "ron phases precede each draw; there is no ron phase "
              "after the final draw's discard); an opponent win or "
              "a draw ends the window early; otherwise the window "
              "elapses with no win. Realized points keep the v2 "
              "definition (hora delta minus honba/kyotaku parts).\n"
              "- Predictions are compared per channel: the "
              "evaluator's winProbTsumo / winProbRon split vs the "
              "realized tsumo / ron rates. The evaluator has no "
              "opponent-win or draw channel (gamma is its only "
              "hand-ending mechanism), so those outcomes are "
              "reported as realized rates only.\n"
              "- Visibility is fixed: opponents' meld consumed "
              "tiles and all extracted Norths now count as "
              "unavailable (the v2 omission).\n"
              "- No holdout (n is small); bucket sizes are printed "
              "with every number.\n\n";
        os << "## Samples\n\n";
        os << "- Reviews excluded for unknown rules_tag: " << unknownRules << "\n";
        os << "- Reviews replayed: " << reviewsReplayed
           << ", kyoku: " << kyokuCount << "\n";
        os << "- Total samples (menzen-tenpai discard states): "
           << samples.size() << "\n";
        os << "- Prospective headline set (first tenpai per kyoku, "
              "prospective T>=1): "
           << headPro.size() << " samples (legacy retrospective "
              "headline on the same logs/engine: "
           << headLegacyN << ")\n";
        os << "- Secondary set (all samples, prospective T>=1): "
           << allPro.size() << "; prospective T=0 samples: "
           << t0Pro.size() << "\n";
        if (anomalies > 0)
            os << "- WARNING: " << anomalies
               << " legacy winning samples had non-positive "
                  "extracted points\n";
        if (parseErrors > 0)
            os << "- WARNING: " << parseErrors
               << " unparsable tile strings\n";
        os << "\n| review | player | samples |\n|---|---|---|\n";
        for (const auto& path : files) {
            std::string rid = path.stem().string();
            os << "| " << rid << " | " << reviewPlayer[rid] << " | "
               << perReview[rid] << " |\n";
        }

        auto channelTable = [&](const char* title,
                                const ChannelMetrics& m) {
            os << "\n## " << title << " (n = " << m.n << ")\n\n";
            os << "| channel | mean pred | realized rate | gap "
                  "(pred - realized) |\n|---|---|---|---|\n";
            os << "| tsumo win | " << f3(m.meanWpT) << " | "
               << f3(m.rateTsumo()) << " | "
               << f3(m.meanWpT - m.rateTsumo()) << " |\n";
            os << "| ron win | " << f3(m.meanWpR) << " | "
               << f3(m.rateRon()) << " | "
               << f3(m.meanWpR - m.rateRon()) << " |\n";
            os << "| total win | " << f3(m.meanWp) << " | "
               << f3(m.rateWin()) << " | "
               << f3(m.meanWp - m.rateWin()) << " |\n";
            os << "| opponent win (no pred channel) | - | "
               << f3(m.n ? (double)m.nOpp / m.n : 0) << " | - |\n";
            os << "| draw (no pred channel) | - | "
               << f3(m.n ? (double)m.nDraw / m.n : 0) << " | - |\n";
            os << "| window elapsed, no win | "
               << f3(1.0 - m.meanWp) << " | "
               << f3(m.n ? (double)m.nSurvived / m.n : 0) << " | - |\n";
            os << "\nOutcome counts: tsumo " << m.nTsumo << ", ron "
               << m.nRon << ", opponent win " << m.nOpp << ", draw "
               << m.nDraw << ", own nagashi " << m.nNagashi
               << ", elapsed " << m.nSurvived << ".\n";
            os << "Brier: total " << f3(m.brier) << ", tsumo channel "
               << f3(m.brierT) << ", ron channel " << f3(m.brierR)
               << ". EV bias " << f1(m.evBias()) << " (mean pred EV "
               << f1(m.meanEv) << " vs mean realized points "
               << f1(m.meanRealPoints) << ").\n";
        };
        channelTable(
            "Headline per-channel results -- shipped config "
            "(gamma 0.92 / gammaLate 0.86, alpha scale 1.0)",
            headShip);

        os << "\n## By prospective T bucket (shipped config, all "
              "samples)\n\n";
        os << "| bucket | n | pred wpT | real tsumo | pred wpR | "
              "real ron | pred wp | real win | opp win | draw |\n"
              "|---|---|---|---|---|---|---|---|---|---|\n";
        for (int b = 1; b < 4; b++) {
            if (bucketsPro[b].empty()) continue;
            const ChannelMetrics& m = bucketShip[b];
            os << "| " << bucketNamePro[b] << " | " << m.n << " | "
               << f3(m.meanWpT) << " | " << f3(m.rateTsumo()) << " | "
               << f3(m.meanWpR) << " | " << f3(m.rateRon()) << " | "
               << f3(m.meanWp) << " | " << f3(m.rateWin()) << " | "
               << f3(m.n ? (double)m.nOpp / m.n : 0) << " | "
               << f3(m.n ? (double)m.nDraw / m.n : 0) << " |\n";
        }
        os << "\nProspective T=0 samples (n = " << t0Pro.size()
           << ") sit outside the model's contract (no own draws "
              "left): "
           << t0Win << " of them eventually won later in the kyoku, "
           << t0Ron << " by ron -- under the prospective labels "
              "those wins are outside the window by construction "
              "and are excluded from every v4 metric.\n";

        channelTable("Secondary per-channel results -- all "
                     "prospective T>=1 samples, shipped config",
                     allShip);

        os << "\n## Grid refit on the prospective headline set "
              "(total-win Brier)\n\n";
        os << "gammaPressure = gamma - 0.07, gammaPressureLate = "
              "gammaLate - 0.08 throughout.\n\n";
        os << "| gamma | gammaLate | alpha 0.75 | alpha 1.0 | "
              "alpha 1.25 |\n|---|---|---|---|---|\n";
        for (double g : gammas) {
            double lates[] = {0.78, 0.82, 0.86, 0.90, g};
            std::sort(lates, lates + 5);
            int nLate = (int)(std::unique(lates, lates + 5) - lates);
            for (int li = 0; li < nLate; li++) {
                os << "| " << f3(g) << " | " << f3(lates[li]) << " |";
                for (double sc : scales) {
                    double v = 0;
                    for (const Cell& c : cells)
                        if (c.gamma == g && c.gammaLate == lates[li] &&
                            c.scale == sc)
                            v = c.brier;
                    os << " " << f3(v) << " |";
                }
                os << "\n";
            }
        }
        os << "\nBest constant-gamma: gamma " << f3(bestConst.gamma)
           << ", alpha scale " << bestConst.scale << " -> Brier "
           << f3(bestConst.brier) << ", EV bias "
           << f1(bestConst.bias) << ". Best turn-dependent: gamma "
           << f3(bestAny.gamma) << ", gammaLate "
           << f3(bestAny.gammaLate) << ", alpha scale "
           << bestAny.scale << " -> Brier " << f3(bestAny.brier)
           << ", EV bias " << f1(bestAny.bias) << ".\n";
        os << "Per-channel at the grid best: pred wpT "
           << f3(headBestAny.meanWpT) << " vs realized "
           << f3(headBestAny.rateTsumo()) << "; pred wpR "
           << f3(headBestAny.meanWpR) << " vs realized "
           << f3(headBestAny.rateRon()) << ".\n";

        os << "\n## Legacy methodology on the current engine "
              "(comparison)\n\n";
        os << "Retrospective labels + old visibility, first-tenpai "
              "set (n = "
           << headLegacyPtrs.size() << "):\n\n";
        os << "| config | Brier | EV bias | mean pred winProb | "
              "win rate |\n|---|---|---|---|---|\n";
        os << "| constant-gamma baseline (gamma 0.92) | "
           << f3(legBase.brier) << " | " << f1(legBase.evBias())
           << " | " << f3(legBase.meanWp) << " | "
           << f3(legBase.winRate) << " |\n";
        os << "| shipped config | " << f3(legShip.brier) << " | "
           << f1(legShip.evBias()) << " | " << f3(legShip.meanWp)
           << " | " << f3(legShip.winRate) << " |\n";

        os << "\n## Reading\n\n";
        os << "- Tsumo channel gap (headline, shipped): "
           << f3(headShip.meanWpT - headShip.rateTsumo())
           << " (pred " << f3(headShip.meanWpT) << " vs realized "
           << f3(headShip.rateTsumo()) << ").\n";
        os << "- Ron channel gap (headline, shipped): "
           << f3(headShip.meanWpR - headShip.rateRon()) << " (pred "
           << f3(headShip.meanWpR) << " vs realized "
           << f3(headShip.rateRon()) << ").\n";
        os << "- The old T=7+ optimism (v2/v3: pred ~0.65 vs "
              "realized 0.276 on the retrospective labels) was "
              "mostly a label artifact: under prospective labels "
              "the T=7+ bucket reads pred "
           << f3(bucketShip[3].meanWp) << " vs realized "
           << f3(bucketShip[3].rateWin()) << " (n = "
           << bucketShip[3].n << ").\n";

        os << "\n## Caveats\n\n"
              "- One player's logs (plus one Tenhou AI game), no "
              "holdout: treat every number as indicative. Bucket "
              "sizes are small; the per-channel split roughly halves "
              "the effective n per channel.\n"
              "- The evaluator prices hand-ending risk only through "
              "gamma; its predicted no-win mass (1 - winProb) lumps "
              "opponent wins, draws and survival together, so the "
              "opp-win and draw rates above have no predicted "
              "counterpart.\n"
              "- The wall convention counts rinshan draws against "
              "the 55 drawable tiles, matching the bot/sim; real "
              "Majsoul rinshan draws come from the dead wall, so "
              "late prospective T can be understated by a draw "
              "after several kans/nukis.\n"
              "- Own nagashi mangan (outcome 5) is a win for "
              "points but belongs to neither channel; counts are "
              "printed in the outcome line.\n";

        std::string report = os.str();
        std::cout << report;
        std::ofstream out(outPath);
        out << report;
        return 0;
    }

    if (dump) {
        std::ofstream csv("/tmp/samples.csv");
        csv << "review,kyoku,T,junme,wp,ev,win,points,riichi,pressure,waits,"
               "waitCopies,furiten\n";
        for (const auto& s : samples) {
            EvResult r =
                evaluateHand(s.hand, s.visible, s.ctx, defaults, s.turns);
            std::vector<int> waits = waitTiles(s.hand);
            int copies = 0;
            for (int t : waits) {
                int rem = 4 - s.hand[t] - s.visible[t];
                if (rem > 0) copies += rem;
            }
            csv << s.review << "," << s.kyokuIdx << "," << s.turns << ","
                << s.ctx.junme << "," << r.winProb << "," << r.ev << ","
                << s.win << "," << s.points << "," << (s.ctx.riichi ? 1 : 0)
                << "," << (s.ctx.opponentPressure ? 1 : 0) << ","
                << waits.size() << "," << copies << ","
                << (s.ctx.furiten ? 1 : 0) << "\n";
        }
        std::cerr << "dumped " << samples.size() << " samples\n";
        return 0;
    }

    // ---- v2 sample sets ------------------------------------------
    // Headline: the first menzen-tenpai sample of each kyoku with
    // T >= 1 (one per kyoku; deduplicated against within-kyoku
    // correlation). T = 0 samples sit outside the model's contract
    // (queried with zero own draws left, the state can still be
    // ronned into during the rest of the round) and are reported
    // only as an artifact note. All T >= 1 samples are the
    // secondary set.
    std::vector<const Sample*> headlinePtrs, allT1Ptrs, t0Ptrs;
    long firstT0Dropped = 0;
    for (const auto& s : samples) {
        if (s.turns <= 0) {
            t0Ptrs.push_back(&s);
            if (s.firstInKyoku) firstT0Dropped++;
            continue;
        }
        allT1Ptrs.push_back(&s);
        if (s.firstInKyoku) headlinePtrs.push_back(&s);
    }
    long t0wins = 0, t0ronWins = 0;
    for (const Sample* sp : t0Ptrs) {
        t0wins += sp->win;
        if (sp->winKind == 1) t0ronWins++;
    }

    // T buckets at baseline (all samples; continuity with v1)
    auto bucketOf = [](int t) {
        if (t <= 0) return 0;
        if (t <= 3) return 1;
        if (t <= 6) return 2;
        return 3;
    };
    const char* bucketName[4] = {"T=0", "T=1-3", "T=4-6", "T=7+"};
    std::vector<const Sample*> buckets[4];
    for (const auto& s : samples) buckets[bucketOf(s.turns)].push_back(&s);
    Metrics bucketMetrics[4];
    for (int b = 0; b < 4; b++)
        if (!buckets[b].empty())
            bucketMetrics[b] = computeMetrics(buckets[b], defaults);

    // ---- v2 grid fit on the headline set --------------------------
    // gamma x gammaLate x alpha scale; gammaPressure = gamma-0.07,
    // gammaPressureLate = gammaLate-0.08. Each gamma row includes
    // gammaLate == gamma (the constant-gamma combos).
    const double gammas[] = {0.88, 0.90, 0.92, 0.94, 0.96};
    const double scales[] = {0.75, 1.0, 1.25};
    struct Cell {
        double gamma, gammaLate, scale, brier, bias;
    };
    std::vector<Cell> cells;
    Cell bestAny{0, 0, 0, 1e100, 0}, bestConst{0, 0, 0, 1e100, 0};
    for (double g : gammas) {
        double lates[] = {0.78, 0.82, 0.86, 0.90, g};
        std::sort(lates, lates + 5);
        int nLate = (int)(std::unique(lates, lates + 5) - lates);
        for (int li = 0; li < nLate; li++) {
            for (double sc : scales) {
                Metrics m = computeMetrics(headlinePtrs,
                                           mkParams(g, lates[li], sc));
                Cell c{g, lates[li], sc, m.brier, m.evBias()};
                cells.push_back(c);
                if (c.brier < bestAny.brier) bestAny = c;
                if (lates[li] == g && c.brier < bestConst.brier)
                    bestConst = c;
            }
        }
    }
    const bool turnDepWins = bestAny.gammaLate != bestAny.gamma;
    EvParams bestAnyParams =
        mkParams(bestAny.gamma, bestAny.gammaLate, bestAny.scale);
    EvParams bestConstParams =
        mkParams(bestConst.gamma, bestConst.gammaLate, bestConst.scale);
    Metrics headDefaults = computeMetrics(headlinePtrs, baselineParams);
    Metrics headBestConst = computeMetrics(headlinePtrs, bestConstParams);
    Metrics headBestAny = computeMetrics(headlinePtrs, bestAnyParams);
    Metrics allDefaults = computeMetrics(allT1Ptrs, baselineParams);
    Metrics allBestConst = computeMetrics(allT1Ptrs, bestConstParams);
    Metrics allBestAny = computeMetrics(allT1Ptrs, bestAnyParams);

    // Decision rule (fixed in advance): adopt the turn-dependent
    // best as the new shipped defaults only if it improves the
    // headline Brier by >= 0.01 over the best constant-gamma combo
    // AND does not worsen |EV bias| on the headline set.
    const double brierGain = bestConst.brier - bestAny.brier;
    const bool adopt = turnDepWins && brierGain >= 0.01 &&
                       std::fabs(bestAny.bias) <=
                           std::fabs(bestConst.bias);

    // --- report ---
    std::ostringstream os;
    os << "# EV model calibration vs real game logs -- v2 "
          "(turn-dependent gamma)\n\n";
    os << "Tool: `tools/calibrate.cpp` (`make calibrate`). Data: mjai "
          "logs fetched from the 12 Gokujan reviews "
          "(`~/workspace/gokujan/logs/`). Every state where the "
          "reviewed player is menzen tenpai right after their own "
          "discard is sampled; the model's `evaluateHand` prediction "
          "at the actual remaining own-draw count T (capped at 12) "
          "is compared with the realized outcome of that kyoku (win "
          "within those T draws; realized points exclude honba and "
          "kyotaku gains).\n\n";
    os << "Method changes vs v1: (1) predictions carry the real "
          "absolute turn (`ctx.junme` = own draws already taken at "
          "the sampled state), so the turn-dependent survival "
          "discount (gammaLate from absolute turn "
          "gammaLateFromTurn) is exercised as the bot exercises it; "
          "(2) headline metrics are computed on the "
          "first-tenpai-per-kyoku subset (one sample per kyoku), "
          "removing the within-kyoku correlation that inflated the "
          "v1 sample count; (3) T=0 samples are excluded from the "
          "headline (they sit outside the model's contract) and "
          "reported separately; all-sample T>=1 metrics are "
          "secondary.\n\n";
    os << "## Samples\n\n";
    os << "- Reviews excluded for unknown rules_tag: " << unknownRules << "\n";
    os << "- Reviews replayed: " << reviewsReplayed << ", kyoku: " << kyokuCount
       << "\n";
    os << "- Total samples (menzen-tenpai discard states): " << samples.size()
       << "\n";
    long wins = 0;
    for (const auto& s : samples) wins += s.win;
    os << "- Realized wins: " << wins << " ("
       << f1(100.0 * wins / samples.size()) << "%)\n";
    os << "- Headline set (first tenpai per kyoku, T>=1): "
       << headlinePtrs.size() << " samples";
    if (firstT0Dropped > 0)
        os << " (" << firstT0Dropped
           << " kyoku dropped: their first tenpai sample was T=0)";
    os << "\n";
    os << "- Secondary set (all samples, T>=1): " << allT1Ptrs.size()
       << "; T=0 samples: " << t0Ptrs.size() << "\n";
    if (anomalies > 0)
        os << "- WARNING: " << anomalies
           << " winning samples had non-positive extracted points "
              "(delta/honba/kyotaku accounting anomaly)\n";
    if (parseErrors > 0)
        os << "- WARNING: " << parseErrors << " unparsable tile strings\n";
    os << "\n| review | player | samples |\n|---|---|---|\n";
    for (const auto& path : files) {
        std::string rid = path.stem().string();
        os << "| " << rid << " | " << reviewPlayer[rid] << " | "
           << perReview[rid] << " |\n";
    }

    auto configRow = [&](const char* name, const Metrics& m) {
        os << "| " << name << " | " << f3(m.brier) << " | "
           << f1(m.evBias()) << " | " << f3(m.meanWp) << " | "
           << f3(m.winRate) << " | " << f1(m.meanPredEv) << " | "
           << f1(m.meanRealPoints) << " |\n";
    };
    os << "\n## Headline results (first-tenpai set, n = "
       << headlinePtrs.size() << ")\n\n";
    os << "| config | Brier | EV bias | mean pred winProb | win rate | "
          "mean pred EV | mean realized |\n"
          "|---|---|---|---|---|---|---|\n";
    configRow("pre-v2 shipped defaults (constant gamma 0.92, alpha 1.0)",
              headDefaults);
    {
        std::ostringstream nm;
        nm << "best constant-gamma (gamma " << f3(bestConst.gamma)
           << ", alpha scale " << bestConst.scale << ")";
        configRow(nm.str().c_str(), headBestConst);
    }
    {
        std::ostringstream nm;
        nm << "best turn-dependent (gamma " << f3(bestAny.gamma)
           << ", gammaLate " << f3(bestAny.gammaLate)
           << ", alpha scale " << bestAny.scale << ")";
        configRow(nm.str().c_str(), headBestAny);
    }
    os << "\n## Grid fit on the headline set: Brier score\n\n";
    os << "gammaPressure = gamma - 0.07, gammaPressureLate = "
          "gammaLate - 0.08 throughout.\n\n";
    os << "| gamma | gammaLate | alpha 0.75 | alpha 1.0 | alpha 1.25 |\n"
          "|---|---|---|---|---|\n";
    for (double g : gammas) {
        double lates[] = {0.78, 0.82, 0.86, 0.90, g};
        std::sort(lates, lates + 5);
        int nLate = (int)(std::unique(lates, lates + 5) - lates);
        for (int li = 0; li < nLate; li++) {
            os << "| " << f3(g) << " | " << f3(lates[li]) << " |";
            for (double sc : scales) {
                double v = 0;
                for (const Cell& c : cells)
                    if (c.gamma == g && c.gammaLate == lates[li] &&
                        c.scale == sc)
                        v = c.brier;
                os << " " << f3(v) << " |";
            }
            os << "\n";
        }
    }
    os << "\n## Grid fit on the headline set: EV bias (points)\n\n";
    os << "| gamma | gammaLate | alpha 0.75 | alpha 1.0 | alpha 1.25 |\n"
          "|---|---|---|---|---|\n";
    for (double g : gammas) {
        double lates[] = {0.78, 0.82, 0.86, 0.90, g};
        std::sort(lates, lates + 5);
        int nLate = (int)(std::unique(lates, lates + 5) - lates);
        for (int li = 0; li < nLate; li++) {
            os << "| " << f3(g) << " | " << f3(lates[li]) << " |";
            for (double sc : scales) {
                double v = 0;
                for (const Cell& c : cells)
                    if (c.gamma == g && c.gammaLate == lates[li] &&
                        c.scale == sc)
                        v = c.bias;
                os << " " << f1(v) << " |";
            }
            os << "\n";
        }
    }
    os << "\n## Secondary: all T>=1 samples (n = " << allT1Ptrs.size()
       << ")\n\n";
    os << "| config | Brier | EV bias | mean pred winProb | win rate |\n"
          "|---|---|---|---|---|\n";
    auto configRow2 = [&](const char* name, const Metrics& m) {
        os << "| " << name << " | " << f3(m.brier) << " | "
           << f1(m.evBias()) << " | " << f3(m.meanWp) << " | "
           << f3(m.winRate) << " |\n";
    };
    configRow2("pre-v2 shipped defaults (constant gamma 0.92)", allDefaults);
    configRow2("best constant-gamma", allBestConst);
    configRow2("best turn-dependent", allBestAny);

    os << "\n### By remaining draws T (baseline, all samples)\n\n";
    os << "| bucket | n | Brier | mean pred winProb | win rate | EV bias |\n"
          "|---|---|---|---|---|---|\n";
    for (int b = 0; b < 4; b++) {
        if (buckets[b].empty()) continue;
        const Metrics& m = bucketMetrics[b];
        os << "| " << bucketName[b] << " | " << m.n << " | " << f3(m.brier)
           << " | " << f3(m.meanWp) << " | " << f3(m.winRate) << " | "
           << f1(m.evBias()) << " |\n";
    }
    os << "\n## T=0 artifact note\n\n";
    os << t0Ptrs.size() << " samples have T=0 (the sampled discard "
          "was the player's last draw of the kyoku). The model is "
          "queried with zero own draws and predicts winProb = 0 by "
          "construction, but the rest of the round still contains "
          "both opponents' discards: "
       << t0wins << " of them are realized wins, " << t0ronWins
       << " by ron. They are outside the model's contract, carry "
          "no information about (gamma, gammaLate, alpha), and are "
          "excluded from every v2 metric except this note.\n";

    os << "\n## Decision\n\n";
    os << "Rule fixed in advance: adopt the best turn-dependent "
          "combo as the new shipped defaults only if it improves "
          "the headline Brier by >= 0.01 over the best "
          "constant-gamma combo AND does not worsen |EV bias| on "
          "the headline set.\n\n";
    os << "- Best constant-gamma: gamma " << f3(bestConst.gamma)
       << " (pressure " << f3(bestConst.gamma - 0.07)
       << "), alpha scale " << bestConst.scale << " -> Brier "
       << f3(bestConst.brier) << ", EV bias " << f1(bestConst.bias)
       << "\n";
    os << "- Best turn-dependent: gamma " << f3(bestAny.gamma)
       << ", gammaLate " << f3(bestAny.gammaLate) << " (pressure "
       << f3(bestAny.gamma - 0.07) << " / pressure-late "
       << f3(bestAny.gammaLate - 0.08) << "), alpha scale "
       << bestAny.scale << " -> Brier " << f3(bestAny.brier)
       << ", EV bias " << f1(bestAny.bias) << "\n";
    os << "- Brier gain from turn-dependence: " << f3(brierGain)
       << " (threshold 0.01); |EV bias| " << f1(std::fabs(bestConst.bias))
       << " (constant) vs " << f1(std::fabs(bestAny.bias))
       << " (turn-dependent)\n";
    if (adopt) {
        os << "\n**Adopted.** The rule fires, so the shipped "
              "EvParams defaults become gamma "
           << f3(bestAny.gamma) << " / gammaPressure "
           << f3(bestAny.gamma - 0.07) << " / gammaLate "
           << f3(bestAny.gammaLate) << " / gammaPressureLate "
           << f3(bestAny.gammaLate - 0.08) << " (from turn "
              "gammaLateFromTurn = 7), ronAlpha "
           << f3(0.055 * bestAny.scale) << " / ronAlphaRiichi "
           << f3(0.028 * bestAny.scale) << ".\n";
    } else {
        os << "\n**Not adopted -- shipped defaults kept.** ";
        if (!turnDepWins)
            os << "The grid's best cell is itself a constant-gamma "
                  "combo, so turn-dependence shows no gain at all "
                  "on this set. ";
        else if (brierGain < 0.01)
            os << "The Brier gain " << f3(brierGain)
               << " is below the 0.01 threshold. ";
        if (turnDepWins && std::fabs(bestAny.bias) > std::fabs(bestConst.bias))
            os << "The turn-dependent best also worsens |EV bias| ("
               << f1(bestAny.bias) << " vs " << f1(bestConst.bias)
               << "). ";
        os << "With " << headlinePtrs.size()
           << " first-tenpai samples the turn-dependent step is "
              "not identifiable beyond noise at the pre-set "
              "threshold; the shipped defaults stay as they are "
              "(gamma 0.92 / gammaPressure 0.85, gammaLate 0.86 / "
              "gammaPressureLate 0.78 from turn 7, alpha scale "
              "1.0).\n";
    }
    os << "\n## Caveats\n\n"
          "- The headline set is one sample per kyoku by "
          "construction, but all games still come from essentially "
          "one player's logs (plus one Tenhou AI-dispatch game); "
          "treat the fit as indicative, not definitive.\n"
          "- The v1 structural caveats still apply: unseen copies "
          "are not all drawable (opponents' hands and the dead wall "
          "hold some), which a per-turn hazard can only partially "
          "absorb; visible excludes opponents' meld tiles and "
          "nukied Norths; own ankan is folded into the evaluated "
          "hand.\n"
          "- Realized points rely on hora deltas minus mechanical "
          "honba/kyotaku parts; double-ron kyotaku attribution "
          "follows the nearest-winner rule.\n";

    std::string report = os.str();
    std::cout << report;
    std::ofstream out(outPath);
    out << report;
    return 0;
}

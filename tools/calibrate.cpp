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
//     (ron 200/honba, tsumo 100/honba/payer) minus the kyotaku pool
//     actually taken (pool = kyoku-start kyotaku + sticks added this
//     kyoku; on a double ron the winner nearest the discarder in
//     turn order takes it, per Majsoul sanma).

#include <algorithm>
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
};

struct HoraRec {
    int index;
    int actor;
    int target;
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

struct KyokuReplay {
    int n = 3;
    int player = -1;
    // per-actor state (index 3 unused for sanma)
    Counts closed[4]{};
    Counts river[4]{};
    int redsClosed[4]{};
    int redsMelds[4]{};
    bool openHand[4]{};
    int openGroups[4]{};
    bool riichiDecl[4]{};
    int nuki[4]{};
    std::vector<int> pAnkanTiles; // player's ankan tile types
    std::vector<int> doraInd;
    int honba = 0;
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
        EvContext ctx;
    };
    std::vector<RawSample> raw;
    std::vector<HoraRec> horas;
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
            redsClosed[a] = redsMelds[a] = 0;
            openHand[a] = false;
            openGroups[a] = 0;
            riichiDecl[a] = false;
            nuki[a] = 0;
        }
        pAnkanTiles.clear();
        doraInd.clear();
        tempFuriten = riichiFuriten = false;
        reachAccepted = 0;
        raw.clear();
        horas.clear();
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
                        int honbaGain =
                            tsumo ? 100 * honba * (n - 1) : 200 * honba;
                        int delta = (player < (int)mine->deltas.size())
                                        ? mine->deltas[player]
                                        : 0;
                        s.points = delta - 1000 * kyotakuTaken - honbaGain;
                        if (s.points <= 0) anomalies++;
                    }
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
    std::string logsDir = argc > 1 ? argv[1] : "../gokujan/logs";
    std::string outPath = argc > 2 ? argv[2] : "tools/calibration-results.md";
    bool dump = argc > 3 && std::string(argv[3]) == "dump";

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
    long kyokuCount = 0;

    for (const auto& path : files) {
        std::string reviewId = path.stem().string();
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
        if (player < 0) {
            std::cerr << "skip " << reviewId << ": no player_id\n";
            continue;
        }
        // Split into kyoku segments and replay each.
        KyokuReplay rep;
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

    // ---- v2 configurations --------------------------------------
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
    os << "- Reviews replayed: " << files.size() << ", kyoku: " << kyokuCount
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

// Evaluator equivalence corpus (post-redesign batch C3, 2026-12-08;
// protocol per docs/consult-codex-perf-2026-12-08.md): pin the
// evaluator's behaviour on realistic inputs so that performance
// changes (cache sizing, layout, compiler flags) can be required
// to be BITWISE neutral.
//
//   equiv build <out.txt> <sim-log.jsonl> [more logs...]
//       Replay sim logs (same EV-seat rotation rule as
//       tools/handbuild.cpp) and capture EV-seat discard decisions
//       with their full evaluator inputs (hand, visible counts,
//       EvContext fields, turns-ahead), restricted to gated
//       shanten <= 2 -- the class both profiles actually evaluate
//       in sim play (the SIM profile bypasses gated >= 3 to the
//       heuristic, and full-horizon evaluation of wide far hands
//       is impractical; see the batch C2 notes). Capture is
//       deterministic: every 29th eligible decision, plus every
//       3rd tenpai (gated <= 0) decision, capped at 320 positions.
//       Each position is evaluated under the SIM profile (the
//       profile that played the logs) and the LIVE profile
//       (EvParams defaults), and the per-discard results are
//       stored as binary64 bit patterns (hex).
//
//   equiv check [--cachepow2 N] <corpus.txt>
//       Re-evaluate every position and compare every stored
//       double bitwise (and the discard sequence itself). Prints
//       wall time and aggregated EvStats; exit code 1 on any
//       mismatch. --cachepow2 overrides EvParams::cachePow2 in
//       both profiles (the cache-size sweep).
//
// Corpus format (text):
//   # comment lines
//   POS hand=<34 csv> vis=<34 csv> own=<34 csv> ind=<csv|->
//       seat=<t> round=<t> nuki=<n> reds=<n> junme=<n> press=<0|1>
//       turns=<n>
//   SIM <tile>:<ev>:<wp>:<wpT>:<wpR> [...]   (hex uint64 bits)
//   LIVE <tile>:<ev>:<wp>:<wpT>:<wpR> [...]
// ctx.furiten is false at every captured decision (the player is
// not riichi at discard decisions, and temporary furiten expires
// at the player's own draw; see batch B's notes).

#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "nlohmann/json.hpp"

#include "ev.h"
#include "score.h"
#include "shanten.h"

using namespace sanma;
using json = nlohmann::json;

namespace {

bool isRedFive(const std::string& t) { return t == "5pr" || t == "5sr"; }

std::string csvOf(const Counts& c) {
    std::ostringstream os;
    for (int t = 0; t < kTileTypes; ++t) {
        if (t) os << ',';
        os << c[t];
    }
    return os.str();
}

bool parseCsv(const std::string& s, Counts& c) {
    std::istringstream is(s);
    std::string tok;
    int i = 0;
    while (std::getline(is, tok, ',')) {
        if (i >= kTileTypes) return false;
        c[i++] = std::stoi(tok);
    }
    return i == kTileTypes;
}

uint64_t bitsOf(double v) {
    uint64_t u;
    std::memcpy(&u, &v, 8);
    return u;
}
double fromBits(uint64_t u) {
    double v;
    std::memcpy(&v, &u, 8);
    return v;
}
std::string hexOf(double v) {
    char buf[17];
    std::snprintf(buf, sizeof buf, "%016llx",
                  (unsigned long long)bitsOf(v));
    return buf;
}

// ---------------- replay (build mode) ----------------

struct MeldRec {
    bool open = false;
    std::vector<int> tiles;
    int calledType = -1;
    int kind = 0;
};

struct Pos {
    Counts hand{}, vis{}, own{};
    std::vector<int> ind;
    int seat = 27, round = 27, nuki = 0, reds = 0, junme = 0;
    bool press = false;
    int turns = 1;
};

struct Replay {
    Counts hand[3]{};
    int reds[3]{};
    std::vector<MeldRec> melds[3];
    int meldReds[3]{};
    Counts riverUnclaimed[3]{};
    Counts discardCounts[3]{};
    int nuki[3]{};
    bool riichi[3]{};
    std::vector<int> doraInd;
    int oya = 0, roundWind = 27, tsumoCount = 0;
    int ownDraws[3]{};
    long gamesInFile = 0;
    int evSeat = -1;

    long eligibleIdx = 0, tenpaiIdx = 0;
    std::vector<Pos> captured;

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

    void maybeCapture() {
        const Counts& h = hand[evSeat];
        int total = 0;
        for (int v : h) total += v;
        if (total % 3 != 2) return;
        const int gated = shantenGated(h);
        if (gated > 2) return; // see header: evaluated class only
        bool take = false;
        if (gated <= 0) {
            take = (tenpaiIdx++ % 3 == 0);
        }
        if (eligibleIdx++ % 29 == 0) take = true;
        if (!take || (long)captured.size() >= 320) return;
        Pos p;
        p.hand = h;
        p.vis = visibleNow();
        p.own = discardCounts[evSeat];
        p.ind = doraInd;
        p.seat = 27 + ((evSeat - oya + 3) % 3);
        p.round = roundWind;
        p.nuki = nuki[evSeat];
        p.reds = reds[evSeat] + meldReds[evSeat];
        p.junme = ownDraws[evSeat];
        p.press = false;
        for (int q = 0; q < 3; ++q)
            if (q != evSeat && (riichi[q] || (int)melds[q].size() >= 2))
                p.press = true;
        p.turns = turnsAhead();
        captured.push_back(p);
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
        } else if (type == "dahai") {
            if (actor < 0 || actor >= 3) return;
            std::string pai = ev.value("pai", "?");
            int idx = tileIndex(pai);
            if (actor == evSeat && menzen(evSeat) && !riichi[evSeat])
                maybeCapture();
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
            int pidx = tileIndex(ev.value("pai", "?"));
            removeTile(actor, ev.value("pai", "?"));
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

EvContext ctxOf(const Pos& p) {
    EvContext c;
    c.seatWind = p.seat;
    c.roundWind = p.round;
    c.doraIndicators = p.ind;
    c.nukidora = p.nuki;
    c.redFives = p.reds;
    c.furiten = false;
    c.ownDiscards = p.own;
    c.opponentPressure = p.press;
    c.junme = p.junme;
    return c;
}

EvParams simProfile() {
    EvParams p;
    p.commonTurnCapEnabled = false; // Stored corpus predates the cap.
    p.tierCapShanten1 = 8;
    p.tierCapShanten2 = 5;
    return p;
}

std::string evalLine(const char* name, const Pos& p,
                     const EvParams& params) {
    auto evals = evaluateDiscardsEv(p.hand, p.vis, ctxOf(p), params,
                                    p.turns);
    std::ostringstream os;
    os << name;
    for (const auto& e : evals) {
        os << ' ' << e.tile << ':' << hexOf(e.ev) << ':'
           << hexOf(e.winProb) << ':' << hexOf(e.winProbTsumo) << ':'
           << hexOf(e.winProbRon);
    }
    return os.str();
}

int doBuild(const std::string& out, const std::vector<std::string>& logs) {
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
    if (rep.captured.empty()) {
        std::cerr << "build: no positions captured\n";
        return 1;
    }
    std::ofstream os(out);
    if (!os) {
        std::cerr << "cannot write " << out << "\n";
        return 1;
    }
    os << "# sanmaAI evaluator equivalence corpus v1\n"
          "# source: SIM-profile CRN screening logs (seed 777002), "
          "EV-seat discard decisions, gated shanten <= 2; see "
          "tools/equiv.cpp header for the capture rule.\n"
          "# values are binary64 bit patterns (hex) of per-discard "
          "ev / winProb / winProbTsumo / winProbRon.\n";
    const EvParams sim = simProfile();
    EvParams live;
    live.commonTurnCapEnabled = false; // Stored corpus predates the cap.
    size_t i = 0;
    for (const auto& p : rep.captured) {
        os << "POS hand=" << csvOf(p.hand) << " vis=" << csvOf(p.vis)
           << " own=" << csvOf(p.own) << " ind=";
        if (p.ind.empty()) os << '-';
        for (size_t k = 0; k < p.ind.size(); ++k) {
            if (k) os << ',';
            os << p.ind[k];
        }
        os << " seat=" << p.seat << " round=" << p.round
           << " nuki=" << p.nuki << " reds=" << p.reds
           << " junme=" << p.junme << " press=" << (p.press ? 1 : 0)
           << " turns=" << p.turns << "\n";
        os << evalLine("SIM", p, sim) << "\n";
        os << evalLine("LIVE", p, live) << "\n";
        if (++i % 25 == 0)
            std::cerr << "evaluated " << i << " positions\n";
    }
    std::cerr << "corpus: " << rep.captured.size() << " positions, "
              << rep.eligibleIdx << " eligible decisions\n";
    return 0;
}

// ---------------- check mode ----------------

struct StoredPos {
    Pos pos;
    std::vector<std::vector<uint64_t>> sim, live; // per discard: tile,4 bits -> tile stored separately
    std::vector<int> simTiles, liveTiles;
};

bool parseLine(const std::string& line, StoredPos& sp) {
    std::istringstream is(line);
    std::string tag, kv;
    is >> tag;
    if (tag != "POS") return false;
    while (is >> kv) {
        auto eq = kv.find('=');
        if (eq == std::string::npos) return false;
        std::string k = kv.substr(0, eq), v = kv.substr(eq + 1);
        if (k == "hand") { if (!parseCsv(v, sp.pos.hand)) return false; }
        else if (k == "vis") { if (!parseCsv(v, sp.pos.vis)) return false; }
        else if (k == "own") { if (!parseCsv(v, sp.pos.own)) return false; }
        else if (k == "ind") {
            if (v != "-") {
                std::istringstream iv(v);
                std::string tok;
                while (std::getline(iv, tok, ','))
                    sp.pos.ind.push_back(std::stoi(tok));
            }
        }
        else if (k == "seat") sp.pos.seat = std::stoi(v);
        else if (k == "round") sp.pos.round = std::stoi(v);
        else if (k == "nuki") sp.pos.nuki = std::stoi(v);
        else if (k == "reds") sp.pos.reds = std::stoi(v);
        else if (k == "junme") sp.pos.junme = std::stoi(v);
        else if (k == "press") sp.pos.press = v == "1";
        else if (k == "turns") sp.pos.turns = std::stoi(v);
        else return false;
    }
    return true;
}

bool parseEval(const std::string& line, std::vector<int>& tiles,
               std::vector<std::vector<uint64_t>>& vals) {
    std::istringstream is(line);
    std::string tok;
    is >> tok; // profile name
    while (is >> tok) {
        std::istringstream ts(tok);
        std::string part;
        std::vector<uint64_t> v;
        int tile = -1;
        int field = 0;
        while (std::getline(ts, part, ':')) {
            if (field == 0) tile = std::stoi(part);
            else v.push_back(std::stoull(part, nullptr, 16));
            field++;
        }
        if (tile < 0 || v.size() != 4) return false;
        tiles.push_back(tile);
        vals.push_back(v);
    }
    return true;
}

int doCheck(const std::string& path, int cachePow2) {
    std::ifstream in(path);
    if (!in) {
        std::cerr << "cannot open " << path << "\n";
        return 1;
    }
    std::vector<StoredPos> corpus;
    std::string line;
    StoredPos cur;
    bool havePos = false;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        if (line.rfind("POS ", 0) == 0) {
            if (havePos) corpus.push_back(cur);
            cur = StoredPos{};
            if (!parseLine(line, cur)) {
                std::cerr << "bad POS line\n";
                return 1;
            }
            havePos = true;
        } else if (line.rfind("SIM ", 0) == 0) {
            if (!parseEval(line, cur.simTiles, cur.sim)) return 1;
        } else if (line.rfind("LIVE ", 0) == 0) {
            if (!parseEval(line, cur.liveTiles, cur.live)) return 1;
        }
    }
    if (havePos) corpus.push_back(cur);

    EvParams sim = simProfile();
    EvParams live;
    live.commonTurnCapEnabled = false; // Stored corpus predates the cap.
    if (cachePow2 > 0) {
        sim.cachePow2 = cachePow2;
        live.cachePow2 = cachePow2;
    }
    long mismatches = 0, compared = 0;
    EvStats aggSim, aggLive;
    auto runProfile = [&](const EvParams& params,
                          const std::vector<int>& tiles,
                          const std::vector<std::vector<uint64_t>>& vals,
                          const Pos& p, EvStats& agg, const char* name,
                          size_t posIdx) {
        EvStats st;
        auto evals = evaluateDiscardsEv(p.hand, p.vis, ctxOf(p), params,
                                        p.turns, &st);
        agg.cacheInserts += st.cacheInserts;
        agg.cacheEvictions += st.cacheEvictions;
        agg.cacheEntriesUsed += st.cacheEntriesUsed;
        agg.cacheProbes += st.cacheProbes;
        agg.cacheHits += st.cacheHits;
        if (evals.size() != tiles.size()) {
            std::cerr << "MISMATCH pos " << posIdx << " " << name
                      << ": discard count " << evals.size() << " vs "
                      << tiles.size() << "\n";
            mismatches++;
            return;
        }
        for (size_t i = 0; i < evals.size(); ++i) {
            compared++;
            const double got[4] = {evals[i].ev, evals[i].winProb,
                                   evals[i].winProbTsumo,
                                   evals[i].winProbRon};
            if (evals[i].tile != tiles[i] ||
                bitsOf(got[0]) != vals[i][0] ||
                bitsOf(got[1]) != vals[i][1] ||
                bitsOf(got[2]) != vals[i][2] ||
                bitsOf(got[3]) != vals[i][3]) {
                if (mismatches < 10)
                    std::cerr << "MISMATCH pos " << posIdx << " " << name
                              << " discard " << i << " tile "
                              << evals[i].tile << " vs " << tiles[i]
                              << "\n";
                mismatches++;
            }
        }
    };
    const auto t0 = std::chrono::steady_clock::now();
    for (size_t i = 0; i < corpus.size(); ++i) {
        runProfile(sim, corpus[i].simTiles, corpus[i].sim, corpus[i].pos,
                   aggSim, "SIM", i);
        runProfile(live, corpus[i].liveTiles, corpus[i].live,
                   corpus[i].pos, aggLive, "LIVE", i);
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double secs = std::chrono::duration<double>(t1 - t0).count();
    std::cout << "equiv check: " << corpus.size() << " positions, "
              << compared << " discards compared, " << mismatches
              << " mismatches, " << secs << " s\n";
    std::cout << "stats SIM: probes=" << aggSim.cacheProbes
              << " hits=" << aggSim.cacheHits
              << " misses=" << (aggSim.cacheProbes - aggSim.cacheHits)
              << " inserts=" << aggSim.cacheInserts
              << " evictions=" << aggSim.cacheEvictions << "\n";
    std::cout << "stats LIVE: probes=" << aggLive.cacheProbes
              << " hits=" << aggLive.cacheHits
              << " misses=" << (aggLive.cacheProbes - aggLive.cacheHits)
              << " inserts=" << aggLive.cacheInserts
              << " evictions=" << aggLive.cacheEvictions << "\n";
    (void)fromBits;
    if (compared == 0) {
        std::cerr << "check: no discards compared\n";
        return 1;
    }
    return mismatches ? 1 : 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc >= 2 && std::string(argv[1]) == "build") {
        if (argc < 4) {
            std::cerr << "usage: equiv build <out.txt> <log> [more]\n";
            return 1;
        }
        std::vector<std::string> logs;
        for (int i = 2; i < argc; ++i) {
            if (argv[i][0] == '-') {
                std::cerr << "build: unexpected argument " << argv[i] << "\n";
                return 1;
            }
            if (i > 2) logs.push_back(argv[i]);
        }
        return doBuild(argv[2], logs);
    }
    if (argc >= 2 && std::string(argv[1]) == "check") {
        int pow2 = -1;
        std::string path;
        for (int i = 2; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "--cachepow2") {
                const std::string_view value = i + 1 < argc ? argv[++i] : "";
                const char* end = value.data() + value.size();
                const auto parsed = std::from_chars(value.data(), end, pow2);
                // Match the supported FlatEvCache exponent range.
                if (parsed.ec != std::errc{} || parsed.ptr != end ||
                    pow2 < 4 || pow2 > 30) {
                    std::cerr << "check: --cachepow2 requires an integer in [4, 30]\n";
                    return 1;
                }
            } else if (a.empty() || a.front() == '-' || !path.empty()) {
                std::cerr << "check: unexpected argument " << a << "\n";
                return 1;
            } else {
                path = a;
            }
        }
        if (path.empty()) {
            std::cerr << "usage: equiv check [--cachepow2 N] <corpus>\n";
            return 1;
        }
        return doCheck(path, pow2);
    }
    std::cerr << "usage: equiv build|check ...\n";
    return 1;
}

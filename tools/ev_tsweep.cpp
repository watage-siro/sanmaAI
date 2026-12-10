// Effective-T sweep for the common-T-cap design (verify branch only).
//
// Reads tools/ev_tsweep_sample.jsonl (stratified sample of LIVE-latency
// positions + the bench wide 5-shanten fixture), reconstructs an
// APPROXIMATE EvContext from the recorded fields (hand, seat/dealer ->
// seatWind, roundWind, junme, nukidora=selfNuki,
// opponentPressure=threat; visible / doraIndicators / ownDiscards
// empty, redFives=0 -- the latency log does not carry those details),
// and evaluates each position under several horizon variants:
//
//   baseline  current EvParams, turns = recorded turns
//             (skipped for root6: recorded decisionMs/tile are the
//             reference; re-running would take ~12 min/position)
//   exact5/6/7 tierCapsEnabled=false, turns=T (same effective T for
//             every candidate)
//   cap6/cap7 per-candidate evaluateHand with tierCapsEnabled=false
//             and horizon=min(current effT, cap), discard reflected in
//             visible/ownDiscards exactly as evaluateDiscardsEv does.
//             NOTE: evaluateHand uses a private DP/score cache per
//             candidate, so cap* wall times are pessimistic vs an
//             in-evaluateDiscardsEv implementation (shared storage).
//   cap7 runs only for root5_eff8 / root6 / fixture5 (elsewhere it is
//   horizon-identical to baseline or exact7; see effT lists).
//
// Usage: ev_tsweep <sample.jsonl> [--ids id1,id2,...] [--variants v1,v2]
// Output: one JSON object per (position, variant) on stdout, flushed.

#include "ev.h"
#include "shanten.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <vector>

namespace {

using namespace sanma;

std::string strField(const std::string& line, const std::string& key) {
    const std::string pat = "\"" + key + "\": \"";
    const auto p = line.find(pat);
    if (p == std::string::npos) return "";
    const auto q = line.find('"', p + pat.size());
    return line.substr(p + pat.size(), q - (p + pat.size()));
}

long long intField(const std::string& line, const std::string& key,
                   long long dflt = 0) {
    const std::string pat = "\"" + key + "\": ";
    const auto p = line.find(pat);
    if (p == std::string::npos) return dflt;
    return std::stoll(line.substr(p + pat.size()));
}

bool boolField(const std::string& line, const std::string& key) {
    const std::string pat = "\"" + key + "\": ";
    const auto p = line.find(pat);
    if (p == std::string::npos) return false;
    return line.compare(p + pat.size(), 4, "true") == 0;
}

Counts handField(const std::string& line) {
    Counts c{};
    c.fill(0);
    const auto p = line.find("\"hand\": [");
    const auto q = line.find(']', p);
    const std::string body = line.substr(p + 9, q - (p + 9));
    int t = 0;
    std::size_t i = 0;
    while (i < body.size() && t < kTileTypes) {
        while (i < body.size() &&
               (body[i] < '0' || body[i] > '9') && body[i] != '-')
            ++i;
        if (i >= body.size()) break;
        std::size_t j = i;
        if (body[j] == '-') ++j;
        while (j < body.size() && body[j] >= '0' && body[j] <= '9') ++j;
        c[t++] = std::stoi(body.substr(i, j - i));
        i = j;
    }
    return c;
}

// Replica of ev.cpp tierTurns with default EvParams (for cap horizons
// and the effT record). Valid here because minSh >= 2 in every sampled
// stratum, so the root shanten-back fair-horizon path never engages
// and baseTurns == turns.
int tierTurnsDefault(int sh13, int turns) {
    const EvParams p;
    if (sh13 == 1) return std::min(turns, p.tierCapShanten1);
    if (sh13 == 2) return std::min(turns, p.tierCapShanten2);
    if (sh13 >= 3) return std::min(turns, sh13 + p.tierHighSlack);
    return turns;
}

struct Cand {
    int tile;
    double ev, wp;
    int sh13, effT;
};

void emit(const std::string& id, const std::string& stratum,
          const std::string& variant, double wallMs, const Counts& hand,
          std::vector<Cand> cands, const EvStats& st) {
    std::vector<DiscardEv> evals;
    for (const auto& c : cands) evals.push_back({c.tile, c.ev, c.wp, 0, 0});
    std::sort(evals.begin(), evals.end(),
              [](const DiscardEv& a, const DiscardEv& b) {
                  if (a.ev != b.ev) return a.ev > b.ev;
                  if (a.winProb != b.winProb) return a.winProb > b.winProb;
                  return a.tile < b.tile;
              });
    const int screenIdx = kokushiScreenPick(hand, evals);
    int zeroEv = 0, zeroWp = 0;
    for (const auto& c : cands) {
        if (c.ev == 0.0) ++zeroEv;
        if (c.wp == 0.0) ++zeroWp;
    }
    std::sort(cands.begin(), cands.end(),
              [](const Cand& a, const Cand& b) { return a.tile < b.tile; });
    std::printf(
        "{\"id\":\"%s\",\"stratum\":\"%s\",\"variant\":\"%s\","
        "\"wallMs\":%.3f,\"topTile\":%d,\"screenTile\":%d,"
        "\"topEv\":%.17g,\"topWinProb\":%.17g,\"zeroEv\":%d,\"zeroWp\":%d,"
        "\"dpProbes\":%zu,\"dpHits\":%zu,\"dpInserts\":%zu,"
        "\"dpEvictions\":%zu,\"dpEntries\":%zu,\"cands\":[",
        id.c_str(), stratum.c_str(), variant.c_str(), wallMs,
        evals.empty() ? -1 : evals[0].tile,
        screenIdx >= 0 ? evals[screenIdx].tile : -1,
        evals.empty() ? 0.0 : evals[0].ev,
        evals.empty() ? 0.0 : evals[0].winProb, zeroEv, zeroWp,
        st.cacheProbes, st.cacheHits, st.cacheInserts, st.cacheEvictions,
        st.cacheEntriesUsed);
    for (std::size_t i = 0; i < cands.size(); ++i) {
        const auto& c = cands[i];
        std::printf("%s{\"tile\":%d,\"ev\":%.17g,\"wp\":%.17g,\"sh13\":%d,"
                    "\"effT\":%d}",
                    i ? "," : "", c.tile, c.ev, c.wp, c.sh13, c.effT);
    }
    std::printf("]}\n");
    std::fflush(stdout);
}

double msSince(std::chrono::steady_clock::time_point a,
               std::chrono::steady_clock::time_point b) {
    return std::chrono::duration<double, std::milli>(b - a).count();
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: ev_tsweep <sample.jsonl> [--ids a,b] "
                             "[--variants a,b]\n");
        return 2;
    }
    std::set<std::string> idFilter, variantFilter;
    for (int i = 2; i + 1 < argc; i += 2) {
        std::set<std::string>& dst =
            std::string(argv[i]) == "--ids" ? idFilter : variantFilter;
        const std::string s = argv[i + 1];
        std::size_t p = 0;
        while (p <= s.size()) {
            const auto q = s.find(',', p);
            dst.insert(s.substr(p, q - p));
            if (q == std::string::npos) break;
            p = q + 1;
        }
    }
    auto wantVariant = [&](const std::string& v) {
        return variantFilter.empty() || variantFilter.count(v);
    };

    std::ifstream in(argv[1]);
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        const std::string id = strField(line, "id");
        const std::string stratum = strField(line, "stratum");
        if (!idFilter.empty() && !idFilter.count(id)) continue;
        const Counts hand = handField(line);
        const int seat = (int)intField(line, "seat");
        const int dealer = (int)intField(line, "dealer");
        const int turns = (int)intField(line, "turns");
        EvContext ctx;
        ctx.seatWind = 27 + ((seat - dealer + 3) % 3);
        ctx.roundWind = (int)intField(line, "roundWind");
        ctx.junme = (int)intField(line, "junme");
        ctx.nukidora = (int)intField(line, "selfNuki");
        ctx.opponentPressure = boolField(line, "threat");
        // visible / doraIndicators / ownDiscards empty, redFives=0:
        // approximation (not present in the latency log).
        const Counts visible{};

        int sh13[kTileTypes];
        int minSh = kTileTypes;
        for (int d = 0; d < kTileTypes; ++d) {
            sh13[d] = -1;
            if (hand[d] == 0) continue;
            Counts h13 = hand;
            h13[d]--;
            sh13[d] = shantenFastGated(h13);
            minSh = std::min(minSh, sh13[d]);
        }
        std::fprintf(stderr, "%s %s minSh=%d turns=%d\n", id.c_str(),
                     stratum.c_str(), minSh, turns);

        auto runDiscards = [&](const std::string& variant,
                               const EvParams& params, int t) {
            EvStats st;
            std::array<int, kTileTypes> eff;
            const auto t0 = std::chrono::steady_clock::now();
            auto r = evaluateDiscardsEv(hand, visible, ctx, params, t, &st,
                                        &eff);
            const auto t1 = std::chrono::steady_clock::now();
            std::vector<Cand> cands;
            for (const auto& e : r)
                cands.push_back(
                    {e.tile, e.ev, e.winProb, sh13[e.tile], eff[e.tile]});
            emit(id, stratum, variant, msSince(t0, t1), hand, cands, st);
        };

        if (stratum != "root6" && wantVariant("baseline"))
            runDiscards("baseline", EvParams{}, turns);
        for (int T : {5, 6, 7}) {
            const std::string v = "exact" + std::to_string(T);
            if (!wantVariant(v)) continue;
            EvParams p;
            p.tierCapsEnabled = false;
            runDiscards(v, p, T);
        }
        for (int cap : {6, 7}) {
            const std::string v = "cap" + std::to_string(cap);
            if (!wantVariant(v)) continue;
            if (cap == 7 && stratum != "root5_eff8" && stratum != "root6" &&
                stratum != "fixture5")
                continue;
            EvParams p;
            p.tierCapsEnabled = false;
            EvStats acc;
            std::vector<Cand> cands;
            const auto t0 = std::chrono::steady_clock::now();
            for (int d = 0; d < kTileTypes; ++d) {
                if (hand[d] == 0) continue;
                Counts h13 = hand;
                h13[d]--;
                Counts visAfter = visible;
                visAfter[d]++;
                EvContext ctxAfter = ctx;
                ctxAfter.ownDiscards[d]++;
                const int horizon =
                    std::min(tierTurnsDefault(sh13[d], turns), cap);
                EvStats st;
                EvResult r =
                    evaluateHand(h13, visAfter, ctxAfter, p, horizon, &st);
                acc.cacheProbes += st.cacheProbes;
                acc.cacheHits += st.cacheHits;
                acc.cacheInserts += st.cacheInserts;
                acc.cacheEvictions += st.cacheEvictions;
                acc.cacheEntriesUsed += st.cacheEntriesUsed;
                cands.push_back({d, r.ev, r.winProb, sh13[d], horizon});
            }
            const auto t1 = std::chrono::steady_clock::now();
            emit(id, stratum, v, msSince(t0, t1), hand, cands, acc);
        }
    }
    return 0;
}

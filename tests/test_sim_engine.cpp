// Scenario tests for the Phase 3 simulator engine (sim/engine.cpp),
// driven through playHanchan with scripted players and verified
// against the emitted mjai log:
//
//   A. Kan dora timing (Majsoul): the new dora indicator flips only
//      AFTER the kan player's next discard, for ankan / daiminkan /
//      kakan alike -- never immediately at the kan.
//   B. Nagashi mangan: an exhaustive draw where one player's discards
//      are all terminals/honors and none was called pays exactly a
//      tsumo mangan (paymentsFor), with no noten penalty mixed in.
//   C. West sudden death: no West kyoku ever starts with the top
//      score already >= 40000 (the hanchan must have ended at the
//      previous kyoku's end).

#include <algorithm>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "engine.h"
#include "players.h"
#include "score.h"

using namespace sim;
using nlohmann::json;

static int g_pass = 0, g_fail = 0;
static void check(const char* name, bool ok, const std::string& detail = "") {
    if (ok) {
        ++g_pass;
        std::printf("PASS %s\n", name);
    } else {
        ++g_fail;
        std::printf("FAIL %s%s%s\n", name, detail.empty() ? "" : ": ",
                    detail.c_str());
    }
}

static std::vector<json> parseLog(const std::string& text) {
    std::vector<json> out;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line))
        if (!line.empty()) out.push_back(json::parse(line));
    return out;
}

static bool isTermOrHonorT(int t) { return t >= 27 || t % 9 == 0 || t % 9 == 8; }

// ------------------------------------------------------------------
// A. Kan dora timing
// ------------------------------------------------------------------

// Declares every kan it legally can (ankan/kakan on draw, daiminkan
// on discards, pon to set up kakan), never wins, never riichis.
// The 4-kan cap is respected by counting kan melds in the view.
class KanSeeker : public Player {
public:
    const char* name() const override { return "kan-seeker"; }
    static int kansInView(const View& v) {
        int n = 0;
        for (int p = 0; p < 3; ++p)
            for (const auto& m : v.melds[p])
                if (m.kind != MeldKind::Pon) ++n;
        return n;
    }
    Action onDraw(const View& v) override {
        const Counts c = countsOf(v.hand);
        if (v.hasDrawn && kansInView(v) < 4 && v.drawable > 0) {
            for (const auto& m : v.melds[v.self])
                if (m.kind == MeldKind::Pon && c[m.calledType] >= 1) {
                    Action a;
                    a.type = ActType::Kakan;
                    a.tileType = m.calledType;
                    return a;
                }
            for (int t = 0; t < sanma::kTileTypes; ++t)
                if (c[t] == 4) {
                    Action a;
                    a.type = ActType::Ankan;
                    a.tileType = t;
                    return a;
                }
        }
        Action a;
        a.type = ActType::Discard;
        const PhysTile d = v.hasDrawn ? v.drawn : v.hand.front();
        a.tileType = d.type;
        a.discardRed = d.red;
        return a;
    }
    Action onDiscard(const View& v, int, PhysTile tile, bool) override {
        const Counts c = countsOf(v.hand);
        Action a;
        if (c[tile.type] >= 3 && kansInView(v) < 4 && v.drawable > 0)
            a.type = ActType::Daiminkan;
        else if (c[tile.type] >= 2) a.type = ActType::Pon;
        else a.type = ActType::Pass;
        return a;
    }
    Action onKan(const View&, int, KanWindow, int) override { return {}; }
    Action onNuki(const View&, int) override { return {}; }
};

static void testKanDoraTiming() {
    KanSeeker p0, p1, p2;
    std::array<Player*, 3> lineup{&p0, &p1, &p2};
    bool seenAnkan = false, seenDaiminkan = false, seenKakan = false;
    bool okOrder = true, okDrained = true;
    std::string failDetail;
    for (uint64_t seed = 1; seed <= 300 && !(seenAnkan && seenDaiminkan && seenKakan);
         ++seed) {
        std::ostringstream log;
        EngineOptions opt;
        opt.validate = true;
        opt.log = &log;
        HanchanResult res = playHanchan(lineup, seed * 1000 + 17, opt);
        if (res.violations != 0) {
            okOrder = false;
            failDetail = "engine violations during kan-seeker game";
            break;
        }
        int pending = 0; // kan flips owed, waiting for a discard
        int owed = 0;    // flips that must arrive immediately (post-dahai)
        for (const auto& e : parseLog(log.str())) {
            const std::string t = e.value("type", "");
            if (t == "dora") {
                if (owed <= 0) {
                    okOrder = false;
                    failDetail = "dora event outside the post-dahai flip run";
                } else {
                    --owed;
                }
                continue;
            }
            if (owed > 0) {
                okOrder = false;
                failDetail = "event '" + t + "' arrived before pending dora flips";
                owed = 0;
            }
            if (t == "ankan" || t == "daiminkan" || t == "kakan") {
                ++pending;
                if (t == "ankan") seenAnkan = true;
                if (t == "daiminkan") seenDaiminkan = true;
                if (t == "kakan") seenKakan = true;
            } else if (t == "dahai") {
                owed = pending;
                pending = 0;
            } else if (t == "end_kyoku") {
                if (pending != 0) okDrained = false;
                pending = 0;
                owed = 0;
            }
        }
    }
    check("A kan dora flips only after the kan player's next discard",
          okOrder, failDetail);
    check("A no kan flip left pending at kyoku end", okDrained);
    check("A scenario exercised ankan", seenAnkan);
    check("A scenario exercised daiminkan", seenDaiminkan);
    check("A scenario exercised kakan", seenKakan);
}

// ------------------------------------------------------------------
// B. Nagashi mangan
// ------------------------------------------------------------------

// Discards terminals/honors first, never calls, never wins: rivers
// stay all-terminal until the hand runs out of them.
class NagashiSeeker : public Player {
public:
    const char* name() const override { return "nagashi-seeker"; }
    Action onDraw(const View& v) override {
        Action a;
        a.type = ActType::Discard;
        const PhysTile* pick = &v.hand.front();
        for (const auto& t : v.hand)
            if (isTermOrHonorT(t.type)) {
                pick = &t;
                break;
            }
        a.tileType = pick->type;
        a.discardRed = pick->red;
        return a;
    }
    Action onDiscard(const View&, int, PhysTile, bool) override { return {}; }
    Action onKan(const View&, int, KanWindow, int) override { return {}; }
    Action onNuki(const View&, int) override { return {}; }
};

static void testNagashiMangan() {
    NagashiSeeker p0, p1, p2;
    std::array<Player*, 3> lineup{&p0, &p1, &p2};
    bool found = false, amountsOk = false;
    std::string detail;
    for (uint64_t seed = 1; seed <= 400 && !found; ++seed) {
        std::ostringstream log;
        EngineOptions opt;
        opt.validate = true;
        opt.log = &log;
        playHanchan(lineup, seed * 31337 + 5, opt);
        int oya = -1;
        for (const auto& e : parseLog(log.str())) {
            const std::string t = e.value("type", "");
            if (t == "start_kyoku") oya = e.value("oya", -1);
            if (t == "ryukyoku" && e.value("reason", "") == "nagashi mangan") {
                found = true;
                const int w = e.value("nagashi", -1);
                const sanma::Payments pay =
                    sanma::paymentsFor(5, 30, w == oya, /*tsumo=*/true, 0);
                amountsOk = (w >= 0);
                long sum = 0;
                for (int q = 0; q < 3; ++q) {
                    const int d = e["deltas"][q].get<int>();
                    sum += d;
                    const int want = (q == w) ? pay.total
                                       : -((w == oya || q == oya)
                                               ? pay.tsumoFromDealer
                                               : pay.tsumoFromNonDealer);
                    if (d != want) amountsOk = false;
                }
                if (sum != 0) amountsOk = false;
                if (!amountsOk)
                    detail = "deltas do not match a tsumo mangan settlement";
                break;
            }
        }
    }
    check("B nagashi mangan occurs in seeker games", found);
    check("B nagashi pays exactly a tsumo mangan, no noten penalty",
          amountsOk, detail);
}

// ------------------------------------------------------------------
// C. West sudden death
// ------------------------------------------------------------------

static void testWestSuddenDeath() {
    HeuristicPlayer h0, h1, h2;
    std::array<Player*, 3> lineup{&h0, &h1, &h2};
    int westStarts = 0, westDeep = 0;
    bool ok = true;
    std::string detail;
    for (uint64_t seed = 1;
         seed <= 800 && (westStarts < 6 || westDeep < 2); ++seed) {
        std::ostringstream log;
        EngineOptions opt;
        opt.log = &log;
        playHanchan(lineup, seed * 7919 + 3, opt);
        for (const auto& e : parseLog(log.str())) {
            if (e.value("type", "") != "start_kyoku") continue;
            if (e.value("bakaze", "") != "W") continue;
            ++westStarts;
            if (e.value("kyoku", 1) >= 2) ++westDeep;
            int top = 0;
            for (const auto& s : e["scores"]) top = std::max(top, s.get<int>());
            if (top >= 40000) {
                ok = false;
                detail = "West kyoku started with top=" + std::to_string(top);
            }
        }
    }
    check("C no West kyoku starts with top >= 40000", ok, detail);
    check("C scenario reached the West extension", westStarts >= 1,
          "westStarts=" + std::to_string(westStarts));
    check("C scenario reached a rotated West kyoku", westDeep >= 1,
          "westDeep=" + std::to_string(westDeep));
}

int main() {
    testKanDoraTiming();
    testNagashiMangan();
    testWestSuddenDeath();
    std::printf("test_sim_engine: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

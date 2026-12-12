// nuki_ref --seed-base S --sets N --split train|val --out PATH
//          [--second-nuki K] [--max-positions M]
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <nlohmann/json.hpp>

#include "defense_select.h"
#include "ev.h"
#include "nuki_value.h"

namespace {
using namespace sanma;
using nlohmann::json;

struct Position {
    Counts hand{};
    NukiContext ctx;
    PublicInfo info;
};

Position sample(uint64_t seed, uint64_t i) {
    std::mt19937_64 rng(seed);
    struct Tile { int type; bool red; };
    std::vector<Tile> wall;
    for (int t = 0; t < kTileTypes; ++t) {
        if (isSanmaPhantom(t)) continue;
        for (int copy = 0; copy < 4; ++copy)
            wall.push_back({t, copy == 0 && (t == tileIndex("5p") || t == tileIndex("5s"))});
    }
    std::shuffle(wall.begin(), wall.end(), rng);
    Position pos;
    auto& c = pos.ctx;
    int cursor = 0;
    while (cursor < 14) {
        const auto tile = wall[cursor++];
        ++pos.hand[tile.type];
        c.redFives += tile.red;
    }
    c.doraIndicators = {wall[cursor++].type};
    ++c.visible[c.doraIndicators.front()];
    c.dealer = i % 3 == 0;
    c.seatWind = c.dealer ? 27 : (i % 2 ? 28 : 29);
    const int stratum = i % 20;
    c.junme = stratum < 12 ? 1 : stratum < 17 ? 2 + i % 2 : 4 + i % 3;
    c.drawable = 54 - 3 * (c.junme - 1);
    for (auto& seat : pos.info.seats) {
        seat.draws = seat.dahaiCount = c.junme - 1;
        for (int j = 0; j < seat.dahaiCount; ++j) {
            const auto tile = wall[cursor++];
            ++seat.discardCounts[tile.type];
            ++c.visible[tile.type]; // visible reds use the same type
        }
    }
    ++pos.info.seats[0].draws;
    return pos;
}

struct Reference {
    PublicInfo info;
    bool invalidRisk = false;

    double best(const Counts& h, const NukiContext& c) {
        EvContext ev;
        ev.seatWind = c.seatWind;
        ev.roundWind = c.roundWind;
        ev.doraIndicators = c.doraIndicators;
        ev.nukidora = c.nukidora;
        ev.redFives = c.redFives;
        ev.ownDiscards = info.seats[0].discardCounts;
        ev.opponentPressure = false;
        // sim increments allDraws before onDraw, so the initial draw is 1.
        // Keep the label's EV anchor fixed across alternatives (ectxN
        // changes only nukidora). The public draw count includes replacements.
        ev.junme = c.junme;
        info.seats[0].draws = c.junme + c.nukidora;
        info.seats[0].nukiCount = c.nukidora;
        const LossContext loss{&info, 0, c.dealer ? 0 : 1, c.visible, h, c.drawable,
                               0, publicDoraBand(c.visible, c.doraIndicators, c.nukidora)};
        const auto evals = evaluateDiscardsEv(h, c.visible, ev, EvParams{},
                                             std::clamp(c.drawable / 3, 1, 12));
        // Plain max(A-L) in points, without the policy's kokushi root screen.
        double value = -std::numeric_limits<double>::infinity();
        for (const auto& e : evals) {
            const auto risk = evaluateDiscardRisk(loss, e.tile);
            if (!risk.valid) invalidRisk = true;
            value = std::max(value, e.ev - (risk.valid ? risk.L : 0));
        }
        if (!std::isfinite(value)) throw std::runtime_error("no finite discard value");
        return value;
    }

    // Compute the optional chain label alongside the primary expectation,
    // sharing each first replacement's score and discard search.
    double nuki(Counts base, NukiContext c, double* chain = nullptr) {
        --base[kNorth];
        ++c.visible[kNorth];
        ++c.nukidora;
        --c.drawable;
        double sum = 0, sum2 = 0;
        int weight = 0;
        for (int t = 0; t < kTileTypes; ++t) {
            const int w = 4 - base[t] - c.visible[t];
            if (isSanmaPhantom(t) || w <= 0) continue;
            Counts h = base;
            ++h[t];
            const int win = shantenFast(h) == -1 ? nukiWinScore(base, t, c) : 0;
            const double value = win ? win : best(h, c);
            sum += w * value;
            if (chain)
                sum2 += w * (nukiGuardOkShared(h) ? nuki(h, c) : value);
            weight += w;
        }
        if (!weight) throw std::runtime_error("empty replacement pool");
        if (chain) *chain = sum2 / weight;
        return sum / weight;
    }
};

void recompute(const std::string& input, const std::string& output) {
    std::ifstream in(input);
    if (!in) throw std::runtime_error("cannot open " + input);
    if (std::filesystem::exists(output) && std::filesystem::equivalent(input, output))
        throw std::invalid_argument("input and output must be different files");
    std::ofstream out(output);
    if (!out) throw std::runtime_error("cannot open " + output);
    uint64_t count = 0;
    std::string line;
    while (std::getline(in, line)) {
        auto row = json::parse(line);
        if (row.at("hand").size() != kTileTypes || row.at("visible").size() != kTileTypes)
            throw std::invalid_argument("expected 34 entries in hand and visible");
        const auto hand = row.at("hand").get<Counts>();
        NukiContext ctx;
        ctx.visible = row.at("visible").get<Counts>();
        const int indicator = row.at("doraIndicator").get<int>();
        if (indicator < 0 || indicator >= kTileTypes)
            throw std::invalid_argument("invalid doraIndicator");
        ctx.doraIndicators = {indicator};
        ctx.nukidora = 0;
        ctx.redFives = row.at("redFives").get<int>();
        ctx.seatWind = row.at("seatWind").get<int>();
        ctx.roundWind = 27;
        ctx.junme = row.at("junme").get<int>();
        ctx.drawable = row.at("drawable").get<int>();
        ctx.dealer = row.at("dealer").get<bool>();
        row["features"] = computeNukiFeatures(hand, ctx).x;
        row["featureNames"] = kNukiFeatureNames;
        out << row.dump() << '\n';
        if (!out) throw std::runtime_error("write failed: " + output);
        ++count;
    }
    if (in.bad()) throw std::runtime_error("read failed: " + input);
    out.close();
    if (!out) throw std::runtime_error("write failed: " + output);
    std::cerr << "recomputed=" << count << '\n';
}


void positions(const std::string& input, const std::string& output) {
    std::ifstream in(input);
    if (!in) throw std::runtime_error("cannot open " + input);
    std::ofstream out(output);
    if (!out) throw std::runtime_error("cannot open " + output);
    std::string line; uint64_t count=0;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        auto row = json::parse(line);
        const auto hand = row.at("hand").get<Counts>();
        NukiContext ctx;
        ctx.visible = row.at("visible").get<Counts>();
        ctx.doraIndicators = row.at("doraIndicators").get<std::vector<int>>();
        ctx.nukidora = row.at("nukidora").get<int>();
        ctx.redFives = row.at("redFives").get<int>();
        ctx.seatWind = row.at("seatWind").get<int>();
        ctx.roundWind = row.at("roundWind").get<int>();
        ctx.junme = row.at("junme").get<int>();
        ctx.drawable = row.at("drawable").get<int>();
        ctx.dealer = row.at("dealer").get<bool>();
        PublicInfo info;
        info.seats[0].discardCounts = row.at("ownDiscards").get<Counts>();
        info.seats[0].nukiCount = ctx.nukidora;
        for (int k = 0; k < 2; ++k) {
            auto& s = info.seats[k+1];
            s.discardCounts = row.at("oppPonds")[k].get<Counts>();
            s.draws = row.at("oppDraws")[k].get<int>();
            s.dahaiCount = row.at("oppDahai")[k].get<int>();
            s.meldCount = row.at("oppMelds")[k].get<int>();
            s.openMeldCount = row.at("oppOpenMelds")[k].get<int>();
            s.riichi = row.at("oppRiichi")[k].get<bool>();
            s.nukiCount = row.at("oppNuki")[k].get<int>();
        }
        Reference ref{info};
        const double hold = ref.best(hand, ctx);
        const double nuki = ref.nuki(hand, ctx);
        row["holdV"] = hold; row["nukiV"] = nuki; row["delta"] = nuki - hold;
        row["invalidRisk"] = ref.invalidRisk;
        out << row.dump() << '\n';
        if (++count % 10 == 0) std::cerr << "positions=" << count << '\n';
    }
    std::cerr << "positions done=" << count << '\n';
}

uint64_t number(const std::string& arg) {
    uint64_t value;
    const char* end = arg.data() + arg.size();
    const auto parsed = std::from_chars(arg.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end)
        throw std::invalid_argument("invalid number: " + arg);
    return value;
}
} // namespace

int main(int argc, char** argv) try {
    if (argc > 1 && std::string(argv[1]) == "--positions") {
        if (argc != 4) throw std::invalid_argument("usage: nuki_ref --positions IN OUT");
        positions(argv[2], argv[3]);
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "--recompute") {
        if (argc != 4) throw std::invalid_argument("usage: nuki_ref --recompute IN OUT");
        recompute(argv[2], argv[3]);
        return 0;
    }
    uint64_t seedBase = 0, sets = 0, second = 0, limit = UINT64_MAX;
    bool haveSeed = false, haveSets = false;
    std::string split, path;
    for (int j = 1; j < argc; j += 2) {
        const std::string key = argv[j];
        if (j + 1 >= argc) throw std::invalid_argument("missing value for " + key);
        const std::string arg = argv[j+1];
        if (key == "--seed-base") { seedBase = number(arg); haveSeed = true; }
        else if (key == "--sets") { sets = number(arg); haveSets = true; }
        else if (key == "--split") split = arg;
        else if (key == "--out") path = arg;
        else if (key == "--second-nuki") second = number(arg);
        else if (key == "--max-positions") limit = number(arg);
        else throw std::invalid_argument("unknown option: " + key);
    }
    if (!haveSeed || !haveSets || path.empty() || (split != "train" && split != "val"))
        throw std::invalid_argument("expected --seed-base S --sets N --split train|val --out PATH");
    std::ofstream out(path);
    if (!out) throw std::runtime_error("cannot open " + path);
    uint64_t scanned = 0, kept = 0;
    while (scanned < sets && kept < limit) {
        const auto i = scanned++;
        const auto seed = seedBase + i * 7919;
        const auto pos = sample(seed, i);
        const auto& h = pos.hand;
        const auto& c = pos.ctx;
        if (!nukiValuePolicyApplies(h, c, false)) continue;
        if (!kept) std::cerr << "scanned=" << scanned << " labeling set=" << i << '\n';
        Reference ref{pos.info};
        const double hold = ref.best(h, c);
        double chain = 0;
        const double nuki = ref.nuki(h, c, kept < second ? &chain : nullptr);
        const json row = {
            {"seed", seed}, {"set", i}, {"split", split}, {"junme", c.junme},
            {"drawable", c.drawable}, {"dealer", c.dealer}, {"seatWind", c.seatWind},
            {"doraIndicator", c.doraIndicators.front()}, {"hand", h}, {"visible", c.visible},
            {"ownDiscards", pos.info.seats[0].discardCounts}, {"redFives", c.redFives},
            {"northCount", h[kNorth]}, {"features", computeNukiFeatures(h, c).x},
            {"featureNames", kNukiFeatureNames}, {"holdV", hold}, {"nukiV", nuki},
            {"delta", nuki - hold}, {"delta2", kept < second ? json(chain-hold) : json(nullptr)},
            {"invalidRisk", ref.invalidRisk}
        };
        out << row.dump() << std::endl;
        if (!out) throw std::runtime_error("write failed: " + path);
        if (++kept % 10 == 0) std::cerr << "scanned=" << scanned << " kept=" << kept << '\n';
    }
    std::cerr << "scanned=" << scanned << " kept=" << kept << '\n';
    return 0;
} catch (const std::exception& e) {
    std::cerr << "nuki_ref: " << e.what() << '\n';
    return 2;
}

#include "nuki_value.h"

#include <algorithm>
#include <numeric>
#include "ev.h"
#include "score.h"

namespace sanma {

NukiGuardClass classifyNukiGuard(const Counts& hand) {
    if (hand[kNorth] <= 0) return NukiGuardClass::NoNorth;
    Counts after = hand;
    --after[kNorth];
    const int kokushi = shantenKokushi(hand);
    if ((kokushi <= 1 || kokushi == shanten(hand)) && !after[kNorth])
        return NukiGuardClass::KokushiReject;
    return shantenGated(after) <= shantenGated(hand)
        ? NukiGuardClass::Pass : NukiGuardClass::StructuralReject;
}

bool nukiGuardOkShared(const Counts& hand) {
    return classifyNukiGuard(hand) == NukiGuardClass::Pass;
}

bool nukiValuePolicyApplies(const Counts& hand, const NukiContext& ctx, bool threat) {
    return !threat && ctx.junme <= 6 && hand[kNorth] >= 2 && hand[kNorth] <= 3 &&
           std::accumulate(hand.begin(), hand.end(), 0) == 14 &&
           classifyNukiGuard(hand) == NukiGuardClass::StructuralReject;
}

int nukiWinScore(const Counts& base, int draw, const NukiContext& after) {
    ScoreContext sc;
    sc.seatWind = after.seatWind;
    sc.roundWind = after.roundWind;
    sc.tsumo = true;
    sc.doraIndicators = after.doraIndicators;
    sc.nukidora = after.nukidora;
    sc.redFives = after.redFives;
    const auto r = scoreHand(base, {}, draw, sc);
    return r.win ? r.totalPoints : 0;
}

namespace {
enum Field { Std, Chi, Kok, Gated, StdU, ChiU, KokU, GatedU,
             Pairs, Alt, Dora, Yakuhai, FieldCount };
using Summary = std::array<double, FieldCount>;

std::array<int, 4> routes(const Counts& h) {
    return {shantenStandard(h), shantenChiitoi(h), shantenKokushi(h),
            shantenFastGated(h)};
}

Summary summarize(Counts h, const NukiContext& ctx) {
    Summary best{99, 99, 99, 99};
    // Ascending tile order resolves exact ties, including the gated snapshot.
    for (int d = 0; d < kTileTypes; ++d) {
        if (!h[d]) continue;
        --h[d];
        const auto sh = routes(h);
        int uke[4]{};
        for (int t = 0; t < kTileTypes; ++t) {
            const int w = 4 - h[t] - ctx.visible[t];
            if (isSanmaPhantom(t) || h[t] >= 4 || w <= 0) continue;
            ++h[t];
            const auto next = routes(h);
            --h[t];
            for (int r = Std; r <= Gated; ++r)
                if (next[r] < sh[r]) uke[r] += w;
        }
        for (int r = Std; r <= Gated; ++r) {
            if (sh[r] > best[r] || (sh[r] == best[r] && uke[r] <= best[StdU+r]))
                continue;
            best[r] = sh[r];
            best[StdU+r] = uke[r];
            if (r != Gated) continue;
            best[Pairs] = pairCount(h);
            best[Alt] = best[Yakuhai] = 0;
            for (int t = 0; t < kTileTypes; ++t) {
                if (h[t] < 2) continue;
                if (t != kNorth) best[Alt] = 1;
                if (t >= 31 || t == ctx.seatWind || t == ctx.roundWind)
                    best[Yakuhai] = 1;
            }
            best[Dora] = ctx.nukidora + ctx.redFives;
            for (int ind : ctx.doraIndicators) best[Dora] += h[scoreDoraTile(ind)];
        }
        ++h[d];
    }
    return best;
}
} // namespace

const std::array<const char*, kNukiFeatureCount> kNukiFeatureNames = {
    "const", "northCount", "northIsTriplet", "holdGatedSh", "holdStdSh",
    "holdChiSh", "holdStdMinusChi", "dGatedSh", "dStdSh", "dChiSh", "dKokSh",
    "dGatedUkeire", "dStdUkeire", "dChiUkeire", "holdGatedUkeire",
    "dPairsAfter", "holdPairsAfter", "holdAltPair", "dAltPair", "dDoraAfter",
    "holdDoraAfter", "dYakuhai", "pImproveGated", "pMaintainGated",
    "pRegressGated", "pWin", "eWinScore", "junme", "drawable",
    "existingNukidora", "dealer", "northRemainingAfter",
    "holdStdUkeire", "holdChiUkeire", "holdKokSh", "holdYakuhai",
    "handDoraTotal", "pairsBefore", "chiGateOpen", "honorTypes",
    "maxSuitFrac", "yakuhaiTriplet", "chiLe2", "gatedLe1",
    "chiLe2_dChiSh", "pairsAfterGe4", "pMaintain_dDora", "triplet_altPair"
};

NukiFeatures computeNukiFeatures(const Counts& hand, const NukiContext& ctx) {
    NukiFeatures f;
    auto& x = f.x;
    x[0] = 1;
    x[1] = hand[kNorth];
    x[2] = hand[kNorth] == 3;
    x[27] = ctx.junme / 6.0;
    x[28] = ctx.drawable / 54.0;
    x[29] = ctx.nukidora;
    x[30] = ctx.dealer;
    x[36] = ctx.nukidora + ctx.redFives;
    for (int ind : ctx.doraIndicators) x[36] += hand[scoreDoraTile(ind)];
    x[37] = pairCount(hand);
    x[38] = shantenChiitoi(hand) <= 0 || (x[37] >= 4 && shantenStandard(hand) >= 3);
    for (int t = 27; t < kTileTypes; ++t) {
        if (hand[t] > 0) ++x[39];
        if (hand[t] >= 3 && (t >= 31 || t == ctx.seatWind || t == ctx.roundWind))
            x[41] = 1;
    }
    for (int start = 0; start < 27; start += 9) {
        const auto first = hand.begin() + start;
        x[40] = std::max(x[40], std::accumulate(first, first + 9, 0) / 14.0);
    }
    if (!hand[kNorth]) return f;
    Counts base = hand;
    x[31] = --base[kNorth];
    NukiContext after = ctx;
    ++after.visible[kNorth];
    ++after.nukidora;
    const Summary hold = summarize(hand, ctx);
    Summary mean{};
    double weight = 0;
    for (int t = 0; t < kTileTypes; ++t) {
        const int w = 4 - hand[t] - ctx.visible[t];
        if (isSanmaPhantom(t) || w <= 0) continue;
        Counts h = base;
        ++h[t];
        // Complete hands also use the ordinary discard summary. Win value
        // is represented separately so it is not folded into shanten.
        const Summary s = summarize(h, after);
        for (int j = 0; j < FieldCount; ++j) mean[j] += w * s[j];
        x[s[Gated] < hold[Gated] ? 22 : s[Gated] == hold[Gated] ? 23 : 24] += w;
        if (shantenFast(h) == -1) {
            const int score = nukiWinScore(base, t, after);
            if (score > 0) x[25] += 10 * w;
            x[26] += w * score / 1000.0;
        }
        weight += w;
    }
    if (!weight) return f;
    for (int j = 22; j <= 26; ++j) x[j] /= weight;
    for (double& m : mean) m /= weight;
    auto delta = [&](Field j) { return mean[j] - hold[j]; };
    x[3] = hold[Gated];
    x[4] = hold[Std];
    x[5] = hold[Chi];
    x[6] = hold[Std] - hold[Chi];
    x[7] = delta(Gated);
    x[8] = delta(Std);
    x[9] = delta(Chi);
    x[10] = delta(Kok);
    x[11] = delta(GatedU) / 10;
    x[12] = delta(StdU) / 10;
    x[13] = delta(ChiU) / 10;
    x[14] = hold[GatedU] / 10;
    x[15] = delta(Pairs);
    x[16] = hold[Pairs];
    x[17] = hold[Alt];
    x[18] = delta(Alt);
    x[19] = delta(Dora);
    x[20] = hold[Dora];
    x[21] = delta(Yakuhai);
    x[32] = hold[StdU] / 10;
    x[33] = hold[ChiU] / 10;
    x[34] = hold[Kok];
    x[35] = hold[Yakuhai];
    x[42] = x[5] <= 2;
    x[43] = x[3] <= 1;
    x[44] = x[42] * x[9];
    x[45] = x[16] >= 4;
    x[46] = x[23] * x[19];
    x[47] = x[2] * x[17];
    return f;
}

// Fitted 2026-12-12 (stage B2): ridge (lambda=1 by 5-fold CV on
// standardized features) on 640 train positions, target = one-step
// replenishment-expansion delta clipped to +-200; 320 validation
// positions (disjoint wall seeds): RMSE 78.0, corr 0.501, threshold
// 15 = ceil(0.15*RMSE_val/5)*5 (rule fixed before this data).
// At thr=15 validation selects 82/320, mean true delta +30.5.
// Generator: tools/nuki_ref.cpp; fit: nuki-guard/fit_nuki.py.
const NukiValueModel kNukiValueModel{{
    135.329517, -34.079233, -34.079233, -58.210509, 39.707065, 5.609512,
    20.903403, -23.191380, 144.905774, -95.509963, -4.045331, 34.839916,
    -25.631517, -33.103128, 27.752960, 6.019358, -10.631040, 35.964580,
    14.911261, 49.802537, -11.641821, -164.020529, 645.489266, 80.474922,
    -84.366379, 0.000000, 0.000000, -2.691529, 8.074586, 0.000000,
    -15.704407, -34.079233, -24.159606, 19.301502, 13.331525, -29.226166,
    6.573225, -5.609512, -29.763488, -4.349475, -271.224101, -77.047360,
    25.728363, 41.798419, -122.153724, 25.728363, -47.662822, -80.972327},
    15.0};

double estimateNukiDelta(const NukiFeatures& f) {
    return std::inner_product(f.x.begin(), f.x.end(), kNukiValueModel.coef.begin(), 0.0);
}
} // namespace sanma

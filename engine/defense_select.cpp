#include "defense_select.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace sanma {

namespace {

bool countsNonNegative(const Counts& c) {
    for (int t = 0; t < kTileTypes; ++t)
        if (c[t] < 0) return false;
    return true;
}

// Shared-input validation for the loss context (addendum 6.4:
// a missing supply field or an out-of-range shared quantity is
// a whole-decision fallback trigger, never a silent zero).
bool lossContextOk(const LossContext& ctx, std::string& why) {
    if (ctx.info == nullptr) {
        why = "missing public info";
        return false;
    }
    if (ctx.self < 0 || ctx.self >= 3) {
        why = "self seat out of range";
        return false;
    }
    if (ctx.dealer < 0 || ctx.dealer >= 3) {
        why = "dealer seat out of range";
        return false;
    }
    if (ctx.remainingDraws < 0) {
        why = "remainingDraws negative";
        return false;
    }
    if (ctx.honba < 0) {
        why = "honba negative";
        return false;
    }
    if (ctx.doraBand < 0 || ctx.doraBand > 2) {
        why = "dora band out of range";
        return false;
    }
    if (!countsNonNegative(ctx.pub)) {
        why = "negative public count";
        return false;
    }
    if (!countsNonNegative(ctx.ownHand)) {
        why = "negative hand count";
        return false;
    }
    return true;
}

std::string fmtD(double v) {
    if (!std::isfinite(v)) return "null";
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.17g", v);
    return buf;
}

} // namespace

// ----------------------------------------------------------------
// 4.1b: common expected-loss evaluator
// ----------------------------------------------------------------

int publicDoraBand(const Counts& pub,
                   const std::vector<int>& indicators, int totalNuki) {
    const int n = publicDoraCount(pub, indicators, totalNuki);
    if (n < 0) return 0;
    return n > 2 ? 2 : n;
}

bool defenseRiskValueOk(double p, double C) {
    return std::isfinite(p) && p >= 0.0 && p <= 1.0 &&
           std::isfinite(C) && C >= 0.0;
}

DiscardRisk evaluateDiscardRisk(const LossContext& ctx, int tileType) {
    DiscardRisk out;
    std::string why;
    if (!lossContextOk(ctx, why)) return out;
    if (tileType < 0 || tileType >= kTileTypes) return out;
    // unseen(t) must not go negative: pub + ownHand can never
    // exceed the four physical copies in a real snapshot.
    if (4 - ctx.pub[tileType] - ctx.ownHand[tileType] < 0) return out;

    double prodPass = 1.0; // prod_i (1 - p_i) for p_any
    double totalL = 0.0;
    bool ok = true;
    for (int q = 0; q < 3; ++q) {
        if (q == ctx.self) continue;
        const SeatPublicInfo& opp = ctx.info->seats[q];
        OpponentLoss ol;
        ol.exactlySafe = exactlySafeAgainst(opp, tileType);
        ol.state = paymentStateOf(opp);
        ol.p = dealInProb(opp, ctx.pub, ctx.ownHand,
                          ctx.remainingDraws, opp.draws, tileType);
        ol.C = expectedRonPayment(q == ctx.dealer, ol.state,
                                  ctx.doraBand, ctx.honba);
        ol.L = ol.p * ol.C;
        if (!defenseRiskValueOk(ol.p, ol.C) || !std::isfinite(ol.L))
            ok = false;
        out.opp[q] = ol;
        totalL += ol.L;
        prodPass *= (1.0 - ol.p);
    }
    out.L = totalL;
    out.pAny = 1.0 - prodPass;
    if (!std::isfinite(out.L) || out.pAny < 0.0 || out.pAny > 1.0)
        ok = false;
    out.valid = ok;
    return out;
}


} // namespace sanma

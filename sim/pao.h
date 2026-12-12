#pragma once

#include "sim_types.h"

namespace sim {

enum class PaoKind { None, Daisangen, Daisuushi };

struct Pao {
    PaoKind kind = PaoKind::None;
    int seat = -1;
    bool u03 = false;
};

// §7: inspect the open sets just before committing the call.
inline Pao determinePao(const std::vector<MeldState>& prior, const MeldState& call) {
    if (call.kind != MeldKind::Pon && call.kind != MeldKind::Daiminkan) return {};
    if (call.calledType < 27 || call.calledType > 33) return {};
    const bool dragons = call.calledType >= 31;
    int open = 0;
    for (const auto& m : prior) {
        if (m.kind != MeldKind::Pon && m.kind != MeldKind::Daiminkan &&
            m.kind != MeldKind::Kakan) continue;
        if (m.calledType >= 27 && m.calledType <= 33 &&
            (m.calledType >= 31) == dragons) ++open;
    }
    if (open != (dragons ? 2 : 3)) return {};
    return {dragons ? PaoKind::Daisangen : PaoKind::Daisuushi,
            call.from, call.kind == MeldKind::Daiminkan}; // provisional U03
}

inline int paoMultiplier(PaoKind kind, const sanma::ScoreResult& sr) {
    for (const auto& y : sr.yaku) {
        if (kind == PaoKind::Daisangen && y.name == "daisangen") return 1;
        if (kind == PaoKind::Daisuushi && y.name == "daisuushi") return 2;
    }
    return 0;
}

// One hora, excluding sticks. target == winner for tsumo. honbaPoints
// is already zero for a second ron. pay includes situational adjustments.
inline std::array<int, 3> horaDeltas(int winner, int dealer, int target,
                                     const sanma::Payments& pay, int yakuman,
                                     int covered, int liable, int honbaPoints) {
    std::array<int, 3> d{};
    d[winner] = pay.total + honbaPoints;
    if (target != winner) {
        d[target] = -d[winner];
        if (covered && liable != target) {
            const int portion = sanma::paymentsFor(0, 0, winner == dealer,
                                                    false, covered).ron;
            const int half = (portion + honbaPoints) / 2;
            d[liable] -= half;
            d[target] += half;
        }
        return d;
    }

    sanma::Payments ordinary = pay;
    if (covered) {
        ordinary = yakuman > covered
            ? sanma::paymentsFor(0, 0, winner == dealer, true, yakuman - covered)
            : sanma::Payments{};
        d[liable] -= pay.total - ordinary.total + honbaPoints;
    }
    for (int q = 0; q < 3; ++q) {
        if (q == winner) continue;
        const int share = (winner == dealer || q == dealer)
                              ? ordinary.tsumoFromDealer
                              : ordinary.tsumoFromNonDealer;
        d[q] -= share + (covered ? 0 : honbaPoints / 2);
    }
    return d;
}

} // namespace sim

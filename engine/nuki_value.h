#pragma once

#include <array>
#include <vector>
#include "shanten.h"

namespace sanma {

enum class NukiGuardClass { NoNorth, Pass, KokushiReject, StructuralReject };
NukiGuardClass classifyNukiGuard(const Counts& hand);
bool nukiGuardOkShared(const Counts& hand);

struct NukiContext {
    Counts visible{};
    std::vector<int> doraIndicators;
    int nukidora = 0;
    int redFives = 0;
    int seatWind = 27;
    int roundWind = 27;
    int junme = 1;
    int drawable = 54;
    bool dealer = false;
};

constexpr int kNukiFeatureCount = 48;
struct NukiFeatures {
    std::array<double, kNukiFeatureCount> x{};
};
extern const std::array<const char*, kNukiFeatureCount> kNukiFeatureNames;
NukiFeatures computeNukiFeatures(const Counts& hand14, const NukiContext& ctx);

struct NukiValueModel {
    std::array<double, kNukiFeatureCount> coef;
    double threshold;
};
extern const NukiValueModel kNukiValueModel;
double estimateNukiDelta(const NukiFeatures& features); // points
inline bool nukiValueSelects(double delta) {
    return delta > kNukiValueModel.threshold;
}
// Caller checks legality, menzen and pre-riichi.
bool nukiValuePolicyApplies(const Counts& hand14, const NukiContext& ctx,
                            bool threatPresent);

// Shared by feature extraction and the detailed reference evaluator.
int nukiWinScore(const Counts& base13, int draw, const NukiContext& after);
} // namespace sanma

#pragma once

namespace sim {

// Measurements up to 2026-12-12 used fractional corrections, lower by
// 0–0.9 pt/hanchan (about 0.45 on average, depending on remainders).
// Do not compare historical E[danPt] directly with this v3.0 §10 metric.
inline int danPtCorrection(int finalScore) {
    const long long diff = finalScore - 35000LL;
    // Division truncates toward zero, already the ceiling for negatives.
    return static_cast<int>(diff / 1000 + (diff % 1000 > 0));
}

inline int danPtForPlace(int place, int finalScore) {
    constexpr int kBase[] = {0, 175, 0, -205}; // Gou-2, including uma
    return kBase[place] + danPtCorrection(finalScore);
}

} // namespace sim

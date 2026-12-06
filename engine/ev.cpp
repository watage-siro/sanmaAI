#include "ev.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <unordered_map>

namespace sanma {
namespace {

// Pack tile counts (each <= 7) into 3 bits per type: 34*3 = 102 bits.
using HandKey = unsigned __int128;

HandKey packHand(const Counts& c) {
    HandKey k = 0;
    for (int i = kTileTypes - 1; i >= 0; --i)
        k = (k << 3) | static_cast<unsigned>(c[i]);
    return k;
}

struct KeyHash {
    size_t operator()(const HandKey& k) const {
        uint64_t x = static_cast<uint64_t>(k) +
                     static_cast<uint64_t>(k >> 64) * 0x9e3779b97f4a7c15ULL;
        x ^= x >> 30;
        x *= 0xbf58476d1ce4e5b9ULL;
        x ^= x >> 27;
        return static_cast<size_t>(x);
    }
};

// --- Fast standard-form shanten (EV-internal accelerator) ----------
// Per-segment (suit / honors) extraction options (groups, taatsu,
// pairs) are enumerated once and memoized per segment count vector;
// a reachability DP combines the four segments. This mirrors
// shantenStandard()'s semantics exactly: maximize
// 2*groups + min(taatsu, 4-groups) + pair, where pairs beyond the
// single head count as taatsu. Validated against shanten() on
// random 13/14-tile hands in tests/test_ev.cpp.

struct SegOpt {
    int g, t, np;
};

void segDfs(std::array<int, 9>& c, int len, bool suit, int g, int t,
            int np, std::vector<SegOpt>& out) {
    int i = 0;
    while (i < len && c[i] == 0) ++i;
    if (i == len) {
        out.push_back({g, t, np});
        return;
    }
    if (c[i] >= 3) { // triplet
        c[i] -= 3;
        segDfs(c, len, suit, g + 1, t, np, out);
        c[i] += 3;
    }
    if (suit && i <= 6 && c[i + 1] > 0 && c[i + 2] > 0) { // sequence
        c[i]--; c[i + 1]--; c[i + 2]--;
        segDfs(c, len, suit, g + 1, t, np, out);
        c[i]++; c[i + 1]++; c[i + 2]++;
    }
    if (c[i] >= 2) { // pair (head or taatsu, decided at combination)
        c[i] -= 2;
        segDfs(c, len, suit, g, t, np + 1, out);
        c[i] += 2;
    }
    if (suit && i <= 7 && c[i + 1] > 0) { // ryanmen / penchan
        c[i]--; c[i + 1]--;
        segDfs(c, len, suit, g, t + 1, np, out);
        c[i]++; c[i + 1]++;
    }
    if (suit && i <= 6 && c[i + 2] > 0) { // kanchan
        c[i]--; c[i + 2]--;
        segDfs(c, len, suit, g, t + 1, np, out);
        c[i]++; c[i + 2]++;
    }
    c[i]--; // leave one tile unused
    segDfs(c, len, suit, g, t, np, out);
    c[i]++;
}

const std::vector<SegOpt>& segmentOptions(uint32_t key, bool suit) {
    static std::unordered_map<uint32_t, std::vector<SegOpt>> cache;
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    const int len = suit ? 9 : 7;
    std::array<int, 9> c{};
    c.fill(0);
    for (int i = 0; i < len; ++i) c[i] = (key >> (3 * i)) & 7u;
    std::vector<SegOpt> raw;
    segDfs(c, len, suit, 0, 0, 0, raw);
    // Dedupe + Pareto prune (the combined value is monotone in
    // groups, taatsu and pairs, so dominated options are useless).
    std::vector<SegOpt> opts;
    for (const auto& o : raw) {
        bool dominated = false;
        for (const auto& k : opts)
            if (k.g >= o.g && k.t >= o.t && k.np >= o.np) {
                dominated = true;
                break;
            }
        if (dominated) continue;
        opts.erase(std::remove_if(opts.begin(), opts.end(),
                                  [&](const SegOpt& k) {
                                      return o.g >= k.g && o.t >= k.t &&
                                             o.np >= k.np;
                                  }),
                   opts.end());
        opts.push_back(o);
    }
    return cache.emplace(key, std::move(opts)).first->second;
}

int fastStandard(const Counts& c) {
    // Reachability over (groups, taatsu, pairs); iterate only the
    // reachable states, encoded as (G*11 + T)*8 + NP.
    std::vector<int> cur{0}, nxt;
    bool seen[6 * 11 * 8];
    for (int seg = 0; seg < 4; ++seg) {
        const bool suit = seg < 3;
        const int base = suit ? seg * 9 : 27;
        const int len = suit ? 9 : 7;
        uint32_t key = suit ? (1u << 30) : 0u;
        for (int i = 0; i < len; ++i)
            key |= static_cast<uint32_t>(c[base + i]) << (3 * i);
        const std::vector<SegOpt>& opts = segmentOptions(key, suit);
        nxt.clear();
        std::fill(std::begin(seen), std::end(seen), false);
        for (int code : cur) {
            const int np0 = code % 8, t0 = (code / 8) % 11, g0 = code / 88;
            for (const auto& o : opts) {
                const int g = std::min(g0 + o.g, 5);
                const int t = std::min(t0 + o.t, 10);
                const int np = std::min(np0 + o.np, 7);
                const int code2 = (g * 11 + t) * 8 + np;
                if (!seen[code2]) {
                    seen[code2] = true;
                    nxt.push_back(code2);
                }
            }
        }
        cur.swap(nxt);
    }
    int best = -1;
    for (int code : cur) {
        const int np = code % 8, t0 = (code / 8) % 11, g = code / 88;
        const int t = t0 + (np >= 1 ? np - 1 : 0);
        const int v =
            2 * g + std::min(t, std::max(0, 4 - g)) + (np >= 1 ? 1 : 0);
        best = std::max(best, v);
    }
    return 8 - best;
}

struct EvPair {
    double ev = 0.0;
    double wp = 0.0;
};

class Evaluator {
  public:
    Evaluator(const Counts& visible, const EvContext& ctx,
              const EvParams& params)
        : visible_(visible), ctx_(ctx), params_(params) {
        dealer_ = (ctx.seatWind == 27);
    }

    // Value of a 3n+1 hand with `turns` own draws remaining.
    EvPair value(const Counts& hand, int turns) {
        if (turns <= 0) return {};
        const HandKey key = packHand(hand) * 32 + turns;
        auto it = memo_.find(key);
        if (it != memo_.end()) return it->second;
        EvPair r = compute(hand, turns);
        memo_.emplace(key, r);
        return r;
    }

  private:
    int shantenOf(const Counts& c) { return shantenFast(c); }

    // ukeireTotal() equivalent via shantenFast (identical results
    // on 13-tile hands; the engine version is DFS-bound).
    int ukeireFast(const Counts& c) {
        const int base = shantenFast(c);
        int total = 0;
        Counts w = c;
        for (int t = 0; t < kTileTypes; ++t) {
            if (w[t] >= 4) continue;
            w[t]++;
            if (shantenFast(w) < base) total += 4 - c[t];
            w[t]--;
        }
        return total;
    }

    // Tsumo score of (hand13 + winTile), or -1 when it has no yaku.
    // In riichi mode the score is replaced by a han-shifted estimate:
    // expected extra han x = ippatsuProb + uraDoraExpected is applied
    // by linearly interpolating paymentsFor() totals between the
    // integer han values floor/ceil around han + x (first-order
    // approximation; yakuman hands are left unchanged).
    double winScore(const Counts& hand13, int winTile) {
        const HandKey key = packHand(hand13) * 64 + winTile;
        auto it = winCache_.find(key);
        if (it != winCache_.end()) return it->second;
        double s = computeWinScore(hand13, winTile);
        winCache_.emplace(key, s);
        return s;
    }

    double computeWinScore(const Counts& hand13, int winTile) {
        ScoreContext sc;
        sc.seatWind = ctx_.seatWind;
        sc.roundWind = ctx_.roundWind;
        sc.tsumo = true;
        sc.riichi = ctx_.riichi ? 1 : 0;
        sc.doraIndicators = ctx_.doraIndicators;
        sc.nukidora = ctx_.nukidora;
        sc.redFives = ctx_.redFives;
        ScoreResult r = scoreHand(hand13, {}, winTile, sc);
        if (!r.win) return -1.0;
        double s = r.totalPoints;
        if (ctx_.riichi && r.yakuman == 0) {
            double x = params_.ippatsuProb + params_.uraDoraExpected;
            int add = static_cast<int>(std::floor(x));
            double frac = x - add;
            int h0 = std::min(r.han + add, 13);
            int h1 = std::min(r.han + add + 1, 13);
            double p0 = paymentsFor(h0, r.fu, dealer_, true, 0).total;
            double p1 = paymentsFor(h1, r.fu, dealer_, true, 0).total;
            s = (1.0 - frac) * p0 + frac * p1;
        }
        return s;
    }

    // Per-draw win aggregate for a locked/tenpai hand: a = expected
    // score contribution of one draw, q = P(win on one draw). The
    // hand never changes in this regime, so it is cached per hand.
    void winAggregate(const Counts& hand, double& a, double& q) {
        const HandKey key = packHand(hand);
        auto it = winAggCache_.find(key);
        if (it != winAggCache_.end()) {
            a = it->second.first;
            q = it->second.second;
            return;
        }
        a = 0.0;
        q = 0.0;
        int rem[kTileTypes];
        int total = 0;
        for (int t = 0; t < kTileTypes; ++t) {
            rem[t] = 4 - hand[t] - visible_[t];
            if (rem[t] < 0) rem[t] = 0;
            total += rem[t];
        }
        if (total > 0) {
            for (int t = 0; t < kTileTypes; ++t) {
                if (rem[t] == 0) continue;
                Counts h14 = hand;
                h14[t]++;
                if (shantenOf(h14) != -1) continue;
                double sc = winScore(hand, t);
                if (sc < 0) continue;
                const double p = static_cast<double>(rem[t]) / total;
                a += p * sc;
                q += p;
            }
        }
        winAggCache_.emplace(key, std::make_pair(a, q));
    }

    EvPair compute(const Counts& hand, int turns) {
        const int s0 = shantenOf(hand);
        if (ctx_.riichi || s0 == 0) {
            // Riichi-locked or tenpai: only a winning draw changes
            // anything; every other draw is tsumogiri. Closed form
            // per turn over the (cached) win aggregate.
            double a, q;
            winAggregate(hand, a, q);
            if (q <= 0.0) return {};
            EvPair rest = value(hand, turns - 1);
            return {a + (1.0 - q) * rest.ev, q + (1.0 - q) * rest.wp};
        }
        int rem[kTileTypes];
        int total = 0;
        for (int t = 0; t < kTileTypes; ++t) {
            rem[t] = 4 - hand[t] - visible_[t];
            if (rem[t] < 0) rem[t] = 0;
            total += rem[t];
        }
        if (total <= 0) return {};
        EvPair out;
        double selfMass = 0.0; // draws folded into value(hand, turns-1)
        Counts h14 = hand;
        Counts h13;
        for (int t = 0; t < kTileTypes; ++t) {
            if (rem[t] == 0) continue;
            const double p = static_cast<double>(rem[t]) / total;
            h14 = hand;
            h14[t]++;
            const int s14 = shantenOf(h14);
            if (s14 == -1) {
                double sc = winScore(hand, t);
                if (sc >= 0) {
                    out.ev += p * sc;
                    out.wp += p;
                    continue;
                }
                // Complete but no yaku (not expected for a closed
                // tsumo); fall through and discard from it.
            }
            // Pruning (v1, necessary-tile model): branch only on
            // draws that reduce the shanten (the hand's ukeire).
            // Every other draw is folded into the self loop
            // (tsumogiri). Same-shanten structural changes (pairing
            // a float, changing a tenpai wait) are not explored;
            // see README.
            if (ctx_.riichi || s14 >= s0) {
                selfMass += p;
                continue;
            }
            // Choose the discard maximizing the recursive value.
            // Only discards achieving the minimum resulting shanten
            // are considered (no sideways moves): this keeps the
            // reachable state space small (see README).
            int minSh = kTileTypes;
            for (int d = 0; d < kTileTypes; ++d) {
                if (h14[d] == 0) continue;
                h13 = h14;
                h13[d]--;
                const int s = shantenOf(h13);
                if (s < minSh) minSh = s;
            }
            EvPair vals[kTileTypes];
            bool has[kTileTypes] = {};
            EvPair best;
            for (int d = 0; d < kTileTypes; ++d) {
                if (h14[d] == 0) continue;
                h13 = h14;
                h13[d]--;
                if (shantenOf(h13) != minSh) continue;
                vals[d] = value(h13, turns - 1);
                has[d] = true;
                if (vals[d].ev > best.ev ||
                    (vals[d].ev == best.ev && vals[d].wp > best.wp))
                    best = vals[d];
            }
            // Tie-break among discards with (near-)equal values:
            // replicate bestDiscard()'s preference (max ukeire of
            // the resulting hand, then lowest tile) via ukeireFast.
            // Calling bestDiscard() itself here was the DP's
            // dominant cost in profiling (its ukeire pass runs the
            // engine's DFS shanten on structured hands). The choice
            // does not affect the propagated value; at a (0,0) tie
            // the first candidate is kept without further work.
            if (best.ev > 0.0 || best.wp > 0.0) {
                int pick = -1, pickUkeire = -1;
                for (int d = 0; d < kTileTypes; ++d) {
                    if (!has[d]) continue;
                    if (vals[d].ev < best.ev - 1e-9 ||
                        vals[d].wp < best.wp - 1e-9)
                        continue;
                    h13 = h14;
                    h13[d]--;
                    const int u = ukeireFast(h13);
                    if (u > pickUkeire) {
                        pickUkeire = u;
                        pick = d;
                    }
                }
                (void)pick; // selection only; values are tied
            }
            out.ev += p * best.ev;
            out.wp += p * best.wp;
        }
        if (selfMass > 0.0) {
            EvPair self = value(hand, turns - 1);
            out.ev += selfMass * self.ev;
            out.wp += selfMass * self.wp;
        }
        return out;
    }

    Counts visible_;
    EvContext ctx_;
    EvParams params_;
    bool dealer_ = false;
    std::unordered_map<HandKey, EvPair, KeyHash> memo_;
    std::unordered_map<HandKey, double, KeyHash> winCache_;
    std::unordered_map<HandKey, std::pair<double, double>, KeyHash>
        winAggCache_;
};

} // namespace

int shantenFast(const Counts& c) {
    int total = 0;
    for (int v : c) total += v;
    if (total != 13 && total != 14) return shanten(c);
    // Full-hand memo (pure function; shared across evaluations).
    static std::unordered_map<HandKey, int, KeyHash> cache;
    const HandKey key = packHand(c);
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    int s = std::min(
        {fastStandard(c), shantenChiitoi(c), shantenKokushi(c)});
    cache.emplace(key, s);
    return s;
}

EvResult evaluateHand(const Counts& hand, const Counts& visible,
                      const EvContext& ctx, const EvParams& params,
                      int turns) {
    Evaluator ev(visible, ctx, params);
    EvPair r = ev.value(hand, turns);
    return {r.ev, r.wp};
}

std::vector<DiscardEv> evaluateDiscardsEv(const Counts& hand,
                                          const Counts& visible,
                                          const EvContext& ctx,
                                          const EvParams& params,
                                          int turns) {
    Evaluator ev(visible, ctx, params);
    std::vector<DiscardEv> out;
    for (int d = 0; d < kTileTypes; ++d) {
        if (hand[d] == 0) continue;
        Counts h13 = hand;
        h13[d]--;
        EvPair r = ev.value(h13, turns);
        out.push_back({d, r.ev, r.wp});
    }
    std::sort(out.begin(), out.end(),
              [](const DiscardEv& a, const DiscardEv& b) {
                  if (a.ev != b.ev) return a.ev > b.ev;
                  if (a.winProb != b.winProb) return a.winProb > b.winProb;
                  return a.tile < b.tile;
              });
    return out;
}

} // namespace sanma

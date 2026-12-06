# 外部AI相談パック：三麻AI「EV計算の状態爆発」をどう抑えるか

作成：2026-12-06（プロジェクト sanmaAI、GitHub: watage-siro/sanmaAI）
このファイルは、別のAIに技術相談するために現状・実測・コード抜粋をまとめたものです。

## 0. 前提と制約

- 言語は C++17、単一コードベース（エンジン＋bot）。OS・外部ライブラリ依存は最小限にしたい。
- ライセンス方針：既存OSSのコード流用は MIT / Apache 2.0 のみ可。GPLv3 の実装（mahjong-cpp 等）は設計の参考のみで、コード・テストデータのコピーは不可（クリーンルーム）。
- 対象ルール：雀魂段位戦の三人麻雀（108枚、萬子は1・9のみ、赤5p/5s各1、北抜きドラ）。手は最大14枚、牌種は34種（ただし萬子は2種のみ実在）。

## 1. プロジェクトの現在地

- 向聴計算：DFS実装、ランダム40,000手で第三者テストデータと完全一致を検証済み。打牌評価（向聴→受け入れ）は 6.6ms→2.6ms/手 に高速化済み（2段構え）。
- 点数計算：役・符・支払いまで完了。支払いは基本点Bからの計算式に一本化し、全翻×全符660ケースを独立実装と照合済み。
- EV評価（本相談の対象）：1人回しモデル（自分のツモのみで和了を目指す）のDPで「打牌ごとの期待獲得点数と和了率」を計算。bot v1 はこのEV最大で打牌し、リーチ判断もEV比較で行う。
- 実測した強さの目安：極雀Baselineのレビュー局面（人間とAIが意見の分かれた門前打牌283局面）で、Baselineのトップ手一致率はヒューリスティクス版 31.4% → EV版 32.9%、選択手の推奨度平均も EV版が上。ただし絶対値はまだ低い。

## 2. EVモデルの設計（現行）

- 状態：手牌の枚数ベクトル（34種、各0〜4、赤は通常の5として数える）＋残りツモ回数 T。メモ化は (手牌キー, T) 単位。手牌キーは各種3bit × 34種 = 102bit を __int128 に詰めたもの。
- 遷移：残り枚数（4 − 手牌 − 見え牌）に比例する確率でツモを引く。
  - 和了すれば点数計算モジュールでツモ和了として採点（確定値）。
  - 聴牌 or リーチ中は「手が変わらない」として、1ツモあたりの和了確率×点数の集約値を使った閉形式の漸化式で処理（キャッシュあり）。
  - それ以外は「向聴が下がるツモだけ分岐し、それ以外はツモ切りの自己ループに折り畳む」という必要牌モデルで剪定。分岐後、打牌候補は「結果の向聴が最小になるもの」だけに限定（横移動＝同向聴内の手変わりは探索しない）。
- リーチ時の一発・裏ドラは期待値パラメータ（P(一発|和了)=0.20、裏ドラ期待+0.9翻）で、paymentsFor の翻数方向の線形補間として加算。
- 既知の簡略化：相手の捨て牌からのロンは未モデル化、自分の過去の捨て牌も「まだ引ける」扱いで確率計算（プールは毎ターン手牌から再計算）、ドラ表示牌は入力固定。

## 3. 実測データ（このVM、g++ -O2）

| 対象 | 時間 |
|---|---|
| shanten() 14枚 | ≈14.5 µs/手（高速版 shantenFast はセグメントメモ化で大幅短縮、40,000手で一致検証済み） |
| bestDiscard()（向聴＋受け入れ） | 2.6 ms/手 |
| EV評価（聴牌手、全打牌、T=10） | ≈11 ms |
| EV評価（1向聴、全打牌、T=10） | ≈90〜130 ms |
| EV評価（5向聴の広い手、T=12） | **完走せず**。プロセス内実行で約528秒・メモリ6GiB超でOOM kill |

- 一致率ハーネス（283局面の一括測定）では安全策として T に上限（3向聴で6、それ以外5）を入れ、1評価ごとに子プロセス分離（2GiB/30秒制限、失敗時は T−1 で再試行）して約12分で完走した。境界局面では結果が ±1 件ぶれる程度の非決定性が残る。

## 4. 問題の所在

1. **状態爆発**：向聴が高い（=和了まで遠い）手ほど、到達可能な手牌ベクトルの数が爆発し、メモ化テーブルがメモリを食い潰す。T（先読みツモ回数）が大きい序盤ほどひどい。
2. **剪定の副作用**：必要牌モデル＋「最小向聴の打牌のみ」剪定は状態数を抑えるためのものだが、同向聴内の手変わり（浮き牌の対子化、聴牌形の変更など、実戦では重要な分岐）を捨てている。序盤の手組みの質を上げたいのに、序盤ほどモデルが粗い。
3. **自己対戦への波及**：最終的には自己対戦シミュレーション（数千〜数万半荘）で強さを測りたい。1判断100ms級だと、EV席1つでも1半荘あたり10秒オーダーになり、測定の反復が現実的でなくなる。実戦利用（1秒以内/判断）は問題ない。

## 5. 相談事項

Q1. 状態爆発への対処として、現行の「(手牌ベクトル, T) メモ化＋必要牌剪定」から次に打つべき一手はどれか。候補として考えているもの：
   (a) 確率質量による分岐打ち切り（確率 ε 未満のツモ分岐を自己ループ側に寄せる）
   (b) 向聴に応じた適応的 T（遠い手は浅く、近い手は深く）— ただし序盤の手組みの質とのトレードオフが心配
   (c) ビームサーチ的な近似（各深さで上位K状態のみ保持）
   (d) モンテカルロサンプリングによるEV推定（厳密DPを諦める）
   (e) テーブル式向聴（nyanten方式、MIT）で1状態あたりのコストを下げ、同じ予算でより広く探索する
   それぞれの精度・実装コスト・三麻（108枚・牌種実質27種）での効き方の見立てがほしい。

Q2. メモ化テーブルのメモリ対策：上限付きキャッシュ（LRU等）にする場合、DPの再計算コストとのトレードオフはどう見積もるべきか。手牌ベクトルの正規化（同型手の同一視）で状態数を圧縮する余地はあるか（例：字牌の置換対称性は打牌評価では使ったが、EVでは風の役牌性があるため単純には使えない）。

Q3. 「同向聴内の手変わり」を安く取り込む方法はあるか。全部入れると爆発するが、実戦的に重要なのは対子化と聴牌形変更くらいだと思っている。選択的に分岐を許す設計の指針がほしい。

Q4. 自己対戦測定の設計：1判断の予算をどこまで落とせば「数千半荘」の反復が現実的か。その予算内で最も精度が落ちない近似構成（適応T＋キャッシュ＋相手は高速bot等）の推奨構成は。

Q5. その他、この設計自体への根本的な指摘（1人回しDPという枠組みの限界、別の定式化の方がよい等）があれば歓迎。

## 6. コード抜粋

### 6.1 engine/ev.h（全文）

```cpp
#pragma once

#include <vector>

#include "score.h"
#include "shanten.h"

namespace sanma {

// One-player expected-value (EV) discard evaluation (Phase 2 core).
//
// Model (v1): the player is alone. Each turn they draw from the wall
// (probability proportional to remaining copies: 4 - hand - visible),
// win by tsumo if the draw completes the hand (scored menzen via
// scoreHand), otherwise discard so the resulting hand's shanten does
// not exceed the pre-draw hand's shanten, choosing the discard with
// the highest recursive EV. Memoized DP over (hand counts, turns).
// See README for the full list of simplifications.

struct EvParams {
    double ippatsuProb = 0.20;     // P(ippatsu | win) in riichi mode
    double uraDoraExpected = 0.9;  // expected ura-dora han in riichi mode
};

struct EvContext {
    int seatWind = 27;  // tile index: 27=E (dealer), 28=S, 29=W
    int roundWind = 27; // tile index
    std::vector<int> doraIndicators; // tile indices
    int nukidora = 0; // nukied Norths (each is 1 dora)
    int redFives = 0; // red fives in the initial hand (kept fixed, v1)
    // Riichi mode: the hand is (or becomes, after the evaluated
    // discard) riichi-locked: tsumogiri only, wins scored with
    // riichi + ippatsu/ura expectation (EvParams).
    bool riichi = false;
};

struct EvResult {
    double ev = 0.0;      // expected points won by tsumo within T draws
    double winProb = 0.0; // probability of winning within T draws
};

struct DiscardEv {
    int tile = -1;
    double ev = 0.0;
    double winProb = 0.0;
};

// Fast shanten for 13/14-tile hands (segment-memoized standard form
// + the engine's chiitoi/kokushi closed forms). Equivalent to
// shanten() there (validated in tests); other sizes fall back to
// shanten(). Used by the evaluator, whose inner loop is
// shanten-bound.
int shantenFast(const Counts& c);

// Value of a 3n+1 (waiting) hand over the next `turns` own draws.
// `visible` counts tiles known to be unavailable (pond, indicators).
EvResult evaluateHand(const Counts& hand, const Counts& visible,
                      const EvContext& ctx, const EvParams& params,
                      int turns);

// Value of every legal discard of a 3n+2 hand (the `turns` draws are
// still ahead after the discard). Sorted by ev desc, then winProb
// desc, then tile index asc (deterministic).
std::vector<DiscardEv> evaluateDiscardsEv(const Counts& hand,
                                          const Counts& visible,
                                          const EvContext& ctx,
                                          const EvParams& params,
                                          int turns);

} // namespace sanma
```

### 6.2 engine/ev.cpp 中核（Evaluator::compute）

```cpp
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
```

### 6.3 関連API（engine/shanten.h 抜粋）

- `int shanten(const Counts&)` — 向聴（-1=和了）。34種カウント配列。標準形・七対・国士の最小。
- `std::vector<DiscardEval> evaluateDiscards(const Counts&)` / `int bestDiscard(const Counts&)` — 向聴→受け入れ順の打牌評価（2.6ms/手）。
- `int shantenFast(const Counts&)` — EV内部用。セグメント単位のメモ化で高速化、shanten() と検証済み一致。
- 点数計算は `scoreHand()` / `paymentsFor(han, fu, dealer, tsumo, yakumanCount)`（基本点B基準の式）。

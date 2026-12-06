# sanmaAI：EV計算の状態爆発対策・設計検討と実装パッチまとめ

対象：三人麻雀AI `sanmaAI`（`watage-siro/sanmaAI` / C++17 / 雀魂段位戦ルール：108枚・実質27種）  
基準実測値：`shanten()` 14.5 µs/手、`bestDiscard()` 2.6 ms/手、EV（聴牌・T=10）11 ms、EV（1向聴・T=10）90〜130 ms、EV（5向聴・T=12）約528秒・6GiB超でOOM

## 0. まず無償で効く `ev.cpp` 内の即効修正

現行の `Evaluator::compute()` には、探索精度を一切変えずに計算量とメモリ消費を削減できる箇所が3つあります。

1. **残りツモ数の下限打ち切り（完全等価）**：`s0` 向聴から和了するには最低 `s0 + 1` 回のツモが必要なため、`turns <= s0` の状態は和了確率が厳密に `0` です。5向聴なら `turns = 1..5` の5層を丸ごと枝刈りできます。
2. **聴牌・リーチ中の閉形式化（完全等価）**：147–156行目の再帰を $P_{\text{win}}(T) = 1 - (1 - q)^T$、$\text{EV}(T) = a \cdot \frac{1 - (1 - q)^T}{q}$ に置き換えることで聴牌ノードのメモ化と再帰が消滅します。
3. **重複 `shantenOf` と未使用 `ukeireFast` の削除**：204行目と214行目の2回呼び出しを配列キャッシュで1回にし、229–245行目の `(void)pick;` で捨てられている `ukeireFast` ループを削除します。

### 修正パッチ案：`Evaluator::compute()`（`engine/ev.cpp` 抜粋ベース）

```cpp
#include <algorithm>
#include <cmath>
#include <vector>

EvPair compute(const Counts& hand, int turns) {
    if (turns <= 0) return {};

    const int s0 = shantenOf(hand);
    if (s0 >= 0 && turns <= s0) {
        // s0向聴から和了するには最低 s0 + 1 回のツモが必要（完全等価な枝刈り）
        return {};
    }

    if (ctx_.riichi || s0 == 0) {
        // 聴牌・リーチ中は状態不変のため O(1) 閉形式で計算
        double a = 0.0, q = 0.0;
        winAggregate(hand, a, q);
        if (q <= 0.0) return {};
        const double missAll = std::pow(1.0 - q, turns);
        const double wp = 1.0 - missAll;
        const double ev = a * (wp / q);
        return {ev, wp};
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
    double selfMass = 0.0;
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
        }
        if (s14 >= s0) {
            selfMass += p;
            continue;
        }

        // shantenOf(h13) を1回だけ計算して保持（重複呼び出し削減）
        int sh13[kTileTypes];
        int minSh = kTileTypes;
        for (int d = 0; d < kTileTypes; ++d) {
            if (h14[d] == 0) {
                sh13[d] = kTileTypes;
                continue;
            }
            h13 = h14;
            h13[d]--;
            sh13[d] = shantenOf(h13);
            if (sh13[d] < minSh) minSh = sh13[d];
        }

        // 【任意・状態爆発対策】s0 >= 2 のときは受け入れ上位 K 枚のみ展開
        // （s0 == 1 では全 minSh 候補を展開して精度を維持）
        constexpr int kMaxBranchesHighShanten = 3;
        int cands[kTileTypes];
        int nCands = 0;
        for (int d = 0; d < kTileTypes; ++d) {
            if (sh13[d] == minSh) cands[nCands++] = d;
        }
        if (s0 >= 2 && nCands > kMaxBranchesHighShanten) {
            struct CandUkeire { int d; int u; };
            CandUkeire ranked[kTileTypes];
            for (int i = 0; i < nCands; ++i) {
                int d = cands[i];
                h13 = h14;
                h13[d]--;
                ranked[i] = {d, ukeireFast(h13)};
            }
            std::partial_sort(ranked, ranked + kMaxBranchesHighShanten, ranked + nCands,
                              [](const CandUkeire& a, const CandUkeire& b) {
                                  return a.u > b.u || (a.u == b.u && a.d < b.d);
                              });
            nCands = kMaxBranchesHighShanten;
            for (int i = 0; i < nCands; ++i) cands[i] = ranked[i].d;
        }

        EvPair best;
        for (int i = 0; i < nCands; ++i) {
            int d = cands[i];
            h13 = h14;
            h13[d]--;
            EvPair v = value(h13, turns - 1);
            if (v.ev > best.ev || (v.ev == best.ev && v.wp > best.wp)) {
                best = v;
            }
        }
        out.ev += p * best.ev;
        out.wp += p * best.wp;
    }
    // ... selfMass の加算処理へ続く
```

## 1. Q1：状態爆発への対処（候補 a〜e の評価と次の一手）

### 各候補の比較（三麻・実質27種基準）

| 候補 | 精度への影響 | 実装コスト | 三麻での効き方と評価 |
| :--- | :--- | :--- | :--- |
| (a) 確率質量打ち切り | 高（低確率ツモを切るだけなら） | 低 | **ツモ側だけでは5向聴に効きにくい**。5向聴では有効牌の多くが残り3〜4枚で確率が均等なため、`p < ε` では枝がほぼ減らない。効くのは**打牌側の絞り込み**。 |
| (b) 適応的 `T` | 中（`s0 >= 3` で浅すぎると歪む） | 極低 | `T = min(rem, s0 + k)` とすると `k` が小さいほど最速ルートしか見えず序盤の打点評価が歪む。補助策としては有効だが単独解決にならない。 |
| (c) ビームサーチ | 中〜高 | 中〜高 | 再帰メモ化DPから深さ別の前向き展開へ書き換える必要があり、中間状態用の評価関数（受け入れ＋ドラ＋役）も別途必要になる。 |
| (d) モンテカルロ (MC) | 高向聴では十分実用的 | 低〜中 | 3向聴以上では1人回しDP自体が粗い近似のため、厳密DPに数GiB費やすより高速な方策でのロールアウトの方が費用対効果が高い。 |
| (e) テーブル式向聴 | **完全等価** | 中（100〜150行） | **三麻と相性抜群**。萬子が `1m, 9m` の2種（面子なし・25通り）のみのため、筒子・索子テーブル＋字牌で **100 ns 未満/手**（現行 `14.5 µs` の100倍以上高速）にできる。ただし**状態数自体は減らない**ため、OOM対策は別途必要。 |

### 推奨する次の一手：ハイブリッド化 ＋ テーブル式向聴

- **`s0 <= 2`（聴牌〜2向聴）**：DP で評価（打点・待ち質・役・ドラの相互作用が勝敗に直結するため）。`s0 == 2` のみ打牌候補を上位 2〜3 枚に制限。
- **`s0 >= 3`（3向聴以上）**：1人回し厳密DPは打ち切り、**高速ヒューリスティック**または**軽量ロールアウト（200〜500回）**へ切り替え。

### 三麻特化・テーブル式向聴の実装案（クリーンルーム C++17）

三麻は萬子が `1m, 9m` のみ（順子なし）のため、**9枚数構成の数牌テーブル（$5^9 = 1,953,125$ エントリ）を1つ起動時に約50msで生成するだけ**で、筒子・索子を各1回の配列参照で評価できます。外部データファイルや GPL コードは一切不要です。

```cpp
// 1スート（9種、各0〜4枚）の「面子数 m」「搭子数 t」を
// 雀頭なし (m0, t0) / 雀頭あり (m1, t1) の4値にパックして保持
// 5^9 = 1,953,125 * 2B ≈ 3.9 MB
struct SuitEntry {
    uint16_t packed; // 4bitずつ: m0, t0, m1, t1
};

// 起動時に再帰DFSで1回だけ埋める（クリーンルーム実装）
// 9種インデックス encodeSuit(c[base..base+8]) -> 0..1953124
inline int encodeSuit(const int* s) {
    int idx = 0;
    for (int i = 0; i < 9; ++i) idx = idx * 5 + s[i];
    return idx;
}
```

- 萬子（`c[0], c[8]`）と字牌（`c[27..33]`）は順子がないため、単純ループ（計9種）で `刻子数・対子数` を加算するだけで済みます。
- 既存の `shanten()` とランダム 40,000 手で一致検証するテストを通せば安全に `shantenFast()` を置き換えられます。

## 2. Q2：メモ化テーブルのメモリ対策と正規化

### 86bit コンパクトキー ＋ 固定長フラットハッシュ表

三麻の実在牌種は **27種** しかないため、`27 × 3 = 81 bit` ＋ `turns (5 bit)` = **86 bit** となり、単一の `unsigned __int128` に盤面と残り巡目を同居させられます。`std::unordered_map` を廃し、固定長のオープンアドレス表にするとメモリが完全に予測可能になります。

```cpp
// 三麻実在27種のマッピング（0..26）
constexpr int kSanmaTiles[27] = {
    0, 8,                                // 1m, 9m
    9, 10, 11, 12, 13, 14, 15, 16, 17,   // 1p..9p
    18, 19, 20, 21, 22, 23, 24, 25, 26,  // 1s..9s
    27, 28, 29, 30, 31, 32, 33           // E, S, W, N, P, F, C
};

inline unsigned __int128 packEvKey(const Counts& hand, int turns) {
    unsigned __int128 k = 0;
    for (int i = 0; i < 27; ++i) {
        k = (k << 3) | static_cast<unsigned>(hand[kSanmaTiles[i]] & 7);
    }
    k = (k << 5) | static_cast<unsigned>(turns & 31);
    return k; // 86bit（最上位bit群が0なので空スロット判定 key == 0 も可能、ただしturns>=1）
}

struct EvEntry {
    unsigned __int128 key = 0; // turns >= 1 なので key == 0 は確実に空
    float ev = 0.0f;
    float wp = 0.0f;
}; // 24〜32B/エントリ（2^21 = 約209万エントリで約64MB固定）

class FlatEvCache {
public:
    explicit FlatEvCache(size_t pow2Size = (1u << 21))
        : table_(pow2Size), mask_(pow2Size - 1) {}

    bool find(unsigned __int128 key, EvPair& out) const {
        const size_t idx = hash128(key) & mask_;
        // 2-way（idx と idx^1）だけでもヒット率が大幅に上がる
        for (size_t probe : {idx, idx ^ 1u}) {
            if (table_[probe].key == key) {
                out = {table_[probe].ev, table_[probe].wp};
                return true;
            }
        }
        return false;
    }

    void insert(unsigned __int128 key, const EvPair& val) {
        const size_t idx = hash128(key) & mask_;
        const size_t alt = idx ^ 1u;
        if (table_[idx].key == 0 || table_[idx].key == key) {
            table_[idx] = {key, static_cast<float>(val.ev), static_cast<float>(val.wp)};
            return;
        }
        if (table_[alt].key == 0 || table_[alt].key == key) {
            table_[alt] = {key, static_cast<float>(val.ev), static_cast<float>(val.wp)};
            return;
        }
        // 深さ優先置換：turns（下位5bit）が小さい方のスロットを上書き
        const int t0 = static_cast<int>(table_[idx].key & 31);
        const int t1 = static_cast<int>(table_[alt].key & 31);
        const size_t victim = (t0 <= t1) ? idx : alt;
        table_[victim] = {key, static_cast<float>(val.ev), static_cast<float>(val.wp)};
    }

private:
    static size_t hash128(unsigned __int128 k) {
        uint64_t lo = static_cast<uint64_t>(k);
        uint64_t hi = static_cast<uint64_t>(k >> 64);
        lo ^= hi * 0x9e3779b97f4a7c15ULL;
        lo ^= lo >> 30;
        lo *= 0xbf58476d1ce4e5b9ULL;
        lo ^= lo >> 27;
        lo *= 0x94d049bb133111ebULL;
        return static_cast<size_t>(lo ^ (lo >> 31));
    }

    std::vector<EvEntry> table_;
    size_t mask_;
};
```

- `evaluateDiscardsEv()` 内の全14打牌で `visible_` は不変のため、**このキャッシュを14打牌間で共有**します。
- 正規化（同型手の同一視）は `visible_` やドラ表示牌が牌種ごとに異なるため一致率が低く、EV計算では上記 86bit パックの方が有効です。

## 3. Q3：「同向聴内の手変わり」を安く取り込む方法

探索爆発を防ぎつつ実戦価値の高い手変わりだけを拾うため、**2箇所に限定**して `s14 == s0` の分岐を許可します。

1. **聴牌時（`s0 == 0`）の1手変わり（最安・最優先）**：  
   聴牌時に `winAggregate` で閉形式計算する前に、**「1巡だけ待ち枚数（`ukeire`）または打点が上がるツモ変化」**を調べる、あるいは `s0 == 0 && turns >= 2` のときだけ `s13 == 0` かつ `ukeire(h13) > ukeire(hand)` となる打牌を許します（`turns - 1` へ遷移するため無限ループしません）。
2. **根元直近（`turns >= rootTurns_ - 1`）限定の受け入れ増手変わり**：  
   `s14 == s0` のときでも、探索木の根元から1〜2巡以内であれば `s13 == s0 && ukeireFast(h13) > baseUkeire` の打牌だけ展開します。これにより「浮き牌の対子化・くっつき」を定数倍のコストで拾えます。

## 4. Q4：自己対戦測定の設計（数千半荘を回す予算と構成）

三麻は1半荘あたり約 120〜160 決断/席のため、**1〜2 ms/決断** に収めると 1,000半荘が 1コアで 2.5〜5分、8並列で 1分未満になり、数千〜1万半荘の反復検証が可能になります。

| 局面（向聴数） | 推奨評価方式 | 想定コスト |
| :--- | :--- | :--- |
| `s0 == 0`（聴牌） | $O(1)$ 閉形式（＋必要なら1手変わり） | < 0.05 ms |
| `s0 == 1`（1向聴） | テーブル式向聴ベースの DP（`T = min(rem, 8)`、上位3〜4打牌） | 0.5〜1.5 ms |
| `s0 == 2`（2向聴） | 浅め DP（`T = min(rem, 5)`、上位2〜3打牌） | 0.5〜1.5 ms |
| `s0 >= 3`（3向聴〜） | テーブル式向聴＋受け入れ＋役牌/ドラの高速ヒューリスティック | < 0.1 ms |

- **共通乱数（Common Random Numbers）**：同じ牌山・配牌で席順を入れ替えた対照実験を行うことで、運の分散を抑え、必要な半荘数を 1/3〜1/5 に減らせます。

## 5. Q5：設計自体への根本的な指摘（生存率割引 $\gamma$ と攻守分離）

1. **ターン生存率 $\gamma$ の導入（1行でできる歪み是正）**  
   現行の `T=10` は他家が和了しない前提のため、遅い高打点手が過大評価されます。閉形式・再帰遷移に他家非和了による生存率 $\gamma$（例：`0.92`）を掛けるだけで、遅い手のリスクを自然に織り込めます。
   - 閉形式への組み込み例：1ターンあたりの継続率を $r = \gamma (1 - q)$ として、$\text{EV}(T) = a \cdot \frac{1 - r^T}{1 - r}$
2. **「1人回しEV（攻撃価値）− 放銃期待失点（守備コスト）」の分離**  
   三麻は和了が速く打点も高いため、勝率には押し引きとロン和了が大きく効きます。1人回しEVを「押し返す価値の基準（攻撃価値）」として使い、別レイヤで放銃危険度を差し引く構造にすると、極雀Baseline・実戦強度ともに伸びやすくなります。

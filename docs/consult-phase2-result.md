# sanmaAI：フェーズ2（EV評価）現在課題の対策まとめ

対象：三人麻雀AI `sanmaAI`（`watage-siro/sanmaAI` / C++17 / 雀魂段位戦ルール：108枚・実質27種）  
前提：前回対策（`turns <= 向聴` 打ち切り、聴牌閉形式、テーブル式向聴、有界フラット DP キャッシュ、ティア＋Top-K 剪定）反映後の課題整理

## 課題1：高向聴の残りコスト（向聴メモの増殖）

### Q1-1：向聴メモも有界フラットキャッシュ化すべきか

**結論：有界キャッシュ化は見送り、フル手→向聴のグローバルメモ自体を廃止すべきです。**

テーブル式向聴（パレートフロンティア保持）を導入済みであれば、1手あたりの向聴計算は L1/L2 キャッシュ上の連続配列参照だけで **30〜100 ns** 程度で完了します。一方、`std::unordered_map<HandKey, int>` が 2.6GB（数千万エントリ）まで膨らむと、ハッシュ計算＋ポインタ追跡＋DRAM キャッシュミスにより**メモ参照の方が素のテーブル計算より遅く**なります。

- **採用すべき案**：`shantenOf()` のグローバルメモを削除し、毎回テーブル式向聴を直接呼ぶ（2.6GB が即座に 0B になります）。重複呼び出しが気になる場合でも、スレッドローカルな極小ダイレクトマップ（例：`2^16 = 65,536` エントリ、約 1MB、置換規則なしの単純上書き）で十分であり、DP キャッシュのような深さ優先置換は不要です。

### Q1-2：実戦 bot 用と自己対戦用で評価器を分ける際の注意点

同一インターフェースのまま `EvParams` で切り替える設計で問題ありませんが、以下の2点を揃える必要があります。

1. **自己対戦用（1〜2ms 目標）では `s0 >= 3` の DP を完全にバイパスする**：`tierHighSlack = 2` でも 5向聴・実効 `T=7` は数万状態を展開して数十 ms 掛かります。`EvParams` に `bool bypassDpFromShanten3 = true` を設け、`s0 >= 3` はテーブル式向聴ベースの高速ヒューリスティック（`ukeire`＋ドラ・役牌・赤5加点）を直接返すようにします。
2. **検証対象の数理コア（`s0 <= 2` の $\gamma$・ロン EV・聴牌閉形式）は完全一致させる**：実戦用と自己対戦用で変えるのは「`s0 >= 3` の探索打ち切り」と「内部ノードの `topK`」だけにし、評価関数の式そのものは共通化しないと自己対戦の結果が実戦に転移しません。

## 課題2：ティア＋Top-K の精度コストの回収

### Q2-1：要求 `T` が小さい時だけティア上限を無効化する是非

**見立て：見送り推奨（ハーネスの数字は戻っても、実戦の弱点は隠れるため）。**

`T <= 6` のハーネスで -3.2pt 落ちたのは、`tierCapShanten2 = 5`（2向聴が 6→5 に削られた）等の影響ですが、実戦の中盤（`T = 8..12`）では毎回ティア上限が効くため、実戦でも同じ損失が起きています。

- **採用すべき案（Root 非剪定 ＋ 内部ノード剪定）**：
  - **Root（`evaluateDiscardsEv` の最初の打牌選択）と深さ0**では候補を絞らず、**再帰内部（`turns - 1` 以降）**でだけ `topK` を強めます（例：`s0 == 1` は `T <= 9`・内部 `topK = 4`、`s0 == 2` は `T <= 6`・内部 `topK = 3`）。
  - 代わりに `s0 >= 3` を DP から外せば、2向聴の `T=5 → 6` や 1向聴の `T=8 → 9` に計算予算を回せます。

### Q2-2：Top-K の順位付けをドラ・役の見込みで補正する安い方法

受け入れ枚数 `ukeireFast(h13)` だけだと、ドラ切りや役牌対子落としが上位に残り、悪手（-1.0pt の原因）を踏みます。1手数十 ns の整数スコアリングを足すだけで改善できます。

```cpp
// Top-K 順位付け用の超軽量保持スコア（10〜20ns級）
inline int quickKeepScore(const Counts& h13, const EvContext& ctx, int ukeire) {
    int score = ukeire * 100;
    // 1. ドラ・赤5の保持（1枚あたり受け入れ約0.35枚分として扱う）
    for (int ind : ctx.doraIndicators) {
        score += h13[nextDoraTile(ind)] * 35;
    }
    // 2. 役牌（三元牌 + 自風 + 場風）の対子・刻子保持
    for (int z : {31, 32, 33, ctx.seatWind, ctx.roundWind}) {
        if (h13[z] >= 3) score += 45;
        else if (h13[z] == 2) score += 25;
    }
    return score;
}
```

## 課題3：手変わり・シャンテンバック未探索（実装設計）

### Q3-1：シャンテンバック（向聴+1）をどこでどう許すか

**結論：再帰 DP の内部（`compute()`）では許さず、Root（`evaluateDiscardsEv`）限定で許します。**

- **分岐爆発の見積もり**：再帰内部で向聴+1を許すと循環と状態爆発が起きますが、**Root（現在の14枚からの打牌選択）**は最大14通りしかありません。Root で `s13 == minSh + 1` を追加評価しても、全体の呼び出し回数は **最大 +3〜5回（計算時間 1.3〜1.5倍）** に収まり、状態爆発はゼロです。
- **Root での候補絞り条件**：以下の条件を満たす打牌 `d` のみ `s13 == minSh + 1` を許可します。
  1. `minSh <= 1`（聴牌→1向聴戻し、または 1向聴→2向聴戻しのみ。2向聴以上での戻しは実戦でもほぼ不要）
  2. `turns >= minSh + 4`（終盤は向聴戻しが間に合わない）
  3. 以下のいずれかを満たす：
     - **待ち・複合形救済**：`ukeireFast(h13) > bestMinShUkeire`（カンチャン聴牌を崩して広い1向聴へ、複合形を壊す打牌の回避）
     - **打点・役狙い**：切った牌 `d` がドラでなく、かつ残った `h13` に「対子が4つ以上（七対子本線）」または「同一スート+字牌が9枚以上（染め手本線）」または「三元/風対子が2組以上」がある。

### Q3-2：浅いティアでの深さ配分（公平な比較）

`s13 == 0`（閉形式 `T=10`）と `s13 == 1`（`tierCapShanten1 = 8`）を比べると、1向聴戻し側が2巡分の和了機会を不当に失います。また `1向聴 vs 2向聴戻し` で `s13 == 2` を `T=5` で切ると、2向聴戻しはほぼ勝てません。

- **推奨する深さ配分**：Root で `minSh` 群と `minSh + 1` 群を比較するときは、**両群に同じ実効ホライズン `T_cmp` を使う**こと。
  - `0 vs 1` 比較時：`T_cmp = std::min(turns, 9)`
  - `1 vs 2` 比較時：`T_cmp = std::min(turns, 6)`（または `s0 == 2` の `tierCap` を `6` に引き上げる）
- **同向聴手変わり（`s14 == s0`）の実装箇所**：まずは **聴牌時（`s0 == 0`）の1手変わり**（閉形式の前に「`turns >= 2` なら良形/打点増になる同向聴手変わりを1巡だけ許す」）を入れるのが最も安く効果が高いです。

```cpp
// evaluateDiscardsEv() の Root 候補生成イメージ
const int minSh = /* 全合法打牌の最小向聴 */;
const bool allowBack = (minSh <= 1) && (turns >= minSh + 4);
const int cmpTurns = (minSh == 0) ? std::min(turns, 9) : std::min(turns, 6);

for (int d = 0; d < kTileTypes; ++d) {
    if (hand14[d] == 0) continue;
    Counts h13 = hand14;
    h13[d]--;
    const int s13 = shantenOf(h13);

    bool eval = (s13 == minSh);
    if (!eval && allowBack && s13 == minSh + 1) {
        if (isNotDora(d, ctx) && (ukeireFast(h13) > bestMinShUkeire || hasValuePotential(h13))) {
            eval = true;
        }
    }
    if (!eval) continue;
    // シャンテンバックを含む場合は cmpTurns で公平に比較
    EvResult res = evaluateHand(h13, visible, ctx, params, allowBack ? cmpTurns : turns);
    ...
}
```

## 課題4：1人モデルの歪み（$\gamma$ 生存率）

### Q4-1：$\gamma$ の既定値と局面依存

雀魂・玉の間の三麻は平均和了巡目が約 **10〜11巡**（4麻より約1.5〜2巡速い）です。

- **初期既定値**：まずは **定数 `gamma = 0.92`** を推奨します。$0.92^{10} \approx 0.43$ となり、「10巡先まで誰にも和了されずに自分の手が進む確率は約43%」という三麻の実感と合致します。
- **局面依存の持たせ方**：連続関数は不要で、**他家リーチ/2副露の有無による2段階**で十分です。
  - 通常時：`gamma = 0.92`
  - 他家リーチまたは2副露以上あり：`gamma = 0.85`（1巡あたりの決着リスク約15%）
- **重要**：再帰遷移だけでなく**聴牌時の閉形式にも同じ `gamma` を掛ける**ことで、`s0 == 0` と `s0 >= 1` の EV スケールが一致します。

### Q4-2：$\gamma$ に含める範囲と守備フェーズへの分離

- **$\gamma$ に含める範囲**：他家ツモ、他家同士のロン、流局など「打牌 `d` の種類によらず、次巡までに局が終了して自分の攻撃機会が消える確率」。
- **守備フェーズに分離すべき範囲**：自分の打牌 `d` による放銃失点。放銃率は切る牌（現物・字牌・無筋）で何十倍も変わるため、$\gamma$ に混ぜず `TotalScore(d) = AttackEV(d) - DealInCost(d)` として外で引く設計にします。

## 課題5：ロン和了を EV に組み込む（実装設計）

DP の状態に他家の進行を入れると破綻するため、**聴牌・リーチ時の閉形式 `winAggregate` の内部で「1巡あたりのツモ和了＋ロン和了」を統合**します。これにより DP の状態数を一切増やさず、ツモとロンの二重計上も数式レベルで防げます。

### Q5-1：三麻・玉の間ベースのロン確率初期値

1巡あたり他家2人の打牌機会（計2回）があります。未見え枚数 `rem[t]` 1枚あたり、1巡（2人合計）で切られる確率 $\alpha$ の初期値目安は以下の通りです。

| 条件・待ち牌種別 | 初期パラメータ目安 |
| :--- | :--- |
| ダマ・副露時 `alphaBase` | `0.055`（1人1巡あたり約 2.8% / 枚） |
| リーチ時 `alphaBase` | `0.028`（他家がオリるためダマの約半分） |
| 補正 `tileOutFactor(t)`：1・9・字牌 | `1.30` |
| 補正 `tileOutFactor(t)`：2・8牌 | `1.10` |
| 補正 `tileOutFactor(t)`：3〜7牌 | `0.85` |
| 補正 `tileOutFactor(t)`：ドラ・赤5牌種 | `0.60`（他家が抱えやすいため） |

### Q5-2：二重計上を防ぐ閉形式統合の数式と実装

自分のツモが先に来るため、**「ツモ和了しなかった場合（確率 $1 - q_{\text{tsumo}}$）にのみ、その巡の他家2打でロン機会が発生する」**と定式化します（フリテン時・役なし牌は `q_ron = 0`）。

```cpp
// 聴牌・リーチ時の 1巡統合和了集計（ツモ + ロン）
void winAggregateWithRon(const Counts& hand, bool isFuriten,
                         double& outA, double& outQ) {
    double aTsumo = 0.0, qTsumo = 0.0;
    double rawQRon = 0.0, rawARon = 0.0;

    const double alphaBase = ctx_.riichi ? 0.028 : 0.055;

    for (int t = 0; t < kTileTypes; ++t) {
        if (rem_[t] <= 0) continue;
        Counts h14 = hand;
        h14[t]++;
        if (shantenOf(h14) != -1) continue;

        // 1. ツモ和了分
        const double pTsumo = static_cast<double>(rem_[t]) / totalRem_;
        const double scTsumo = winScore(hand, t, /*isTsumo=*/true);
        if (scTsumo >= 0) {
            qTsumo += pTsumo;
            aTsumo += pTsumo * scTsumo;
        }

        // 2. ロン和了分（非フリテン かつ ロンで役あり）
        if (!isFuriten) {
            const double scRon = winScore(hand, t, /*isTsumo=*/false);
            if (scRon >= 0) {
                const double pRonT = std::min(0.18, rem_[t] * alphaBase * tileOutFactor(t));
                rawQRon += pRonT;
                rawARon += pRonT * scRon;
            }
        }
    }

    // 1巡の合計ロン確率に現実的な上限（0.45）を設け、非ツモ時のみ発生させる
    const double ronScale = (rawQRon > 0.45) ? (0.45 / rawQRon) : 1.0;
    const double condQRon = rawQRon * ronScale;
    const double condARon = rawARon * ronScale;

    const double missTsumo = 1.0 - qTsumo;
    const double qRon = missTsumo * condQRon;
    const double aRon = missTsumo * condARon;

    outQ = qTsumo + qRon;
    outA = aTsumo + aRon; // 1巡あたりの期待和了点数
}
```

$\gamma$ 付きの閉形式への組み込み（`compute()` 内）：

```cpp
double a = 0.0, q = 0.0;
winAggregateWithRon(hand, isFuriten, a, q);
if (q <= 0.0) return {};
const double r = gamma * (1.0 - q); // 誰も和了せず次巡へ続く確率
const double geom = (1.0 - std::pow(r, turns)) / (1.0 - r);
return {a * geom, q * geom};
```

これにより、「ツモのみではリーチ有利に見えていた愚形・出和了しやすい役あり手」でダマ EV が自然に上がり、リーチ判断の精度も同時に改善します。

## 課題6：測定ノイズとフェーズ2単体の評価軸

### Q6-1：自己対戦なしで EV 評価そのものの良さを測る指標

Baseline 一致率は総合判断との比較のため、フェーズ2（攻撃価値モデル）単体の健全性を測るには以下の2つのオフライン指標が有効です。

1. **牌譜ログに対する和了率・期待点数のキャリブレーション（最重要）**：実戦牌譜（玉の間など）の門前局面ごとに `evaluateHand()` が予測した `winProb` と `EV` を記録し、実際の結果（和了したか 0/1、実測獲得点数）と突合して **Brier Score（和了率の信頼性曲線）** と **EV バイアス（平均予測 EV − 平均実測点数）** を測ります。$\gamma$ やロン係数 $\alpha$ を自己対戦ゼロ・数秒の集計で校正できます。
2. **無制限 DP に対する近似 Regret（EV 損失）**：1向聴・2向聴のテストセット（100局面程度）で「近似 OFF（全展開）」を基準とし、高速近似版が選んだ打牌 $d_{\text{approx}}$ の損失 $\text{EV}_{\text{exact}}(d_{\text{exact}}) - \text{EV}_{\text{exact}}(d_{\text{approx}})$ の平均を測ります。一致率の低下が微差の揺れか致命的ミスかを切り分けられます。

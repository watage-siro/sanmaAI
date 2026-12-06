# sanmaAI フェーズ2（EV評価）実装監査レポート

監査対象コミット相当：`9ebbf77b`（`ev.h`, `ev.cpp`, `regret.cpp`, `test_ev.cpp`, `bot main.cpp`）  
監査基準：`監査パック.md` 観点 1〜9 および設計仕様

## 監査結果サマリー

| 観点 | 判定 | 要点 |
| :--- | :--- | :--- |
| 1. $\gamma$ の適用漏れ・二重適用 | **問題なし** | 全遷移で1巡1回のみ乗算。`gamma == 1.0` で変更前と完全一致。 |
| 2. ロン EV の数式 | **問題あり（重大）** | `tenpaiExpand()` 実行時、現巡のロン分が丸ごと欠落し `closedForm` より低評価になる場合がある。 |
| 3. シャンテンバックの公平比較 | **問題なし（軽微な注記）** | 既定値では両群が同一ホライズンで比較される。`tierCapsEnabled == false` 時の挙動のみ注意。 |
| 4. 聴牌手変わりの安全性 | **問題あり（重大）** | 再帰停止・`stay` 比較は安全だが、観点2のロン欠落により `ronModel = true` 時に不整合が生じる。 |
| 5. 有界向聴メモの正確性 | **問題なし** | 102bit フルキー一致比較、値域 `int8_t` とも正確（マルチスレッド時は `thread_local` 化が必要）。 |
| 6. フラット DP キャッシュ | **問題なし** | キーに `turns` 含有、`Evaluator` 単位分離で安全（`turns >= 32` 未ガードのみ軽微注記）。 |
| 7. Regret ツールの厳密設定 | **問題なし** | `exact` で全近似・バッチB項が確実に無効化されている。 |
| 8. `bot` 側の配線 | **問題あり（軽微）** | (1) `evaluateDiscardsEv` 側への `ownDiscards` フリテン未反映、(2) `bestReachEv` が最善非聴牌EVを下回る場合のリーチ優先。 |
| 9. 数値の健全性 | **問題なし** | 0除算・確率 `[0, 1]` 逸脱・負の EV すべて適切にガード済み。 |

## 観点別 詳細監査

### 1. $\gamma$ の適用漏れ・二重適用：**問題なし**

- **確認箇所**：`ev.cpp` `closedForm()`（433–443行）、`tenpaiExpand()`（697–742行）、`compute()`（792–880行）。
- **検証結果**：
  - `closedForm()` は $r = \gamma (1 - q)$ により $a + \gamma(1-q)E(T-1)$ を展開しており、当巡和了 $a$ には $\gamma$ を掛けず、次巡以降にのみ1回ずつ掛けている。
  - `tenpaiExpand()` の当巡ツモ（708–717行）は割引なし、スワップ分岐（733–734行）と自己ループ（740–741行）は `g * best` / `g * stay` で1回のみ割引。
  - `compute()` の当巡ツモ（792–798行）は割引なし、再帰分岐（872–873行）と自己ループ（877–878行）は `gammaEff()` を1回のみ乗算。
  - `gamma == 1.0` の場合、`closedForm` は明示的な分岐（436–439行）で従来の `1 - (1-q)^T` 式をそのまま実行するため、ビット単位で変更前と一致する。

### 2. ロン EV の数式：**問題あり（重大）**

#### 指摘事項（仕様と実装の不一致）：`tenpaiExpand()` で当巡のロン和了が欠落する
- **該当箇所**：`ev.cpp` `Evaluator::tenpaiExpand()`（685–745行）、`Evaluator::compute()`（766–772行）。
- **再現条件**：`params_.ronModel == true`（既定値）、非リーチ聴牌（`s0 == 0 && !ctx_.riichi`）、`turns >= 2`、かつ改善する手変わり候補（`swapOptions`）が1つ以上存在する局面。
- **原因と影響**：
  - `compute()` は `swapOptions` が空でない場合、`closedForm(a, q, turns)` ではなく `tenpaiExpand()` の結果を返す（770行）。
  - `tenpaiExpand()` のループ（703–738行）は当巡のツモ和了（`shantenOf(h14) == -1`）のみを加算し、**当巡のロン和了（`(1 - q_tsumo) * q_ron` と `a_ron`）を一切加算していない**。
  - さらに `stay = value(hand, turns - 1)` も `turns - 1 >= 2` の間は再び `tenpaiExpand()` に入るため、`turns == 1` に到達するまで全巡のロン分が欠落する。結果として、**手変わりがある聴牌手の方が `closedForm`（手変わりなしの聴牌手）より EV・和了率が低く評価される逆転現象**が起きる。
  - `test_ev.cpp` の `tenpai sideways` テスト（241–276行）は `neutralParams()`（`ronModel = false`）で走っているため検出できていない。

#### その他のロン数式チェック（問題なし）
- `(1 - q_tsumo)` 条件付け（627–629行）、`0.45` 上限スケーリングで確率・期待点数の両方に同一係数 `scale` を掛ける処理（621–626行）、`ctx_.furiten` 時のロン無効化（594行）、`winScoreRon()` での `tsumo = false` および `paymentsFor(..., false, 0)` 呼び出し（527, 541–542行）はいずれも仕様通り。

### 3. シャンテンバックの公平比較：**問題なし（軽微な注記）**

- **確認箇所**：`ev.cpp` `evaluateDiscardsEv()`（989–1018行）。
- **検証結果**：
  - 資格条件（`minSh <= 1 && turns >= minSh + 4`、ドラ切り除外、`ukeireFastImpl(h13) > bestMinUkeire || hasValuePotential(h13, ctx)`）は設計通り実装されている。
  - 資格あり（`anyBack == true`）の場合、`baseTurns = cmpTurns`（`minSh == 0` なら `min(turns, 9)`、`minSh == 1` なら `min(turns, 6)`）が全打牌候補に適用され、既定の `tierCapShanten1 = 9`, `tierCapShanten2 = 6` と一致するため両群が同一ホライズンで比較される。`anyBack == false` の場合は `baseTurns == turns` となり従来通り。
- **軽微な注記**：`params.tierCapsEnabled == false` かつ `params.enableShantenBack == true` で `turns > 9`（または `> 6`）を渡すと、`tierCapsEnabled` が無効でも `cmpTurns` により `baseTurns` が 9（または 6）に丸められる。また、`tierCapShanten1` を 9 未満に変更したプロファイルでは `0 vs 1` のホライズンが再びズレるため、`cmpTurns` 側も `std::min(turns, params_.tierCapShanten1)` 等に連動させる方が安全。

### 4. 聴牌手変わりの安全性：**問題あり（重大・観点2と同一原因）**

- **確認箇所**：`ev.cpp` `swapOptions()`（646–670行）、`tenpaiExpand()`（685–745行）。
- **検証結果（安全面）**：
  - 再帰は `stay = value(hand, turns - 1)` で `turns` が厳密減少し、スワップ先 `opts[oi].target` は `closedForm(a1, q1, turns - 1)` を直接呼ぶため（724行）、1回のみ展開・循環なしが保証されている。
  - 改善判定は `swapOptions()` で `a1 > a0 || q1 > q0` を拾い、`tenpaiExpand()` で `best = stay` と EV 比較するため（718–727行）、確率だけ上がって EV が下がる手変わりで元手より悪化することはない。
- **問題点**：観点2で指摘した `tenpaiExpand()` の当巡ロン欠落により、`ronModel = true` 時は `stay` 自体がロン欠落状態となり、手変わり候補を持つ聴牌手が不当に過小評価される（`best` の比較自体は壊れていないが、基盤の `tenpaiExpand` の値が `closedForm` を下回り得る）。

### 5. 有界向聴メモの正確性：**問題なし**

- **確認箇所**：`ev.cpp` `shantenFast()`（898–928行）、`packHand()`（17–22行）。
- **検証結果**：
  - `HandKey`（`unsigned __int128`）に全34種 × 3bit = 102bit を過不足なくパックし、スロット参照時に `slot.valid && slot.key == key` で **102bit 全体を比較**しているため、ハッシュ衝突時は必ず上書き再計算となり誤った値は返らない。
  - 13/14枚手の向聴範囲（`-1〜8`）は `int8_t`（`-128〜127`）に完全に収まる。
- **注記（仕様外の将来課題）**：`memo[1 << 18]` は関数内 `static` のため、フェーズ3で自己対戦をマルチスレッド並列化する場合は `thread_local` 化が必要（現在は単一スレッド前提で問題なし）。

### 6. フラット DP キャッシュ：**問題なし**

- **確認箇所**：`ev.cpp` `FlatEvCache`（263–335行）、`Evaluator::value()`（404–412行）。
- **検証結果**：
  - キーは `packHand(hand) * 32 + turns`（107bit）で `turns`（下位5bit）を厳密に含む。
  - `memo_` は `Evaluator` のメンバ変数であり、1回の `evaluateHand` / `evaluateDiscardsEv` 呼び出しごとに固定の `(visible_, ctx_, params_)` で生成・破棄されるため、リーチモードやフリテン等のコンテキストが混ざることはない。
  - 同一 `(visible_, ctx_, params_)` 下で `compute(hand, turns)` は純粋関数のため、深さ優先置換で浅い `turns` を追い出しても再計算コストが変わるだけで計算結果の正確性には影響しない。
- **軽微な注記**：`turns >= 32` が渡されると下位5bitから溢れて別手牌のキーと衝突し得る（実戦の残りツモ数は最大18前後のため通常は発生しないが、`turns <= 31` のアサーションがあるとより安全）。

### 7. Regret ツールの「厳密」設定：**問題なし**

- **確認箇所**：`regret.cpp`（107–114行）。
- **検証結果**：
  - `exact` で `topK = 0`、`tierCapsEnabled = false`、`gamma = 1.0`、`gammaPressure = 1.0`、`ronModel = false`、`enableShantenBack = false` が設定されており、`ev.cpp` 側のバッチA/B近似およびモデル追加項はすべて確実にバイパスされる。
  - なお、`tenpaiExpand()` は `exact` でも有効になるが、これは「1手変わりを含む厳密1人回しモデル」側の一貫した仕様であり、バッチA/Bの近似（Top-K・ティア上限）やモデル変更（$\gamma$・ロン・Rootシャンテンバック）の差分測定という `regret.cpp` の目的と整合している。

### 8. `bot` 側の配線：**問題あり（軽微）**

#### 指摘事項 8-1（仕様と実装の不一致・軽微）：打牌選択 `evaluateDiscardsEv` での `ownDiscards` フリテン未反映
- **該当箇所**：`bot main.cpp` `makeEvCtx()`（93–108行）、`actOnTsumoEv()`（208–211行）。
- **再現条件**：自分が過去に切った牌（`ownDiscards[t] > 0`）を待ちに含む聴牌（または1向聴）で打牌候補を比較するとき。
- **原因と影響**：`makeEvCtx()` は `tempFuriten || riichiFuriten` のみをセットし、`ownDiscards` によるフリテンはリーチ判断ループ（231–236行）でのみ候補手別に再計算している（コメント100–101行で自覚的）。しかしバッチBで `ronModel = true` が既定になったため、`evaluateDiscardsEv()` 内でもフリテン聴牌待ちにロン EV が加算されてしまい、フリテン待ちを非フリテン待ちより過大評価するケースが生じる。

#### 指摘事項 8-2（仕様と実装の不一致・軽微）：リーチ判断時の非聴牌最善手との比較漏れ
- **該当箇所**：`bot main.cpp` `actOnTsumoEv()`（219–258行）。
- **再現条件**：シャンテンバック等により「聴牌を取る打牌のリーチ EV」よりも「1向聴戻しの打牌 EV（`evals.front().ev`）」の方が高い局面。
- **原因と影響**：`bestReachTile` は聴牌となる打牌の中で `ri.ev > dama.ev` かつ最大のものを無条件に採用し、即リーチ宣言してしまう（250行）。`ri.ev > evals.front().ev`（あるいは非聴牌候補の最大 EV）との比較がないため、打牌評価で選んだシャンテンバックをリーチ判断が上書きする可能性がある。

#### その他の配線チェック（問題なし）
- `opponentPressure` の追跡：`oppRiichi`（`reach` イベント）・`oppMelds`（`pon`/`chi`/`daiminkan` のみ加算、`ankan`/`kakan`/`nukidora` で二重加算しない）のカウント、および `start_kyoku` でのリセット（380行）はいずれも適切。
- `tempFuriten`（ツモ時解除、ロン見送り時セット）・`riichiFuriten`（リーチ時見送りセット）・`start_kyoku` リセットも整合している。

### 9. 数値の健全性：**問題なし**

- **確認箇所**：`ev.cpp` `closedForm()`（433–443行）、`winAggregate()`（571–633行）、`compute()`（792–880行）。
- **検証結果**：
  - `closedForm()` は `turns <= 0 || q <= 0.0` で即リターンし、`g == 1.0` の `wp / q` での 0 除算を防止。`g < 1.0` の分母 `1.0 - r` も `q in (0, 1]` かつ `g < 1` より常に `>= 1 - g > 0` となる。
  - `q = q_tsumo + (1 - q_tsumo) * q_ron` は $q_{\text{tsumo}} \in [0, 1],\, q_{\text{ron}} \in [0, 0.45]$ より必ず $[0, 1]$ に収まる。`closedForm` の `wp` も $r = \gamma(1-q) \le 1-q \implies \frac{q}{1-r} \le 1$ により常に $[0, 1]$。
  - `winScore` / `winScoreRon` の `-1.0`（役なし）は `sc >= 0` で弾かれ、`compute()` の `best` 初期値 `{-1.0, -1.0}` も `if (best.ev < 0.0) best = {};` で保護されているため負の EV は発生しない。

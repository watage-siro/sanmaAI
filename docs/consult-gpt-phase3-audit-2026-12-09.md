# 外部監査結果：sanmaAI Defense D1 Phase 3

- 監査日：2026-12-09
- 対象コミット：`31e3c0a..00a7f35`
- 資料：`gemini-phase3-pack.md`（主張文書、48半荘の分割マニフェスト、全差分）
- 方法：静的コードレビュー、提出JSONと生成ヘッダ・マニフェスト・主張文書の照合。元の牌譜、labels.jsonl、リポジトリ全体は未提供のため、学習の再実行・ビルド・テストの独立再現はしていない。
- 判定：**MUST-FIX（Phase 4への接続はいったん保留）**

## 0. 総評

危険度ロジスティックモデルの採用判定自体は妥当である。現行マニフェストで学習・検証のゲームが混入している証拠はなく、損失関数、ベースライン比較、Gold追加の棄却、生成された危険度係数も整合している。C++とPythonのフィクスチャ比較も循環した自己テストではない。

一方、支払いモデルについては、文書の金額表が実際に出荷される生成ヘッダと大幅に異なる。また、本場を除いて裏ドラ倍率を計算したという主張に反し、実装は本場込みの点数に対して倍率を推定している。その倍率を本場抜きの点数表に適用するため、推定対象と適用対象が異なる。

さらに、学習マニフェストには雀魂以外の牌譜が含まれ、本場点の規則が異なる可能性がコード上明示されている。雀魂向け損失推定器の投入前に、この取扱いを確定する必要がある。

モデル全体を破棄する必要はない。危険度モデルの方向性は維持し、データ定義・支払いモデル・監査再現性を修正すべきである。

| 確認項目 | 判定 | 要旨 |
|---|---|---|
| 1. Split hygiene | RISK / BUG（厳格な除外条件） | 現行の学習・検証分離はOK。大会牌譜が全体診断に残り、ルールタグとgroup_idの防御が不足 |
| 2. Structural zeros | OK / RISK | 安全牌の除外、C++のゼロ、リーチ聴牌はOK。北抜きの副露数除外は既存labelerの確認が必要 |
| 3. Adoption gate | OK / BUG（集計単位の説明） | 採用数値は一致。piの「decision level」という説明は実装と異なる |
| 4. Ura estimate | BUG | train限定・ratio-of-sums・リーチだけの倍率適用はOK。ただし本場を引いていない |
| 5. Side effects | OK | 意思決定系への接続なし。labelerの変更はsidecarの追加のみ（バイト一致は報告値） |
| 6. C++/Python agreement | OK / RISK | 22件のPython生成fixtureは妥当。支払いモデルの独立照合はない |
| 追加：支払い表・ルール整合 | BUG | 文書と生成物の不一致、本場規則と暗槓の分類を修正・確認する必要あり |

以下、重要度は P1 = Phase 4前に解決、P2 = 改善・追加検証。監査パックの行番号は参照位置であり、ソースファイル実際の行番号とは異なる。

## 1. SPLIT HYGIENE

### 1.1 現行マニフェストの分割：OK

実際の48行を照合した。

| rules_tag | split | 半荘数 | decision_points合計 |
|---|---|---:|---:|
| ranked | train | 26 | 7,366 |
| ranked | validation | 7 | 2,026 |
| ranked-gold | auxiliary | 6 | 1,308 |
| tournament | excluded | 9 | 3,324 |

`tools/fit_defense.py::main`（パック2827–2890行付近）では `train`、`gold`、`valid` をsplitで分ける。正則化係数の選択はtrain内のみ。foldはreview_id単位で振られているため、現行マニフェストにおいて同一ゲームの候補牌が学習foldと検証foldにまたがらない。

ベースラインA/Bもtrainのみで学習。train_only と train_plus_gold はいずれも同一のvalidを使って評価している。validationによる係数の直接学習は見当たらない。

Goldの採否をvalidationで決めることは事前指定されたモデル選択であり、今回の要件では許容される。ただし、そのvalidationは完全に未使用の最終テストセットではない。

### 1.2 大会牌譜の除外とマニフェスト防御：BUG / RISK（P1）

- 現行マニフェストでは大会9ゲームがexcludedなので、係数学習、CV、採用指標、支払い表、裏ドラ倍率には入らない。
- 一方、`load_pairs()` は除外ゲームも読み込み、`recon_total`、`recon_bad`、`pair_features()` の対象にする。`main()` の `rslots = [p for p in pairs if p["opp_riichi"]]` にも大会牌譜が入る。
- したがって「大会データをeverywhereで除外する」という厳格な要求については不合格。ただし、現状で大会牌譜が係数を汚染したと結論づける根拠はない。
- train/gold/validの抽出はsplitだけを見ている。将来、大会牌譜にtrainという誤ったタグを付けても学習に入る。
- 現行の `group_id == review_id` は全行で成立するが、コードはgroup_idを保存せずreview_idだけで分割する。将来同一groupに複数reviewが入る場合は漏洩を防げない。

修正案：

1. `(rules_tag, split)` の許容組合せを厳密に検証し、異常時はfail closed。group_idのsplit跨ぎ、review_idの重複、sidecarキーの重複も検査する。
2. モデル用pairはranked/train、ranked/validation、ranked-gold/auxiliaryのみに限定する。大会を含むlabeler全体の再構築診断は、モデル診断と明確に分離して出す。
3. CVはgroup_id単位で作成する。
4. 大会牌譜の内容を置換してもモデル係数・採用指標が変わらない回帰テストを追加する。

### 1.3 雀魂以外の学習牌譜：RISK（支払いについてはP1）

マニフェストのranked/train 26ゲームは一律に雀魂玉の間ではない。

- 雀魂：24ゲーム
- 天鳳：1ゲーム（`81ced4b28eb6de9c`）
- unknown：1ゲーム（`6c7c2bfab0f08b45`）

よって主張文書の「one player's Jade-room games」「same room, same account」は少なくとも全26ゲームについては確認できない。これは現行の指定されたtrain条件自体への違反ではない。しかしプラットフォーム差、牌譜変換時の点数ルール、対戦者層の差を無視できない。

支払いについては第4節で別途扱う。危険度学習についても、26ゲーム版と雀魂限定24ゲーム版を感度分析し、正確なデータ構成を明記すること。

## 2. STRUCTURAL ZEROS

### 2.1 正確に安全な牌とリーチ聴牌：OK

- `r_mask = lambda p: p["tenpai"] and not p["safe"]` がCVと本学習の双方で使われる。
- Pythonの `p_fn` および両ベースラインはsafeなら0を返す。
- `engine/defense.cpp::dealInProb` は `exactlySafeAgainst(opp, tileType)` がtrueなら、特徴計算前に0を返す。
- PythonとC++のpiはともにaccepted-riichiなら1.0。
- `testModelStructural()` は現物、リーチ後通過牌、リーチ聴牌1、非安全牌の正値を検査している。

なお、現物とリーチ後通過の定義そのものは既存のexactlySafeAgainstとPublicTracker側に依存する。差分に関数本体は含まれないため、既存コードの数学的完全性までは今回証明できない。

### 2.2 北抜きの副露数除外：RISK（P1の確認ゲート）

C++は `opp.meldCount`、Pythonは `len(opp["melds"])` を使う。北抜き回数は別途sidecarのnukiに保持される。

しかし、labelerが既存の `opp["melds"]` に北抜きを入れないこと、trackerが北抜きでmeldCountを増やさないことは、その箇所のソースがこの差分にないため独立に確証できない。北抜きが混入していると断定するものではない。

必要な回帰テスト：

- 同一のremainingDraws、oppDraws、リーチ状態、副露数で、北抜き回数だけを変更してもpiが同じ。
- ポン・大明槓・暗槓はメンツ数を1増やし、加槓は増やさない。北抜きは増やさない。
- labelerの各decision/opponentについて `len(opp["melds"]) == tracker.meldCount` を独立に確認。
- 全学習・検証データで `safe && legal_ron` が0件、`legal_ron && !tenpai` が0件、accepted-riichiかつnot-tenpaiが0件であることをassertする。

## 3. HONESTY OF THE ADOPTION GATE

### 3.1 指標、採用判定、係数：OK

`evaluate_probs()` の教師値はlegal_ron（0/1）、予測値はp。Brierは全候補pairの二乗誤差平均、log-lossは自然対数によるbinary cross entropy。確率のクリップは1e-9から1-1e-9であり、0や1の扱いを安定させる標準的な処理。

Brier/log-lossを小さくする方向も、Gold採用に両指標の厳密な改善を要求する条件も正しい。

JSONの数値を独立に読み取った結果：

| モデル | Brier | Log-loss |
|---|---:|---:|
| train_only | 0.013439401233 | 0.053632738906 |
| train_plus_gold | 0.013449446922 | 0.053761466457 |
| baseline_B | 0.013532651122 | 0.055041969731 |
| baseline_A | 0.014799928373 | 0.076552893209 |

全モデルのvalidation calibrationのn合計は50,376。実打牌限定のn=4,052もマニフェストの2,026 decision × 2 opponentと一致する。

- fittedはA/Bの両方を両指標で上回る。
- Gold追加は両指標で微悪化する。
- JSONはadopted_model=train_only、gold_helps=false。
- 生成ヘッダはFittedLogistic、pi/r係数はJSONと一致。

よって、**現在報告されている危険度モデルの採用ゲートを否定する理由はない**。Brierの改善絶対値は約0.00009325（B比約0.69%）、log-lossは約2.56%。この差が打牌性能を改善するという証明ではないが、指定されたPhase 3のゲートには合格している。

### 3.2 piのサンプル単位が文書と異なる：BUG（P1）

主張文書にはpiを「non-riichi opponent slots」「at decision level」として182,762 train pairsと記載しているが、実際の `fit_danger()`、`cv_lambda()`、`stage_metrics()` と `fit_baseline_b()` は候補牌ごとのpairをそのまま使用する。

同一decision・同一opponentのpi設計行列と聴牌ラベルは候補牌間で共通である。例えば合法候補が14個なら、その相手の聴牌ラベルは14回寄与する。

- trainのdecisionは7,366なので、decision×opponentは最大14,732。非リーチ限定ならさらに少ない。
- JSONの182,762は全学習候補×相手のpair件数で、非リーチdecision slotの件数ではない。
- validationのpi n=46,011も候補牌による複製を含む。一意なdecision×opponentは全体でも4,052。

これは情報漏洩でも、combined p指標の計算ミスでもない。combined pの候補牌単位の目的を重視するなら、この重み付けには合理性がある。ただし「局面単位の聴牌率を学習した」とする説明や独立サンプル数の解釈は誤りで、リーチ後の自家の強制打牌など候補数の少ない状態を相対的に軽く扱う。

推奨：明示的にdecision_idをpairに保持し、(review_id, decision_id, opp_seat)で重複排除したpi学習/CVおよびbaseline Bのpiを再比較する。原方式を維持する場合は「候補牌数で重み付けされたpi」と仕様を明記し、固有slot数と重み付きpair数を両方報告する。いずれにせよ同じ版のモデルを全指標・ヘッダ・fixtureで再生成すること。

### 3.3 統計的な強さの限界：RISK（P2）

validationは50,376 pairだが、独立したゲームは7つに過ぎない。候補牌・相手・巡目が同じゲーム内で相関している。pair数を独立標本数と扱わず、ゲーム単位のpaired bootstrapやゲームごとのBrier/log-loss差を報告するのが適切。

教師のlegal_ronは「ロン可能」であって実際の放銃頻度とは厳密に同じではない（見逃し等は別）。Phase 4では、期待損失の近似として使うことを明示する。

また全候補pairのdatasetを生成しているため、文書の「candidate distribution is human-chosen tiles」は不正確。人間が形成した手牌・到達局面・候補集合に分布の偏りがあるのであり、実打牌だけで学習しているわけではない。

## 4. URA ESTIMATE / PAYMENT

### 4.1 裏ドラ倍率の抽出範囲と倍率適用：部分的OK

`ura_uplift()` は読み込む牌譜も集計するpairもranked/trainに限定している。actual、legal_ron、opponent riichi等の条件も実装されている。

`sum_paid / sum_label` を採用しているので、mean-of-ratiosとの取り違えはない。JSONに残っている結果も主張の丸め値と一致する。

- リーチ46件：ratio-of-sums = 1.2509840240796481
- リーチ46件：mean-of-ratios = 1.2822728626090951
- 非リーチ56件：両方1.0

`fit_payment()` はstate==2のみに倍率を掛ける。生成ヘッダには既に倍率が適用済みで、C++の `expectedRonPayment()` は再度倍率を掛けない。二重適用はない。

### 4.2 裏ドラ倍率の本場除去が未実装：BUG（P1）

根拠：`tools/fit_defense.py::ura_uplift`（パック2682–2738行）、`fit_payment`（2758行以降）。

```python
paid = scan(p)
r = paid / p["ron_points"]
sum_paid += paid
sum_label += p["ron_points"]
```

scanは `-e["deltas"][discarder]` をそのまま返しており、ここに本場除去処理は存在しない。一方、支払い表の学習は `ron_points - 200 * honba` という本場抜き値へ倍率を適用し、C++は最後に本場を足している。

観測された実際の支払いをA、裏ドラなしのラベル支払いをB、本場分をHとすると、現在の倍率は

```
rho_current = Σ A / Σ B
rho_base    = Σ (A - H) / Σ (B - H)
```

で一致しない。例えば、B=8,200、A=12,200、H=200なら、現行は1.4878、意図された倍率は1.5。非リーチでA=Bなら両方式で1.0になるので、非リーチ対照群が1.000であることはこの不整合を検出できない。

修正：

- 対象牌譜の正しいhonba_rateを使い、両方から同じ本場額を除いて集計する。
- `paid_base`、`label_base` の正値、合計値、試料数、除外理由、プラットフォーム別件数を記録。
- 本場0、本場ありの合成レコードでratio-of-sumsを検査。非リーチ1.0の対照検査も継続。
- リーチupliftが非有限値・空データの場合はエラーにする。
- rho、payment table、生成ヘッダ、文書を一括再生成する。修正後の値が1.2510と同じとは仮定しないこと。

### 4.3 支払い表が文書と出荷物で食い違う：BUG（P1）

主張文書§5、JSONの `payment.table_base_plus_ura`、`engine/defense_params.h::kDefensePaymentBase` を比較した。

| 相手 | 状態 | 文書の band 0 / 1 / 2+ | JSON・C++の実値（丸め） |
|---|---|---|---|
| 子 | ダマ | 7459 / 6653 / 8024 | 6860 / 7355 / 7990 |
| 子 | 副露あり | 5004 / 6210 / 7473 | 5047 / 5881 / 7500 |
| 子 | リーチ | 9482 / 10047 / 11496 | 6606 / 9534 / 9336 |
| 親 | ダマ | 8681 / 10374 / 11686 | 11104 / 10997 / 11238 |
| 親 | 副露あり | 8429 / 9237 / 11653 | 5618 / 9095 / 9098 |
| 親 | リーチ | 13533 / 13073 / 13761 | 13202 / 8891 / 13490 |

18セルすべてが丸め誤差の範囲を超えて違う。例：親リーチband 1は文書13,073点、実装8,890.57点で約4,182点差。

JSONと生成ヘッダの一致は確認した。一方、bucket_countsの総数3,173、global mean 8,680.523は文書と一致している。したがって、文書が旧版等を参照した可能性はあるが、差分だけからどちらの金額表が元データに対して正しいかまでは確定できない。

正しい本場処理などを修正してから再学習し、出荷物と文書を同一結果から生成すること。手で表を調整したり、文書の値にヘッダを合わせたりしてはならない。

### 4.4 本場レートと異プラットフォーム混在：BUG / RISK（P1）

`defense_labels.cpp` のmain差分には、honbaRateを `? 1000 : 200` とする分岐が残っている。条件式の全体は差分にないため各牌譜への適用結果は直接確認できない。しかし学習には天鳳・unknownが含まれ、`fit_payment()` は全件で200点固定を引いている。

もし1000点/本場の牌譜から200点/本場しか引かなければ、本場hの1行につき800h点が基礎点に残留する。これはh>0の該当positive pairに対する系統誤差である。現在何件に影響したかは元データなしでは不明。

対策は次のいずれか。

- 支払いモデルと裏ドラ推定を雀魂のルールが確定したtrain牌譜に限定する（推奨。ただし26ゲームという記述を更新）。
- またはlabel/manifestにhonba_rate・rule_idを明示し、正しい基礎点へ変換できる牌譜だけ採用する。その他の点数規則の差も点検する。

C++評価器はあくまで雀魂用として200点/本場の加算を維持できる。

### 4.5 暗槓と門前ダマの分類：BUG / RISK（P1）

`opp_state()` はリーチでない場合 `opp_melds > 0` だけでopenと判定する。piのmeldCountでは暗槓も1とする定義であるため、暗槓だけを行った門前手もopenバケツに入る。

ヘッダのstate 0はdama (closed, no riichi)、state 1はopenと記載されている。これが本当に門前/副露を区別する意図ならコードは不正確。暗槓しかない手がダマでロン可能な状況は存在する。

対策：meld_count（進行度）とは別にis_open/menzen情報を取り出し、支払い状態はriichi優先、その次にis_openで決定する。意図的に暗槓も含む「メンツあり・非リーチ」を分類とするなら、openという名称と定義を変更しC++呼出側も同じ分類に統一する。暗槓、ポン、加槓、北抜きの回帰テストを追加する。

### 4.6 実ロン照合の精度と支払いの汎化：RISK（P2）

- `scan()` はevent_index+1から最大10イベントを進み、actor/targetでhoraを照合する。対応する実打牌イベントを明示的に検証せず、未照合ケースは黙ってskipする。現データで誤照合したという証拠はない。
- ポン後打牌、リーチ宣言打牌、ダブロン、実ログのdelta解釈、二重actual、honba・供託扱いを対象に独立照合テストを追加する。未照合の実ロンをゲーム別に集計し、46+56件になる根拠を監査可能にする。
- 支払い表はtrainの条件付き平均を平滑化したものだが、validationの支払い予測誤差は提出されていない。Phase 4のL = ΣpCでは、Cの精度も重要。validationのpositive pairを用いたMAE、平均予測/実測、親子・リーチ状態別の較正、および実ロンの点数照合を追加する。
- publicDoraCountは全公開牌に含まれるドラ種類のコピー数であり、相手が持つドラの推定数ではない。同種の複数表示牌はsetで重複排除される。Python/C++は一致しているので現在の特徴定義に対するバグではないが、「実得点上のドラ枚数」と混同しないこと。
- 0件セルは親平均に収縮する。薄いバケツの金額を強い統計的根拠がある値として扱わないこと。

## 5. SIDE EFFECTS：OK

変更対象はdocs、defense.cpp/h、生成パラメータ、テスト、fitスクリプトと結果JSON、defense_labels.cppのみ。bot、sim、EV、discard選択器への呼び出し追加は差分にない。したがってPhase 3が未接続のモデル実装だけという主張は、提出差分に照らして妥当。

labelerはrow出力ロジックを変えず、同じ決定時点でpub/self/nukiを文字列化し、既存rowBufferのflush時に別ファイルへ出す。features出力のopen確認と引数追加以外にラベル計算を変更する差分は見当たらない。

ただしlabels MD5、manifestバイト一致、全テスト、fuzz、evcorpusのbitwise一致は開発側の報告値であり独立再現していない。sidecarの整合性については `recon_bad==0` の証拠は提出JSONにあるが、候補牌のunseenという限定された一致チェックである。

Phase 4接続前に、pubを物理的な公開牌の集合として重複なしで数える契約も明文化すること。鳴かれた捨て牌が河履歴と副露牌リストの両方にある場合でも1枚とする。これは既存実装への指摘ではなく、呼出側を実装する際の重要な契約である。

## 6. C++ / PYTHON AGREEMENT：OK / RISK

`emit_fixtures()` がvalidationの生入力（pub、自家手牌、相手河、通過牌、リーチ、メンツ数、巡目等）からPythonのpi/r/pを計算し、22件をヘッダへ出力する。

`testModelFixtures()` は生入力からC++の特徴計算と推論を実行し、Pythonの値に対して誤差1e-6で比較する。C++の計算結果をC++の定数から作って自己照合しているわけではない。suji、kabe、tile class、pi正規化の実装もソース照合で一致する。

追加改善（P2）：

- `std::fabs(NaN - expected) > tolerance` はfalseになり得るため、pi/r/pのisfiniteと[0,1]を明示検査する。
- fixtureの「kabe no-chance suited」は実際には9m（tile 8）を拾っているため、筒子/索子で全両面・辺張経路が壁で消えるケースを別途追加する。
- 北抜き、暗槓、加槓、赤牌、公開牌の重複、同種ドラ表示、複数本場、dealer state、非安全牌の確率を検査する。
- paymentのhonbaテストは期待値を同じC++生成表から取っているため、加算ロジックは検査できるが、Pythonの学習済み支払い表との独立照合にはならない。Python側の期待支払いを含むfixtureを追加する。
- `fit_logistic()` は `minimize()` のsuccess/statusを確認せず `res.x` を返す。失敗時をfail closedにし、収束状態・反復回数・有限性をJSONへ残す。
- 現行のunseen単調性とsuji/kabe順序は満たされているが、将来の再fitで係数が逆転する可能性がある。主張する順序を全てテストするか、必要な制約をCV・本学習で統一する。現状、unseen係数のみ負になったら本学習で制約付き再fitする構造である。

## 7. Phase 4への引き継ぎ判断

現時点で危険度の採用ゲートに大きな計算ミスは見つからなかった。Phase 4の設計を並行して進めることは可能だが、点数・確率の安全契約と以下の必須修正を満たすまでは統合済みのモデルとして性能評価しないこと。

再提出には、修正diff、変更後のmanifest（使用プールが変わる場合）、結果JSON、生成パラメータ、fixture、各必須修正の検証結果を添付する。元の生牌譜を全て共有できない場合でも、集計中間値と合成テストを提示することで監査可能性を上げられる。

MUST-FIX
1. **本場込みのura倍率推定を修正**：本場抜きの実支払いと本場抜きラベルのratio-of-sumsを採用し、合計値・対照群・本場ありテストを提示する。
2. **支払い表の不一致を解消**：文書の18セルとJSON/C++の値を、正しい再学習結果から一括生成して一致させる。
3. **点数ルールを確定**：天鳳・unknown牌譜のhonba_rateとルール適合性を確認し、雀魂向け支払い表の学習から不適合牌譜を除外するか正規化する。trainの実際の構成を文書に反映する。
4. **piの学習単位を確定**：一意なdecision×opponentへの変更、または候補数重み付き学習の明示と固有slot件数の報告を行い、CV・baseline B・pi診断を統一する。
5. **split防御を強化**：許容rules_tag/split、group_id単位の分離、モデル診断からのtournament除外を保証する。全コーパスのlabeler診断は別枠にする。
6. **メンツ数・門前状態・安全性の契約を確認**：北抜きがpiのmeldCountに混入しないことをtracker/label双方で検査し、支払いの暗槓分類を仕様に合わせる。safe/tenpai/riichiの教師ラベル不変条件をassertする。
7. **再生成と再監査**：修正後の学習・採用ゲート・支払い較正・Python/C++ fixture比較・既存テストを再実行し、生成物と文書の整合を提示する。

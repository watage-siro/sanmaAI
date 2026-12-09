# sanmaAI Defense D1 Phase 3 — 外部再監査

- 日付：2026-12-09
- 対象：修正差分 `00a7f35..9534376`
- 資料：`gpt-phase3-reaudit-pack.md`（改訂文書、manifest、closure diff）
- 方法：静的レビューのみ。元牌譜・全ラベル・リポジトリ全体は未提供。学習、ビルド、テストは独立実行していない。以下の行番号は提出パック上の位置、関数名は実ソース上の参照先。
- 判定の対象：前回の必須7項目およびCodexの追加1項目。現行の生成物の正しさと、将来の再生成経路の正しさを区別する。

## 0. 結論

前回指摘した本場込みの裏ドラ倍率、18セルの支払い表の不一致、雀魂以外の支払いデータ混在、πのサンプル単位、暗槓の分類について、主要な実装修正は成立している。現行の採用モデル `fitted_slots26` を破棄したり、危険度モデルを再設計したりする必要はない。

ただし、再生成処理のbaseline Bフォールバックに具体的な不整合が残っている。また、前回要求したlabeler側のメンツ数の直接照合と、支払いモデルのvalidation評価が未提出である。これらを修正・提示すればPhase 3を閉じられる見込みである。

| 前回項目 | 判定 | 根拠の要約 |
|---|---|---|
| 1. 裏ドラ倍率 | CLOSED | 本場除去後のratio-of-sums、対象限定、アンカー、合成テスト |
| 2. 支払い表 | CLOSED | 現行18セルすべて一致、同一fit由来の生成 |
| 3. データプール・ルール | CLOSED | 支払い24件限定、危険度26件の採用条件と結果が整合 |
| 4. πの学習単位 | CLOSED | 一意slotのCV・本学習・評価・両baseline B比較 |
| 5. splitの防御 | CLOSED | allowlist、group CV、モデル診断の大会除外 |
| 6. 門前状態・メンツ数・不変条件 | PARTIALLY | 開閉分類とtracker修正は成立、labelerとの直接照合が未提示 |
| 7. 一括再生成・検証 | PARTIALLY | 現行生成物は一致、fallbackの不整合と支払いvalidation未実施 |
| 8. Codex Gold採用ルールの記述 | CLOSED | 事前記録と実装ルールを区別、最終形式で再評価 |

## 1. Ura estimand — CLOSED

根拠：`tools/fit_defense.py::load_log_events`、`scan_actual_payment`、`ura_uplift`、`selftest`（パック4374–4590、5570–5635行付近）、JSON差分2990–3055行付近。

- `compute_results` は `train_ms` のみを `ura_uplift` に渡す。
- `h = honba_rate * honba` とし、実支払いとラベル点の双方から同じhを差し引いた後、それぞれの総和を除算する。推定対象と適用対象が一致した。
- 提出値：リーチ42件、501900 / 396300 = 1.2664647993943983。ヘッダの `kDefenseUraUplift` と一致。非リーチ50件は328900 / 328900 = 1.0。未照合・非正値除外ともに報告値0。
- 本場込み倍率1.2632759910は比較値としてのみ残り、採用値と取り違えていない。
- メタ行を除くイベント列を用い、event_indexの範囲、dahai、actor、tileを検証してからhoraを探索する。前回の暗黙の1行オフセット依存は解消された。
- 合成テストはrate=200/honba=2、rate=1000/honba=1の二例を含む。25500 / 17000 = 1.5をassertし、非リーチ対照と誤ったevent_indexも検査する。

残存する非ブロッキング改善：未照合は「実打牌がロン可能でも実際には見逃された」ケースを含み得るので無条件にゼロを要求してはならない。一方、元hora列から実ロン件数を独立集計した照合、赤牌同一性を含むアンカー検査、ダブロン・供託付き合成例は今後有益。非リーチの合計比1.0だけでは個々の誤差相殺を排除できないが、今回の修正を否定する根拠はない。

## 2. Payment table consistency — CLOSED

根拠：`main`、`emit_params`、`render_blocks`、`splice_doc`、生成ヘッダ差分1535–1618行、JSON3088–3139行。

現行の18セルを改訂文書、JSON、C++ヘッダで照合した。JSONとヘッダは数値が一致し、文書は同じ値を整数丸めしている。

| 相手 | 状態 | dora band 0 / 1 / 2+（整数丸め） |
|---|---|---|
| 子 | ダマ | 6861 / 7356 / 7990 |
| 子 | 副露 | 5156 / 5211 / 7489 |
| 子 | リーチ | 6694 / 9654 / 9472 |
| 親 | ダマ | 10897 / 11311 / 10986 |
| 親 | 副露 | 5555 / 9061 / 8942 |
| 親 | リーチ | 14002 / 10903 / 14156 |

バケツ数の合計は2989。表は `fit_payment` の結果からJSONとemit stashへ渡され、同一fit内で `emit_params` および `splice_doc(results)` が呼ばれる。正しい生成物に文書を手修正で合わせた構造ではない。

なお、文書のGENマーカー欠損時の動作については項目7の補足を参照。

## 3. Pool/rules — CLOSED

根拠：manifest（457–507行）、`validate_manifest`、`load_pairs`、`compute_results`、`fit_payment`（4590行以降）。

- ranked train 26ゲーム：雀魂24、天鳳1（81ced4b28eb6de9c）、unknown1（6c7c2bfab0f08b45）。改訂文書とmanifestは一致する。
- 支払いと裏ドラ倍率は `train_ms` のみから推定される。danger poolやgold採用結果に依存しない。現在の対象24ログのhonba_rateはすべて200。
- labelerがmanifestとsidecarにhonba_rateを出し、fitはmanifestから取得して本場を除去する。両方に値が存在する場合の不一致も検知する。
- dangerの比較は同一π単位および同一validationで行われた。JSONのrelative improvementはBrier 0.0014479436、log-loss 0.0018646093、つまり約0.1448%、0.1865%。両方とも0.5%を下回るため26ゲーム維持は実装ルールどおり。

今回の感度分析は採用ルールには十分。ただし7検証ゲームの僅差から異プラットフォーム差が一般に無害と証明されたわけではない。閾値とπ採用条件の事前登録を示すprogress file本体はパックにないため、事前登録の時系列自体は独立認証できない（結果と実装ルールの整合は確認済み）。

将来の堅牢化として、雀魂rankedのrate=200をassertし、v3 sidecarでhonba_rateが欠損している場合もfail closedにするとよい。現manifestに不適合値はない。

## 4. Pi unit — CLOSED

根拠：`dedup_slots`（4286行付近）、`cv_lambda`、`fit_pi_on`、`stage_metrics`、`fit_baseline_b`、採用ゲート（4833–5032行付近）。

- キーは(review, decision, opp_seat)。重複slotでtenpai、remaining_draws、opp_draws、opp_melds、riichiが不一致なら例外。
- 非リーチtrainは166248候補pair、13367固有slot。validationは46011 pair、3689 slot。双方を明示。
- πのCVも各単位で実施され、rは同じ学習済み係数を使ってπ単位だけを比較している。
- slot版はBrier 0.0134317、log-loss 0.0535695で、pair版0.0134394、0.0536327の双方を改善した。slot採用は正しい。
- baseline Bも双方のπ単位で評価し、fitted modelはbaseline Aおよび両Bを全指標で上回る条件になった。

現行の採用判断はCLOSED。将来fallbackが採用された場合の出力経路には別個の欠陥があるため、項目7で扱う。

## 5. Split hardening — CLOSED

根拠：`validate_manifest`、`load_pairs`、`compute_results`、`selftest`（4161–4286、4700–4755、5636–5672行付近）。

- 許可された(rules_tag, split)の組合せ以外を拒否する。
- 同一review_id・sidecarキーの重複と、同一group_idのsplit跨ぎを拒否する。
- CVはgroup_id単位で5分割する。
- train、gold、validの抽出および全モデル診断のriichi_tenpai_rate、label invariantからtournamentが除外される。corpus-wide unseen再構築は明示されたlabeler診断として残っており、意図どおり。
- 現manifestの48ゲームは26/7/6/9で分離している。tournamentの教師値、特徴の一部、支払い等を変更する回帰テストで、主要係数・採用指標・支払い表・rhoの変化を検出する。8グループPASSとの報告を確認。

注意：文書の「every fitted quantity bit-identical」はテストの厳密な動作より強い。実際は指定した結果キーのPython数値等価比較であり、convergence、全variantの係数、cv、validation_stages_adopted、validation_actual_only_allなどの全出力をバイト比較してはいない。大会由来の係数漏洩はコード上認められないため本項目は閉じるが、文書を「主要出力の数値等価を検査」に改めるか、比較対象を拡大するとよい。また `pair_features` は大会行にも実行されるため、不正な大会特徴が変換を中断し得る。これは係数混入とは別の可用性上の問題である。

## 6. Meld/openness contract — PARTIALLY

根拠：`engine/defense.h::SeatPublicInfo`、`PublicTracker::onCall`、`engine/defense.cpp::paymentStateOf`、`sim_types.h::publicInfoOf`、`defense_labels.cpp`、`defense_oracle.cpp`、`test_defense.cpp::testPaymentState/testNukiNotInPi`（1432–1980、3929–4054行）。

### 確認済み

- 進行度meldCountと門前判定openMeldCountを分離。
- pon/chi/daiminkanは両者を増やす。ankanは前者のみ。kakanは既存ponの変換で両者とも不変。
- C++の支払い状態はリーチ優先、次にopenMeldCount。Pythonはmeld kindによるopp_openで同じ分類となる。
- Pythonの状態分類テスト、C++のtrackerテスト、sim/bot/oracleへの伝播が提示された。oracleもopenMeldCountを独立再計算する。
- nukiのみを変えたときπとpが不変のテストを追加。
- safe && legal_ron、legal_ron && !tenpai、riichi && !tenpaiの3不変条件は実行時に検査し、提出JSONは全0。

### 残存

前回§2.2で明示要求した、**実際にfitが読み込むlabelerの各decision/opponentのmeldリストがtrackerのmeldCountと一致することの直接照合**が未提示である。

`load_pairs` は依然として `opp_melds = len(opp["melds"])` を採用する。`opp_is_open` は未知kindをopenとしないが、未知kindやnukidoraをmeldCountから除く検査にはなっていない。合成の `testNukiNotInPi` はC++モデルのnukiCountへの非依存を確認する一方、実ラベルのmeldリストへの北抜き混入を検出できない。oracleのイベントtracker照合もラベル出力との照合とは別物である。

現行ラベルが誤っているとは断定しない。前回の未確認契約を閉じるには、labelerのdecision snapshot出力時点で各seatの `s.melds.size() == tracker.info().seats[seat].meldCount`、open種類の個数とopenMeldCountの一致をassertするか、同等の独立監査を行い、全対象decisionの比較件数・不一致件数を提示すること。北抜き・暗槓・加槓を含むログを対象にする。fitのmeld kind allowlistチェックも追加するとよい。

## 7. Regeneration — PARTIALLY

### 7.1 現行fitの生成物とゲート

JSON、ヘッダ、fixture、文書は一度のfitで再生成される。現行 `fitted_slots26` の選択、係数、支払い表、裏ドラ倍率は提出数値と整合する。現行のC++/Python fixture比較に明示的な有限性・範囲検査が追加された。最終fitのoptimizer成功状態もJSONにある。

報告されたゲートはmake test全suite、bot 47/47、oracle 48/48、fuzz 2003局・違反0、evcorpus 380/380 bitwise一致、fit selftest 8グループPASS。これらは開発側の報告結果であり、今回の外部監査で独立再実行したものではない。

### 7.2 BUG：baseline B fallbackで採用モデルと出力モデルが食い違う

根拠：`compute_results` のStep 4（4970–5032行付近）、emit stash作成（5165–5183行付近）、`emit_params`、`emit_fixtures`。

採用方針はfitが全baselineに勝たなければlog-loss最小のbaselineを選ぶ。ここで `adopted` は `baseline_b_pairs` または `baseline_b_slots` になり得る。しかし生成に渡す `bb_emit` は次のように選ばれる。

```python
bb_emit = bb_slots if pi_unit == "slots" else bb_pairs
```

これは**baseline B自身の採用単位ではなく、fitted logisticの採用π単位**で選択している。例えばfittedのπ単位がslotsで、baseline_b_pairsが最小log-lossなら、JSONの採用評価はpair版だがヘッダとfixtureはslot版を出力する。逆方向も同様。

`emit_fixtures` も `emit["bb"]` を使用するので、C++とPythonのfixtureが一致してもこの問題を見逃す。両者が同じ誤ったモデルを参照するためである。

修正例：

```python
if adopted == "baseline_b_pairs":
    bb_emit = bb_pairs
elif adopted == "baseline_b_slots":
    bb_emit = bb_slots
else:
    bb_emit = bb_slots if pi_unit == "slots" else bb_pairs
```

あわせてヘッダのbaseline B単位コメントには `bb["pi_unit"]` を使う。fixtureおよび出荷パラメータを、採用指標と同一のbaseline Bへ結び付ける。両方向の不一致ケースを強制した合成回帰テストを追加する。現行のfitted採用に影響を与える必要はない。

関連する軽微な問題：fallback時に `emit_params` がlog-loss最小の任意のfitted variantを選び、JSONの `fitted_variant`、lambdaコメント、adopted_poolと異なる係数を記録し得る。emit stashに `fitted_name` を保持して統一するのが簡潔である。

### 7.3 未実施：支払いvalidation

改訂文書§9は「Payment predictions have not yet been scored on the validation split」と明記する。危険度pの採用ゲートは合格しているが、これはCの精度を証明しない。前回最終MUST-FIX 7には支払い較正が含まれていた。また修正側自身がPhase 4の前提と位置付けている。したがって、再監査ではその部分を未完了とする。

必要なのは新しいモデルや採用閾値の設計ではない。**既存validation 7ゲームを対象に、固定済みの支払い表をそのまま評価し、結果を提示すること。**

- positive legal-ron pairでは裏ドラなしのlabel baseを教師とし、ura補正前の予測表と比較する（本場を両者から除く、または両者に同じ本場を加算）。
- 実ロンについては、実ログの支払いとura補正後の予測を比較する（本場込み/抜きを揃え、供託は除外）。非リーチとリーチ、親と子を分け、件数、予測平均、実測平均、MAEを最低限報告する。
- データの少ない状態は件数を明示し、精度を過大主張しない。validationを使って表やrhoを調整しない。絶対的なMAE合格閾値の後付けは要求しない。
- Pythonから独立した期待支払いをfixtureとして出力し、C++で状態・dora band・honbaを組み合わせた `expectedRonPayment` を比較することは有益。現行の18セル静的照合だけでは推論経路を網羅しないため、Phase 4接続テストに含めたい。

### 7.4 非ブロッキングの生成・検証改善

- `splice_doc` は文書やGENマーカーが欠損した場合にskip/warningだけで進む。自動再生成保証を保つには、必要ブロックの存在・一意性を全出力の書き込み前に検証して異常時に終了することが望ましい。
- optimizerの非収束は例外になる。ただし `res.fun` 自体の有限性は明示検査されず、CVの `_info` は保存されない。「every fit's convergence record」の記述は「最終variantの収束結果」に狭めるかCV分も保存する。
- fixtureの有限性検査はC++のpi/r/pを対象にする。Python側の期待値もisfiniteと範囲を検査すれば、期待値NaNによる比較の穴まで塞げる。
- 現検証セットはπ単位・pool・gold・baselineの選択に使われたので最終未使用testではない。Phase 4の対局性能評価は独立seedおよび可能なら新規ゲームで行う。7ゲームしかない以上、僅差を一般化しない。

## 8. Codex追加項目：Goldルール — CLOSED

根拠：改訂文書§4、`compute_results` Step 3、JSON `gold_decision`。

事前記録の表現は「better-supported; ties to train-only」であり、実装が両指標の厳密改善を採用条件とすることと区別された。最終のranked26/slot πでGoldを再評価してBrier 0.013440対0.013432、log-loss 0.053670対0.053569と両指標で悪化している。Goldを使わずに出荷する判断は妥当。

## 最終判定

現行モデルは前回指摘の主要な数値不整合を解消済みで、危険度モデルの採用を撤回する必要はない。残存修正は限定的であり、Phase 4の設計作業は進めてよいが、以下を閉じるまでPhase 3の正式完了・接続性能評価への移行は保留する。

MUST-FIX
1. **Baseline B fallbackの出力単位を修正**：採用baseline名に従ってbb_emitを選び、ヘッダ・fixture・採用評価を同じモデルに対応させる。pair/slotが逆転するケースの回帰テストを追加する。
2. **Labelerのメンツ数・門前状態を直接照合**：実際のラベル出力に用いるmeldリストとtrackerのmeldCount/openMeldCountをdecision単位で検証し、不一致0を報告する。北抜き・暗槓・加槓を含む。
3. **支払いvalidationを完成**：既存表を固定したまま裏ドラなしpositive pairおよび実ロンを適切な推定対象で評価し、件数・平均予測/実測・MAEを提示する。その後一括再生成と関連ゲートの再実行結果を提出する。

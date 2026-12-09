# sanmaAI Defense D1 Phase 3 — Closure-2 外部再々監査

- 対象コミット：`9534376..31f06e0`
- 監査日：2026-12-09
- 資料：`phase3 re-audit pack 2.md`
- 方法：提出された差分、生成fixture、結果JSON、主張文書の静的レビュー。実コードの実行・ビルド・学習・牌譜の独立再集計は行っていない。

## 0. 総評

前回の3つの必須修正はすべて閉じてよい。今回の変更は、採用済みの危険度・支払いモデルのパラメータを変更せず、モデル選択と出力の整合性、ラベルの契約、支払い推定の検証を補完している。

| 前回の必須項目 | 判定 |
|---|---|
| 1. Baseline B fallback emission | CLOSED |
| 2. Labeler meld audit | CLOSED |
| 3. Payment validation | CLOSED |
| 既存生成物の凍結と再現性の判断 | 妥当 |

## 1. Baseline B fallback emission — CLOSED

根拠：`tools/fit_defense.py::compute_results`、`emit_params`、`emit_fixtures`、`selftest`（パック1498–1637、1766–1876行付近）。

前回の不整合は、fitted logisticのπ単位を基準にbaseline Bの出力形を選んでいたことにある。今回の本番経路では採用されたモデル名を優先している。

- baseline_b_pairs採用時はbb_pairs。
- baseline_b_slots採用時はbb_slots。
- それ以外の場合のみfitted側のπ単位に対応するBを同梱。

このため、JSONの採用判定と生成ヘッダ・fixtureが異なるBを参照する問題は解消された。

また、`fitted_name` をemit stashに格納し、`emit_params` がその係数を直接使用する。以前のように、log-lossだけで別のfitted variantを選び直すことはない。lambdaもそのfitted variantのπ単位から選択する。ヘッダのbaseline B単位コメントもbb自身の単位を参照する。

両方向（fitted slotsに対してB pairs、逆方向）のsentinel付き合成テストは、生成ヘッダのセレクタ、π単位、重みおよびfixtureの予測値を検査する。意図したfitted係数の代わりに別variantの係数が出る問題も検出できる。

**非ブロッキング改善：** selftestは本番のbb選択分岐をテスト内部で再記述してからstashを作っている。そのため将来、本番分岐だけが退行した場合は検出できない可能性がある。共通のselect-emission helperを本番とテストで共有するとさらに堅牢になる。現行本番分岐そのものは静的に正しいため、この点は再オープンしない。

## 2. Labeler meld audit — CLOSED

根拠：`tools/defense_labels.cpp::Replay::emitDecision`、`Stats`、`FileOutcome`、mainのpool別集計（1211–1340行付近）；`tools/fit_defense.py::validate_meld_kinds/load_pairs`（1353–1380行）。

ラベル出力に使用するreplay自身のmeldsと、同一イベント列を受け取るPublicTrackerを、意思決定snapshotで直接照合するようになった。

- リストのsizeとmeldCountを比較。
- 暗槓以外のmeld数とopenMeldCountを比較。
- 不整合を別々のanomalyとして記録。
- fit側ではpon/chi/ankan/daiminkan/kakanのみを許す。nukidoraや未知kindの混入は例外になる。

前回要求した直接比較が追加されており、単にtracker同士が一致することを確認するテストではない。

件数も既存の決定点数と整合する。

| 対象 | decision × opponent | 不一致（報告値） |
|---|---:|---:|
| ranked train | 14,732 | — |
| ranked validation | 4,052 | — |
| ranked-gold | 2,616 | — |
| モデル対象合計 | 21,400 | 0 |
| tournament | 6,648 | — |
| コーパス全体 | 28,048 | 0 |

内訳としてメンツあり4,293件、北抜きあり14,172件。北抜きの混入を実データ上でも広くチェックできている。labels.jsonlのMD5が従来と同一であるとの報告も、監査用比較が既存教師値を変更しない設計と整合する。

差分ではanomaly呼出と不一致集計を確認した。既存のanomaly処理から最終終了コードに至る全実装は差分外なので、失敗終了の独立再現まではしていない。将来、明示的な `meldMismatches != 0` の終了コードテストを追加するとよいが、現在の照合要求は満たしたと判断する。

## 3. Payment validation — CLOSED

根拠：`payment_validation`、`extend_results`、`render_blocks`、結果JSON（1104–1210、1381–1573、1703–1750行）；新規`defense_payment_fixtures.h` と `testPaymentFixtures`（958–1103行）。

### 3.1 推定対象と評価

(a) 全positive legal-ron pairでは、リーチセルの出荷値をrhoで割り、本場抜きラベルと照合する。(b) 実ロンでは出荷表そのものに本場を足し、同じ実打牌に対応するhoraの支払いと照合する。この区別は前回の評価指示に沿っており、検証データでパラメータを変更する経路はない。

| 評価対象 | n | 予測平均 | 実測平均 | MAE | 平均水準の誤差 |
|---|---:|---:|---:|---:|---:|
| legal-ron pair・裏ドラなし基礎点 | 758 | 8,917 | 8,837 | 2,890 | 約+0.9% |
| 実ロン・裏ドラ補正込み | 37 | 9,852 | 7,586 | 3,620 | 約+29.9% |

六つの親子・状態別セルの件数と平均値は文書およびJSONと整合している。実ロン候補の未照合1件も明示された。親ダマは実ロン0件であり、欠測セルに数値を捏造していない。

重要なのは、ここで「支払いモデルが高精度」と認定したわけではないことだ。全候補で平均水準が近いことは好材料だが、セル別では子の副露手を約1,789点過大予測し、子のリーチ基礎点を約918点過小予測する。実ロン平均の約30%過大予測も無視できない。37件の実ロンのみから確定的な補正係数を作ることは推奨しない。妥当な不確実性の記述があり、前回要求した評価そのものは完了したのでCLOSEDとする。

### 3.2 C++ / Python 支払いfixture

新規fixtureは2（親子）×3（状態）×3（ドラband）×4（本場0,1,2,5）=72件。Pythonの凍結済みtableから生成し、C++ヘッダを読み戻して期待値を作る方式ではない。

C++は `expectedRonPayment` の実出力について有限性と絶対誤差1e-9を検査する。現行表の18セルと本場加算を独立に対応付けるという前回の要望を満たしている。ただし、このfixtureは状態判定そのものや確率モデルの実戦性能を測るものではない。

## 4. 浮動小数点の再生成差と凍結方針

**判断：妥当。今回の監査を止める理由にはならない。**

同じ環境で未修正コードと修正コードが同じ出力になる一方、旧環境で生成した係数とは約1e-13相対の差があるという報告は、コード変更による実質的なモデル変更と環境差を切り分けている。絶対的なバイト一致を別環境にまで要求するのは適切でない。ほぼ一定の予測に対するdecile分割のtie順序差にも注意が必要だが、旧生成物を変更せず、今回のvalidationを実際に出荷する凍結済み表から計算したのは合理的である。

ただし環境差の原因と同一環境比較の実行結果は提出側の報告であり、独立に再現してはいない。JSONから取り出した値、既存ヘッダ、追加の支払いfixtureの一致は前回および今回の差分で確認できる。

今後はPython/NumPy/SciPy/BLASのバージョンとスレッド設定、入力ハッシュ、係数・予測の数値許容差、採用判定の不変性を再現性契約に記録するとよい。凍結済みの出荷物のハッシュと、別環境での再学習の数値一致は別の検証とする。

### 非ブロッキングの小規模修正

`extend_results()` で既存JSONを列挙しながらpaymentの直後にpvalを挿入しているが、二回目以降は既存payment_validationキーが後からpvalを上書きし得る。今回の初回挿入結果には影響しない。再評価・再生成の保守性のため、既存キーをskipして常に新しい評価を挿入する形にすることを推奨する。

```python
for k, v in results.items():
    if k == "payment_validation":
        continue
    out[k] = v
    if k == "payment":
        out["payment_validation"] = pval
```

また、scopeに7ゲームと固定記載するより、入力から実際のゲーム数を取得すると今後の再利用に耐える。

## 5. 回帰検証・Phase 3完了の範囲

提出されたClosure-2の実行報告：

- make test：shanten 76、score 122、ev 107、defense 67、bot_tracker 15、sim 107、全通過。
- botテスト47/47。
- oracle 48/48、不一致0。
- fit selftest 11グループ通過。
- ラベルMD5、feature、manifestの不変。
- evcorpusは今回未実行であり、closure-1の380/380 bitwise一致を再実行したとは扱わない。今回の差分にはC++意思決定コードと既存パラメータの変更がないため、再実行省略は受容可能。

上記は開発側の実行報告であって、外部監査で独立実行した結果ではない。

前回の3つの必須項目は閉じた。追加の改善提案は現在の出荷モデルの矛盾や未完了の前回必須事項ではないため、今回の正式な完了を妨げない。認定範囲はPhase 3の学習・生成・検証契約に限る。対局AIとしての強さや実戦性能の認定ではない。

ACCEPTED

# Defense D1 Phase 5 仕様（凍結、2026-12-12）

基点: `0064f40`。計画書 D1-phase5-implementation-plan.md と突き合わせメモ
（phase5-reconciliation-notes.md）のうち、既に完了した北抜きガード再設計
（既定ON）・B1統合を差し引いた残りを本書で凍結する。G1/G2守備ゲートの
実行化はしない（GPT保留、ログ解析のみ）。B2包・B3フリテン・B4王牌は
測定基点競合のため後回し。

## 1. フラグと適用範囲（凍結）

- フェーズ5経路は単一フラグ `phase5`（既定OFF）で切替可能にする。
  sim: `--ev-phase5` / `--ev-no-phase5`（EV席）、bot: `--phase5` /
  `--no-phase5`。測定: `PHASE5=0|1`（measure_chunk.sh）/
  measure.yml の `phase5` 入力。
- `phase5` OFF時は基点 `0064f40` とビット一致（evcorpus、固定seed sim
  行動ログ、bot raw reply）。カウンタ・traceの追加フィールドは
  OFF時の行動・乱数・stdoutプロトコルを変えない。
- フォールバック守備化（§2）は守備ON（`--ev-defense` / `--defense`）
  かつ `phase5` ONのときのみ発動する。守備OFFでは発動しない
  （守備入力を使わないため）。
- 立直中一律実施（§3）は `phase5` ONのとき、守備ON/OFFによらず適用
  する（守備ではなく方策の明示固定のため）。
- L0（HeuristicPlayer）への立直中一律実施は別フラグ
  `--l0-phase5`（sim_run、既定OFF）で切替える。旧L0は凍結維持し、
  「北抜き・槓に対するロン能力なし」という制限を明記する（§4）。
  測定では両アームとも `--l0-phase5` ONとし、対戦相手を両アームで
  同一に保つ（EV席のフェーズ5差分だけを測る）。bot `--heuristic`
  モードにも `--phase5` で同じ一律実施を適用する。
- mainへのマージ・既定ON化は測定判定の報告後に別途決める。
  → 2026-12-12 実施: 182セット diff +7.45pt/半荘、片側95%下限 +3.71、
  速度 p99比 1.011、GPT条件付きACCEPT（条件5点の証拠は
  sanma-ai-fixes/PROGRESS-phase5.md）。bot/sim EV席の `phase5` 既定を ON とし、
  `--no-phase5` / `--ev-no-phase5` / `PHASE5=0` / `phase5=false` を
  ロールバック用に維持。L0 `--l0-phase5` は既定OFFのまま（対照凍結）。

## 2. フォールバック守備化（3経路＋root非有限）

対象経路:
1. SIM高向聴バイパス（`bypassHighShanten && shantenFastGated >= 3`）
2. SIM evals空/例外
3. BOT evals空/例外
4. root非有限（evals非空だが `rootInvalid`。全候補非有限でevals空の
   場合は経路2/3として扱う）

規則（全経路共通、共有関数で実装）:
- 脅威述語（§5）で脅威下、かつ共有LossContextが有効で全合法打牌の
  Lが有効なときのみ、全合法打牌（手牌に実在し合法性APIで合法な牌種
  全体）から L 最小を選ぶ。epsilonなしの完全同値のみ同点とする。
- 同点内では旧heuristic順位（shanten昇順、ukeire降順、
  discardCutKey昇順、牌種昇順）で決める。旧heuristic首位が同点集合
  内にあればそれを返す。国士screen（simのみ。bot旧fallbackには
  ない）は同点集合内でのみ適用する: 旧首位が同点集合外で、同点集合
  内に非blocked候補があれば非blocked内旧順位、なければ同点集合全体
  の旧順位。L最小を破ってscreenを優先しない。
- 脅威なしでは旧fallbackと完全一致。
- 共有LossContext無効、または任意候補のL無効のときはL比較をせず、
  記録付き（degradedカウンタ＋traceに理由）で従来fallbackへ戻る。
  無効なLを0や無限大で埋めない（ゼロ埋め禁止）。部分候補だけから
  L最小を名乗らない。
- root非有限でL最小を使う場合は、旧A0'（有限生存候補に対する旧
  パイプラインの画面首位 `front`）をtraceに `old_a0prime_tile` として
  残す。L最小打牌は立直宣言にはならない（通常打牌として返す）。
- リーチ候補単独の例外は従来どおりその候補のみ除外し、本経路へ
  落とさない（フェーズ4の局所失敗の扱いを維持）。
- ポン後打牌は対象外（EV席はポンしない）。

## 3. 立直中暗槓・引いた北抜きの一律実施

- 立直中（受付済み。botでは宣言中含む）の自ツモで、和了判定の後、
  合法な暗槓（待ち不変、合法性APIの判定どおり引いた牌で4枚目）と
  引いた北の北抜きを一律実施する。手牌に保持していた北は抜かない。
- 両方可能な場合（引いた北で北4枚）は北抜きを優先する。
- 合法条件（残壁、槓回数上限、送り槓禁止、待ち不変）を迂回しない。
  合法性は合法性API（engine/legal.cpp）を正本とする。
- 四槓散了を発火させる暗槓（実施で総槓数4かつ自家4槓でない）の
  扱いは未決。方策は変えず（一律実施のまま）、発火ケースの頻度を
  カウンタで数える。
- 適用範囲は§1のとおり（EV席・bot・L0別フラグ）。

## 4. 対照プレイヤー（北抜き/槓ロン可能）

- 旧L0（HeuristicPlayer）は凍結維持。制限: 北抜き・槓に対する
  ロン能力なし（onKan/onNukiは常にpass）。通常打牌へのロンは取る。
- 対照として `HeuristicRonWindowPlayer` を別導入する: L0と同一だが
  北抜き・槓（暗槓は国士のみ、加槓は通常ロン＋槍槓）の合法ロンを
  常に取る。合法性は合法性APIで判定する。測定の対戦相手には使わず、
  特殊窓fixtureの検証用とする（L1正式評価はフェーズ6）。

## 5. 脅威述語の使用範囲

- フェーズ5脅威述語: 相手が立直受付済み、または副露2つ以上
  （暗槓を含む。meldCount >= 2）。北抜き対象判定でsim/bot一致を
  確認済みの述語であり、本フェーズでフォールバック発動条件にも
  使う（使用範囲の拡大をここに明記する）。
- 既存の診断用 `defenseThreat`（立直受付 or 開いた副露2つ以上、
  暗槓を含まない）はフェーズ4のログ分類専用のまま変更しない。
  両者は暗槓2つ・ポン＋暗槓の局面で異なる。
- 脅威述語は発動条件であり、p/Lの対象を切り取る条件ではない
  （Lは両他家について常に計算する）。

## 6. 観測カウンタ・trace

- 経路別カウンタ: enter / threat / scored（L最小適用）/ degraded
  （LossContext無効等で従来fallback）/ changed（旧fallbackと異なる
  選択）/ tie（同点2件以上）/ all_equal / screen_conflict
  （L最小集合が全てblockedで、より大きいLの非blocked候補が存在）。
- 立直中: ankan実施数 / 北抜き実施数 / 四槓散了発火暗槓数。
- trace（defense trace有効時のみ、JSONL）: 経路、脅威数、旧選択、
  選択、changed、degraded理由、候補別L（無効時はnull）、
  未計算のA/Vはnull（0で埋めない）、root非有限時の旧A0'。
- カウンタはtrace有無によらず取る。ログ有無で方策を変えない。

## 7. 測定設計（事前固定）

- 比較: 同一ブランチ、守備ON固定、`phase5` OFF（フェーズ4守備ON）
  vs ON（フェーズ5守備ON）。両アーム `--l0-phase5` ON、validate ON、
  共通T・共通T上限・北抜き価値モデルは既定ON、EV latency記録ON、
  北抜きログON。
- 新規CRN base_seed=20261216、1セット/chunk。まず67セット点検
  （対応差のsdのみ確認し平均は見ない）→
  N=ceil((2.49*sd/5)^2) を67〜400に丸め、追加dispatchして判定1回。
- 判定: 非劣性 片側95%下限 > -5pt/半荘、速度 p99比（latency
  decisionMs）<= 1.10。優越性は主張しない。
- GitHub Actions（measure.yml）で実行する。

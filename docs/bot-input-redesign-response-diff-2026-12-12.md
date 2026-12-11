# bot 入力再設計の応答差分

変更前は `25b2a09` のバイナリと当時のフィクスチャ。変更後は再設計したバイナリと修正後のフィクスチャ。
`BOT_TEST_RAW_OUT` が出力する全応答の通し行番号（1始まり）を使用。変更前 1,205 行、変更後 1,249 行。
同じシナリオ・起動引数内でイベント種別と席を照合し、山終盤のフィクスチャは席ごとのツモと打牌の出現順で対応付けた。
対応する 1,199 行のうち 1,128 行がバイト一致し、71 行で応答が変わった。

## フィクスチャの変更理由

- スモークの三麻外牌を置き換え、合成ケースに不足していたツモ・打牌を補った。case 4/8 の失敗した応答は変更前後で同一。
- 加槓の前に実在するポンを置いた。case 11/12 は相手が槓牌を4枚持てる手牌に組み替え、case 16 は別の待ち牌を河に置いた。途中ターンにも応答行が増えた。
- 山終盤の埋め合わせは実在する牌の在庫から取り、検証対象の待ちを確保した。ツモ切りや EV 判断に使う公開牌が変わるため、途中打牌の生応答も変わった。

## 対応行で応答が変わった箇所

| シナリオ（実行順） | モード | 旧行 | 新行 | 旧応答 | 新応答 |
| --- | --- | ---: | ---: | --- | --- |
| heuristic_smoke (1) | heuristic | 3 | 3 | `{"actor":0,"pai":"S","tsumogiri":false,"type":"dahai"}` | `{"actor":0,"pai":"1m","tsumogiri":false,"type":"dahai"}` |
| chankan_ron (15) | EV | 115 | 134 | `{"actor":0,"pai":"F","target":1,"type":"hora"}` | `{"actor":0,"pai":"6s","target":1,"type":"hora"}` |
| chankan_only_ron (16) | EV | 118 | 146 | `{"actor":0,"pai":"5s","target":2,"type":"hora"}` | `{"actor":0,"pai":"5sr","target":2,"type":"hora"}` |
| houtei_ron (21) | EV | 161 | 193 | `{"actor":0,"pai":"C","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"9m","tsumogiri":true,"type":"dahai"}` |
| houtei_ron (21) | EV | 167 | 199 | `{"actor":0,"pai":"C","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"2s","tsumogiri":false,"type":"dahai"}` |
| houtei_ron (21) | EV | 173 | 205 | `{"actor":0,"pai":"C","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"3p","tsumogiri":true,"type":"dahai"}` |
| houtei_ron (21) | EV | 179 | 211 | `{"actor":0,"pai":"C","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"4p","tsumogiri":true,"type":"dahai"}` |
| houtei_ron (21) | EV | 185 | 217 | `{"actor":0,"pai":"C","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"5p","tsumogiri":true,"type":"dahai"}` |
| houtei_ron (21) | EV | 191 | 223 | `{"actor":0,"pai":"C","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"3p","tsumogiri":false,"type":"dahai"}` |
| houtei_ron (21) | EV | 197 | 229 | `{"actor":0,"pai":"C","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"7p","tsumogiri":true,"type":"dahai"}` |
| houtei_ron (21) | EV | 203 | 235 | `{"actor":0,"pai":"C","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"8p","tsumogiri":true,"type":"dahai"}` |
| houtei_ron (21) | EV | 209 | 241 | `{"actor":0,"pai":"C","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"9p","tsumogiri":true,"type":"dahai"}` |
| houtei_ron (21) | EV | 215 | 247 | `{"actor":0,"pai":"C","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"1p","tsumogiri":false,"type":"dahai"}` |
| houtei_ron (21) | EV | 221 | 253 | `{"actor":0,"pai":"C","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"1p","tsumogiri":false,"type":"dahai"}` |
| houtei_ron (21) | EV | 227 | 259 | `{"actor":0,"pai":"C","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"3s","tsumogiri":true,"type":"dahai"}` |
| houtei_ron (21) | EV | 233 | 265 | `{"actor":0,"pai":"C","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"4s","tsumogiri":true,"type":"dahai"}` |
| houtei_ron (21) | EV | 239 | 271 | `{"actor":0,"pai":"C","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"6s","tsumogiri":true,"type":"dahai"}` |
| window_furiten_control (23) | EV | 248 | 287 | `{"actor":0,"pai":"9m","tsumogiri":false,"type":"dahai"}` | `{"actor":0,"pai":"4s","target":0,"type":"hora"}` |
| riichi_wall_guard (29) | EV | 560 | 600 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (29) | EV | 578 | 618 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (29) | EV | 584 | 624 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (29) | EV | 590 | 630 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (29) | EV | 596 | 636 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (29) | EV | 602 | 642 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (29) | EV | 608 | 648 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"6p","tsumogiri":true,"type":"dahai"}` |
| riichi_wall_guard (29) | EV | 614 | 654 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (29) | EV | 620 | 660 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (29) | EV | 626 | 666 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (29) | EV | 632 | 672 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"9p","tsumogiri":true,"type":"dahai"}` |
| riichi_wall_guard (29) | EV | 638 | 678 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (29) | EV | 644 | 684 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"type":"reach"}` |
| riichi_wall_guard (29) | EV | 650 | 690 | `{"actor":0,"pai":"2p","tsumogiri":false,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (30) | heuristic | 659 | 699 | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` |
| riichi_wall_guard (30) | heuristic | 665 | 705 | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` |
| riichi_wall_guard (30) | heuristic | 671 | 711 | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` |
| riichi_wall_guard (30) | heuristic | 677 | 717 | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` |
| riichi_wall_guard (30) | heuristic | 749 | 789 | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` | `{"actor":0,"type":"reach"}` |
| riichi_wall_guard (31) | EV | 770 | 812 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (31) | EV | 776 | 818 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (31) | EV | 788 | 830 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (31) | EV | 794 | 836 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (31) | EV | 800 | 842 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (31) | EV | 806 | 848 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (31) | EV | 812 | 854 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (31) | EV | 818 | 860 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (31) | EV | 824 | 866 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"7p","tsumogiri":true,"type":"dahai"}` |
| riichi_wall_guard (31) | EV | 830 | 872 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (31) | EV | 836 | 878 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (31) | EV | 842 | 884 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (31) | EV | 848 | 890 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (31) | EV | 854 | 896 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"type":"reach"}` |
| riichi_wall_guard (32) | heuristic | 871 | 913 | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` |
| riichi_wall_guard (32) | heuristic | 877 | 919 | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` |
| riichi_wall_guard (32) | heuristic | 883 | 925 | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` |
| riichi_wall_guard (32) | heuristic | 889 | 931 | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` |
| riichi_wall_guard (32) | heuristic | 961 | 1003 | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` | `{"actor":0,"type":"reach"}` |
| riichi_wall_guard (33) | EV | 1002 | 1046 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (33) | EV | 1008 | 1052 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (33) | EV | 1014 | 1058 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (33) | EV | 1020 | 1064 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (33) | EV | 1026 | 1070 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (33) | EV | 1032 | 1076 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (33) | EV | 1038 | 1082 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (33) | EV | 1044 | 1088 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"8p","tsumogiri":true,"type":"dahai"}` |
| riichi_wall_guard (33) | EV | 1050 | 1094 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"9p","tsumogiri":true,"type":"dahai"}` |
| riichi_wall_guard (33) | EV | 1056 | 1100 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (33) | EV | 1062 | 1106 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"type":"reach"}` |
| riichi_wall_guard (33) | EV | 1068 | 1112 | `{"actor":0,"pai":"W","tsumogiri":true,"type":"dahai"}` | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` |
| riichi_wall_guard (33) | EV | 1074 | 1118 | `{"actor":0,"pai":"2p","tsumogiri":false,"type":"dahai"}` | `{"actor":0,"type":"reach"}` |
| riichi_wall_guard (34) | heuristic | 1171 | 1215 | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` | `{"actor":0,"type":"reach"}` |
| riichi_wall_guard (34) | heuristic | 1183 | 1227 | `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}` | `{"actor":0,"type":"reach"}` |

## 対応しない行

- 旧入力のみ 6 行。応答が `none` の行は 251, 862–863, 969–970。
  - 250 行（実行順 23） `{"actor":0,"pai":"E","tsumogiri":false,"type":"dahai"}`
- 新入力のみ 50 行。応答が `none` の行は 7, 16, 24–27, 86, 90, 119, 121, 125, 127–130, 132–133, 137–140, 142–145, 149, 153, 157, 161, 277, 281–286, 289, 298–301, 360, 368, 906–907, 1013–1014。
  - 126 行（実行順 15） `{"actor":0,"pai":"6s","target":2,"type":"hora"}`
  - 131 行（実行順 15） `{"actor":0,"type":"reach"}`
  - 141 行（実行順 16） `{"actor":0,"type":"reach"}`

## 検証 HOLD 修正の再比較

- 基準は `508feb4`。修正前後とも同じフィクスチャで
  `BOT_TEST_RAW_OUT` を指定して `make bottest` を実行した。
- 修正前後とも45成功、既知の case 4/8 のみ失敗。case 4の打牌は `E`、
  case 8の打牌は `3p`。
- 生応答は両方とも1,249行、27,354バイト。全行が `cmp` でバイト一致し、
  追加・削除・変更は0行。SHA-256は両方とも
  `918266a5e33ec41486de8c3932bde87f012186fdeffc99dea770ac382d7e2bd3`。
- 河底のみで和了できる合成入力を別途、親13枚と親14枚の両形式で再生した。
  最終打牌に対する `5s` のロンと、共通の入力に対する応答が一致した。

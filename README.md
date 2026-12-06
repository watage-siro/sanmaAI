# sanma-ai

三人麻雀（sanma）AI を作るプロジェクト。目標は雀魂・玉の間で雀豪3相当
以上の強さ。当面はルールベースで組み、mjai プロトコルで対戦できる
bot として育てる。

## Roadmap

1. **engine** — 向聴数・受け入れ計算（完了：v0）
2. **mjai bot** — 門前のみの最小戦略で対戦可能な bot（完了：v0）
3. **期待値・押し引き** — 打点期待値ベースの打牌、危険度評価による
   押し引き判断、副露・北抜き判断の精緻化
4. **順位管理** — 南場・オーラスでの順位点期待値による意思決定
5. **検証基盤** — 極雀レビューとの一致率測定、シミュレーション対戦

## Layout

```
engine/       向聴数・受け入れライブラリ（I/Oなし、再利用可能）
tests/        エンジンのテスト
bot/          mjai bot 本体（main.cpp）とスモークテスト入力
third_party/  nlohmann/json 単一ヘッダ（v3.12.0）
scripts/      スモークテスト等の補助スクリプト
```

## Build

CMake:

```sh
cmake -S . -B build
cmake --build build -j
./build/test_shanten     # エンジンテスト
```

Make でも可:

```sh
make          # build/test_shanten と build/sanma_bot を生成
make test     # エンジンテスト
make smoke    # bot スモークテスト
```

コンパイラは g++（`-std=c++17 -O2 -Wall`）。

## Bot (v0)

標準入出力で mjai プロトコルを話す。入力は「イベント配列の JSON」1行
ごとに、出力はアクション JSON 1行（打つ必要がない場合は
`{"type":"none"}`）。

v0 の戦略（門前のみ・三麻）:

- ツモ和了可能なら常に和了（門前ツモは常時役あり）
- 北を持っていたら常に北抜き
- 聴牌で待ちの残り枚数が2枚以上なら立直（宣言牌は聴牌を保つ最良打牌）
- それ以外はエンジンの評価（向聴数が最小、同点なら受け入れ最大）で打牌
- 他家の打牌には立直中のみロン、それ以外はスルー。ポン・チー・カンなし

手動で試す:

```sh
./build/sanma_bot < bot/smoke_input.jsonl
```

`bot/smoke_input.jsonl` は start_game → start_kyoku（固定の13枚）→
自摸 の短い列で、最後の行に対して bot が dahai を返す。

## References

- [Cryolite/nyanten](https://github.com/Cryolite/nyanten) — 高速向聴数
  計算ライブラリ（MIT）。テーブル駆動方式の参考。
- [nekobean/mahjong-cpp](https://github.com/nekobean/mahjong-cpp) —
  向聴数・点数計算・期待値計算ライブラリ（GPLv3）。アルゴリズムと
  テストデータの参考（コード・データの複製はしていない）。

両ライブラリの調査結果・自前エンジンとの照合結果は
[docs/references.md](docs/references.md) にまとめた。

## TODO / 簡略化している点

- ロンのフリテン未チェック
- 立直後はツモ切りのみ（北抜き・暗槓は未対応）
- 打牌評価は向聴数と受け入れ枚数のみ（打点・危険度は未考慮）
- 鳴き・副露手の評価なし（常時門前）
- mjai の応答は全入力行に対して1行返す方式（実コントローラ接続時に
  要調整の可能性あり）

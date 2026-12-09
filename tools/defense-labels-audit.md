<!-- Final corpus audit report, defense_labels run over all 48 logs (2026-12-09).
     Regenerate: make build/defense_labels && ./build/defense_labels ../gokujan/logs ../gokujan/corpus-index.csv <out-dir> -->

# defense_labels audit report

files: 48  kyokus: 441
per-pool headline counts:
  pool ranked       games 33, kyokus 298, decisions 9392, tenpai-opp decisions 3087 (32.9%), threat 2155 (22.9%), rows 116569, label positives 3931, ron records 140
  pool ranked-gold  games 6, kyokus 40, decisions 1308, tenpai-opp decisions 464 (35.5%), threat 314 (24.0%), rows 16172, label positives 547, ron records 19
  pool tournament   games 9, kyokus 103, decisions 3324, tenpai-opp decisions 1166 (35.1%), threat 874 (26.3%), rows 40388, label positives 1572, ron records 41
decision points (all seats): 14024
candidate rows: 173129
decision points with >= 1 tenpai opponent: 4717 (33.6%)
decision x opponent slots: 28048, tenpai slots: 5519 (19.7%)
decisions under threat (opp riichi accepted or >= 2 melds): 3343 (23.8%)
decisions under an accepted opponent riichi: 2533; under a declared (incl. unaccepted) one: 2533
label positives (row x opponent legal ron): 6050 / 346258 (1.75%)
actual ron hora records: 200; ronned decisions: 198; double-ron windows: 1; tsumo hora records: 192
exactly-safe false positives: 0 (gate: 0)
duplicate groups (identical event stream): 0
split: train 26 games / 7366 decisions; validation 7 games / 2026 decisions; auxiliary (ranked-gold) 6 games / 1308 decisions; excluded 9 games / 3324 decisions (ranked pool: 9392 decisions)
anomalies: 5
  ron_payment_mismatch         2
  score_discontinuity          3
  [51edce21829cfbb2 @372] ron_payment_mismatch: winner 1 predicted 7700 recorded 8000 honba=0 pool=0 win=1 han=4 fu=30 yaku=[yakuhai:1,honitsu:2] dora=0 aka=0 nuki=1 hand_nuki=1 indicators=1 ura=0 riichi_ctx=0 ippatsu=0 dealer=0 win_tile=2p inds=[9m->1m] closed=[2p,3p,3p,4p,4p,6p,6p] melds=[pon:W,W,W;pon:8p,8p,8p] adj_bonus=0 nuki_ind_dora=0
  [51edce21829cfbb2 @372] ron_payment_mismatch: discarder 0 predicted -7700 recorded -8000
  [e904d9238e37ecc5 @367] score_discontinuity: seat 0 tracked 2500 recorded 2100
  [e904d9238e37ecc5 @367] score_discontinuity: seat 1 tracked 47100 recorded 46700
  [e904d9238e37ecc5 @367] score_discontinuity: seat 2 tracked 55400 recorded 56200
AUDIT: ANOMALIES PRESENT

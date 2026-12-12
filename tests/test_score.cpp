// Score tests: hand-verified han / fu / payments (Majsoul sanma).
// Prints PASS/FAIL per case and a summary; exit code != 0 on failure.

#include "score.h"

#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_pass = 0, g_fail = 0;

void check(const std::string& name, bool ok, const std::string& detail = "") {
    if (ok) {
        g_pass++;
        std::cout << "PASS " << name << "\n";
    } else {
        g_fail++;
        std::cout << "FAIL " << name << (detail.empty() ? "" : " : " + detail) << "\n";
    }
}

sanma::ScoreContext baseCtx(int seat, int round) {
    sanma::ScoreContext ctx;
    ctx.seatWind = seat;
    ctx.roundWind = round;
    return ctx;
}

sanma::ScoreResult run(std::vector<std::string> closed,
                       std::vector<sanma::Meld> melds,
                       const std::string& win,
                       const sanma::ScoreContext& ctx) {
    return sanma::scoreHand(sanma::countsFromTiles(closed), melds,
                            sanma::tileIndex(win), ctx);
}

int runFu(std::vector<std::string> closed,
          std::vector<sanma::Meld> melds, const std::string& win,
          const sanma::ScoreContext& ctx) {
    return sanma::fuForCompleteHand(sanma::countsFromTiles(closed), melds,
                                    sanma::tileIndex(win), ctx);
}

void expect(const std::string& name, const sanma::ScoreResult& r, int han,
            int fu, int total) {
    const bool ok = r.win && r.han == han && r.fu == fu &&
                    r.totalPoints == total;
    check(name, ok,
          "want han=" + std::to_string(han) + " fu=" + std::to_string(fu) +
              " total=" + std::to_string(total) + ", got win=" +
              (r.win ? "1" : "0") + " han=" + std::to_string(r.han) +
              " fu=" + std::to_string(r.fu) +
              " total=" + std::to_string(r.totalPoints));
}

int yakuHan(const sanma::ScoreResult& r, const std::string& name) {
    for (const auto& y : r.yaku) if (y.name == name) return y.han;
    return 0;
}

constexpr int E = 27, S = 28, W = 29;

} // namespace

int main() {
    using namespace sanma;

    // Pinfu shape: 234p 456p 345s 678s + 99s, ryanmen win on 8s.
    // (9s pair keeps it out of tanyao.)
    const std::vector<std::string> pinfuHand = {
        "2p","3p","4p","4p","5p","6p","3s","4s","5s","6s","7s","9s","9s"};

    { // riichi+pinfu ron: 2 han, 20+10 menzen ron = 30 fu, child ron 2000
        auto ctx = baseCtx(S, E); ctx.riichi = 1;
        auto r = run(pinfuHand, {}, "8s", ctx);
        expect("pinfu riichi ron 2han30fu", r, 2, 30, 2000);
        check("pinfu riichi ron payments", r.ronPoints == 2000);
    }
    { // +menzen tsumo: 3 han, pinfu tsumo = 20 fu. B = 20*2^5 = 640,
      // so sanma split is 700 from the non-dealer + 1300 from the
      // dealer = 2000 total (the standard 700/1300 of 4p, minus the
      // absent 4th player's 700).
        auto ctx = baseCtx(S, E); ctx.riichi = 1; ctx.tsumo = true;
        auto r = run(pinfuHand, {}, "8s", ctx);
        expect("pinfu tsumo 3han20fu", r, 3, 20, 2000);
        check("pinfu tsumo payments 700/1300",
              r.tsumoFromNonDealer == 700 && r.tsumoFromDealer == 1300);
    }
    { // same hand: dora ind 2s -> 3s x1; ura ind 8s -> 9s x2.
      // riichi+pinfu + dora 1 + ura 2 = 5 han mangan ron 8000.
        auto ctx = baseCtx(S, E); ctx.riichi = 1;
        ctx.doraIndicators = {19};
        ctx.uraIndicators = {25};
        auto r = run(pinfuHand, {}, "8s", ctx);
        expect("pinfu riichi dora ura ron mangan", r, 5, 30, 8000);
        check("dora incl ura", r.dora == 3);
    }
    { // pinfu tsumo + 2 nukidora: 3+2 = 5 han mangan tsumo,
      // 2000 from the non-dealer + 4000 from the dealer = 6000
        auto ctx = baseCtx(S, E); ctx.riichi = 1; ctx.tsumo = true;
        ctx.nukidora = 2;
        auto r = run(pinfuHand, {}, "8s", ctx);
        expect("pinfu tsumo nukidora2 mangan", r, 5, 20, 6000);
        check("mangan tsumo payments 2000/4000",
              r.tsumoFromNonDealer == 2000 && r.tsumoFromDealer == 4000);
        check("nukidora counted", r.nukidora == 2 && r.dora == 0);
    }

    // Chiitoi: six pairs + single 6s, tanki win on 6s.
    const std::vector<std::string> chitoiHand = {
        "2p","2p","3p","3p","5p","5p","7s","7s","8s","8s","9s","9s","6s"};
    { // riichi+chiitoi ron: 3 han, fixed 25 fu, child ron 3200
        auto ctx = baseCtx(S, E); ctx.riichi = 1;
        auto r = run(chitoiHand, {}, "6s", ctx);
        expect("chiitoi riichi ron 3han25fu", r, 3, 25, 3200);
    }
    { // +tsumo: 4 han 25 fu, B = 25*2^6 = 1600, so 1600 from the
      // non-dealer + 3200 from the dealer = 4800
        auto ctx = baseCtx(S, E); ctx.riichi = 1; ctx.tsumo = true;
        auto r = run(chitoiHand, {}, "6s", ctx);
        expect("chiitoi tsumo 4han25fu", r, 4, 25, 4800);
        check("chiitoi tsumo payments 1600/3200",
              r.tsumoFromNonDealer == 1600 && r.tsumoFromDealer == 3200);
    }

    { // Tanyao dama ron, tanki: tanyao 1 + dora 1 (ind 1s -> 2s x1)
      // + aka 1 (red 5p) = 3 han; fu 20+10 menzen +2 tanki = 32 -> 40;
      // 3han40fu child ron = 5200.
        auto ctx = baseCtx(W, E);
        ctx.redFives = 1;
        ctx.doraIndicators = {18};
        auto r = run({"2p","3p","4p","4p","5p","6p","2s","3s","4s",
                      "6s","7s","8s","5s"}, {}, "5s", ctx);
        expect("tanyao aka dora ron 3han40fu", r, 3, 40, 5200);
        check("tanyao breakdown", r.dora == 1 && r.akadora == 1 &&
              yakuHan(r, "tanyao") == 1);
    }

    // Tanki 8p wait, all sequences: riichi + dora only.
    const std::vector<std::string> tankiHand = {
        "1p","2p","3p","4p","5p","6p","3s","4s","5s","6s","7s","8s","8p"};
    { // indicators 7p/7s/3s -> dora 8p x2 + 8s x1 + 4s x1 = 4;
      // riichi 1 + 4 = 5 han mangan, child ron 8000
        auto ctx = baseCtx(S, E); ctx.riichi = 1;
        ctx.doraIndicators = {15, 24, 20};
        auto r = run(tankiHand, {}, "8p", ctx);
        expect("riichi dora4 ron mangan", r, 5, 40, 8000);
        check("mangan ron payment", r.ronPoints == 8000);
    }
    { // same hand, dealer: mangan ron 12000
        auto ctx = baseCtx(E, E); ctx.riichi = 1;
        ctx.doraIndicators = {15, 24, 20};
        auto r = run(tankiHand, {}, "8p", ctx);
        expect("dealer riichi dora4 ron mangan", r, 5, 40, 12000);
    }
    { // tsumo, dora 3 (ind 7p/7s): riichi+tsumo+3 = 5 han mangan;
      // fu 20 +2 tanki +2 tsumo = 24 -> 30 (ron was 32 -> 40);
      // child tsumo 2000 from the non-dealer + 4000 from the dealer
      // = 6000 (tsumo-son: the 4th player's 2000 share vanishes)
        auto ctx = baseCtx(S, E); ctx.riichi = 1; ctx.tsumo = true;
        ctx.doraIndicators = {15, 24};
        auto r = run(tankiHand, {}, "8p", ctx);
        expect("riichi tsumo dora3 mangan", r, 5, 30, 6000);
        check("mangan tsumo payments 2000/4000",
              r.tsumoFromNonDealer == 2000 && r.tsumoFromDealer == 4000);
    }
    { // same hand, tsumo with dora 4: riichi+tsumo+4 = 6 han haneman;
      // 3000 from the non-dealer + 6000 from the dealer = 9000
        auto ctx = baseCtx(S, E); ctx.riichi = 1; ctx.tsumo = true;
        ctx.doraIndicators = {15, 24, 20};
        auto r = run(tankiHand, {}, "8p", ctx);
        expect("riichi tsumo dora4 haneman", r, 6, 30, 9000);
        check("haneman tsumo payments 3000/6000",
              r.tsumoFromNonDealer == 3000 && r.tsumoFromDealer == 6000);
    }
    { // 40 fu 3 han tsumo, non-dealer: EEE ankou (round wind, seat S)
      // + riichi + tsumo = 3 han; fu 20 +8 ankou +2 tanki +2 tsumo
      // = 32 -> 40. B = 40*2^5 = 1280, so 1300 + 2600 = 3900.
        auto ctx = baseCtx(S, E); ctx.riichi = 1; ctx.tsumo = true;
        auto r = run({"E","E","E","2p","3p","4p","4p","5p","6p",
                      "3s","4s","5s","7s"}, {}, "7s", ctx);
        expect("yakuhai tsumo 3han40fu", r, 3, 40, 3900);
        check("3han40fu tsumo payments 1300/2600",
              r.tsumoFromNonDealer == 1300 && r.tsumoFromDealer == 2600);
    }
    { // dealer mangan tsumo: 4000 all, total 8000
        auto ctx = baseCtx(E, E); ctx.riichi = 1; ctx.tsumo = true;
        ctx.doraIndicators = {15, 24};
        auto r = run(tankiHand, {}, "8p", ctx);
        expect("dealer mangan tsumo", r, 5, 30, 8000);
        check("dealer mangan tsumo 4000 all",
              r.tsumoFromDealer == 4000 && r.tsumoFromNonDealer == 4000);
    }
    { // one more indicator 2p -> dora 3p x1: riichi + 5 = 6 han haneman
        auto ctx = baseCtx(S, E); ctx.riichi = 1;
        ctx.doraIndicators = {15, 24, 20, 10};
        auto r = run(tankiHand, {}, "8p", ctx);
        expect("riichi dora5 ron haneman", r, 6, 40, 12000);
    }

    { // Open honitsu: pon F (yakuhai) + pon 9s + 234s 678s + 55s.
      // yakuhai 1 + honitsu (open) 2 = 3 han; fu 20 + 4 (F pon)
      // + 4 (9s pon) = 28 -> 30; 3han30fu child ron = 3900.
        auto ctx = baseCtx(S, E);
        std::vector<Meld> melds = {
            {MeldKind::Pon, {32, 32, 32}},
            {MeldKind::Pon, {26, 26, 26}},
        };
        auto r = run({"2s","3s","4s","5s","5s","6s","7s"}, melds, "8s", ctx);
        expect("open honitsu yakuhai ron 3han30fu", r, 3, 30, 3900);
        check("honitsu yakuhai yaku",
              yakuHan(r, "yakuhai") == 1 && yakuHan(r, "honitsu") == 2);
    }

    { // Menzen ron: 333p ankou + 456p 234s 678s + 55p, tanki on 5p.
      // riichi + tanyao = 2 han; fu 20+10 menzen +4 ankou +2 tanki
      // = 36 -> 40; 2han40fu child ron = 2600.
        auto ctx = baseCtx(S, E); ctx.riichi = 1;
        auto r = run({"3p","3p","3p","4p","5p","6p","2s","3s","4s",
                      "6s","7s","8s","5p"}, {}, "5p", ctx);
        expect("riichi tanyao ron 2han40fu", r, 2, 40, 2600);
    }

    { // Double wind: EEE ankou, seat E + round E = yakuhai 2.
      // fu 20+10 menzen +8 (closed honor triplet) +2 tanki = 40;
      // dealer ron 2han40fu = 3900.
        auto ctx = baseCtx(E, E);
        auto r = run({"E","E","E","2p","3p","4p","4p","5p","6p",
                      "3s","4s","5s","7s"}, {}, "7s", ctx);
        expect("double wind ron 2han40fu", r, 2, 40, 3900);
        check("double wind yakuhai 2", yakuHan(r, "yakuhai") == 2);
    }

    { // Open all-sequence ron, no riichi: pinfu needs menzen -> no yaku.
        auto ctx = baseCtx(S, E);
        std::vector<Meld> melds = {{MeldKind::Chi, {11, 12, 13}}};
        auto r = run({"6p","7p","8p","2s","3s","4s","6s","7s","8s","9s"},
                     melds, "9s", ctx);
        check("open pinfu shape ron -> no yaku", !r.win);
    }

    // ---- Part B: yakuman patterns ----
    { // v3.0 §5.1: tenhou maximizes the multiplier over all 14 tiles.
        auto ctx = baseCtx(E, E);
        ctx.tsumo = ctx.tenhou = true;
        auto triple = [&](const char* pattern, const ScoreResult& r) {
            expect(pattern, r, 39, 0, 96000);
            check(pattern, r.yakuman == 3 && yakuHan(r, pattern) == 26 &&
                           yakuHan(r, "tenhou") == 13);
        };
        triple("kokushi musou", run({"1m","1m","9m","1p","9p","1s","9s",
                "E","S","W","N","P","F"}, {}, "C", ctx));
        triple("suuankou", run({"3p","3p","3p","5p","5p","5p","7s","7s",
                "7s","9s","9s","5s","5s"}, {}, "9s", ctx));
        triple("chuuren poutou", run({"1p","1p","1p","2p","2p","3p","4p",
                "5p","6p","7p","9p","9p","9p"}, {}, "8p", ctx));
    }
    { // Chiihou keeps the actual draw.
        auto ctx = baseCtx(S, E);
        ctx.tsumo = ctx.chiihou = true;
        auto r = run({"1m","1m","9m","1p","9p","1s","9s","E","S","W",
                      "N","P","F"}, {}, "C", ctx);
        expect("chiihou kokushi single wait", r, 26, 0, 48000);
        check("chiihou fixed draw", r.yakuman == 2 &&
              yakuHan(r, "kokushi musou") == 13 && yakuHan(r, "chiihou") == 13);
    }
    { // Ron completes the fourth wind triplet, so no suuankou.
        auto r = run({"E","E","E","S","S","S","W","W","W","N","N",
                      "P","P"}, {}, "N", baseCtx(S, E));
        expect("daisuushi + tsuuiisou", r, 39, 0, 96000);
        check("three yakuman child ron", r.yakuman == 3 && r.ronPoints == 96000 &&
              yakuHan(r, "daisuushi") == 26 && yakuHan(r, "tsuuiisou") == 13);
    }
    { // Kokushi, non-13-wait ron: closed pair of 1m, C missing.
      // Child ron = 32000.
        auto ctx = baseCtx(S, E);
        auto r = run({"1m","1m","9m","1p","9p","1s","9s","E","S","W",
                      "N","P","F"}, {}, "C", ctx);
        expect("kokushi ron", r, 13, 0, 32000);
        check("kokushi single", r.yakuman == 1 &&
              yakuHan(r, "kokushi musou") == 13);
    }
    { // Kokushi 13-wait tsumo: closed holds all 13 types -> double.
      // Child tsumo: 16000 from the non-dealer + 32000 from the
      // dealer = 48000.
        auto ctx = baseCtx(S, E); ctx.tsumo = true;
        auto r = run({"1m","9m","1p","9p","1s","9s","E","S","W","N",
                      "P","F","C"}, {}, "E", ctx);
        expect("kokushi 13-wait tsumo double", r, 26, 0, 48000);
        check("kokushi 13-wait payments 16000/32000",
              r.tsumoFromNonDealer == 16000 && r.tsumoFromDealer == 32000);
    }
    { // Suuankou tanki ron -> double yakuman 64000.
        auto ctx = baseCtx(S, E);
        auto r = run({"3p","3p","3p","5p","5p","5p","7s","7s","7s",
                      "9s","9s","9s","5s"}, {}, "5s", ctx);
        expect("suuankou tanki ron double", r, 26, 0, 64000);
        check("suuankou tanki yaku", yakuHan(r, "suuankou") == 26);
    }
    { // Suuankou shanpon tsumo -> single yakuman, 8000/16000.
        auto ctx = baseCtx(S, E); ctx.tsumo = true;
        auto r = run({"3p","3p","3p","5p","5p","5p","7s","7s","7s",
                      "9s","9s","5s","5s"}, {}, "9s", ctx);
        expect("suuankou tsumo single", r, 13, 0, 24000);
        check("suuankou tsumo payments 8000/16000",
              r.tsumoFromNonDealer == 8000 && r.tsumoFromDealer == 16000);
    }
    { // Suuankou shape but shanpon RON: the winning triplet counts
      // as open -> sanankou + toitoi only. Fu 20+4+4+4+4(open 999s)
      // +10 menzen ron = 46 -> 50; 4han50fu = mangan 8000.
        auto ctx = baseCtx(S, E);
        auto r = run({"3p","3p","3p","5p","5p","5p","7s","7s","7s",
                      "9s","9s","5s","5s"}, {}, "9s", ctx);
        expect("shanpon ron is sanankou+toitoi mangan", r, 4, 50, 8000);
        check("shanpon ron not yakuman", r.yakuman == 0 &&
              yakuHan(r, "sanankou") == 2 && yakuHan(r, "toitoi") == 2);
    }
    { // Daisuushi (ron on a wind triplet): double yakuman 64000.
        auto ctx = baseCtx(S, E);
        auto r = run({"E","E","E","S","S","S","W","W","W","N","N",
                      "5p","5p"}, {}, "N", ctx);
        expect("daisuushi ron double", r, 26, 0, 64000);
        check("daisuushi yaku", yakuHan(r, "daisuushi") == 26);
    }
    { // Shousuushi: 3 wind triplets + wind pair -> single 32000.
        auto ctx = baseCtx(S, E);
        auto r = run({"E","E","E","S","S","S","W","W","W","2p","3p",
                      "4p","N"}, {}, "N", ctx);
        expect("shousuushi ron", r, 13, 0, 32000);
        check("shousuushi yaku", yakuHan(r, "shousuushi") == 13);
    }
    { // Chuuren, non-pure (closed lacks 8p): single 32000.
        auto ctx = baseCtx(S, E);
        auto r = run({"1p","1p","1p","2p","2p","3p","4p","5p","6p",
                      "7p","9p","9p","9p"}, {}, "8p", ctx);
        expect("chuuren ron single", r, 13, 0, 32000);
        check("chuuren yaku", yakuHan(r, "chuuren poutou") == 13);
    }
    { // Pure chuuren: closed is exactly 1112345678999 -> double.
      // Child tsumo 16000/32000 = 48000.
        auto ctx = baseCtx(S, E); ctx.tsumo = true;
        auto r = run({"1p","1p","1p","2p","3p","4p","5p","6p","7p",
                      "8p","9p","9p","9p"}, {}, "5p", ctx);
        expect("pure chuuren tsumo double", r, 26, 0, 48000);
        check("pure chuuren yaku", yakuHan(r, "chuuren poutou") == 26);
    }
    { // Tsuuiisou ron: all honors -> single 32000 (ron on S triplet
      // is not suuankou: the pair is P, not the winning tile).
        auto ctx = baseCtx(S, E);
        auto r = run({"E","E","E","F","F","F","C","C","C","P","P",
                      "S","S"}, {}, "S", ctx);
        expect("tsuuiisou ron", r, 13, 0, 32000);
        check("tsuuiisou yaku", yakuHan(r, "tsuuiisou") == 13);
    }
    { // Chinroutou ron: all terminals -> single 32000.
        auto ctx = baseCtx(S, E);
        auto r = run({"1m","1m","1m","9m","9m","9m","1p","1p","1p",
                      "9p","9p","9s","9s"}, {}, "9p", ctx);
        expect("chinroutou ron", r, 13, 0, 32000);
        check("chinroutou yaku", yakuHan(r, "chinroutou") == 13);
    }
    { // Daisangen ron: three dragon triplets -> single 32000.
        auto ctx = baseCtx(S, E);
        auto r = run({"P","P","P","F","F","F","C","C","C","3p","4p",
                      "5p","9s"}, {}, "9s", ctx);
        expect("daisangen ron", r, 13, 0, 32000);
        check("daisangen yaku", yakuHan(r, "daisangen") == 13);
    }
    { // Tenhou flag on a normal pinfu tsumo shape (dealer):
      // yakuman, 16000 all = 32000.
        auto ctx = baseCtx(E, E); ctx.tsumo = true; ctx.tenhou = true;
        auto r = run(pinfuHand, {}, "8s", ctx);
        expect("tenhou dealer tsumo", r, 13, 0, 32000);
        check("tenhou yaku", yakuHan(r, "tenhou") == 13);
    }
    { // Suukantsu: four kan melds + pair. Child ron 32000.
        auto ctx = baseCtx(S, E);
        std::vector<Meld> melds = {
            {MeldKind::Ankan, {18, 18, 18, 18}},
            {MeldKind::Ankan, {13, 13, 13, 13}},
            {MeldKind::Daiminkan, {26, 26, 26, 26}},
            {MeldKind::Kakan, {27, 27, 27, 27}},
        };
        auto r = run({"5s"}, melds, "5s", ctx);
        expect("suukantsu ron", r, 13, 0, 32000);
        check("suukantsu yaku", yakuHan(r, "suukantsu") == 13);
    }

    // ---- Part B: remaining regular yaku ----
    { // Honroutou + toitoi + sanankou (3 closed TOH triplets, the
      // 4th completed by ron): 2+2+2 = 6 han. Fu 20 +8+8+8 +4 (open
      // 999s ron triplet) +2 (P pair) +10 menzen ron = 60;
      // 6han60fu = haneman 12000.
        auto ctx = baseCtx(S, E);
        auto r = run({"1m","1m","1m","9p","9p","9p","N","N","N",
                      "9s","9s","P","P"}, {}, "9s", ctx);
        expect("honroutou toitoi sanankou ron haneman", r, 6, 60,
               12000);
        check("honroutou yaku", yakuHan(r, "honroutou") == 2 &&
              yakuHan(r, "toitoi") == 2 &&
              yakuHan(r, "sanankou") == 2);
    }
    { // Sankantsu: ankan 2s + daiminkan 5p + kakan 9s + 345p + EE.
      // Fu 20 +16 (closed simple kan) +8 (open simple kan) +16
      // (open TOH kan) +2 (tanki) = 62 -> 70; 2han70fu ron = 4500.
        auto ctx = baseCtx(S, S);
        std::vector<Meld> melds = {
            {MeldKind::Ankan, {19, 19, 19, 19}},
            {MeldKind::Daiminkan, {13, 13, 13, 13}},
            {MeldKind::Kakan, {26, 26, 26, 26}},
        };
        auto r = run({"3p","4p","5p","E"}, melds, "E", ctx);
        expect("sankantsu ron 2han70fu", r, 2, 70, 4500);
        check("sankantsu yaku", yakuHan(r, "sankantsu") == 2);
    }
    { // Double riichi pinfu ron: daburi 2 + pinfu 1 = 3 han 30 fu.
        auto ctx = baseCtx(S, E); ctx.riichi = 2;
        auto r = run(pinfuHand, {}, "8s", ctx);
        expect("double riichi pinfu ron 3han30fu", r, 3, 30, 3900);
        check("double riichi yaku", yakuHan(r, "double riichi") == 2 &&
              yakuHan(r, "riichi") == 0);
    }

    // ---- Ankou strictness: ron winning triplet counts as open ----
    { // Sanankou tsumo stands: 3 closed triplets + sequence, tanki
      // tsumo. sanankou 2 + menzen tsumo 1 = 3 han; fu 20+4+4+4
      // +2 tanki +2 tsumo = 36 -> 40; child tsumo 1300/2600.
        auto ctx = baseCtx(S, E); ctx.tsumo = true;
        auto r = run({"3p","3p","3p","5p","5p","5p","7s","7s","7s",
                      "2s","3s","4s","9s"}, {}, "9s", ctx);
        expect("sanankou tsumo 3han40fu", r, 3, 40, 3900);
        check("sanankou tsumo yaku", yakuHan(r, "sanankou") == 2);
    }
    { // Sanankou shanpon ron with an open meld: winning triplet is
      // open -> only 2 closed triplets, NO sanankou; toitoi stands.
      // toitoi 2 + yakuhai 1 = 3 han; fu 20+4+4+2 (open 777s) +4
      // (open FFF pon) = 34 -> 40; 3han40fu child ron = 5200.
        auto ctx = baseCtx(S, E);
        std::vector<Meld> melds = {{MeldKind::Pon, {32, 32, 32}}};
        auto r = run({"3p","3p","3p","5p","5p","5p","7s","7s","9s",
                      "9s"}, melds, "7s", ctx);
        expect("shanpon ron no sanankou, toitoi 3han40fu", r, 3, 40,
               5200);
        check("shanpon ron sanankou absent",
              yakuHan(r, "sanankou") == 0 && yakuHan(r, "toitoi") == 2);
    }
    { // Sanankou tanki ron: pair completion adds no closed triplet
      // -> NO sanankou. riichi only, 1 han; fu 20+4+4+2 tanki +10
      // menzen ron = 40; child ron 1300.
        auto ctx = baseCtx(S, E); ctx.riichi = 1;
        auto r = run({"3p","3p","3p","5p","5p","5p","2s","3s","4s",
                      "6s","7s","8s","9s"}, {}, "9s", ctx);
        expect("tanki ron no sanankou 1han40fu", r, 1, 40, 1300);
        check("tanki ron sanankou absent", yakuHan(r, "sanankou") == 0);
    }
    { // Fu: the ron winning triplet is scored as OPEN. FFF pon +
      // 444p ankou + 234p + shanpon 7s/9s, ron on 7s.
      // Fu 20 +4 (closed 444p) +2 (open 777s; closed would give 4
      // -> 32 -> 40 fu) +4 (open FFF) = 30; yakuhai 1 han,
      // 1han30fu child ron = 1000.
        auto ctx = baseCtx(S, E);
        std::vector<Meld> melds = {{MeldKind::Pon, {32, 32, 32}}};
        auto r = run({"4p","4p","4p","2p","3p","4p","7s","7s","9s",
                      "9s"}, melds, "7s", ctx);
        expect("ron triplet fu is open 1han30fu", r, 1, 30, 1000);
    }

    // ---- Part A: paymentsFor sweep vs an independent reference ----
    { // Reference written directly from the formula in score.h
      // (shares no code with the engine implementation).
        auto ref = [](int han, int fu, bool dealer, bool tsumo, int yk) {
            long B;
            if (yk >= 1 || han >= 13) B = 8000L * std::max(yk, 1);
            else if (han >= 11) B = 6000;
            else if (han >= 8) B = 4000;
            else if (han >= 6) B = 3000;
            else if (han == 5) B = 2000;
            else {
                long raw = (long)fu << (han + 2);
                B = raw >= 2000 ? 2000 : raw;
            }
            auto c = [](long x) { return (int)((x + 99) / 100 * 100); };
            Payments p;
            if (!tsumo) {
                p.ron = c(dealer ? 6 * B : 4 * B);
                p.total = p.ron;
            } else if (dealer) {
                int s = c(2 * B);
                p.tsumoFromDealer = p.tsumoFromNonDealer = s;
                p.total = 2 * s;
            } else {
                p.tsumoFromNonDealer = c(B);
                p.tsumoFromDealer = c(2 * B);
                p.total = p.tsumoFromNonDealer + p.tsumoFromDealer;
            }
            return p;
        };
        const int fus[] = {20, 25, 30, 40, 50, 60, 70, 80, 90, 100, 110};
        int cases = 0, bad = 0;
        std::string firstBad;
        for (int han = 1; han <= 13; ++han)
            for (int fu : fus)
                for (int d = 0; d < 2; ++d)
                    for (int t = 0; t < 2; ++t)
                        for (int yk : {0, 1, 2}) {
                            if (yk > 0 && han < 13) continue;
                            cases++;
                            auto got = paymentsFor(han, fu, d, t, yk);
                            auto want = ref(han, fu, d, t, yk);
                            if (got.total != want.total ||
                                got.ron != want.ron ||
                                got.tsumoFromDealer != want.tsumoFromDealer ||
                                got.tsumoFromNonDealer !=
                                    want.tsumoFromNonDealer) {
                                bad++;
                                if (firstBad.empty())
                                    firstBad = "han=" + std::to_string(han) +
                                               " fu=" + std::to_string(fu);
                            }
                        }
        check("payments sweep " + std::to_string(cases) + " cases",
              bad == 0, firstBad);
        // Spot checks against known table values.
        check("spot 3han40fu dealer ron 7700",
              paymentsFor(3, 40, true, false, 0).ron == 7700);
        check("spot 3han40fu child ron 5200",
              paymentsFor(3, 40, false, false, 0).ron == 5200);
        check("spot 4han30fu child ron 7700",
              paymentsFor(4, 30, false, false, 0).ron == 7700);
        check("spot mangan ron 8000 / tsumo 2000+4000",
              paymentsFor(5, 30, false, false, 0).ron == 8000 &&
                  paymentsFor(5, 30, false, true, 0).tsumoFromNonDealer ==
                      2000 &&
                  paymentsFor(5, 30, false, true, 0).tsumoFromDealer ==
                      4000);
        check("spot kazoe child ron 32000",
              paymentsFor(13, 30, false, false, 0).ron == 32000);
        check("spot double yakuman dealer tsumo 32000 all",
              paymentsFor(13, 30, true, true, 2).tsumoFromNonDealer ==
                  32000);
    }
    { // Kazoe yakuman through scoreHand: riichi + dora 12 = 13 han.
      // (Indicators tripled synthetically to reach 12 dora.)
        auto ctx = baseCtx(S, E); ctx.riichi = 1;
        ctx.doraIndicators = {15, 15, 15, 24, 24, 24, 20, 20, 20};
        auto r = run(tankiHand, {}, "8p", ctx);
        check("kazoe yakuman ron 32000",
              r.win && r.han == 13 && r.yakuman == 1 &&
                  r.totalPoints == 32000);
    }

    { // North pon is NEVER a yakuhai in sanma (no North seat, round
      // wind is never N): NNN pon + 234p 456p 678s + 99s has no yaku.
        auto ctx = baseCtx(S, E);
        std::vector<Meld> melds = {{MeldKind::Pon, {30, 30, 30}}};
        auto r = run({"2p","3p","4p","4p","5p","6p","6s","7s","9s","9s"},
                     melds, "8s", ctx);
        check("north pon -> no yaku, no win", !r.win);
        // Control: the same shape with a dragon pon does win (yakuhai).
        std::vector<Meld> dmelds = {{MeldKind::Pon, {32, 32, 32}}};
        auto rd = run({"2p","3p","4p","4p","5p","6p","6s","7s","9s","9s"},
                      dmelds, "8s", ctx);
        check("dragon pon control wins with yakuhai",
              rd.win && yakuHan(rd, "yakuhai") == 1);
    }
    { // North pair is a guest-wind pair: no pair fu, pinfu stands.
      // riichi + pinfu ron on 8s = 2 han 30 fu (not 40), child 2000.
        auto ctx = baseCtx(S, E); ctx.riichi = 1;
        auto r = run({"2p","3p","4p","4p","5p","6p","3s","4s","5s",
                      "6s","7s","N","N"}, {}, "8s", ctx);
        expect("north pair pinfu riichi ron 2han30fu", r, 2, 30, 2000);
        check("north pair pinfu yaku", yakuHan(r, "pinfu") == 1);
    }

    // ---- fuForCompleteHand: fu without a yaku requirement ----
    // (drives the simulator's situational-only wins; expectations
    // below are hand-computed from the standard fu table).
    {
        // Open ron, guest-wind pon (open TOH triplet 4) + closed 1p
        // triplet (8) + tanki wait (2): 20+4+8+2 = 34 -> 40 fu.
        // The hand itself has NO yaku (scoreHand must reject it).
        auto ctx = baseCtx(S, E);
        std::vector<Meld> melds = {{MeldKind::Pon, {29, 29, 29}}};
        auto r = run({"1p","1p","1p","6p","7p","8p","2s","3s","4s","5p"},
                     melds, "5p", ctx);
        check("fuHelper: open no-yaku hand is not a scoreHand win", !r.win);
        const int fu = runFu({"1p","1p","1p","6p","7p","8p","2s","3s",
                              "4s","5p"}, melds, "5p", ctx);
        check("fuHelper: open tanki ron = 40 fu", fu == 40,
              "got " + std::to_string(fu));
    }
    {
        // Open simple pon (2) + all-sequence rest, ryanmen ron:
        // 20+2 = 22 -> 30 fu (the standard open 30-fu shape).
        auto ctx = baseCtx(S, E);
        std::vector<Meld> melds = {{MeldKind::Pon, {11, 11, 11}}};
        auto r = run({"2p","3p","4p","4s","5s","7p","8p","9p","2s","2s"},
                     melds, "6s", ctx);
        check("fuHelper: open seq hand is not a scoreHand win", !r.win);
        const int fu = runFu({"2p","3p","4p","4s","5s","7p","8p","9p",
                              "2s","2s"}, melds, "6s", ctx);
        check("fuHelper: open ryanmen ron = 30 fu", fu == 30,
              "got " + std::to_string(fu));
    }
    {
        // Closed ron, guest-wind triplet (8) + tanki (2) + menzen
        // ron (10): 20+8+2+10 = 40 fu, still no yaku.
        auto ctx = baseCtx(S, E);
        auto r = run({"W","W","W","2p","3p","4p","6p","7p","8p","5s","6s",
                      "7s","3p"}, {}, "3p", ctx);
        check("fuHelper: closed no-yaku hand is not a scoreHand win",
              !r.win);
        const int fu = runFu({"W","W","W","2p","3p","4p","6p","7p","8p",
                              "5s","6s","7s","3p"}, {}, "3p", ctx);
        check("fuHelper: closed tanki ron = 40 fu", fu == 40,
              "got " + std::to_string(fu));
    }
    {
        // Chiitoi shape: fixed 25 fu.
        auto ctx = baseCtx(S, E);
        const int fu = runFu({"1p","1p","3p","3p","5p","5p","7p","7p",
                              "9p","2s","2s","4s","4s"}, {}, "9p", ctx);
        check("fuHelper: chiitoi = 25 fu", fu == 25,
              "got " + std::to_string(fu));
    }
    {
        // Consistency: for hands WITH a yaku the helper agrees with
        // scoreHand's fu (pinfu tsumo 20; the north-pair pinfu
        // riichi ron 30 from the case above).
        auto ctx = baseCtx(S, E);
        ctx.tsumo = true;
        auto r = run({"2p","3p","4p","4p","5p","6p","3s","4s","5s","6s",
                      "7s","9s","9s"}, {}, "8s", ctx);
        check("fuHelper: pinfu tsumo control wins", r.win && r.fu == 20);
        const int fu = runFu({"2p","3p","4p","4p","5p","6p","3s","4s",
                              "5s","6s","7s","9s","9s"}, {}, "8s", ctx);
        check("fuHelper: pinfu tsumo = 20 fu", fu == 20,
              "got " + std::to_string(fu));
        auto ctx2 = baseCtx(S, E);
        ctx2.riichi = 1;
        const int fu2 = runFu({"2p","3p","4p","4p","5p","6p","3s","4s",
                               "5s","6s","7s","N","N"}, {}, "8s", ctx2);
        check("fuHelper: pinfu riichi ron = 30 fu", fu2 == 30,
              "got " + std::to_string(fu2));
    }
    {
        // Not a complete hand: 0.
        auto ctx = baseCtx(S, E);
        const int fu = runFu({"1p","2p","4p","5p","7p","8p","9p","2s",
                              "3s","5s","6s","8s","9s"}, {}, "1s", ctx);
        check("fuHelper: incomplete hand = 0", fu == 0,
              "got " + std::to_string(fu));
    }

    // --- Ikkitsuukan (phase-2 audit gap G1) ---
    { // closed pinzu ittsu: 123p 456p 789p 234s + 55s, tanki ron.
      // Ittsu only: 2 han; fu 20 + tanki 2 + menzen ron 10 = 32 -> 40.
        auto ctx = baseCtx(S, E);
        auto r = run({"1p","2p","3p","4p","5p","6p","7p","8p","9p",
                      "2s","3s","4s","5s"}, {}, "5s", ctx);
        expect("ittsu closed 2han40fu", r, 2, 40, 2600);
        check("ittsu closed yaku", yakuHan(r, "ikkitsuukan") == 2);
    }
    { // open ittsu: pon 5s + 123p 456p 789p + 55s pair, tanki ron.
      // Ittsu open = 1 han; fu 20 + open trip 2 + tanki 2 = 24 -> 30.
        auto ctx = baseCtx(S, E);
        std::vector<Meld> melds = {{MeldKind::Pon, {22, 22, 22}}};
        auto r = run({"1p","2p","3p","4p","5p","6p","7p","8p","9p",
                      "5s"}, melds, "5s", ctx);
        expect("ittsu open 1han30fu", r, 1, 30, 1000);
        check("ittsu open yaku", yakuHan(r, "ikkitsuukan") == 1);
    }
    { // Counterexample (audit 51edce21829cfbb2 @782 shape class):
      // chinitsu whose counts cover 1p-9p but whose decompositions
      // (123p 234p 567p 789p + 11p) never assemble 123/456/789:
      // NO ittsu despite the tile counts. Best interpretation is
      // pinfu (ron 1p completes 123p ryanmen) + chinitsu = 7 han
      // 30 fu; a tile-count ittsu would wrongly make it 9 han.
        auto ctx = baseCtx(S, E);
        auto r = run({"1p","1p","2p","2p","3p","3p","4p","5p","6p",
                      "7p","7p","8p","9p"}, {}, "1p", ctx);
        expect("chinitsu no-ittsu 7han30fu", r, 7, 30, 12000);
        check("chinitsu no-ittsu yaku absent",
              yakuHan(r, "ikkitsuukan") == 0 &&
              yakuHan(r, "chinitsu") == 6 &&
              yakuHan(r, "pinfu") == 1);
    }

    // --- Shousangen (audit gap G2; 683af4f95e793878 @346 shape) ---
    { // open: pon chun + pon hatsu + 234p 678p + haku pair, tanki.
      // Shousangen 2 + yakuhai 2 + honitsu (open) 2 = 6 han; fu
      // 20 + 4 + 4 + dragon pair 2 + tanki 2 = 32 -> 40; haneman.
        auto ctx = baseCtx(S, E);
        std::vector<Meld> melds = {{MeldKind::Pon, {33, 33, 33}},
                                   {MeldKind::Pon, {32, 32, 32}}};
        auto r = run({"2p","3p","4p","6p","7p","8p","P"}, melds, "P",
                     ctx);
        expect("shousangen open 6han40fu", r, 6, 40, 12000);
        check("shousangen open yaku",
              yakuHan(r, "shousangen") == 2 &&
              yakuHan(r, "yakuhai") == 2);
    }
    { // closed: CCC FFF 234p 678p + PP, tanki ron.
      // Shousangen 2 + yakuhai 2 + honitsu (closed) 3 = 7 han;
      // fu 20 + 8 + 8 + pair 2 + tanki 2 + menzen 10 = 50; haneman.
        auto ctx = baseCtx(S, E);
        auto r = run({"C","C","C","F","F","F","2p","3p","4p","6p",
                      "7p","8p","P"}, {}, "P", ctx);
        expect("shousangen closed 7han50fu", r, 7, 50, 12000);
        check("shousangen closed yaku",
              yakuHan(r, "shousangen") == 2 &&
              yakuHan(r, "yakuhai") == 2);
    }
    { // negative: two dragon triplets but a non-dragon pair.
      // Yakuhai 2 + honitsu (closed) 3 = 5 han, NO shousangen;
      // fu 20 + 8 + 8 + tanki 2 + menzen 10 = 48 -> 50; mangan.
        auto ctx = baseCtx(S, E);
        auto r = run({"C","C","C","F","F","F","2p","3p","4p","6p",
                      "7p","8p","5p"}, {}, "5p", ctx);
        expect("two dragon trips no shousangen 5han50fu", r, 5, 50,
               8000);
        check("shousangen absent without dragon pair",
              yakuHan(r, "shousangen") == 0 &&
              yakuHan(r, "yakuhai") == 2);
    }

    // --- Sanshoku doukou (audit gap G3) ---
    { // rank 1, closed: 111m 111p 111s 234s + 55s, tanki ron.
      // Doukou 2 + sanankou 2 = 4 han; fu 20 + 8*3 + tanki 2 +
      // menzen 10 = 56 -> 60; 4han60fu = mangan.
        auto ctx = baseCtx(S, E);
        auto r = run({"1m","1m","1m","1p","1p","1p","1s","1s","1s",
                      "2s","3s","4s","5s"}, {}, "5s", ctx);
        expect("sanshoku doukou rank1 4han60fu", r, 4, 60, 8000);
        check("sanshoku doukou rank1 yaku",
              yakuHan(r, "sanshoku doukou") == 2);
    }
    { // rank 9, open: pon 9m + pon 9p + 999s 234s + 55s, shanpon.
      // Doukou 2 han; fu 20 + 4 + 4 + 8 = 36 -> 40.
        auto ctx = baseCtx(S, E);
        std::vector<Meld> melds = {{MeldKind::Pon, {8, 8, 8}},
                                   {MeldKind::Pon, {17, 17, 17}}};
        auto r = run({"9s","9s","2s","3s","4s","5s","5s"}, melds,
                     "9s", ctx);
        expect("sanshoku doukou rank9 2han40fu", r, 2, 40, 2600);
        check("sanshoku doukou rank9 yaku",
              yakuHan(r, "sanshoku doukou") == 2);
    }

    // --- Nukied Norths stack as indicator dora (audit gap G4) ---
    { // West indicator -> North is dora; 2 nukied Norths stack on
      // top of the flat nukidora bonus. Riichi+pinfu 2 han + dora
      // 2 (stacking) + nukidora 2 = 6 han haneman.
        auto ctx = baseCtx(S, E); ctx.riichi = 1;
        ctx.doraIndicators = {29}; // W
        ctx.nukidora = 2;
        auto r = run(pinfuHand, {}, "8s", ctx);
        expect("nuki dora stacking 6han30fu", r, 6, 30, 12000);
        check("nuki dora stacking counts",
              r.dora == 2 && r.nukidora == 2);
    }
    { // Stacking via an ura indicator (riichi ron): ura W -> each
      // nukied North is one more dora. 2 + 1 + 1 = 4 han 30 fu.
        auto ctx = baseCtx(S, E); ctx.riichi = 1;
        ctx.uraIndicators = {29}; // W
        ctx.nukidora = 1;
        auto r = run(pinfuHand, {}, "8s", ctx);
        expect("nuki ura dora stacking 4han30fu", r, 4, 30, 7700);
        check("nuki ura dora stacking counts",
              r.dora == 1 && r.nukidora == 1);
    }
    { // Kazoe boundary (audit 100bb68995669c99 @776 shape class):
      // riichi+pinfu+tsumo 3 han; dora: 9s x2 (ind 8s) + stacking
      // 3 (ind W x nukidora 3); reds 2; nukidora 3 -> han 13,
      // kazoe yakuman, child tsumo 8000/16000.
        auto ctx = baseCtx(S, E); ctx.riichi = 1; ctx.tsumo = true;
        ctx.doraIndicators = {29, 25}; // W, 8s
        ctx.nukidora = 3;
        ctx.redFives = 2;
        auto r = run(pinfuHand, {}, "8s", ctx);
        check("nuki stacking kazoe yakuman",
              r.win && r.yakuman == 1 && r.han == 13 &&
              r.totalPoints == 24000 && r.tsumoFromDealer == 16000 &&
              r.tsumoFromNonDealer == 8000,
              "got win=" + std::to_string(r.win) + " han=" +
              std::to_string(r.han) + " yakuman=" +
              std::to_string(r.yakuman) + " total=" +
              std::to_string(r.totalPoints));
        check("nuki stacking kazoe dora", r.dora == 5);
    }
    { // Paired boundary: one fewer red than the kazoe fixture
      // above -> 12 han, which is NOT kazoe (base stays 6000).
      // Same dora 5 (9s x2 + stacking 3) and nukidora 3; han =
      // 3 (riichi+pinfu+tsumo) + 5 + 1 (red) + 3 = 12; child
      // tsumo 6000/12000, total 18000.
        auto ctx = baseCtx(S, E); ctx.riichi = 1; ctx.tsumo = true;
        ctx.doraIndicators = {29, 25}; // W, 8s
        ctx.nukidora = 3;
        ctx.redFives = 1;
        auto r = run(pinfuHand, {}, "8s", ctx);
        check("nuki stacking 12han not kazoe",
              r.win && r.yakuman == 0 && r.han == 12 &&
              r.totalPoints == 18000 && r.tsumoFromDealer == 12000 &&
              r.tsumoFromNonDealer == 6000,
              "got win=" + std::to_string(r.win) + " han=" +
              std::to_string(r.han) + " yakuman=" +
              std::to_string(r.yakuman) + " total=" +
              std::to_string(r.totalPoints));
        check("nuki stacking 12han dora", r.dora == 5);
    }
    { // Negative: East indicator -> dora is South; no stacking.
      // Riichi+pinfu 2 + nukidora 2 = 4 han, dora 0.
        auto ctx = baseCtx(S, E); ctx.riichi = 1;
        ctx.doraIndicators = {27}; // E
        ctx.nukidora = 2;
        auto r = run(pinfuHand, {}, "8s", ctx);
        expect("nuki no stacking on E indicator 4han30fu", r, 4, 30,
               7700);
        check("nuki no stacking dora 0", r.dora == 0);
    }

    std::cout << (g_fail == 0 ? "ALL PASS" : "FAILURES PRESENT") << ": "
              << g_pass << " passed, " << g_fail << " failed\n";
    return g_fail == 0 ? 0 : 1;
}

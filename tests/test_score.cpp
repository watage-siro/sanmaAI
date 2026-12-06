// Score tests: hand-verified han / fu / payments (Majsoul sanma).
// Prints PASS/FAIL per case and a summary; exit code != 0 on failure.

#include "score.h"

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

    std::cout << (g_fail == 0 ? "ALL PASS" : "FAILURES PRESENT") << ": "
              << g_pass << " passed, " << g_fail << " failed\n";
    return g_fail == 0 ? 0 : 1;
}

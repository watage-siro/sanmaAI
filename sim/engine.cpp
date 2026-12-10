#include "engine.h"

#include <algorithm>
#include <random>

#include <nlohmann/json.hpp>

#include "ev.h"
#include "score.h"
#include "shanten.h"

namespace sim {
namespace {

using nlohmann::json;
using namespace sanma;

uint64_t splitmix64(uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

bool isTermOrHonor(int t) { return t >= 27 || t % 9 == 0 || t % 9 == 8; }

enum class Sit { None, Rinshan, Haitei, Houtei, Chankan };

struct WinEval {
    bool win = false;
    int han = 0;
    int fu = 0;
    Payments pay{};
    ScoreResult sr{};
    bool situationalOnly = false; // scoreHand found no yaku; situational saved it
};

struct PState {
    std::vector<PhysTile> hand;
    std::vector<MeldState> melds;
    std::vector<PhysTile> river; // unclaimed discards
    Counts discardCounts{};
    std::vector<PhysTile> nukiTiles;
    bool riichi = false;
    bool dblRiichi = false;
    bool ippatsuOpen = false;
    // Tile type of the pon this player just made; the immediate
    // post-pon discard must not be this type (kuikae). Cleared by
    // that discard (or by any kan/nuki the engine lets follow).
    int ponCalledType = -1;
    bool tempFuriten = false;
    bool riichiFuriten = false;
    // Defense D1 phase 1 public information (engine/defense.h):
    // the declaration discard (tile type + own discard ordinal,
    // -1 until riichi) and the tile types this player has passed
    // since their riichi acceptance (recorded at dahai windows
    // only; kan / nuki windows are deferred, plan phase 1).
    int riichiDeclTile = -1;
    int riichiDeclOrdinal = -1;
    std::array<bool, kTileTypes> passedAfterRiichi{};
    int liveDraws = 0;
    int allDraws = 0;
    int dahaiCount = 0;
    int nuki() const { return static_cast<int>(nukiTiles.size()); }
    bool hasMelds() const { return !melds.empty(); }
    bool menzen() const {
        for (const auto& m : melds)
            if (m.kind == MeldKind::Pon || m.kind == MeldKind::Daiminkan ||
                m.kind == MeldKind::Kakan)
                return false;
        return true;
    }
};

struct Game {
    std::array<Player*, 3> players{};
    EngineOptions opt;
    long violations = 0;
    long fallbacks = 0;

    // Hanchan-level state.
    std::array<int, 3> scores{35000, 35000, 35000};
    int honba = 0;
    int pool = 0; // riichi sticks

    // Kyoku-level state.
    int dealer = 0;
    int roundWindIdx = 0; // 0=E, 1=S, 2=W
    std::vector<PhysTile> wall;
    int drawPtr = 39;
    int liveEnd = 94;
    int indicatorsRevealed = 1;
    std::array<PState, 3> st;
    int callsMade = 0;
    int totalKans = 0;
    std::array<int, 3> kansBy{};
    bool suukaikanPending = false;
    int pendingKanDora = 0; // kan indicators waiting for the next discard
    // (Majsoul flips the new dora indicator after the kan player's
    // next discard for ALL kan types; there is no immediate flip.)
    // A riichi declaration whose discard is still inside its ron
    // window (GPT audit P1-01, 2026-12-10): in Majsoul the riichi
    // is established only once the declaration discard passes
    // un-ronned, so the deposit, the riichi flag and the
    // reach_accepted event are all deferred to handleResponses.
    // If the discard is ronned the riichi never stands and no
    // deposit is taken. Set at the declaration, always resolved
    // (accepted or dropped) inside the same handleResponses call.
    int pendingRiichiSeat = -1;
    bool pendingDblRiichi = false;
    std::array<int, 3> kyokuStartScores{};
    KyokuOutcome out;

    // ---- wall ----
    int drawable() const { return liveEnd - drawPtr; }
    PhysTile drawLive() { return wall[drawPtr++]; }
    PhysTile drawRinshan() { return wall[--liveEnd]; }
    int indicatorType(int k) const { return wall[98 + 2 * k].type; }
    int uraType(int k) const { return wall[99 + 2 * k].type; }
    std::vector<int> indicatorTypes() const {
        std::vector<int> v;
        for (int k = 0; k < indicatorsRevealed; ++k)
            v.push_back(indicatorType(k));
        return v;
    }
    std::vector<int> uraTypes() const {
        std::vector<int> v;
        for (int k = 0; k < indicatorsRevealed; ++k) v.push_back(uraType(k));
        return v;
    }

    // ---- logging ----
    void logEvent(const json& e) {
        if (opt.log) *opt.log << e.dump() << "\n";
    }
    static json tileArr(const std::vector<PhysTile>& ts) {
        json a = json::array();
        for (const auto& t : ts) a.push_back(mjaiName(t));
        return a;
    }

    // ---- invariants ----
    void violate(const std::string& msg) {
        ++violations;
        if (opt.onViolation && violations <= 20) opt.onViolation(msg);
    }
    void checkInvariants(const char* where) {
        if (!opt.validate) return;
        // Per-type tile conservation over every location.
        Counts tot{};
        tot.fill(0);
        int redP = 0, redS = 0;
        auto eat = [&](const PhysTile& t) {
            tot[t.type]++;
            if (t.red && t.type == 13) ++redP;
            if (t.red && t.type == 22) ++redS;
        };
        for (int p = 0; p < 3; ++p) {
            for (const auto& t : st[p].hand) eat(t);
            for (const auto& m : st[p].melds)
                for (const auto& t : m.tiles) eat(t);
            for (const auto& t : st[p].river) eat(t);
            for (const auto& t : st[p].nukiTiles) eat(t);
            // Structural hand size: concealed + 3 per meld (a kan
            // counts 3 structurally). Nukied Norths are NOT added:
            // each nuki is compensated by its replacement draw.
            const int held = static_cast<int>(st[p].hand.size()) +
                             3 * static_cast<int>(st[p].melds.size());
            if (held != 13 && held != 14)
                violate(std::string(where) + ": seat " + std::to_string(p) +
                        " holds " + std::to_string(held) + " tiles");
        }
        for (int i = drawPtr; i < liveEnd; ++i) eat(wall[i]);
        for (int i = 94; i < 108; ++i) eat(wall[i]);
        for (int t = 0; t < kTileTypes; ++t) {
            // Sanma wall: manzu middles (2m-8m) do not exist at all.
            const int expected = (t >= 1 && t <= 7) ? 0 : 4;
            if (tot[t] != expected)
                violate(std::string(where) + ": tile type " +
                        std::to_string(t) + " count " +
                        std::to_string(tot[t]));
        }
        if (redP != 1 || redS != 1)
            violate(std::string(where) + ": red five counts off");
        long sum = pool * 1000L;
        for (int s : scores) {
            sum += s;
            if (s % 100 != 0)
                violate(std::string(where) + ": score not a multiple of 100");
        }
        if (sum != 105000)
            violate(std::string(where) + ": score sum " +
                    std::to_string(sum) + " != 105000");
        // Kan / dora-indicator bookkeeping: every completed kan owes
        // exactly one indicator flip, paid at the kan player's next
        // discard; revealed = 1 (initial) + flips already paid.
        if (totalKans > 4)
            violate(std::string(where) + ": totalKans " +
                    std::to_string(totalKans) + " > 4");
        if (indicatorsRevealed != 1 + totalKans - pendingKanDora)
            violate(std::string(where) + ": indicatorsRevealed " +
                    std::to_string(indicatorsRevealed) +
                    " != 1 + totalKans " + std::to_string(totalKans) +
                    " - pendingKanDora " + std::to_string(pendingKanDora));
        // Riichi state sanity: an open meld (pon / daiminkan /
        // kakan) can never coexist with riichi -- those calls are
        // barred under riichi, and riichi requires menzen.
        // Nukidora is NOT an opening call: for menzen it is
        // exactly an ankan (user-confirmed 2026-12-07), so riichi
        // may be declared after any number of nukis, and a nuki
        // after riichi is constrained by the drawn-North-only
        // legality check (legalDrawAction), not by state sanity.
        // Double riichi implies riichi. (An ankan-only hand is
        // still menzen and may riichi. The naive global form --
        // dblRiichi set while callsMade > 0 -- is NOT an
        // invariant: another player's later call raises callsMade
        // after a legitimate double riichi declaration.)
        for (int p = 0; p < 3; ++p) {
            if (!st[p].menzen() && st[p].riichi)
                violate(std::string(where) + ": seat " +
                        std::to_string(p) + " riichi with an open meld");
            if (st[p].dblRiichi && !st[p].riichi)
                violate(std::string(where) + ": seat " +
                        std::to_string(p) + " dblRiichi without riichi");
        }
    }

    // After a call / nuki resolves, every ippatsu window at the table
    // must be closed (calls and nuki cancel ippatsu for everyone).
    // Checked at the resolution sites, not in checkInvariants: a
    // window legitimately stays open across other players' turns.
    void checkIppatsuCleared(const char* where) {
        if (!opt.validate) return;
        for (int p = 0; p < 3; ++p)
            if (st[p].ippatsuOpen)
                violate(std::string(where) +
                        ": ippatsu window survived a call/nuki (seat " +
                        std::to_string(p) + ")");
    }

    // ---- views ----
    View buildView(int self, bool hasDrawn, PhysTile drawn,
                   bool fromRinshan) const {
        View v;
        v.self = self;
        v.dealer = dealer;
        v.roundWind = 27 + roundWindIdx;
        v.honba = honba;
        v.pool = pool;
        v.scores = scores;
        v.hand = st[self].hand;
        for (int p = 0; p < 3; ++p) {
            v.melds[p] = st[p].melds;
            v.rivers[p] = st[p].river;
            v.discardCounts[p] = st[p].discardCounts;
            v.nuki[p] = st[p].nuki();
            v.riichi[p] = st[p].riichi;
            v.dblRiichi[p] = st[p].dblRiichi;
            v.riichiDeclTile[p] = st[p].riichiDeclTile;
            v.riichiDeclOrdinal[p] = st[p].riichiDeclOrdinal;
            v.passedAfterRiichi[p] = st[p].passedAfterRiichi;
            v.draws[p] = st[p].allDraws;
        }
        v.doraIndicators = indicatorTypes();
        v.drawable = drawable();
        v.hasDrawn = hasDrawn;
        v.drawn = drawn;
        v.drawnFromRinshan = fromRinshan;
        v.ownDraws = st[self].allDraws;
        v.liveDraws = st[self].liveDraws;
        v.callsMade = callsMade;
        v.ponCalledType = st[self].ponCalledType;
        v.selfTempFuriten = st[self].tempFuriten;
        v.selfRiichiFuriten = st[self].riichiFuriten;
        return v;
    }

    // ---- furiten ----
    bool furiten(int p) const {
        if (st[p].tempFuriten || st[p].riichiFuriten) return true;
        const Counts closed = countsOf(st[p].hand);
        for (int t : shapeWaits(closed, (int)st[p].melds.size()))
            if (st[p].discardCounts[t] > 0) return true;
        return false;
    }

    // ---- win evaluation (authoritative) ----
    // `full` already includes the meld tiles (fullCounts), so dora
    // are counted from `full` alone. (Counting the melds again on top
    // double-counted open-hand dora -- audit 2026-12-07, point 7.)
    int countDoraAll(const Counts& full, int p, int redFives) const {
        int n = 0;
        auto countFor = [&](const std::vector<int>& inds) {
            for (int ind : inds) {
                n += full[doraFromIndicator(ind)];
                // Nukied Norths also scan as indicator dora when
                // an indicator points at North (a West indicator),
                // on top of the flat nukidora bonus below -- the
                // same stacking as scoreHand's countDora (audit
                // gap G4). This fallback serves situational-only
                // wins, which scoreHand rejects; without the term
                // a child houtei-only ron at 30 fu with 2 nukied
                // Norths and a West indicator paid 3 han / 3900
                // instead of 5 han / 8000 (Codex verification of
                // cf69e11, must-fix 2).
                if (doraFromIndicator(ind) == kNorth)
                    n += st[p].nuki();
            }
        };
        countFor(indicatorTypes());
        if (st[p].riichi) countFor(uraTypes());
        return n + redFives + st[p].nuki();
    }

    // Evaluate a win for player p on `winTile`. For tsumo the tile is
    // already in p's hand; for ron it is not. `sit` adds the
    // situational yaku (rinshan / haitei / houtei / chankan) that
    // engine/score.cpp cannot express: +1 han on top of scoreHand's
    // best interpretation, or a bare win when it is the only yaku
    // (fu then comes from fuForCompleteHand, the score module's
    // yaku-free decomposition fu).
    WinEval evalWin(int p, PhysTile winTile, bool tsumo, Sit sit,
                    bool ippatsu) const {
        WinEval we;
        const PState& s = st[p];
        Counts closed = countsOf(s.hand);
        if (tsumo) closed[winTile.type]--;
        int redFives = redsOf(s.hand) + redsOfMelds(s.melds);
        if (!tsumo && winTile.red) redFives += 1;
        ScoreContext ctx;
        ctx.seatWind = seatWindOf(p, dealer);
        ctx.roundWind = 27 + roundWindIdx;
        ctx.tsumo = tsumo;
        ctx.riichi = s.riichi ? (s.dblRiichi ? 2 : 1) : 0;
        ctx.ippatsu = ippatsu;
        if (tsumo && s.liveDraws == 1 && callsMade == 0) {
            ctx.tenhou = (p == dealer);
            ctx.chiihou = (p != dealer);
        }
        ctx.doraIndicators = indicatorTypes();
        ctx.uraIndicators = uraTypes();
        ctx.nukidora = s.nuki();
        ctx.redFives = redFives;
        const std::vector<Meld> melds = toScoreMelds(s.melds);
        ScoreResult sr = scoreHand(closed, melds, winTile.type, ctx);
        const bool dealerWin = (p == dealer);
        if (sr.win) {
            we.win = true;
            we.sr = sr;
            we.han = sr.han;
            we.fu = sr.fu;
            we.pay = paymentsFor(sr.han, sr.fu, dealerWin, tsumo, sr.yakuman);
            if (sit != Sit::None && sr.yakuman == 0) {
                we.han = sr.han + 1;
                we.pay = paymentsFor(we.han, sr.fu, dealerWin, tsumo, 0);
            }
            return we;
        }
        if (sit != Sit::None) {
            // Completeness with the melds FIXED: fuForCompleteHand
            // enumerates decompositions against the fixed meld groups
            // and returns 0 for a non-complete hand. A shanten test on
            // meld-merged counts would let a pon/kan meld split on
            // paper (pair + sequence piece) and pay phantom wins.
            const int fu =
                fuForCompleteHand(closed, melds, winTile.type, ctx);
            if (fu > 0) {
                Counts full = fullCounts(s.hand, s.melds);
                if (!tsumo) full[winTile.type]++;
                we.win = true;
                we.situationalOnly = true;
                we.han = 1 + countDoraAll(full, p, redFives);
                we.fu = fu;
                we.pay = paymentsFor(we.han, we.fu, dealerWin, tsumo, 0);
            }
        }
        return we;
    }

    Sit drawSituational(bool fromRinshan) const {
        if (fromRinshan) return Sit::Rinshan;
        if (drawable() == 0) return Sit::Haitei;
        return Sit::None;
    }

    // ---- legality ----
    bool legalDrawAction(int p, const Action& a, bool hasDrawn,
                         PhysTile drawn, bool fromRinshan) const {
        const PState& s = st[p];
        const Counts hc = countsOf(s.hand);
        switch (a.type) {
            case ActType::Tsumo:
                return hasDrawn &&
                       evalWin(p, drawn, true, drawSituational(fromRinshan),
                               s.ippatsuOpen)
                           .win;
            case ActType::Discard: {
                if (a.tileType < 0 || hc[a.tileType] == 0) return false;
                // Kuikae: on the discard right after a pon, the
                // ponned tile type itself must not be thrown (a pon
                // made from three copies in hand leaves a fourth).
                if (!hasDrawn && s.ponCalledType >= 0 &&
                    a.tileType == s.ponCalledType)
                    return false;
                if (s.riichi) return hasDrawn && a.tileType == drawn.type;
                return true;
            }
            case ActType::Riichi: {
                // Riichi requires a fully closed hand (menzen).
                // Nukidora does not open the hand -- it is exactly
                // an ankan for menzen purposes (user-confirmed
                // 2026-12-07) -- so any number of prior nukis is
                // fine.
                if (s.riichi || !s.menzen() ||
                    scores[p] < 1000 || drawable() < 3 || a.tileType < 0 ||
                    hc[a.tileType] == 0)
                    return false;
                Counts after = countsOf(s.hand);
                after[a.tileType]--;
                // Tenpai of the closed part with melds fixed (an
                // ankan is the only meld a riichi hand can have).
                return s.melds.empty()
                           ? shantenFast(after) == 0
                           : sanma::shantenStandardFor(
                                 after, 4 - (int)s.melds.size()) == 0;
            }
            case ActType::Ankan: {
                // Kan is a draw-turn action: in the post-pon
                // window (hasDrawn == false) the ponner must
                // discard, so a kan there is illegal (bug 8 /
                // GPT P2-1 -- this check used to be missing).
                if (!hasDrawn) return false;
                // No kan at all once 4 kans exist (rinshan
                // exhausted).
                if (totalKans >= 4 || a.tileType < 0 ||
                    hc[a.tileType] != 4 || drawable() <= 0)
                    return false;
                if (!s.riichi) return true;
                // Riichi (rules-notes): the kan must preserve the
                // wait set exactly -- the same shapeWaits check as
                // the riichi nuki below, with the kan moving four
                // tiles into a new fixed meld (before: hand minus
                // the drawn tile, melds unchanged; after: hand
                // minus the four kan tiles, one more meld) -- and
                // it must be made with the tile just drawn:
                // okurikikan (a kan of four copies already held,
                // declared on an unrelated draw) is prohibited.
                // A sampling pass over ~1M tenpai shapes holding
                // four of a kind found no case where wait
                // preservation alone would accept an other-draw
                // kan, so the two conditions coincide in practice;
                // both are enforced to match the stated rule.
                // Chiitoi / kokushi waits enter through the
                // meldSets == 0 branch of shapeWaits (full
                // shanten); with melds fixed, only the standard
                // form counts -- exactly as in the nuki check.
                if (!hasDrawn || drawn.type != a.tileType) return false;
                Counts before = hc;
                before[drawn.type]--;
                Counts after = hc;
                after[a.tileType] -= 4;
                const int meldSets = static_cast<int>(s.melds.size());
                return shapeWaits(before, meldSets) ==
                       shapeWaits(after, meldSets + 1);
            }
            case ActType::Kakan: {
                // Draw-turn action, like ankan: illegal in the
                // post-pon window (bug 8 / GPT P2-1).
                if (!hasDrawn) return false;
                if (totalKans >= 4 || drawable() <= 0 || a.tileType < 0 ||
                    hc[a.tileType] == 0)
                    return false;
                for (const auto& m : s.melds)
                    if (m.kind == MeldKind::Pon &&
                        m.tiles[0].type == a.tileType)
                        return true;
                return false;
            }
            case ActType::Nuki: {
                // Nukidora never opens the hand (ankan-equivalent
                // for menzen). Developer ruling, 2026-12-10
                // (rules-notes): off riichi, any North in hand --
                // held or just drawn -- may be nukied. Under
                // riichi the hand is locked, so only the
                // just-drawn North may be nukied (unrestricted:
                // it is not part of the locked hand, so the waits
                // cannot change); a North that is part of the
                // locked hand may not be nukied at all, regardless
                // of wait preservation. This supersedes the former
                // wait-preservation check, which mirrored the
                // riichi-kan rule; a shape analysis found no
                // reachable tenpai shape where wait preservation
                // would accept a held-North nuki on another draw,
                // but the drawn-only form is the stated rule and
                // is enforced directly, exactly as the ankan case
                // enforces its drawn-tile condition.
                // Draw-turn action, like the kans: illegal in
                // the post-pon window, where the ponner must
                // discard (bug 8 / GPT P2-1 -- hasDrawn used to
                // appear here only inside the riichi condition,
                // which let a post-pon nuki through).
                if (!hasDrawn) return false;
                if (hc[kNorth] == 0 || drawable() <= 0) return false;
                if (!s.riichi) return true;
                return drawn.type == kNorth;
            }
            case ActType::Kyushu: {
                if (!hasDrawn || s.liveDraws != 1 || callsMade != 0)
                    return false;
                int kinds = 0;
                for (int t = 0; t < kTileTypes; ++t)
                    if (hc[t] > 0 && isTermOrHonor(t)) ++kinds;
                return kinds >= 9;
            }
            default:
                return false;
        }
    }

    bool legalRon(int p, PhysTile tile, Sit sit) const {
        if (furiten(p)) return false;
        return evalWin(p, tile, false, sit, st[p].ippatsuOpen).win;
    }

    bool legalPon(int p, PhysTile tile) const {
        // Haitei: responses to the final discard are ron-only --
        // no calls once the wall is empty (user-confirmed rule).
        if (st[p].riichi || drawable() <= 0) return false;
        return countsOf(st[p].hand)[tile.type] >= 2;
    }
    bool legalDaiminkan(int p, PhysTile tile) const {
        // The drawable() check does double duty: a daiminkan needs
        // a rinshan tile, and at drawable() == 0 the discard is the
        // haitei tile, where calls are barred (ron only).
        if (st[p].riichi || totalKans >= 4 || drawable() <= 0) return false;
        return countsOf(st[p].hand)[tile.type] >= 3;
    }

    // ---- tile manipulation ----
    // Remove one tile of `type` from p's hand; prefer the copy whose
    // red flag matches `wantRed` (fall back to any copy).
    PhysTile takeFromHand(int p, int type, bool wantRed) {
        auto& h = st[p].hand;
        int fallback = -1;
        for (int i = 0; i < static_cast<int>(h.size()); ++i) {
            if (h[i].type != type) continue;
            if (h[i].red == wantRed) {
                PhysTile t = h[i];
                h.erase(h.begin() + i);
                return t;
            }
            fallback = i;
        }
        PhysTile t = h[fallback];
        h.erase(h.begin() + fallback);
        return t;
    }

    void flipDora() {
        if (indicatorsRevealed < 5) {
            ++indicatorsRevealed;
            logEvent({{"type", "dora"},
                      {"pai", tileName(indicatorType(indicatorsRevealed - 1))}});
        }
    }

    void clearAllIppatsu() {
        for (int p = 0; p < 3; ++p) st[p].ippatsuOpen = false;
    }

    json scoresJson() const {
        return json::array({scores[0], scores[1], scores[2]});
    }

    // ---- win resolution ----
    void finishKyokuDelta() {
        for (int p = 0; p < 3; ++p)
            out.delta[p] = scores[p] - kyokuStartScores[p];
    }

    bool resolveTsumo(int p, PhysTile drawn, bool fromRinshan) {
        const WinEval we =
            evalWin(p, drawn, true, drawSituational(fromRinshan),
                    st[p].ippatsuOpen);
        if (!we.win) return false;
        int gain = 0;
        for (int q = 0; q < 3; ++q) {
            if (q == p) continue;
            const int share = (p == dealer || q == dealer)
                                  ? we.pay.tsumoFromDealer
                                  : we.pay.tsumoFromNonDealer;
            const int pay = share + 100 * honba;
            scores[q] -= pay;
            gain += pay;
        }
        scores[p] += gain + 1000 * pool;
        pool = 0;
        out.wins[p]++;
        out.winHandPoints[p] += we.pay.total;
        out.dealerRepeat = (p == dealer);
        json d = json::array({0, 0, 0});
        for (int q = 0; q < 3; ++q) d[q] = scores[q] - kyokuStartScores[q];
        logEvent({{"type", "hora"},
                  {"actor", p},
                  {"target", p},
                  {"pai", mjaiName(drawn)},
                  {"deltas", d},
                  {"scores", scoresJson()}});
        checkInvariants("hora tsumo");
        finishKyokuDelta();
        return true;
    }

    // Resolve a ron by one or two winners on `tile` from `discarder`
    // (for nuki ron, the discarder is the player who nukied).
    bool resolveRon(const std::vector<int>& winners, int discarder,
                    PhysTile tile, Sit sit) {
        if (winners.empty()) return false;
        int nearest = winners.front();
        for (int k = 1; k <= 2; ++k) {
            const int cand = (discarder + k) % 3;
            if (std::find(winners.begin(), winners.end(), cand) !=
                winners.end()) {
                nearest = cand;
                break;
            }
        }
        bool dealerWon = false;
        for (int w : winners) {
            const WinEval we = evalWin(w, tile, false, sit, st[w].ippatsuOpen);
            if (!we.win) continue;
            const int pay = we.pay.ron + 200 * honba;
            scores[discarder] -= pay;
            scores[w] += pay;
            out.wins[w]++;
            out.winHandPoints[w] += we.pay.total;
            if (w == dealer) dealerWon = true;
            json d = json::array({0, 0, 0});
            d[discarder] = -pay;
            d[w] = pay;
            logEvent({{"type", "hora"},
                      {"actor", w},
                      {"target", discarder},
                      {"pai", mjaiName(tile)},
                      {"deltas", d}});
        }
        scores[nearest] += 1000 * pool;
        pool = 0;
        out.dealIn[discarder] = 1;
        out.dealerRepeat = dealerWon;
        logEvent({{"type", "hora_scores"}, {"scores", scoresJson()}});
        checkInvariants("hora ron");
        finishKyokuDelta();
        return true;
    }

    void resolveExhaustive() {
        for (int p = 0; p < 3; ++p) {
            const Counts closed = countsOf(st[p].hand);
            out.tenpai[p] = isTenpaiShape(closed, (int)st[p].melds.size());
        }
        // Nagashi mangan: a player whose discards are ALL terminals /
        // honors and NONE of which was called (pon/daiminkan/nuki-ron
        // target) wins a mangan paid like a tsumo, regardless of
        // tenpai (a riichi player's discards are their own choices,
        // so riichi does not disqualify -- composition rule only).
        // `river` holds exactly the unclaimed discards, so
        // river.size() == dahaiCount proves no discard was called.
        // Discards are disjoint, but if two players somehow both
        // qualify, the first in turn order from the dealer wins.
        // On nagashi the noten penalty does NOT move and riichi
        // sticks stay in the pool. Honba: the payment itself does
        // not move it -- dealer tenpai renchans (honba +1 via the
        // dealerRepeat branch of the hanchan loop), dealer noten
        // RESETS it, because the settlement is a win, not a plain
        // draw (user-confirmed 2026-12-07; see nagashiSettled).
        int nagashiWinner = -1;
        for (int k = 0; k < 3; ++k) {
            const int p = (dealer + k) % 3;
            const PState& s = st[p];
            if (s.dahaiCount == 0) continue;
            if (static_cast<int>(s.river.size()) != s.dahaiCount) continue;
            bool allTerm = true;
            for (int t = 0; t < kTileTypes; ++t)
                if (s.discardCounts[t] > 0 && !isTermOrHonor(t)) {
                    allTerm = false;
                    break;
                }
            if (allTerm) {
                nagashiWinner = p;
                break;
            }
        }
        if (nagashiWinner >= 0) {
            const int w = nagashiWinner;
            out.nagashi = w;
            out.nagashiSettled = true;
            const Payments pay =
                paymentsFor(5, 30, w == dealer, /*tsumo=*/true, 0);
            std::array<int, 3> d{0, 0, 0};
            for (int q = 0; q < 3; ++q) {
                if (q == w) continue;
                const int share = (w == dealer || q == dealer)
                                      ? pay.tsumoFromDealer
                                      : pay.tsumoFromNonDealer;
                d[q] -= share;
                d[w] += share;
            }
            for (int p = 0; p < 3; ++p) scores[p] += d[p];
            // Renchan is decided by the dealer's tenpai only: nagashi
            // is not a dealer win.
            out.dealerRepeat = out.tenpai[dealer];
            logEvent({{"type", "ryukyoku"},
                      {"reason", "nagashi mangan"},
                      {"nagashi", w},
                      {"tenpai", json::array({out.tenpai[0], out.tenpai[1],
                                              out.tenpai[2]})},
                      {"deltas", json::array({d[0], d[1], d[2]})},
                      {"scores", scoresJson()}});
            checkInvariants("ryukyoku nagashi");
            finishKyokuDelta();
            return;
        }
        out.ryukyoku = true; // plain exhaustive draw (no nagashi)
        const int nTenpai = out.tenpai[0] + out.tenpai[1] + out.tenpai[2];
        std::array<int, 3> d{0, 0, 0};
        if (nTenpai == 1 || nTenpai == 2) {
            for (int p = 0; p < 3; ++p) {
                if (out.tenpai[p]) {
                    d[p] = (nTenpai == 1) ? 2000 : 1000;
                } else {
                    d[p] = (nTenpai == 1) ? -1000 : -2000;
                }
            }
        }
        for (int p = 0; p < 3; ++p) scores[p] += d[p];
        out.dealerRepeat = out.tenpai[dealer];
        logEvent({{"type", "ryukyoku"},
                  {"reason", "exhaustive"},
                  {"tenpai", json::array({out.tenpai[0], out.tenpai[1],
                                          out.tenpai[2]})},
                  {"deltas", json::array({d[0], d[1], d[2]})},
                  {"scores", scoresJson()}});
        checkInvariants("ryukyoku");
        finishKyokuDelta();
    }

    void resolveAbort(const char* reason) {
        out.abort = true;
        out.dealerRepeat = true; // dealer stays, honba +1 (game loop)
        logEvent({{"type", "ryukyoku"},
                  {"reason", reason},
                  {"deltas", json::array({0, 0, 0})},
                  {"scores", scoresJson()}});
        finishKyokuDelta();
    }

    // ---- response windows ----
    // Ron window on a nukied North (plain ron, no chankan yaku).
    // Returns the winners (0, 1 or 2 seats), asked in turn order.
    std::vector<int> collectNukiRon(int actor, PhysTile north) {
        std::vector<int> winners;
        std::array<bool, 3> declared{};
        for (int k = 1; k <= 2; ++k) {
            const int q = (actor + k) % 3;
            View v = buildView(q, false, PhysTile{-1, false}, false);
            Action a = players[q]->onNuki(v, actor);
            if (a.type == ActType::Ron) {
                declared[q] = true;
                if (legalRon(q, north, Sit::None)) {
                    winners.push_back(q);
                } else {
                    ++fallbacks;
                    if (opt.validate)
                        violate("illegal nuki ron declared by seat " +
                                std::to_string(q));
                }
            }
        }
        // Passing a legal ron in this window sets furiten exactly
        // as in the dahai window (bug 10 / Codex trial finding 2):
        // the nukied North is a ron opportunity like any discard.
        if (winners.empty())
            for (int k = 1; k <= 2; ++k) {
                const int q = (actor + k) % 3;
                if (!declared[q] && legalRon(q, north, Sit::None)) {
                    if (st[q].riichi) st[q].riichiFuriten = true;
                    else st[q].tempFuriten = true;
                }
            }
        return winners;
    }

    // Could seat q legally ron the kan tile of a kan window?
    // Kakan: any winning hand (+chankan han). Ankan: kokushi only.
    bool kanRonLegal(int q, KanWindow kind, PhysTile tile) const {
        if (furiten(q)) return false;
        if (kind == KanWindow::Kakan)
            return evalWin(q, tile, false, Sit::Chankan,
                           st[q].ippatsuOpen)
                .win;
        // Kokushi on an ankan: scoreHand reports the yakuman;
        // ippatsu never applies to a yakuman.
        const WinEval we = evalWin(q, tile, false, Sit::None, false);
        if (we.win && we.sr.yakuman > 0)
            for (const auto& y : we.sr.yaku)
                if (y.name.rfind("kokushi", 0) == 0) return true;
        return false;
    }

    // Chankan window on actor's kan of tileType. Ankan can only be
    // ronned by kokushi; kakan by any winning hand (+chankan han).
    std::vector<int> collectChankan(int actor, KanWindow kind, int tileType,
                                    PhysTile addedTile) {
        std::vector<int> winners;
        std::array<bool, 3> declared{};
        for (int k = 1; k <= 2; ++k) {
            const int q = (actor + k) % 3;
            View v = buildView(q, false, PhysTile{-1, false}, false);
            Action a = players[q]->onKan(v, actor, kind, tileType);
            if (a.type != ActType::Ron) continue;
            declared[q] = true;
            if (kanRonLegal(q, kind, addedTile)) {
                winners.push_back(q);
            } else {
                ++fallbacks;
                if (opt.validate)
                    violate("illegal chankan ron by seat " +
                            std::to_string(q));
            }
        }
        // Passing a legal ron in this window sets furiten exactly
        // as in the dahai window (bug 10 / Codex trial finding 2).
        if (winners.empty())
            for (int k = 1; k <= 2; ++k) {
                const int q = (actor + k) % 3;
                if (!declared[q] && kanRonLegal(q, kind, addedTile)) {
                    if (st[q].riichi) st[q].riichiFuriten = true;
                    else st[q].tempFuriten = true;
                }
            }
        return winners;
    }

    // Mark temporary / riichi furiten for players who let a tile
    // pass that they could actually have ronned on -- a complete
    // hand WITH a yaku under the situational rules, i.e. legalRon
    // (bug 4 / GPT P1-6). The old shape-based check also flagged
    // yaku-less tenpai passes, which are not ron passes at all;
    // the bogus flag then refused later legitimate rons.
    void notePassFuriten(int discarder, PhysTile tile, Sit sit) {
        for (int k = 1; k <= 2; ++k) {
            const int q = (discarder + k) % 3;
            if (legalRon(q, tile, sit)) {
                if (st[q].riichi) st[q].riichiFuriten = true;
                else st[q].tempFuriten = true;
            }
        }
    }

    // ---- kan completion ----
    PhysTile peekTile(int p, int type) const {
        PhysTile best{-1, false};
        for (const auto& t : st[p].hand)
            if (t.type == type && (best.type < 0 || (best.red && !t.red)))
                best = t;
        return best;
    }

    void noteKanCompleted(int p) {
        ++totalKans;
        ++kansBy[p];
        ++callsMade;
        ++pendingKanDora; // one indicator flip is now owed, paid at
        // this player's next discard (all kan types alike)
        clearAllIppatsu();
        // Suukaikan abort only when the 4 kans are split across 2+
        // players; one player owning all 4 plays on (suukantsu live).
        if (totalKans == 4 && kansBy[0] != 4 && kansBy[1] != 4 &&
            kansBy[2] != 4)
            suukaikanPending = true;
    }

    void completeKan(int p, const Action& a, bool isAnkan) {
        MeldState m;
        m.calledType = a.tileType;
        if (isAnkan) {
            m.kind = MeldKind::Ankan;
            m.from = -1;
            for (int i = 0; i < 4; ++i)
                m.tiles.push_back(takeFromHand(p, a.tileType, false));
            logEvent({{"type", "ankan"},
                      {"actor", p},
                      {"consumed", tileArr(m.tiles)}});
        } else {
            m.kind = MeldKind::Kakan;
            for (auto& meld : st[p].melds) {
                if (meld.kind == MeldKind::Pon &&
                    meld.tiles[0].type == a.tileType) {
                    PhysTile added = takeFromHand(p, a.tileType, false);
                    meld.tiles.push_back(added);
                    meld.kind = MeldKind::Kakan;
                    m = meld;
                    break;
                }
            }
            logEvent({{"type", "kakan"},
                      {"actor", p},
                      {"pai", tileName(a.tileType)},
                      {"consumed", tileArr(m.tiles)}});
        }
        if (isAnkan) st[p].melds.push_back(m);
        st[p].ponCalledType = -1; // a kan supersedes the post-pon state
        noteKanCompleted(p);
        checkInvariants("kan");
        checkIppatsuCleared("kan");
    }

    void doPon(int q, int discarder, PhysTile disc) {
        auto& river = st[discarder].river;
        for (int i = static_cast<int>(river.size()) - 1; i >= 0; --i)
            if (river[i] == disc) {
                river.erase(river.begin() + i);
                break;
            }
        MeldState m;
        m.kind = MeldKind::Pon;
        m.from = discarder;
        m.calledType = disc.type;
        m.tiles.push_back(disc);
        m.tiles.push_back(takeFromHand(q, disc.type, false));
        m.tiles.push_back(takeFromHand(q, disc.type, false));
        st[q].melds.push_back(m);
        st[q].ponCalledType = disc.type; // kuikae guard for the
        // discard this player is about to make
        ++callsMade;
        clearAllIppatsu();
        logEvent({{"type", "pon"},
                  {"actor", q},
                  {"target", discarder},
                  {"pai", mjaiName(disc)},
                  {"consumed", tileArr({m.tiles[1], m.tiles[2]})}});
        checkInvariants("pon");
        checkIppatsuCleared("pon");
    }

    void doDaiminkan(int q, int discarder, PhysTile disc) {
        auto& river = st[discarder].river;
        for (int i = static_cast<int>(river.size()) - 1; i >= 0; --i)
            if (river[i] == disc) {
                river.erase(river.begin() + i);
                break;
            }
        MeldState m;
        m.kind = MeldKind::Daiminkan;
        m.from = discarder;
        m.calledType = disc.type;
        m.tiles.push_back(disc);
        for (int i = 0; i < 3; ++i)
            m.tiles.push_back(takeFromHand(q, disc.type, false));
        st[q].melds.push_back(m);
        logEvent({{"type", "daiminkan"},
                  {"actor", q},
                  {"target", discarder},
                  {"pai", mjaiName(disc)},
                  {"consumed",
                   tileArr({m.tiles[1], m.tiles[2], m.tiles[3]})}});
        noteKanCompleted(q); // also books the owed dora flip
        checkInvariants("daiminkan");
        checkIppatsuCleared("daiminkan");
    }

    struct Flow {
        bool over = false;
        int next = -1; // next actor to draw live (when !over)
    };

    Flow runActorTurn(int actor, bool hasDrawn, PhysTile drawn,
                      bool fromRinshan);
    Flow handleResponses(int discarder, PhysTile disc, bool riichiDecl);

    Action fallbackDrawAction(int p, bool hasDrawn, PhysTile drawn) {
        Action a;
        a.type = ActType::Discard;
        if (hasDrawn) {
            a.tileType = drawn.type;
            a.discardRed = drawn.red;
        } else {
            // Post-pon fallback: never throw the ponned type itself
            // (the engine must not commit kuikae on the player's
            // behalf); take the first tile of any other type.
            a.tileType = st[p].hand.front().type;
            a.discardRed = st[p].hand.front().red;
            if (st[p].ponCalledType >= 0)
                for (const auto& t : st[p].hand)
                    if (t.type != st[p].ponCalledType) {
                        a.tileType = t.type;
                        a.discardRed = t.red;
                        break;
                    }
        }
        return a;
    }

    void buildWall(uint64_t seed);
    KyokuOutcome playKyoku(int ordinal, uint64_t wallSeed, int kyokuInWind);
};


// ------------------------------------------------------------------
// Turn machinery
// ------------------------------------------------------------------

Game::Flow Game::handleResponses(int discarder, PhysTile disc,
                                 bool riichiDecl) {
    const Sit sit = (drawable() == 0) ? Sit::Houtei : Sit::None;
    // Ask both opponents once; ron has priority over calls.
    std::array<Action, 3> acts;
    for (int k = 1; k <= 2; ++k) {
        const int q = (discarder + k) % 3;
        View v = buildView(q, false, PhysTile{-1, false}, false);
        acts[q] = players[q]->onDiscard(v, discarder, disc, riichiDecl);
    }
    std::vector<int> winners;
    for (int k = 1; k <= 2; ++k) {
        const int q = (discarder + k) % 3;
        if (acts[q].type != ActType::Ron) continue;
        if (legalRon(q, disc, sit)) {
            winners.push_back(q);
        } else {
            ++fallbacks;
            if (opt.validate)
                violate("illegal ron declared by seat " + std::to_string(q));
        }
    }
    if (!winners.empty()) {
        // A ron on a riichi declaration discard voids the riichi
        // (Majsoul, GPT audit P1-01): it was never established, so
        // no deposit was taken and no reach_accepted is logged.
        // The pending declaration is simply dropped; resolveRon
        // settles against the pool as it stood before the
        // declaration.
        pendingRiichiSeat = -1;
        resolveRon(winners, discarder, disc, sit);
        return {true, -1};
    }
    // The discard passed its ron window. If it was a riichi
    // declaration, the riichi is accepted NOW: the deposit is
    // taken, the stick joins the pool, and reach_accepted is
    // logged -- before any call resolution below, so its order
    // against pon / daiminkan events is unchanged. (One order
    // change vs the pre-P1-01 stream: owed kan-dora flips, paid
    // in runActorTurn before this call, now precede
    // reach_accepted; both events are transparent to consumers.)
    if (riichiDecl) {
        if (opt.validate && pendingRiichiSeat != discarder)
            violate("riichi declaration without a pending seat");
        scores[discarder] -= 1000;
        ++pool;
        st[discarder].riichi = true;
        st[discarder].dblRiichi = pendingDblRiichi;
        st[discarder].ippatsuOpen = true;
        pendingRiichiSeat = -1;
        logEvent({{"type", "reach_accepted"}, {"actor", discarder}});
        checkInvariants("reach_accepted");
    }
    // Defense D1 phase 1, public pass record (Codex audit B1):
    // this dahai resolved with no ron, so every other seat whose
    // riichi was already accepted when the discard opened has
    // publicly passed this tile type -- it is exactly safe against
    // that seat for the rest of the kyoku. Recorded for ALL such
    // seats (even when the tile could never have been ronned),
    // outside notePassFuriten's legalRon condition below, which
    // tracks the private furiten consequence instead. Event-order
    // note: for q != discarder, st[q].riichi is set only at that
    // seat's acceptance (above, in an earlier window), so it reads
    // exactly "accepted before this window opened"; the
    // discarder's own just-accepted riichi is irrelevant here
    // because the loop only visits the other seats.
    for (int k = 1; k <= 2; ++k) {
        const int q = (discarder + k) % 3;
        if (st[q].riichi) st[q].passedAfterRiichi[disc.type] = true;
    }
    notePassFuriten(discarder, disc, sit);
    // A pending suukaikan abort fires right after this discard;
    // calls on it are not processed (ron above took precedence).
    if (suukaikanPending) {
        resolveAbort("suukaikan");
        return {true, -1};
    }
    for (int k = 1; k <= 2; ++k) {
        const int q = (discarder + k) % 3;
        if (acts[q].type == ActType::Pon) {
            if (legalPon(q, disc)) {
                doPon(q, discarder, disc);
                return runActorTurn(q, false, PhysTile{-1, false}, false);
            }
            ++fallbacks;
            if (opt.validate) violate("illegal pon by seat " +
                                      std::to_string(q));
        } else if (acts[q].type == ActType::Daiminkan) {
            if (legalDaiminkan(q, disc)) {
                doDaiminkan(q, discarder, disc);
                PhysTile rinshan = drawRinshan();
                st[q].hand.push_back(rinshan);
                st[q].allDraws++;
                logEvent({{"type", "tsumo"},
                          {"actor", q},
                          {"pai", mjaiName(rinshan)}});
                checkInvariants("rinshan draw");
                return runActorTurn(q, true, rinshan, true);
            }
            ++fallbacks;
            if (opt.validate) violate("illegal daiminkan by seat " +
                                      std::to_string(q));
        }
    }
    return {false, (discarder + 1) % 3};
}

Game::Flow Game::runActorTurn(int actor, bool hasDrawn, PhysTile drawn,
                              bool fromRinshan) {
    while (true) {
        View v = buildView(actor, hasDrawn, drawn, fromRinshan);
        Action a = players[actor]->onDraw(v);
        if (!legalDrawAction(actor, a, hasDrawn, drawn, fromRinshan)) {
            ++fallbacks;
            if (opt.validate)
                violate("illegal draw action by seat " +
                        std::to_string(actor) + " type " +
                        std::to_string(static_cast<int>(a.type)) +
                        " tile " + std::to_string(a.tileType) +
                        " hasDrawn " + (hasDrawn ? "1" : "0") +
                        " rinshan " + (fromRinshan ? "1" : "0"));
            a = fallbackDrawAction(actor, hasDrawn, drawn);
        }
        switch (a.type) {
            case ActType::Tsumo:
                resolveTsumo(actor, drawn, fromRinshan);
                return {true, -1};
            case ActType::Kyushu:
                resolveAbort("kyushu kyuhai");
                return {true, -1};
            case ActType::Ankan:
            case ActType::Kakan: {
                const bool isAnkan = (a.type == ActType::Ankan);
                const PhysTile added = peekTile(actor, a.tileType);
                auto winners = collectChankan(
                    actor, isAnkan ? KanWindow::Ankan : KanWindow::Kakan,
                    a.tileType, added);
                if (!winners.empty()) {
                    resolveRon(winners, actor, added,
                               isAnkan ? Sit::None : Sit::Chankan);
                    return {true, -1};
                }
                completeKan(actor, a, isAnkan);
                // The owed dora flip was booked by noteKanCompleted;
                // it is paid at this player's next discard below (the
                // chankan window above ran on the pre-flip indicators).
                drawn = drawRinshan();
                st[actor].hand.push_back(drawn);
                st[actor].allDraws++;
                fromRinshan = true;
                hasDrawn = true;
                logEvent({{"type", "tsumo"},
                          {"actor", actor},
                          {"pai", mjaiName(drawn)}});
                checkInvariants("rinshan draw");
                continue;
            }
            case ActType::Nuki: {
                const PhysTile north = peekTile(actor, kNorth);
                auto winners = collectNukiRon(actor, north);
                if (!winners.empty()) {
                    resolveRon(winners, actor, north, Sit::None);
                    return {true, -1};
                }
                // Consume the drawn individual when the draw is
                // the North being nukied: it was appended to the
                // hand at the draw, and under riichi it is the
                // ONLY North that may leave (legality above) --
                // takeFromHand removes the FIRST North in hand
                // order, i.e. a held one when both are present
                // (Codex phase-4 verification, must-fix 5). Off
                // riichi the same drawn-first consumption is the
                // documented preference (rules-notes).
                PhysTile nt;
                if (drawn.type == kNorth) {
                    auto& h = st[actor].hand;
                    int idx = -1;
                    for (int i = static_cast<int>(h.size()) - 1;
                         i >= 0; --i)
                        if (h[i].type == kNorth) {
                            idx = i;
                            break;
                        }
                    if (idx >= 0) {
                        nt = h[idx];
                        h.erase(h.begin() + idx);
                    } else {
                        nt = takeFromHand(actor, kNorth, false);
                    }
                } else {
                    nt = takeFromHand(actor, kNorth, false);
                }
                st[actor].nukiTiles.push_back(nt);
                st[actor].ponCalledType = -1; // nuki supersedes it too
                ++callsMade;
                clearAllIppatsu();
                logEvent({{"type", "nukidora"}, {"actor", actor}});
                checkInvariants("nukidora");
                checkIppatsuCleared("nukidora");
                drawn = drawRinshan();
                st[actor].hand.push_back(drawn);
                st[actor].allDraws++;
                fromRinshan = true;
                hasDrawn = true;
                logEvent({{"type", "tsumo"},
                          {"actor", actor},
                          {"pai", mjaiName(drawn)}});
                checkInvariants("rinshan draw");
                continue;
            }
            default:
                // Unreachable (the legality check replaced any
                // non-draw action with the fallback); discard.
                a = fallbackDrawAction(actor, hasDrawn, drawn);
                [[fallthrough]];
            case ActType::Riichi:
            case ActType::Discard: {
                const bool decl = (a.type == ActType::Riichi);
                if (decl) {
                    // Declaration only: the deposit, the riichi
                    // flag and reach_accepted are deferred until
                    // the discard passes its ron window (see
                    // pendingRiichiSeat). A ronned declaration
                    // never stands in Majsoul, so nothing is
                    // charged or marked yet.
                    pendingRiichiSeat = actor;
                    pendingDblRiichi =
                        (st[actor].dahaiCount == 0 && callsMade == 0);
                    out.riichiDeclared[actor] = 1;
                    logEvent({{"type", "reach"}, {"actor", actor}});
                }
                PhysTile disc = takeFromHand(actor, a.tileType, a.discardRed);
                st[actor].ponCalledType = -1; // the post-pon discard
                // (the only decision the kuikae guard covers) is done
                st[actor].river.push_back(disc);
                st[actor].discardCounts[disc.type]++;
                st[actor].dahaiCount++;
                if (decl) {
                    // Pair the reach with this dahai (Codex B2):
                    // the declaration discard, with its ordinal
                    // including the discard itself.
                    st[actor].riichiDeclTile = disc.type;
                    st[actor].riichiDeclOrdinal = st[actor].dahaiCount;
                }
                logEvent({{"type", "dahai"},
                          {"actor", actor},
                          {"pai", mjaiName(disc)},
                          {"tsumogiri",
                           hasDrawn && disc == drawn}});
                checkInvariants("dahai");
                while (pendingKanDora > 0) {
                    flipDora();
                    --pendingKanDora;
                }
                return handleResponses(actor, disc, decl);
            }
        }
    }
}

// ------------------------------------------------------------------
// Kyoku / hanchan
// ------------------------------------------------------------------

void Game::buildWall(uint64_t seed) {
    wall.clear();
    auto add = [&](int type, int n) {
        for (int i = 0; i < n; ++i) wall.push_back({type, false});
    };
    add(0, 4); // 1m
    add(8, 4); // 9m
    for (int t = 9; t <= 17; ++t) add(t, 4);  // pinzu
    for (int t = 18; t <= 26; ++t) add(t, 4); // souzu
    for (int t = 27; t <= 33; ++t) add(t, 4); // honors
    // Exactly one red 5p and one red 5s:
    bool doneP = false, doneS = false;
    for (auto& t : wall) {
        if (t.type == 13 && !doneP) { t.red = true; doneP = true; }
        if (t.type == 22 && !doneS) { t.red = true; doneS = true; }
        if (doneP && doneS) break;
    }
    std::mt19937_64 rng(seed);
    std::shuffle(wall.begin(), wall.end(), rng);
}

KyokuOutcome Game::playKyoku(int ordinal, uint64_t wallSeed,
                             int kyokuInWind) {
    (void)ordinal;
    for (int p = 0; p < 3; ++p) st[p] = PState{};
    callsMade = 0;
    totalKans = 0;
    kansBy = {0, 0, 0};
    suukaikanPending = false;
    pendingKanDora = 0;
    indicatorsRevealed = 1;
    kyokuStartScores = scores;
    out = KyokuOutcome{};
    buildWall(wallSeed);
    drawPtr = 39;
    liveEnd = 94;
    for (int p = 0; p < 3; ++p)
        for (int i = 0; i < 13; ++i) st[p].hand.push_back(wall[p * 13 + i]);
    json tehai = json::array();
    for (int p = 0; p < 3; ++p) tehai.push_back(tileArr(st[p].hand));
    logEvent({{"type", "start_kyoku"},
              {"bakaze", tileName(27 + roundWindIdx)},
              {"kyoku", kyokuInWind},
              {"honba", honba},
              {"kyotaku", pool},
              {"oya", dealer},
              {"scores", scoresJson()},
              {"dora_marker", tileName(indicatorType(0))},
              {"tehai", tehai}});
    checkInvariants("start_kyoku");
    int actor = dealer;
    while (true) {
        if (drawable() == 0) {
            resolveExhaustive();
            break;
        }
        PhysTile drawn = drawLive();
        st[actor].hand.push_back(drawn);
        st[actor].liveDraws++;
        st[actor].allDraws++;
        st[actor].tempFuriten = false;
        logEvent({{"type", "tsumo"},
                  {"actor", actor},
                  {"pai", mjaiName(drawn)}});
        checkInvariants("tsumo");
        const bool windowWasOpen = st[actor].ippatsuOpen;
        Flow f = runActorTurn(actor, true, drawn, false);
        if (windowWasOpen) st[actor].ippatsuOpen = false;
        if (f.over) break;
        actor = f.next;
    }
    logEvent({{"type", "end_kyoku"}});
    return out;
}

} // namespace

HanchanResult playHanchan(std::array<Player*, 3> players, uint64_t seedBase,
                          const EngineOptions& opt) {
    Game g;
    g.players = players;
    g.opt = opt;
    g.logEvent({{"type", "start_game"}, {"seed", seedBase}});
    HanchanResult res;
    int dealer = 0, windIdx = 0, inWind = 1, ordinal = 0;
    while (true) {
        g.dealer = dealer;
        g.roundWindIdx = windIdx;
        const uint64_t ws =
            splitmix64(seedBase + 0x9e3779b97f4a7c15ULL * (ordinal + 1));
        KyokuOutcome o = g.playKyoku(ordinal, ws, inWind);
        res.kyoku.push_back(o);
        ++ordinal;
        bool tobi = false;
        for (int s : g.scores)
            if (s < 0) tobi = true;
        if (tobi) break;
        // West sudden death: in the West extension the hanchan ends
        // after ANY kyoku (renchan included) that leaves the top
        // score at >= 40000, not only after West 3.
        if (windIdx == 2) {
            const int top = std::max({g.scores[0], g.scores[1], g.scores[2]});
            if (top >= 40000) break;
        }
        if (o.abort || o.dealerRepeat) {
            // All-last dealer-top stop (agari-yame / tenpai-yame;
            // user-confirmed 2026-12-10, applied here): at the
            // final scheduled kyoku, a dealer who meets the
            // renchan condition -- a win, or tenpai at an
            // exhaustive draw (nagashi mangan with dealer tenpai
            // rides the same dealerRepeat flag) -- but is TOP
            // does not renchan; the hanchan ends. South 3 counts
            // as the final kyoku only when the top score has
            // reached 40000 (user ruling 2026-12-10,
            // interpretation B): below 40000 West entry is
            // pending, so the dealer renchans as usual. West 3
            // is the final kyoku unconditionally. Abortive draws
            // are exempt: they set dealerRepeat mechanically and
            // are not a renchan "condition" for this rule. Ties
            // are ranked by seat order from the first dealer
            // (seat 0 first, the same convention as the
            // leftover-pool award): the dealer is top only if no
            // seat is strictly above and no earlier-order seat
            // is level.
            const bool southLast = (windIdx == 1 && inWind == 3);
            const bool westLast = (windIdx == 2 && inWind == 3);
            if (!o.abort && (southLast || westLast)) {
                bool dealerTop = true;
                for (int p = 0; p < 3; ++p) {
                    if (p == dealer) continue;
                    if (g.scores[p] > g.scores[dealer] ||
                        (g.scores[p] == g.scores[dealer] && p < dealer))
                        dealerTop = false;
                }
                // Dealer top implies the dealer's score IS the
                // top score, so the 40000 line is checked on it.
                if (dealerTop &&
                    (westLast || g.scores[dealer] >= 40000))
                    break;
            }
            g.honba++;
            continue;
        }
        // Plain exhaustive draw: honba +1. Anything else reaching
        // here ended with a win (or a nagashi mangan settlement,
        // which is win-like for honba): honba resets to 0.
        g.honba = o.ryukyoku ? g.honba + 1 : 0;
        dealer = (dealer + 1) % 3;
        if (++inWind > 3) {
            if (windIdx == 0) {
                windIdx = 1;
                inWind = 1;
            } else if (windIdx == 1) {
                int top = std::max({g.scores[0], g.scores[1], g.scores[2]});
                if (top >= 40000) break;
                windIdx = 2;
                inWind = 1;
            } else {
                break;
            }
        }
    }
    // Leftover riichi sticks go to the top player (ties: earliest
    // seat in turn order from the first dealer, seat 0).
    if (g.pool > 0) {
        int top = 0;
        for (int p = 1; p < 3; ++p)
            if (g.scores[p] > g.scores[top]) top = p;
        g.scores[top] += 1000 * g.pool;
        g.pool = 0;
    }
    g.logEvent({{"type", "end_game"}, {"scores", g.scoresJson()}});
    res.finalScores = g.scores;
    res.violations = g.violations;
    res.fallbacks = g.fallbacks;
    return res;
}

} // namespace sim

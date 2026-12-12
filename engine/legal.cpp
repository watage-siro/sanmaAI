#include "legal.h"

#include <algorithm>
#include <numeric>

namespace sanma {
namespace {

bool validTile(int t) {
    return t >= 0 && t < kTileTypes;
}

bool usesTile(LegalActionKind kind) {
    return kind == LegalActionKind::Discard || kind == LegalActionKind::Riichi ||
           kind == LegalActionKind::Ankan || kind == LegalActionKind::Kakan;
}

bool menzen(const LegalState& s) {
    return std::none_of(s.melds.begin(), s.melds.end(), [](const Meld& m) {
        return m.kind == MeldKind::Pon || m.kind == MeldKind::Daiminkan ||
               m.kind == MeldKind::Kakan;
    });
}

int totalKans(const LegalState& s) {
    return std::accumulate(s.kansBy.begin(), s.kansBy.end(), 0);
}

int closedShanten(const Counts& closed, int meldSets) {
    return meldSets == 0 ? shanten(closed)
                         : shantenStandardFor(closed, 4 - meldSets);
}

} // namespace

bool completesShape(Counts closed, int meldSets, int tile) {
    if (!validTile(tile) || isSanmaPhantom(tile) || closed[tile] >= 4) return false;
    ++closed[tile];
    return closedShanten(closed, meldSets) == -1;
}

Counts waitCopies(const Counts& closed, const std::vector<Meld>& melds, int nukidora) {
    Counts used = closed, waits{};
    used[kNorth] += nukidora;
    for (const auto& m : melds)
        for (int t : m.tiles) ++used[t];
    for (int t = 0; t < kTileTypes; ++t)
        if (used[t] < 4 && completesShape(closed, melds.size(), t))
            waits[t] = 4 - used[t];
    return waits;
}

void retainPonWaits(MissedTiles& missed, const Counts& waits) {
    for (int t = 0; t < kTileTypes; ++t)
        if (!waits[t]) missed.reset(t);
}

namespace {

bool furiten(const LegalState& s) {
    if (s.tempFuriten || s.riichiFuriten) return true;
    // Only discarded types can furiten, so test those as waits
    // directly instead of enumerating the whole wait set: this is
    // the hot path (every ron window), and shanten() here is the
    // unmemoized DFS, unlike the sim's shantenFast-based helper.
    const int meldSets = static_cast<int>(s.melds.size());
    for (int t = 0; t < kTileTypes; ++t) {
        if (s.ownDiscardCounts[t] == 0 || s.hand[t] >= 4) continue;
        Counts withTile = s.hand;
        ++withTile[t];
        if (closedShanten(withTile, meldSets) == -1) return true;
    }
    return false;
}

ScoreContext winContext(const LegalState& s, bool tsumo, bool winTileRed) {
    ScoreContext ctx;
    ctx.seatWind = s.seatWind;
    ctx.roundWind = s.roundWind;
    ctx.tsumo = tsumo;
    ctx.riichi = s.dblRiichi ? 2 : (s.riichi ? 1 : 0);
    ctx.doraIndicators = s.doraIndicators;
    ctx.nukidora = s.nukidora;
    ctx.redFives = s.redFives + (!tsumo && winTileRed ? 1 : 0);
    if (tsumo && s.liveDraws == 1 && s.callsMade == 0) {
        ctx.tenhou = s.isDealer;
        ctx.chiihou = !s.isDealer;
    }
    return ctx;
}

bool winLegal(const LegalState& s, int tile, bool red, bool tsumo,
              bool situational) {
    Counts closed = s.hand;
    if (tsumo) --closed[tile];
    const ScoreContext ctx = winContext(s, tsumo, red);
    return scoreHand(closed, s.melds, tile, ctx).win ||
           (situational && fuForCompleteHand(closed, s.melds, tile, ctx) > 0);
}

bool ankanRonLegal(const LegalState& s, int tile, bool red) {
    const ScoreResult result = scoreHand(s.hand, s.melds, tile,
                                         winContext(s, false, red));
    return result.win && result.yakuman > 0 &&
           std::any_of(result.yaku.begin(), result.yaku.end(), [](const YakuHan& y) {
               return y.name.rfind("kokushi", 0) == 0;
           });
}

bool drawLegal(const LegalState& s, LegalAction a) {
    const int t = a.tileType;
    switch (a.kind) {
        case LegalActionKind::Tsumo:
            return s.hasDrawn && validTile(s.drawnType) &&
                   winLegal(s, s.drawnType, s.drawnRed, true,
                            s.drawnFromRinshan || s.drawable == 0);
        case LegalActionKind::Discard:
            return s.hand[t] > 0 && (s.hasDrawn || t != s.ponCalledType) &&
                   (!s.riichi || (s.hasDrawn && t == s.drawnType &&
                                  a.discardRed == s.drawnRed));
        case LegalActionKind::Riichi: {
            if (s.riichi || !menzen(s) || s.score < 1000 || s.drawable < 3 ||
                s.hand[t] <= 0)
                return false;
            Counts after = s.hand;
            --after[t];
            return closedShanten(after, static_cast<int>(s.melds.size())) == 0 &&
                   waitCopies(after, s.melds, s.nukidora) != Counts{};
        }
        case LegalActionKind::Ankan: {
            if (!s.hasDrawn || totalKans(s) >= 4 || s.hand[t] != 4 || s.drawable <= 0)
                return false;
            if (!s.riichi) return true;
            if (t != s.drawnType) return false;
            Counts before = s.hand;
            --before[t];
            Counts after = s.hand;
            after[t] -= 4;
            auto melds = s.melds;
            melds.push_back({MeldKind::Ankan, {t, t, t, t}});
            return waitCopies(before, s.melds, s.nukidora) ==
                   waitCopies(after, melds, s.nukidora);
        }
        case LegalActionKind::Kakan:
            return s.hasDrawn && totalKans(s) < 4 && s.drawable > 0 && s.hand[t] > 0 &&
                   std::any_of(s.melds.begin(), s.melds.end(), [t](const Meld& m) {
                       return m.kind == MeldKind::Pon && m.tiles.front() == t;
                   });
        case LegalActionKind::Nuki:
            return s.hasDrawn && s.hand[kNorth] > 0 && s.drawable > 0 &&
                   (!s.riichi || s.drawnType == kNorth);
        case LegalActionKind::Kyushu: {
            if (!s.hasDrawn || s.liveDraws != 1 || s.callsMade != 0) return false;
            int kinds = 0;
            for (int tile = 0; tile < kTileTypes; ++tile)
                if (s.hand[tile] > 0 && (tile >= 27 || tile % 9 == 0 || tile % 9 == 8))
                    ++kinds;
            return kinds >= 9;
        }
        default:
            return false;
    }
}

bool ronLegal(const LegalState& s, const WindowContext& w) {
    // Win first, furiten second: most response tiles do not complete
    // the hand, and the furiten wait scan is the expensive part.
    if (w.window == DecisionWindow::NukiResponse)
        return winLegal(s, kNorth, false, false, false) && !furiten(s);
    if (!validTile(w.tileType)) return false;
    if (w.window == DecisionWindow::KanResponse) {
        if (w.kan == KanKind::Ankan)
            return ankanRonLegal(s, w.tileType, w.tileRed) && !furiten(s);
        return winLegal(s, w.tileType, w.tileRed, false, true) && !furiten(s);
    }
    return winLegal(s, w.tileType, w.tileRed, false, s.drawable == 0 && w.discardFromLiveDraw) &&
           !furiten(s);
}

} // namespace

bool operator==(const LegalAction& a, const LegalAction& b) {
    return a.kind == b.kind && a.tileType == b.tileType && a.discardRed == b.discardRed;
}

bool isLegal(const LegalState& s, const WindowContext& w, LegalAction a) {
    if (a.discardRed && ((a.kind != LegalActionKind::Discard && a.kind != LegalActionKind::Riichi) ||
                         (a.tileType != 13 && a.tileType != 22))) return false;
    if (usesTile(a.kind) ? !validTile(a.tileType) : a.tileType != -1) return false;
    if (w.window == DecisionWindow::Draw) return drawLegal(s, a);

    switch (a.kind) {
        case LegalActionKind::Pass:
            return true;
        case LegalActionKind::Ron:
            return ronLegal(s, w);
        case LegalActionKind::Pon:
            return w.window == DecisionWindow::DiscardResponse && validTile(w.tileType) &&
                   !s.riichi && s.drawable > 0 && s.hand[w.tileType] >= 2;
        case LegalActionKind::Daiminkan:
            return w.window == DecisionWindow::DiscardResponse && validTile(w.tileType) &&
                   !s.riichi && s.drawable > 0 && s.hand[w.tileType] >= 3 &&
                   totalKans(s) < 4;
        default:
            return false;
    }
}

std::vector<LegalAction> legalActions(const LegalState& s, const WindowContext& w) {
    std::vector<LegalAction> actions;
    for (int i = static_cast<int>(LegalActionKind::Pass);
         i <= static_cast<int>(LegalActionKind::Kyushu); ++i) {
        const auto kind = static_cast<LegalActionKind>(i);
        const bool tiled = usesTile(kind);
        for (int t = tiled ? 0 : -1; t < (tiled ? kTileTypes : 0); ++t) {
            const LegalAction a{kind, t};
            if (isLegal(s, w, a)) actions.push_back(a);
        }
    }
    return actions;
}

} // namespace sanma

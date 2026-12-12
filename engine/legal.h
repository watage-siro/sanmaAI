#pragma once

#include <bitset>

#include "score.h"
#include "shanten.h"

namespace sanma {

enum class LegalActionKind { Pass, Discard, Riichi, Tsumo, Ron, Pon,
                             Daiminkan, Ankan, Kakan, Nuki, Kyushu };

struct LegalAction {
    LegalActionKind kind = LegalActionKind::Pass;
    // Discard, Riichi, Ankan and Kakan use a tile index. All others use -1.
    int tileType = -1;
    bool discardRed = false; // Discard / Riichi only.
};

bool operator==(const LegalAction&, const LegalAction&);

enum class DecisionWindow { Draw, DiscardResponse, KanResponse, NukiResponse };
enum class KanKind { Kakan, Ankan };

struct LegalState {
    Counts hand{};                    // Closed part, including the drawn tile on a draw.
    std::vector<Meld> melds;
    std::array<int, 3> kansBy{};
    int seatWind = 27;                 // Tile index: 27=E, 28=S, 29=W.
    int roundWind = 27;
    bool riichi = false;
    bool dblRiichi = false;
    int score = 0;
    int drawable = 0;                 // Live tiles remaining after the draw.
    Counts ownDiscardCounts{};        // Entire river history, including called tiles.
    bool tempFuriten = false;
    bool riichiFuriten = false;
    std::vector<int> doraIndicators;
    int nukidora = 0;
    int redFives = 0;                  // Closed hand + melds, excluding the response tile.
    bool hasDrawn = false;
    int drawnType = -1;
    bool drawnRed = false;            // Already accounted for in redFives.
    bool drawnFromRinshan = false;
    int liveDraws = 0;                 // Own live draws.
    int callsMade = 0;                 // All players' calls, including nuki.
    int ponCalledType = -1;           // Kuikae restriction immediately after pon.
    bool isDealer = false;
};

struct WindowContext {
    DecisionWindow window = DecisionWindow::Draw;
    int tileType = -1;                 // Discard or kan tile. Nuki always targets North.
    bool tileRed = false;
    bool riichiDeclaration = false;   // Context only; does not affect legality.
    KanKind kan = KanKind::Kakan;      // Used only in KanResponse.
    bool discardFromLiveDraw = true;   // DiscardResponse: eligible for houtei.
};

// Shape waits keyed by type, valued at 4 minus own use (no river/visibility).
Counts waitCopies(const Counts& closed, const std::vector<Meld>& melds, int nukidora);
bool completesShape(Counts closed, int meldSets, int tile);
using MissedTiles = std::bitset<kTileTypes>;
void retainPonWaits(MissedTiles& missed, const Counts& waits);

// The caller supplies a consistent snapshot (tile counts for the window,
// fixed sanma melds, and a drawn tile included in hand when hasDrawn is true).
// Malformed snapshots are outside the API contract. A noncanonical action
// or an action unavailable in the window is rejected.
// Riichi intentionally has no hasDrawn gate: after pon, menzen already fails.
// Ippatsu only adds to riichi yaku, and ura-dora are dora, not yaku.
// Locked discards must match drawnRed. Otherwise the caller resolves copies.
// Ron priority, pending four-kan abort masking, riichi cancellation on ron,
// and assignment of furiten after passing are the caller's responsibility.
bool isLegal(const LegalState& s, const WindowContext& w, LegalAction a);

// Ordered by kind, then by ascending tile type. Pass appears in every
// response window and is absent from the draw window. One entry per type,
// discardRed=false only. Check a locked red tsumogiri directly with isLegal.
std::vector<LegalAction> legalActions(const LegalState& s, const WindowContext& w);

} // namespace sanma

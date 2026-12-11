#include "ui/auction-house-price-policy.hpp"
#include <iostream>
#include <stdexcept>

using namespace auctionHousePrice;

static void Check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }

int main() {
    try {
        const std::vector<MarketLot> chanvre{
            {425, 1, 639},
            {425, 10, 2974},
            {425, 100, 19881},
            {425, 1000, 179997},
        };
        Check(SuggestPrice(425, 1, chanvre, {}) == 638, "Lot 1 takes lowest market price minus 1");
        Check(SuggestPrice(425, 10, chanvre, {}) == 2973, "Lot 10 takes lowest market price minus 1");
        Check(SuggestPrice(425, 100, chanvre, {}) == 19880, "Lot 100 takes lowest market price minus 1");
        Check(SuggestPrice(425, 1000, chanvre, {}) == 179996, "Lot 1000 takes lowest market price minus 1");

        // Multiple listings on the same tier (e.g. equipments): always pick the cheapest one.
        const std::vector<MarketLot> equips{
            {9001, 1, 450000},
            {9001, 1, 390000},
            {9001, 1, 420000},
        };
        Check(SuggestPrice(9001, 1, equips, {}) == 389999, "Multiple listings on same tier pick minimum minus 1");

        // Stale market list from a previously selected item must be ignored.
        Check(!SuggestPrice(289, 100, chanvre, {}), "Mismatched item GID produces no price");
        Check(!SuggestPrice(425, 50, chanvre, {}), "Missing quantity tier produces no price");
        Check(!SuggestPrice(0, 100, chanvre, {}), "Zero GID produces no price");
        Check(!SuggestPrice(425, 0, chanvre, {}), "Zero quantity produces no price");

        // Never suggest 0 kamas when the lowest listing is already 1 kama.
        Check(SuggestPrice(425, 1, {{425, 1, 1}}, {}) == 1, "Minimum price of 1 kama clamps to 1");
        Check(!SuggestPrice(425, 1, {{425, 1, 0}, {425, 1, -5}}, {}), "Non-positive market prices are ignored");

        // Self-undercut protection: match own cheapest listing instead of undercutting ourselves.
        const std::vector<MarketLot> ownCheapest{{425, 100, 19881}};
        Check(SuggestPrice(425, 100, chanvre, ownCheapest) == 19881, "Match own price when already cheapest");

        // Own listing more expensive than competitor: still undercut competitor by 1 kama.
        const std::vector<MarketLot> ownHigher{{425, 100, 21000}};
        Check(SuggestPrice(425, 100, chanvre, ownHigher) == 19880, "Undercut competitor when own lot is higher");

        // Own lot on a different quantity tier does not block undercutting the selected tier.
        const std::vector<MarketLot> ownOtherTier{{425, 10, 2974}};
        Check(SuggestPrice(425, 100, chanvre, ownOtherTier) == 19880, "Own lot on another quantity tier does not match");

        // Modifying a lot already for sale: lowered only when another seller is cheaper.
        const std::vector<MarketLot> listed{{425, 100, 21000}};
        const std::vector<MarketLot> withListed{{425, 100, 19881}, {425, 100, 21000}};
        Check(SuggestModifiedPrice(425, 100, 21000, withListed, listed) == 19880, "A listed lot undercut by a seller goes 1 kama below");
        const std::vector<MarketLot> stillCheapest{{425, 100, 19000}, {425, 100, 21000}};
        const std::vector<MarketLot> ownCheapestLot{{425, 100, 19000}};
        Check(!SuggestModifiedPrice(425, 100, 19000, stillCheapest, ownCheapestLot), "The cheapest listed lot keeps its price");
        Check(!SuggestModifiedPrice(425, 100, 19000, {{425, 100, 21000}}, ownCheapestLot), "Market without the own lot: never raised");
        Check(!SuggestModifiedPrice(425, 100, 19881, {{425, 100, 19881}, {425, 100, 19881}}, {{425, 100, 19881}}), "Tied with a seller: still the lowest price, kept");
        Check(SuggestModifiedPrice(425, 100, 21000, {{425, 100, 19000}, {425, 100, 21000}},
            {{425, 100, 19000}, {425, 100, 21000}}) == 19000, "Another own lot cheaper: matched, not undercut");
        Check(!SuggestModifiedPrice(425, 10, 21000, withListed, listed), "Another quantity tier: nothing");
        Check(!SuggestModifiedPrice(425, 100, 0, withListed, listed), "A lot without a price: nothing");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}

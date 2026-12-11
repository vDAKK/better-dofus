#pragma once
#include <cstdint>
#include <optional>
#include <vector>

// Auction house sell tab auto-pricing: suggests the lowest market lot price for the
// selected item and quantity minus 1 kama (clamped to >= 1), or matches the player's
// own lot price when they already hold the cheapest listing on that tier.
namespace auctionHousePrice {
struct MarketLot {
    int gid = 0;
    int quantity = 0;
    int64_t price = 0;
};

inline std::optional<int64_t> SuggestPrice(
    int currentGid,
    int quantity,
    const std::vector<MarketLot>& marketLots,
    const std::vector<MarketLot>& ownLots) {
    if (currentGid <= 0 || quantity <= 0) return std::nullopt;
    std::optional<int64_t> lowest;
    for (const auto& lot : marketLots) {
        if (lot.gid != currentGid || lot.quantity != quantity || lot.price <= 0) continue;
        if (!lowest || lot.price < *lowest) lowest = lot.price;
    }
    if (!lowest) return std::nullopt;
    for (const auto& own : ownLots) {
        if (own.gid == currentGid && own.quantity == quantity && own.price > 0 && own.price <= *lowest)
            return *lowest;
    }
    return *lowest > 1 ? (*lowest - 1) : 1;
}

// A lot already for sale, its price being modified: the same price, but only
// to lower it, when another lot of that item and quantity is now cheaper. A
// lot that is still the cheapest (or tied with the player's own cheapest)
// keeps its price, and a price is never raised.
inline std::optional<int64_t> SuggestModifiedPrice(
    int currentGid,
    int quantity,
    int64_t currentPrice,
    const std::vector<MarketLot>& marketLots,
    const std::vector<MarketLot>& ownLots) {
    if (currentPrice <= 0) return std::nullopt;
    const auto suggested = SuggestPrice(currentGid, quantity, marketLots, ownLots);
    if (!suggested || *suggested >= currentPrice) return std::nullopt;
    return suggested;
}
}

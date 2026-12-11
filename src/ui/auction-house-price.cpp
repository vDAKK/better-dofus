#include "ui/auction-house-price.hpp"
#include "ui/auction-house-price-policy.hpp"
#include "core/module.hpp"
#include <string>
#include <vector>

namespace {
using namespace managed;
using namespace auctionHousePrice;
constexpr const char* Sell = "Core.UILogic.TradeCenter.Sell";
// AuctionHouseSell fields verified at install time.
constexpr size_t SellQuantities = 584, SellCurrentLot = 664, SellCurrentObject = 744, SellItemCard = 1024;
constexpr size_t SellLots = 1376, SellOtherItems = 1384, SellMode = 1432, SellExchangeQuantity = 1448;
// BasicItemCardBinding struct fields (unboxed offsets inside m_itemCardBinding).
constexpr size_t CardInputPrice = 144 - 16, CardDropdownQuantity = 176 - 16;
// Core.UILogic.Components.Figma.Dropdown.selectedIndex.
constexpr size_t DropdownSelectedIndex = 1016;
// ItemToSale struct (40 bytes inside ItemToSale[] arrays).
constexpr size_t LotSize = 40, LotItem = 16 - 16, LotPrice = 24 - 16, LotQuantity = 44 - 16, LotInit = 48 - 16;
// Managed List<int> and SZ[] array layout.
constexpr size_t ListItems = 0x10, ListSize = 0x18;
constexpr size_t ArrayLength = 0x18, ArrayData = 0x20;

using BidListFn = void (*)(Obj, Obj, Method);
using QtyFn = void (*)(Obj, int, Method);
using LotFn = void (*)(Obj, void*, Method);
BidListFn originalBidList = nullptr;
QtyFn originalQuantity = nullptr;
LotFn originalStockLot = nullptr;
Method setInputValue{};
int depth = 0;
bool installed = false, reported = false;

struct Depth { Depth() { ++depth; } ~Depth() { --depth; } };
bool Ready() {
    return module && module->ready && module->servicesReady && !module->stopped && !module->stopRequested
        && module->settings.auctionHouseAutoPrice;
}
void Report(const char* where, const std::exception& error) {
    if (!reported) Log(std::string("AUCTION_PRICE_ERROR ") + where + ": " + error.what());
    reported = true;
}
void Field(Klass type, const char* name, size_t offset) {
    const auto field = api.class_get_field_from_name(type, name);
    if (!field || api.field_get_offset(field) != offset)
        throw std::runtime_error(std::string("Auction house price field layout: ") + name);
}
int ItemGid(Obj wrapper) {
    if (!wrapper) return 0;
    const auto result = api.Call(wrapper, "nfg");
    return result ? api.Value<int>(result) : 0;
}
// AuctionHouseSell stores the dropdown index in dd_quantity.selectedIndex / m_exchangeQuantity
// and maps index -> actual lot size (1, 10, 100, 1000) through List<int> m_quantities.
int SelectedQuantity(Obj sell, int explicitIndex = -1) {
    int idx = explicitIndex;
    if (idx < 0) {
        const auto dd = Read<Obj>(sell, SellItemCard + CardDropdownQuantity);
        idx = dd ? Read<int>(dd, DropdownSelectedIndex) : Read<int>(sell, SellExchangeQuantity);
    }
    if (idx < 0) return 0;
    const auto list = Read<Obj>(sell, SellQuantities);
    if (!list) return 0;
    const int size = Read<int>(list, ListSize);
    if (idx >= size) return 0;
    const auto items = Read<Obj>(list, ListItems);
    if (!items) return 0;
    const auto len = Read<size_t>(items, ArrayLength);
    if (static_cast<size_t>(idx) >= len) return 0;
    return Read<int>(static_cast<char*>(items) + ArrayData, static_cast<size_t>(idx) * sizeof(int));
}
std::vector<MarketLot> ReadLots(Obj sell, size_t arrayFieldOffset) {
    std::vector<MarketLot> out;
    const auto arr = Read<Obj>(sell, arrayFieldOffset);
    if (!arr) return out;
    const auto count = Read<size_t>(arr, ArrayLength);
    if (count == 0 || count > 2048) return out;
    const auto data = static_cast<char*>(arr) + ArrayData;
    out.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        const auto elem = data + i * LotSize;
        const auto wrapper = Read<Obj>(elem, LotItem);
        const auto price = Read<int64_t>(elem, LotPrice);
        const auto qty = Read<int>(elem, LotQuantity);
        if (!wrapper || price <= 0 || qty <= 0) continue;
        out.push_back({ItemGid(wrapper), qty, price});
    }
    return out;
}
void ApplySuggestedPrice(Obj sell, int explicitIndex = -1) {
    if (!sell || !Read<bool>(sell, SellMode)) return;
    const auto currentObject = Read<Obj>(sell, SellCurrentObject);
    if (!currentObject) return;
    const int gid = ItemGid(currentObject);
    const int qty = SelectedQuantity(sell, explicitIndex);
    if (gid <= 0 || qty <= 0) return;
    const auto inputPrice = Read<Obj>(sell, SellItemCard + CardInputPrice);
    if (!inputPrice) return;
    const auto marketLots = ReadLots(sell, SellOtherItems);
    if (marketLots.empty()) return;
    const auto ownLots = ReadLots(sell, SellLots);
    const auto suggested = SuggestPrice(gid, qty, marketLots, ownLots);
    if (!suggested) return;
    const std::string text = std::to_string(*suggested);
    Ref managedText(api.string_new(text.c_str()));
    api.Invoke(setInputValue, inputPrice, {managedText.get()});
}
// The modification of a lot already for sale (m_mode false, the lot chosen in
// the list of lots for sale, m_currentItemToSale): its item, quantity and
// price are the lot's own. Lowered only when another lot is now cheaper.
void ApplyModifiedPrice(Obj sell) {
    if (!sell || Read<bool>(sell, SellMode)) return;
    const auto lot = static_cast<char*>(sell) + SellCurrentLot;
    const auto wrapper = Read<Obj>(lot, LotItem);
    const int gid = ItemGid(wrapper);
    const int qty = Read<int>(lot, LotQuantity);
    const auto price = Read<int64_t>(lot, LotPrice);
    if (gid <= 0 || qty <= 0 || price <= 0) return;
    const auto inputPrice = Read<Obj>(sell, SellItemCard + CardInputPrice);
    if (!inputPrice) return;
    const auto marketLots = ReadLots(sell, SellOtherItems);
    if (marketLots.empty()) return;
    const auto suggested = SuggestModifiedPrice(gid, qty, price, marketLots, ReadLots(sell, SellLots));
    if (!suggested) return;
    const std::string text = std::to_string(*suggested);
    Ref managedText(api.string_new(text.c_str()));
    api.Invoke(setInputValue, inputPrice, {managedText.get()});
}

void BidListHook(Obj sell, Obj message, Method method) {
    originalBidList(sell, message, method);
    if (depth || !sell || !Ready()) return;
    Depth inside;
    try { ApplySuggestedPrice(sell); ApplyModifiedPrice(sell); }
    catch (const std::exception& error) { Report("bidList", error); }
}
// A lot chosen in the list of lots for sale: the market list may already be
// that item's, without a new answer from the server.
void StockLotHook(Obj sell, void* lot, Method method) {
    originalStockLot(sell, lot, method);
    if (depth || !sell || !Ready()) return;
    Depth inside;
    try { ApplyModifiedPrice(sell); }
    catch (const std::exception& error) { Report("stockLot", error); }
}
void QuantityHook(Obj sell, int quantityIndex, Method method) {
    originalQuantity(sell, quantityIndex, method);
    if (depth || !sell || !Ready()) return;
    Depth inside;
    try { ApplySuggestedPrice(sell, quantityIndex); }
    catch (const std::exception& error) { Report("quantity", error); }
}
}

void InstallAuctionHousePrice() {
    if (installed) return;
    try {
        const auto sell = api.Class("Core.dll", Sell, "AuctionHouseSell");
        Field(sell, "m_quantities", SellQuantities);
        Field(sell, "m_currentItemToSale", SellCurrentLot);
        Field(sell, "m_currentObject", SellCurrentObject);
        Field(sell, "m_itemCardBinding", SellItemCard);
        Field(sell, "itemsToSale", SellLots);
        Field(sell, "m_otherItemsDataProvider", SellOtherItems);
        Field(sell, "m_mode", SellMode);
        Field(sell, "m_exchangeQuantity", SellExchangeQuantity);
        const auto card = api.Class("Core.dll", "Core.UILogic.Bindings", "BasicItemCardBinding");
        Field(card, "_inputPrice", CardInputPrice + 16);
        Field(card, "_dd_quantity", CardDropdownQuantity + 16);
        Field(api.Class("Core.dll", "Core.UILogic.Components.Figma", "Dropdown"), "selectedIndex", DropdownSelectedIndex);
        const auto isSelected = api.FindVerified(sell, "ItemSelectedToBeRemoved", 1, 0x28C95B0);
        const auto lot = api.class_from_type(api.method_get_param(isSelected, 0));
        if (!lot || !api.class_is_valuetype(lot)) throw std::runtime_error("Auction house price lot type");
        Field(lot, "itemWrapper", LotItem + 16);
        Field(lot, "price", LotPrice + 16);
        Field(lot, "quantity", LotQuantity + 16);
        Field(lot, "isInit", LotInit + 16);
        api.FindVerified(api.Class("Core.dll", "", "me"), "nfg", 0, 0xF29740);
        setInputValue = api.FindVerified(api.Class("Core.dll", "Core.UILogic.Components.Figma", "TextInput"), "SetValue", 1, 0x17E3730);
        AddHook(api.FindVerified(sell, "OnBidObjectListUpdate", 1, 0x28CAAE0), 0x28CAAE0,
            reinterpret_cast<void*>(&BidListHook), reinterpret_cast<void**>(&originalBidList));
        AddHook(api.FindVerified(sell, "OnCbQuantitySelected", 1, 0x28CC130), 0x28CC130,
            reinterpret_cast<void*>(&QuantityHook), reinterpret_cast<void**>(&originalQuantity));
        AddHook(api.FindVerified(sell, "OnSelectItemFromStockItemList", 1, 0x28D2AE0), 0x28D2AE0,
            reinterpret_cast<void*>(&StockLotHook), reinterpret_cast<void**>(&originalStockLot));
        installed = true;
        Log("AUCTION_PRICE_READY");
    } catch (const std::exception& error) {
        Log(std::string("AUCTION_PRICE_UNAVAILABLE ") + error.what());
        throw;
    }
}

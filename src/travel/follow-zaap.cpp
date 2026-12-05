#include "travel/follow-zaap.hpp"
#include "travel/follow-zaap-policy.hpp"
#include "travel/chat-travel.hpp"
#include "core/module.hpp"
#include <cstdlib>

namespace {
using namespace managed;

constexpr const char* DataImage = "Ankama.Dofus.Core.DataCenter.dll";
constexpr const char* WorldSpace = "Core.DataCenter.Metadata.World";

bool installed = false;
bool partyReadReady = false;
bool reportedError = false;
uint64_t nextTick = 0;
follow_zaap::Policy policy;

Klass characterClass{}, routeClass{}, mapInfoClass{}, subRootClass{}, subAreaClass{}, dataCenterClass{};
Klass hubClass{}, displayClass{}, slotClass{}, memberClass{}, companionClass{};
Method following{}, currentMap{}, inBag{}, playerId{}, routeActive{};
Method mapInfo{}, mapSubArea{}, subAreas{}, subAreaById{}, subAreaWorld{}, memberId{};

bool Is(Obj object, Klass klass) { return object && klass && api.object_get_class(object) == klass; }
void RequireField(Klass type, const char* name, size_t offset) {
    if (api.field_get_offset(api.FieldInfo(type, name)) != offset) {
        throw std::runtime_error(std::string("Follow zaap field layout: ") + name);
    }
}

int Count(Obj list, int limit) {
    if (!list) return 0;
    const int n = api.Value<int>(api.Call(list, "get_Count"));
    if (n < 0 || n > limit) throw std::runtime_error("Follow zaap list bounds");
    return n;
}

bool MapCoords(int64_t mapId, int& x, int& y, int& world) {
    if (mapId <= 0) return false;
    Ref info(api.Invoke(mapInfo, nullptr, {&mapId}));
    if (!Is(info.get(), mapInfoClass)) return false;
    Ref area(api.Invoke(mapSubArea, info.get()));
    if (!Is(area.get(), subAreaClass)) return false;
    x = Read<int16_t>(info.get(), 0x18);
    y = Read<int16_t>(info.get(), 0x1A);
    world = api.Value<int>(api.Invoke(subAreaWorld, area.get()));
    return world >= 0;
}

// Synthetic non-zero key encoding (world, x, y) for party-fallback targets.
int64_t MakeCoordKey(int x, int y, int world) {
    const uint64_t wx = static_cast<uint64_t>(world & 0xFFFF);
    const uint64_t ux = static_cast<uint64_t>(static_cast<int32_t>(x) + 32768) & 0xFFFF;
    const uint64_t uy = static_cast<uint64_t>(static_cast<int32_t>(y) + 32768) & 0xFFFF;
    // Bit 62 set so it never collides with real positive 32-bit mapIds.
    return static_cast<int64_t>((1ULL << 62) | (wx << 32) | (ux << 16) | uy);
}

// Reads ONLY the party leader's last known coordinates (PartyDisplayUi.leaderId
// and lg.ddkv isLeader). Used as fallback when Dofus's native walking autopilot
// stopped/refused (e.g. leader teleported to Frigost/Otomai/Incarnam where no
// walking path exists). Also flags when the local character is itself the leader.
follow_zaap::Target ReadPartyLeader(Obj character, int hereX, int hereY, int hereWorld, bool& selfIsLeader) {
    selfIsLeader = false;
    if (!partyReadReady || !character) return {};
    try {
        Ref hub(module->FindService("fqv"));
        if (!Is(hub.get(), hubClass)) return {};
        Ref display(api.Field(hub.get(), "dytb"));
        if (!Is(display.get(), displayClass)) return {};
        if (*static_cast<bool*>(api.FieldAddress(display.get(), "isArenaParty"))) return {};
        const auto self = api.Value<int64_t>(api.Invoke(playerId, character));
        if (self <= 0) return {};
        const auto leaderId = *static_cast<int64_t*>(api.FieldAddress(display.get(), "leaderId"));
        if (leaderId == self) {
            selfIsLeader = true;
            return {};
        }
        Ref slots(api.Field(display.get(), "m_partyMemberSlots"));
        if (!slots.get()) return {};
        Ref root(api.Invoke(subAreas, nullptr));
        if (!root.get()) return {};

        for (int i = 0, n = Count(slots.get(), 128); i < n; ++i) {
            Ref slot(api.Call(slots.get(), "get_Item", {&i}));
            if (!Is(slot.get(), slotClass) || *static_cast<bool*>(api.FieldAddress(slot.get(), "m_isWaitingMember"))) continue;
            Ref member(api.Field(slot.get(), "partyMemberWrapper"));
            if (!Is(member.get(), memberClass) || Is(member.get(), companionClass)) continue;
            if (!*static_cast<bool*>(api.FieldAddress(member.get(), "ddku"))) continue;
            const auto id = api.Value<int64_t>(api.Invoke(memberId, member.get()));
            if (id <= 0) continue;
            const bool isLeaderFlag = *static_cast<bool*>(api.FieldAddress(member.get(), "ddkv"));
            const bool isLeader = (leaderId > 0) ? (id == leaderId) : isLeaderFlag;
            if (!isLeader) continue;
            if (id == self) {
                selfIsLeader = true;
                return {};
            }
            const int x = *static_cast<int32_t*>(api.FieldAddress(member.get(), "ddll"));
            const int y = *static_cast<int32_t*>(api.FieldAddress(member.get(), "ddlm"));
            int subId = *static_cast<int16_t*>(api.FieldAddress(member.get(), "ddln"));
            if (subId <= 0 || std::abs(x) > 10000 || std::abs(y) > 10000) return {};
            Ref area(api.Invoke(subAreaById, root.get(), {&subId}));
            if (!Is(area.get(), subAreaClass)) return {};
            const int world = api.Value<int>(api.Invoke(subAreaWorld, area.get()));
            if (world < 0) return {};
            const bool otherWorld = (world != hereWorld);
            const int dist = std::abs(x - hereX) + std::abs(y - hereY);
            if (otherWorld || dist >= follow_zaap::MinDistance) {
                return {MakeCoordKey(x, y, world), x, y, world};
            }
            return {};
        }
    } catch (...) {}
    return {};
}

bool Available() {
    return installed && module && module->ready && module->servicesReady &&
        !module->stopped && !module->stopRequested && ChatTravelAvailable();
}

} // namespace

bool FollowZaapAvailable() { return installed; }

void RestoreFollowZaap() {
    policy.Reset();
    nextTick = 0;
}

void TickFollowZaap() {
    if (!Available()) { RestoreFollowZaap(); return; }
    if (!module->settings.followAutoZaap) {
        policy.Reset();
        return;
    }
    const auto now = GetTickCount64();
    if (now < nextTick) return;
    nextTick = now + 250;

    try {
        Ref character(module->FindService("fng"));
        Ref routeService(module->FindService("fjs"));
        if (!Is(character.get(), characterClass) || !Is(routeService.get(), routeClass)) {
            policy.Reset();
            return;
        }

        follow_zaap::Sample s;
        s.now = now;
        s.enabled = module->settings.followAutoZaap;
        s.following = api.Value<bool>(api.Invoke(following, character.get()));
        s.inCombat = module->InCombat();
        s.inBag = api.Value<bool>(api.Invoke(inBag, character.get()));
        s.chatTravelBusy = ChatTravelActive();

        Ref location(api.Invoke(currentMap, character.get()));
        s.hereMap = location.get() ? *static_cast<int64_t*>(api.FieldAddress(location.get(), "m_mapId")) : 0;
        if (!MapCoords(s.hereMap, s.hereX, s.hereY, s.hereWorld)) {
            s.hereWorld = -1;
        }

        const bool active = api.Value<bool>(api.Invoke(routeActive, routeService.get()));
        const bool pending = api.Value<bool>(api.Field(routeService.get(), "dsjd"));
        s.routeActive = active || pending;
        if (s.routeActive) {
            Ref destination(api.Field(routeService.get(), "dsjs"));
            const int64_t destMap = destination.get()
                ? static_cast<int64_t>(api.Value<uint32_t>(api.Field(destination.get(), "id")))
                : 0;
            int tx = 0, ty = 0, tw = -1;
            if (MapCoords(destMap, tx, ty, tw)) {
                s.routeTarget = {destMap, tx, ty, tw};
            }
        }

        if (s.following && !s.inCombat && !s.inBag && s.hereWorld >= 0) {
            bool selfIsLeader = false;
            s.partyFallback = ReadPartyLeader(character.get(), s.hereX, s.hereY, s.hereWorld, selfIsLeader);
            if (selfIsLeader) s.following = false;
        }

        const auto decision = policy.Observe(s);
        if (decision.action == follow_zaap::Action::TriggerZaap) {
            Log("FOLLOW_ZAAP_EVALUATE x=" + std::to_string(decision.target.x) +
                " y=" + std::to_string(decision.target.y) +
                " world=" + std::to_string(decision.target.world) +
                " source=" + (s.routeActive ? "route" : "party"));
            StartFollowZaapTravel({decision.target.x, decision.target.y, decision.target.world});
        }
        reportedError = false;
    } catch (const std::exception& e) {
        if (!reportedError) {
            Log(std::string("FOLLOW_ZAAP_ERROR ") + e.what());
            reportedError = true;
        }
        policy.Reset();
    }
}

void InstallFollowZaap() {
    try {
        if (!ChatTravelAvailable()) throw std::runtime_error("Chat travel unavailable");
        const auto verify = [](const char* type, const char* name, int argc, uintptr_t rva) {
            return api.FindVerified(api.Class("Core.dll", "", type), name, argc, rva);
        };
        characterClass = api.Class("Core.dll", "", "esg");
        routeClass = api.Class("Core.dll", "", "faw");
        following = verify("esg", "zcl", 0, 0x18B0510);
        currentMap = verify("esg", "zeo", 0, 0x18516B0);
        inBag = verify("esg", "zfr", 0, 0x18B10B0);
        playerId = verify("esg", "zcx", 0, 0x18B07F0);
        routeActive = verify("faw", "bcdi", 0, 0x7D3390);
        mapInfoClass = api.Class(DataImage, WorldSpace, "MapInformationData");
        subAreaClass = api.Class(DataImage, WorldSpace, "SubAreaData");
        mapInfo = api.FindVerified(mapInfoClass, "GetMapInformationById", 1, 0x7B5980);
        mapSubArea = api.FindVerified(mapInfoClass, "get_subArea", 0, 0x7B5C30);
        subAreaWorld = api.FindVerified(subAreaClass, "get_worldmapId", 0, 0x7C27C0);

        // Optional party-member fallback (for cross-island Zaaps where native walk stops).
        try {
            hubClass = api.Class("Core.dll", "", "ghu");
            displayClass = api.Class("Core.dll", "Core.UILogic.Party", "PartyDisplayUi");
            slotClass = api.Class("Core.dll", "Core.UILogic.Party", "PartyMember");
            memberClass = api.Class("Core.dll", "", "lg");
            companionClass = api.Class("Core.dll", "", "lf");
            RequireField(displayClass, "leaderId", 0x1B0);
            RequireField(displayClass, "isArenaParty", 0x1D0);
            RequireField(memberClass, "ddku", 0x20);
            RequireField(memberClass, "ddkv", 0x21);
            RequireField(memberClass, "ddll", 0x68);
            RequireField(memberClass, "ddlm", 0x6C);
            RequireField(memberClass, "ddln", 0x70);
            subRootClass = api.Class(DataImage, WorldSpace, "SubAreasDataRoot");
            dataCenterClass = api.Class(DataImage, "Core.DataCenter", "DataCenterModule");
            memberId = api.FindVerified(memberClass, "oab", 0, 0x68E2B0);
            subAreas = api.FindVerified(dataCenterClass, "get_subAreasDataRoot", 0, 0x7B31C0);
            subAreaById = api.FindVerified(subRootClass, "GetSubAreaById", 1, 0x7C27E0);
            partyReadReady = true;
        } catch (const std::exception& e) {
            partyReadReady = false;
            Log(std::string("FOLLOW_ZAAP_PARTY_FALLBACK_UNAVAILABLE ") + e.what());
        }

        installed = true;
    } catch (const std::exception& e) {
        installed = false;
        Log(std::string("FOLLOW_ZAAP_UNAVAILABLE ") + e.what());
        throw;
    }
}

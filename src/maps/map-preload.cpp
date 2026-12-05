#include "maps/map-preload.hpp"
#include "maps/map-transitions.hpp"
#include "core/module.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <deque>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {
using namespace managed;
// Bounded zone LRU cache: retains recent ClientMapData and Sprite Addressables
// handles across transitions so native uu.Release does not drop shared zone
// assets back to disk between neighboring maps.
constexpr size_t MaxCachedMaps = 20;
constexpr size_t MaxCachedSprites = 1500;
constexpr size_t MaxSpritesPerMap = 1024;
constexpr size_t MaxScanElements = 16384;
constexpr size_t MaxNegativeMaps = 128;
// Adaptive budgets: aggressive for known destination / autopilot path, gentle
// for background 4-neighbor preloading (paused while autopilot or transition runs).
constexpr size_t UrgentMaxPending = 48, BgMaxPending = 12;
constexpr int UrgentMaxStarts = 32, BgMaxStarts = 8;
constexpr int UrgentScanSteps = 1024, BgScanSteps = 512;
constexpr int UrgentBudgetMs = 4, BgBudgetMs = 2;
constexpr int AutopilotLookahead = 3;
constexpr ULONGLONG BgTickIntervalMs = 32;

Klass addressesClass{}, inputClass{}, mapClass{}, spriteClass{}, handleClass{};
Klass mapServiceClass{}, routeClass{}, edgeClass{}, vertexClass{};
Method locate{}, provide{}, release{}, getManager{}, isValid{}, isDone{}, status{}, result{};
Method mapReady{}, mapData{}, routeActive{};
Ref manager;

struct MapEntry {
    Ref handle;
    bool done = false;
    bool scanned = false;
    uint64_t lastUse = 0;
    std::vector<int> spriteIds;
};
struct SpriteEntry {
    Ref handle;
    bool done = false;
    uint64_t lastUse = 0;
};
struct ScanState {
    int64_t mapId = -1;
    bool urgent = false;
    bool fromCache = false;
    Ref data, groups, elements;
    int layer = 0, group = 0, element = 0;
    size_t inspected = 0;
    std::unordered_set<int> seen;
    std::vector<int> collected;
    void Reset() {
        mapId = -1; urgent = false; fromCache = false;
        data.reset(); groups.reset(); elements.reset();
        layer = group = element = 0; inspected = 0;
        seen.clear(); collected.clear();
    }
};

std::unordered_map<int64_t, MapEntry> mapCache;
std::unordered_map<int, SpriteEntry> spriteCache;
std::unordered_set<int64_t> unavailableMaps;
std::deque<int64_t> urgentMaps, bgMaps;
std::unordered_set<int64_t> queuedUrgentMaps, queuedBgMaps;
std::deque<int> urgentSprites, bgSprites;
std::unordered_set<int> queuedUrgentSprites, queuedBgSprites;
ScanState scan;
uint64_t lruClock = 0;
int64_t observed = -1, currentMapId = -1, urgentTarget = -1;
int pack = 0;
ULONGLONG urgentStarted = 0, nextTick = 0;
size_t urgentNewLoaded = 0, urgentCacheHits = 0, missedSprites = 0;
bool installed = false, faulted = false, reportedReady = false;
const char* scanStop = "pending";

bool Exact(Obj object, Klass klass) { return object && klass && api.object_get_class(object) == klass; }
int Count(Obj list, int maximum) {
    if (!list) return 0;
    const int count = api.Value<int>(api.Call(list, "get_Count"));
    if (count < 0 || count > maximum) throw std::runtime_error("Map preload collection bounds");
    return count;
}
Obj Item(Obj list, int index) { return api.Call(list, "get_Item", {&index}); }
bool HandleFlag(Method method, Obj handle) {
    if (!Exact(handle, handleClass)) throw std::runtime_error("Map preload handle type mismatch");
    return api.Value<bool>(api.Invoke(method, api.object_unbox(handle)));
}
void ReleaseHandle(Ref& handle) {
    if (!handle.get()) return;
    if (HandleFlag(isValid, handle.get()))
        api.Invoke(release, manager.get(), {api.object_unbox(handle.get())});
    handle.reset();
}
void ClearQueues() {
    scan.Reset();
    urgentMaps.clear(); bgMaps.clear();
    queuedUrgentMaps.clear(); queuedBgMaps.clear();
    urgentSprites.clear(); bgSprites.clear();
    queuedUrgentSprites.clear(); queuedBgSprites.clear();
}
void ClearBackgroundQueues() {
    bgMaps.clear(); queuedBgMaps.clear();
    bgSprites.clear(); queuedBgSprites.clear();
}
void ReleaseAssets() {
    ClearQueues();
    unavailableMaps.clear();
    // Retain ownership on failure so shutdown can retry. Release only handles
    // returned to this module, never uu.Release or native map cache entries.
    for (auto it = spriteCache.begin(); it != spriteCache.end(); ) {
        ReleaseHandle(it->second.handle);
        it = spriteCache.erase(it);
    }
    for (auto it = mapCache.begin(); it != mapCache.end(); ) {
        ReleaseHandle(it->second.handle);
        it = mapCache.erase(it);
    }
    manager.reset();
    currentMapId = -1; urgentTarget = -1; pack = 0;
    reportedReady = false; urgentNewLoaded = 0; urgentCacheHits = 0; missedSprites = 0;
    scanStop = "pending";
}
bool StartHandle(const std::string& key, Klass klass, Ref& outHandle) {
    Ref implementation(api.StaticField(addressesClass, "m_AddressablesInstance"));
    if (!implementation.get()) return false; // Do not initialize/load catalogs speculatively.
    Ref type(api.type_get_object(api.class_get_type(klass)));
    Ref address(api.string_new(key.c_str()));
    Obj locations = nullptr;
    const bool found = api.Value<bool>(api.Invoke(locate, implementation.get(), {address.get(), type.get(), &locations}));
    Ref roots(locations);
    if (!found || Count(roots.get(), 32) != 1) return false; // Ambiguous address: native fallback.
    Ref location(Item(roots.get(), 0));
    if (!location.get()) return false;
    if (!manager.get()) manager.reset(api.Invoke(getManager, nullptr));
    if (!manager.get()) return false;
    bool releaseDependencies = true;
    Ref handle(api.Invoke(provide, manager.get(), {location.get(), type.get(), &releaseDependencies}));
    if (!HandleFlag(isValid, handle.get())) throw std::runtime_error("Invalid map preload operation");
    outHandle = std::move(handle);
    return true;
}
size_t PendingOperations() {
    size_t pending = 0;
    for (const auto& [id, entry] : mapCache) if (!entry.done) ++pending;
    for (const auto& [id, entry] : spriteCache) if (!entry.done) ++pending;
    return pending;
}
void TouchSprites(const std::vector<int>& ids, bool urgent, bool countHits) {
    for (const int id : ids) {
        auto it = spriteCache.find(id);
        if (it != spriteCache.end()) {
            it->second.lastUse = ++lruClock;
            if (countHits) ++urgentCacheHits;
            continue;
        }
        if (urgent) {
            if (queuedUrgentSprites.insert(id).second) urgentSprites.push_back(id);
        } else {
            if (!queuedUrgentSprites.count(id) && queuedBgSprites.insert(id).second) bgSprites.push_back(id);
        }
    }
}
void EvictOldestMap(const std::unordered_set<int64_t>& pinned) {
    while (mapCache.size() >= MaxCachedMaps) {
        auto victim = mapCache.end();
        for (auto it = mapCache.begin(); it != mapCache.end(); ++it) {
            if (!it->second.done || it->first == scan.mapId || pinned.count(it->first)) continue;
            if (victim == mapCache.end() || it->second.lastUse < victim->second.lastUse) victim = it;
        }
        if (victim == mapCache.end()) break;
        ReleaseHandle(victim->second.handle);
        mapCache.erase(victim);
    }
}
void EvictOldestSprite() {
    while (spriteCache.size() >= MaxCachedSprites) {
        auto victim = spriteCache.end();
        for (auto it = spriteCache.begin(); it != spriteCache.end(); ++it) {
            if (!it->second.done) continue;
            if (victim == spriteCache.end() || it->second.lastUse < victim->second.lastUse) victim = it;
        }
        if (victim == spriteCache.end()) break;
        ReleaseHandle(victim->second.handle);
        spriteCache.erase(victim);
    }
}
bool RefreshPack() {
    Ref container(api.Call(module->cached.get(), "get_dofusOptionsContainer"));
    Ref setting(api.Field(container.get(), "currentTexturePack"));
    const int current = api.Value<int>(api.Call(setting.get(), "get_property"));
    if (current != 1 && current != 2 && current != 4) return false;
    if (pack != 0 && pack != current) {
        Log("MAP_PRELOAD_PACK_CHANGED from=" + std::to_string(pack) + " to=" + std::to_string(current));
        ReleaseAssets();
    }
    pack = current;
    return true;
}
void EnqueueMap(int64_t mapId, bool urgent, bool primaryTarget, const char* source, ULONGLONG now) {
    if (mapId <= 0 || mapId > INT_MAX) return;
    if (unavailableMaps.count(mapId)) return;
    auto it = mapCache.find(mapId);
    if (it != mapCache.end()) {
        it->second.lastUse = ++lruClock;
        if (it->second.scanned) {
            const bool newPrimary = primaryTarget && mapId != urgentTarget;
            if (newPrimary) {
                urgentTarget = mapId; urgentStarted = now; reportedReady = false;
                urgentNewLoaded = 0; urgentCacheHits = 0;
                TouchSprites(it->second.spriteIds, true, true);
                Log("MAP_PRELOAD_BEGIN map=" + std::to_string(mapId) + " source=" + source +
                    " pack=" + std::to_string(pack) + " hit=map-cached sprites=" + std::to_string(it->second.spriteIds.size()));
            } else {
                // Re-queue only sprites that were evicted from the sprite LRU, without resetting telemetry.
                TouchSprites(it->second.spriteIds, urgent, false);
            }
            return;
        }
    }
    if (urgent) {
        if (primaryTarget && mapId != urgentTarget) {
            urgentTarget = mapId; urgentStarted = now; reportedReady = false;
            urgentNewLoaded = 0; urgentCacheHits = 0;
            Log("MAP_PRELOAD_BEGIN map=" + std::to_string(mapId) + " source=" + source +
                " pack=" + std::to_string(pack) + " cachedMaps=" + std::to_string(mapCache.size()) +
                " cachedSprites=" + std::to_string(spriteCache.size()));
        }
        if (it == mapCache.end() && queuedUrgentMaps.insert(mapId).second) urgentMaps.push_back(mapId);
    } else {
        if (it == mapCache.end() && !queuedUrgentMaps.count(mapId) && queuedBgMaps.insert(mapId).second)
            bgMaps.push_back(mapId);
    }
}
void BeginScan(int64_t mapId, Obj data, bool urgent, bool fromCache) {
    if (!Exact(data, mapClass) || api.Value<int>(api.Field(data, "id")) != mapId)
        throw std::runtime_error("Preloaded map ID mismatch");
    scan.Reset();
    scan.mapId = mapId;
    scan.urgent = urgent;
    scan.fromCache = fromCache;
    scan.data.reset(data);
    scanStop = "pending";
}
void ScanSprites(bool urgent) {
    if (!scan.data.get()) return;
    constexpr std::array<const char*, 3> layers{"backgroundMapElements", "middlegroundMapElements", "foregroundMapElements"};
    const int maxSteps = urgent ? UrgentScanSteps : BgScanSteps;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(urgent ? UrgentBudgetMs : BgBudgetMs);
    for (int steps = 0; steps < maxSteps && std::chrono::steady_clock::now() < deadline; ++steps) {
        if (scan.layer == 3 || scan.seen.size() == MaxSpritesPerMap || scan.inspected >= MaxScanElements) {
            scanStop = scan.layer == 3 ? "complete" : scan.seen.size() == MaxSpritesPerMap ? "sprite-limit" : "element-limit";
            if (scan.fromCache) {
                if (auto it = mapCache.find(scan.mapId); it != mapCache.end()) {
                    it->second.scanned = true;
                    it->second.spriteIds = std::move(scan.collected);
                }
            }
            if (scan.urgent && scan.mapId == urgentTarget) {
                Log("MAP_PRELOAD_SCAN map=" + std::to_string(scan.mapId) + " uniqueSprites=" + std::to_string(scan.seen.size()) +
                    " inspected=" + std::to_string(scan.inspected) + " stop=" + scanStop);
            }
            scan.Reset();
            return;
        }
        if (!scan.groups.get()) scan.groups.reset(api.Field(scan.data.get(), layers[scan.layer]));
        if (scan.group >= Count(scan.groups.get(), 4096)) {
            ++scan.layer; scan.group = scan.element = 0; scan.groups.reset(); continue;
        }
        if (!scan.elements.get()) {
            Ref group(Item(scan.groups.get(), scan.group));
            if (group.get()) scan.elements.reset(api.Field(group.get(), "mapElements"));
        }
        if (scan.element >= Count(scan.elements.get(), 8192)) {
            ++scan.group; scan.element = 0; scan.elements.reset(); continue;
        }
        Ref element(Item(scan.elements.get(), scan.element++)); ++scan.inspected;
        if (!element.get()) continue;
        const int id = api.Value<int>(api.Field(element.get(), "gfxId"));
        if (id >= 0 && scan.seen.insert(id).second) {
            scan.collected.push_back(id);
            auto it = spriteCache.find(id);
            if (it != spriteCache.end()) {
                it->second.lastUse = ++lruClock;
                if (scan.urgent && scan.mapId == urgentTarget) ++urgentCacheHits;
            } else if (scan.urgent) {
                if (queuedUrgentSprites.insert(id).second) urgentSprites.push_back(id);
            } else {
                if (!queuedUrgentSprites.count(id) && queuedBgSprites.insert(id).second) bgSprites.push_back(id);
            }
        }
    }
}
bool ObserveAutopilot(ULONGLONG now, std::unordered_set<int64_t>& pinned) {
    if (!routeClass || !routeActive) return false;
    Ref route(module->FindService("fjs"));
    if (!Exact(route.get(), routeClass)) return false;
    if (!api.Value<bool>(api.Invoke(routeActive, route.get()))) return false;
    Ref list(api.Field(route.get(), "dsjt"));
    if (!list.get()) return false;
    const int count = Count(list.get(), 512);
    const int index = api.Value<int>(api.Field(route.get(), "dsju"));
    if (index < 0 || index >= count) return false;
    int queued = 0;
    for (int i = index; i < count && queued < AutopilotLookahead; ++i) {
        Ref edge(Item(list.get(), i));
        if (!Exact(edge.get(), edgeClass)) continue;
        Ref to(api.Field(edge.get(), "m_to"));
        if (!Exact(to.get(), vertexClass)) continue;
        const auto nextMap = api.Value<int64_t>(api.Field(to.get(), "m_mapId"));
        if (nextMap <= 0 || nextMap > INT_MAX || nextMap == currentMapId) continue;
        pinned.insert(nextMap);
        // Only the immediate next map (queued == 0) is the primary urgent target;
        // lookahead maps (+1, +2) still preload urgently without clobbering urgentTarget.
        EnqueueMap(nextMap, true, queued == 0, queued == 0 ? "autopilot" : "autopilot-next", now);
        ++queued;
    }
    return queued > 0;
}
void ObserveCurrentAndNeighbors(ULONGLONG now, bool autopilotRunning, std::unordered_set<int64_t>& pinned) {
    if (!mapServiceClass || !mapReady || !mapData) return;
    Ref scene(module->FindService("fpm"));
    if (!Exact(scene.get(), mapServiceClass)) return;
    if (!api.Value<bool>(api.Invoke(mapReady, scene.get()))) return;
    Ref current(api.Invoke(mapData, scene.get()));
    if (!Exact(current.get(), mapClass)) return;
    const int id = api.Value<int>(api.Field(current.get(), "id"));
    if (id <= 0) return;
    pinned.insert(id);
    if (autopilotRunning) {
        // While autopilot is active, its exact path is known: drop unrelated
        // background neighbors to avoid wasting I/O and churning the LRU cache.
        ClearBackgroundQueues();
        currentMapId = id;
        return;
    }
    const std::array<int, 4> neighbors{
        api.Value<int>(api.Field(current.get(), "topNeighbourId")),
        api.Value<int>(api.Field(current.get(), "bottomNeighbourId")),
        api.Value<int>(api.Field(current.get(), "leftNeighbourId")),
        api.Value<int>(api.Field(current.get(), "rightNeighbourId"))
    };
    for (const int nId : neighbors) {
        if (nId > 0 && nId != id) pinned.insert(nId);
    }
    if (id != currentMapId) {
        currentMapId = id;
        if (!scan.data.get()) BeginScan(id, current.get(), false, false);
        for (const int nId : neighbors) {
            if (nId > 0 && nId != id) EnqueueMap(nId, false, false, "neighbor", now);
        }
    }
}
void PollCompleted(ULONGLONG now) {
    for (auto it = mapCache.begin(); it != mapCache.end(); ) {
        auto& entry = it->second;
        if (entry.done) { ++it; continue; }
        if (!HandleFlag(isDone, entry.handle.get())) { ++it; continue; }
        entry.done = true;
        if (api.Value<int>(api.Invoke(status, api.object_unbox(entry.handle.get()))) != 1) {
            const bool isUrgent = (it->first == urgentTarget);
            ReleaseHandle(entry.handle);
            it = mapCache.erase(it);
            if (isUrgent) throw std::runtime_error("Map data preload failed");
            continue;
        }
        entry.lastUse = ++lruClock;
        if (it->first == urgentTarget) {
            ++urgentNewLoaded;
            Log("MAP_PRELOAD_DATA map=" + std::to_string(it->first) + " elapsedMs=" + std::to_string(now - urgentStarted) +
                " phase=scan-decors");
        }
        ++it;
    }
    for (auto it = spriteCache.begin(); it != spriteCache.end(); ) {
        auto& entry = it->second;
        if (entry.done) { ++it; continue; }
        if (!HandleFlag(isDone, entry.handle.get())) { ++it; continue; }
        entry.done = true;
        if (api.Value<int>(api.Invoke(status, api.object_unbox(entry.handle.get()))) != 1) {
            ReleaseHandle(entry.handle);
            it = spriteCache.erase(it);
            ++missedSprites;
            continue;
        }
        entry.lastUse = ++lruClock;
        if (urgentTarget > 0 && !reportedReady) ++urgentNewLoaded;
        ++it;
    }
    if (!scan.data.get()) {
        if (urgentTarget > 0) {
            auto it = mapCache.find(urgentTarget);
            if (it != mapCache.end() && it->second.done && !it->second.scanned) {
                Ref data(api.Invoke(result, api.object_unbox(it->second.handle.get())));
                BeginScan(it->first, data.get(), true, true);
            }
        }
        if (!scan.data.get()) {
            for (auto& [id, entry] : mapCache) {
                if (entry.done && !entry.scanned) {
                    Ref data(api.Invoke(result, api.object_unbox(entry.handle.get())));
                    const bool isUrgent = (id == urgentTarget) || !urgentMaps.empty();
                    BeginScan(id, data.get(), isUrgent, true);
                    break;
                }
            }
        }
    }
}
void Advance(ULONGLONG now, const std::unordered_set<int64_t>& pinned) {
    PollCompleted(now);
    const bool hasUrgent = !urgentMaps.empty() || !urgentSprites.empty() || (scan.data.get() && scan.urgent) ||
        (urgentTarget > 0 && !reportedReady);
    ScanSprites(hasUrgent);
    const size_t maxPending = hasUrgent ? UrgentMaxPending : BgMaxPending;
    const int maxStarts = hasUrgent ? UrgentMaxStarts : BgMaxStarts;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(hasUrgent ? UrgentBudgetMs : BgBudgetMs);
    size_t pending = PendingOperations();
    int starts = 0;

    auto launchMap = [&](int64_t mapId, bool urgent) {
        if (mapCache.count(mapId) || unavailableMaps.count(mapId)) return;
        EvictOldestMap(pinned);
        Ref handle;
        if (!StartHandle("map_" + std::to_string(mapId) + ".asset", mapClass, handle)) {
            if (unavailableMaps.size() >= MaxNegativeMaps) unavailableMaps.clear();
            unavailableMaps.insert(mapId);
            if (urgent) Log("MAP_PRELOAD_SKIP map=" + std::to_string(mapId) + " reason=location-unavailable-or-ambiguous");
            return;
        }
        MapEntry entry;
        entry.handle = std::move(handle);
        entry.lastUse = ++lruClock;
        mapCache.emplace(mapId, std::move(entry));
        ++pending; ++starts;
    };
    auto launchSprite = [&](int gfxId) {
        if (spriteCache.count(gfxId)) return;
        EvictOldestSprite();
        Ref handle;
        if (!StartHandle(std::to_string(pack) + "x-" + std::to_string(gfxId), spriteClass, handle)) {
            ++missedSprites;
            return;
        }
        SpriteEntry entry;
        entry.handle = std::move(handle);
        entry.lastUse = ++lruClock;
        spriteCache.emplace(gfxId, std::move(entry));
        ++pending; ++starts;
    };

    while (starts < maxStarts && pending < maxPending && !urgentMaps.empty() &&
            std::chrono::steady_clock::now() < deadline) {
        const int64_t id = urgentMaps.front(); urgentMaps.pop_front();
        queuedUrgentMaps.erase(id);
        launchMap(id, true);
    }
    while (starts < maxStarts && pending < maxPending && !urgentSprites.empty() &&
            std::chrono::steady_clock::now() < deadline) {
        const int id = urgentSprites.front(); urgentSprites.pop_front();
        queuedUrgentSprites.erase(id);
        launchSprite(id);
    }
    if (!hasUrgent) {
        while (starts < maxStarts && pending < maxPending && !bgMaps.empty() &&
                std::chrono::steady_clock::now() < deadline) {
            const int64_t id = bgMaps.front(); bgMaps.pop_front();
            queuedBgMaps.erase(id);
            launchMap(id, false);
        }
        while (starts < maxStarts && pending < maxPending && !bgSprites.empty() &&
                std::chrono::steady_clock::now() < deadline) {
            const int id = bgSprites.front(); bgSprites.pop_front();
            queuedBgSprites.erase(id);
            launchSprite(id);
        }
    }

    if (urgentTarget > 0 && !reportedReady && urgentMaps.empty() && urgentSprites.empty() &&
            !(scan.data.get() && scan.urgent)) {
        auto it = mapCache.find(urgentTarget);
        const bool mapDone = (it != mapCache.end() && it->second.done && it->second.scanned);
        if (mapDone && pending == 0) {
            reportedReady = true;
            Log("MAP_PRELOAD_READY map=" + std::to_string(urgentTarget) + " elapsedMs=" + std::to_string(now - urgentStarted) +
                " newLoaded=" + std::to_string(urgentNewLoaded) + " cacheHits=" + std::to_string(urgentCacheHits) +
                " missedSprites=" + std::to_string(missedSprites) + " cachedMaps=" + std::to_string(mapCache.size()) +
                " cachedSprites=" + std::to_string(spriteCache.size()) + " scan=" + scanStop);
        }
    }
}
void TickAt(ULONGLONG now) {
    if (!module || !module->ready || !module->servicesReady || module->stopped || module->stopRequested ||
        !module->settings.preloadNextMap) {
        ReleaseAssets(); observed = -1; faulted = false; nextTick = 0; return;
    }
    // Never compete with the game's own map loader / Addressables during an active map swap.
    if (MapTransitionLoading()) return;
    const bool urgentWorkPending = !urgentMaps.empty() || !urgentSprites.empty() ||
        (scan.data.get() && scan.urgent) || (urgentTarget > 0 && !reportedReady);
    if (!urgentWorkPending && now < nextTick) return;
    nextTick = now + BgTickIntervalMs;
    if (module->InCombat()) {
        // Pause all new speculative work in combat while keeping the warm zone
        // LRU cache intact so returning to the map stays instant.
        observed = -1;
        return;
    }
    if (faulted) { ReleaseAssets(); return; }
    Ref input(module->FindService("fnv"));
    if (!Exact(input.get(), inputClass)) { ReleaseAssets(); observed = -1; return; }
    if (!RefreshPack()) return;

    std::unordered_set<int64_t> pinned;
    // Source 1: manual edge click / interactive map change intent (fce.dsvp).
    const auto destination = api.Value<int64_t>(api.Field(input.get(), "dsvp"));
    if (destination != observed) {
        observed = destination;
        if (destination > 0 && destination <= INT_MAX) {
            unavailableMaps.erase(destination);
            pinned.insert(destination);
            EnqueueMap(destination, true, true, "edge", now);
        }
    }
    if (observed > 0) pinned.insert(observed);

    // Source 2: Zaap / Chat-TP / Map-Travel destination hint.
    if (module->preloadHintMap > 0 && module->preloadHintMap <= INT_MAX) {
        const int64_t hint = module->preloadHintMap;
        module->preloadHintMap = -1;
        unavailableMaps.erase(hint);
        pinned.insert(hint);
        EnqueueMap(hint, true, true, "zaap", now);
    }

    // Source 3: Active autopilot path (next 3 upcoming maps in faw.dsjt).
    bool autopilotRunning = false;
    try { autopilotRunning = ObserveAutopilot(now, pinned); }
    catch (const std::exception&) {}

    // Source 4: Current map sprites + 4 adjacent neighbors (skipped while autopilot runs).
    try { ObserveCurrentAndNeighbors(now, autopilotRunning, pinned); }
    catch (const std::exception&) {}

    if (urgentTarget > 0) pinned.insert(urgentTarget);
    Advance(now, pinned);
}
}
void InstallMapPreload() {
    addressesClass = api.Class("Unity.Addressables.dll", "UnityEngine.AddressableAssets", "Addressables");
    inputClass = api.Class("Core.dll", "", "fce");
    mapClass = api.Class("AleCore.dll", "AleCore.Data.UnityClient", "ClientMapData");
    spriteClass = api.Class("UnityEngine.CoreModule.dll", "UnityEngine", "Sprite");
    handleClass = api.Class("Unity.ResourceManager.dll", "UnityEngine.ResourceManagement.AsyncOperations", "AsyncOperationHandle");
    mapServiceClass = api.Class("Core.dll", "", "epf");
    routeClass = api.Class("Core.dll", "", "faw");
    edgeClass = api.Class("Core.dll", "Core.PathFinding.WorldPathfinding", "Edge");
    vertexClass = api.Class("Core.dll", "Core.PathFinding.WorldPathfinding", "Vertex");
    auto implementation = api.Class("Unity.Addressables.dll", "UnityEngine.AddressableAssets", "AddressablesImpl");
    auto resourceManager = api.Class("Unity.ResourceManager.dll", "UnityEngine.ResourceManagement", "ResourceManager");
    locate = api.FindVerified(implementation, "GetResourceLocations", 3, 0x4D3FE40);
    provide = api.FindVerified(resourceManager, "ProvideResource", 3, 0x52427A0);
    release = api.FindVerified(resourceManager, "Release", 1, 0x5243760);
    getManager = api.FindVerified(addressesClass, "get_ResourceManager", 0, 0x4D4A7F0);
    isValid = api.FindVerified(handleClass, "IsValid", 0, 0x5233400);
    isDone = api.FindVerified(handleClass, "get_IsDone", 0, 0x5233AB0);
    status = api.FindVerified(handleClass, "get_Status", 0, 0x5233D50);
    result = api.FindVerified(handleClass, "get_Result", 0, 0x5233600);
    mapReady = api.FindVerified(mapServiceClass, "xkj", 0, 0x1831020);
    mapData = api.FindVerified(mapServiceClass, "xkd", 0, 0x11DE480);
    routeActive = api.FindVerified(routeClass, "bcdi", 0, 0x7D3390);
    installed = true;
}
void TickMapPreload() {
    if (!installed) return;
    try { TickAt(GetTickCount64()); }
    catch (const std::exception& error) {
        if (!faulted) Log(std::string("MAP_PRELOAD_ERROR ") + error.what());
        faulted = true;
        try { ReleaseAssets(); } catch (...) {} // Retry retained ownership on following ticks.
    }
}
void RestoreMapPreload() {
    if (!installed) return;
    try { ReleaseAssets(); observed = -1; }
    catch (const std::exception& error) { Log(std::string("MAP_PRELOAD_CLEANUP_ERROR ") + error.what()); }
}
bool MapPreloadCleanupPending() { return !mapCache.empty() || !spriteCache.empty(); }

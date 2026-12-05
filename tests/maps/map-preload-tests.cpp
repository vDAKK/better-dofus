#include "core/module.hpp"
#include "appearance/features.hpp"
#include "ui/options-ui.hpp"
#include <iostream>
#include <map>
#include <memory>
#include <cstring>
#include <algorithm>
#include "maps/map-preload.cpp"

namespace fake {
using namespace managed;
struct Type { std::string name; };
struct Node;
struct Payload { Node* owner; int64_t number = 0; };
struct Node {
    Type* type; Payload payload{this};
    std::string text; std::map<std::string, Obj> fields; std::vector<Obj> items;
    bool valid = true, done = false; int state = 1, references = 1; Obj output = nullptr;
};
std::map<std::string, Type> types;
std::vector<std::unique_ptr<Node>> heap;
std::vector<Obj> operations;
std::vector<std::string> keys, logs;
std::map<uintptr_t, std::string> methods;
Obj input, container, cached, implementation, rm, textureSetting;
Obj sceneService = nullptr, routeService = nullptr, currentMapObj = nullptr;
bool combat = false, unavailable = false, ambiguous = false, failRelease = false, wrongMap = false;
bool sceneReady = false, autopilotOn = false, transitionLoading = false;
int expectedPack = 2;
int liveRoots = 0, released = 0;
std::map<int, std::vector<int>> customMapSprites;

void Check(bool b, const char* s) { if (!b) throw std::runtime_error(s); }
Node& Get(Obj o) { Check(o != nullptr, "Null fake object"); return *static_cast<Node*>(o); }
Type* TypeOf(std::string name) { auto& t = types[name]; t.name = name; return &t; }
Obj Make(std::string type) { auto n = std::make_unique<Node>(); n->type = TypeOf(type); auto o = n.get(); heap.push_back(std::move(n)); return o; }
Obj Box(int64_t value) { auto o = Make("Box"); Get(o).payload.number = value; return o; }
Obj List(std::vector<Obj> items = {}) { auto o = Make("List"); Get(o).items = std::move(items); return o; }
Obj Map(int id, int count = 80, int top = -1, int bottom = -1, int left = -1, int right = -1) {
    auto m = Make("ClientMapData");
    Get(m).fields["id"] = Box(id);
    Get(m).fields["topNeighbourId"] = Box(top);
    Get(m).fields["bottomNeighbourId"] = Box(bottom);
    Get(m).fields["leftNeighbourId"] = Box(left);
    Get(m).fields["rightNeighbourId"] = Box(right);
    std::vector<Obj> elements;
    if (auto it = customMapSprites.find(id); it != customMapSprites.end()) {
        for (int gfx : it->second) {
            auto e = Make("ClientMapElement"); Get(e).fields["gfxId"] = Box(gfx); elements.push_back(e);
        }
    } else {
        for (int i = 0; i < count; ++i) {
            auto e = Make("ClientMapElement"); Get(e).fields["gfxId"] = Box(i / 2); elements.push_back(e);
        }
    }
    auto group = Make("ClientMergedMapElements"); Get(group).fields["mapElements"] = List(elements);
    Get(m).fields["backgroundMapElements"] = List({group});
    Get(m).fields["middlegroundMapElements"] = List();
    Get(m).fields["foregroundMapElements"] = List();
    return m;
}
Obj MakeEdge(int64_t toMapId) {
    auto v = Make("Vertex"); Get(v).fields["m_mapId"] = Box(toMapId);
    auto e = Make("Edge"); Get(e).fields["m_to"] = v;
    return e;
}
void Complete() { for (auto o : operations) Get(o).done = true; }
void Destination(int64_t id) { Get(input).fields["dsvp"] = Box(id); }
void SetPack(int p) { expectedPack = p; Get(textureSetting).fields["value"] = Box(p); }
void Setup() {
    api.gchandle_new = [](Obj o, bool) -> GCHandle { ++liveRoots; return reinterpret_cast<GCHandle>(o); };
    api.gchandle_get_target = [](GCHandle h) -> Obj { return reinterpret_cast<Obj>(h); };
    api.gchandle_free = [](GCHandle) { --liveRoots; };
    api.object_get_class = [](Obj o) -> Klass { return Get(o).type; };
    api.object_unbox = [](Obj o) -> void* {
        return Get(o).type->name == "Box" ? static_cast<void*>(&Get(o).payload.number) : static_cast<void*>(&Get(o).payload);
    };
    api.class_get_type = [](Klass c) -> const void* { return c; };
    api.type_get_object = [](const void* c) -> Obj { return const_cast<void*>(c); };
    api.string_new = [](const char* s) -> Obj { auto o = Make("String"); Get(o).text = s; return o; };
    input = Make("fce"); container = Make("Container"); cached = Make("Cached");
    implementation = Make("AddressablesImpl"); rm = Make("ResourceManager");
    textureSetting = Make("Setting"); SetPack(2);
    Get(container).fields["currentTexturePack"] = textureSetting;
    sceneService = Make("epf"); routeService = Make("faw");
    Get(routeService).fields["dsjt"] = List(); Get(routeService).fields["dsju"] = Box(0);
    Destination(-1);
}
}
namespace managed {
Api api{}; uintptr_t gameBase = 0;
Klass Api::Class(const char*, const char*, const char* n) const { return fake::TypeOf(n); }
Method Api::FindVerified(Klass, const char* n, int, uintptr_t rva) const { fake::methods[rva] = n; return reinterpret_cast<Method>(rva); }
Obj Api::StaticField(Klass, const char* n) const { fake::Check(std::string(n) == "m_AddressablesInstance", "Do not mutate native map caches"); return fake::implementation; }
Obj Api::Field(Obj o, const char* n) const { return fake::Get(o).fields.at(n); }
Obj Api::Call(Obj o, const char* n, std::initializer_list<void*> args) const {
    using namespace fake;
    std::string name = n;
    if (name == "get_Count") return Box(Get(o).items.size());
    if (name == "get_Item") return Get(o).items.at(*static_cast<int*>(*args.begin()));
    if (name == "get_dofusOptionsContainer") return container;
    if (name == "get_property") return Get(o).fields.at("value");
    throw std::runtime_error("Unexpected call " + name);
}
Obj Api::Invoke(Method m, Obj self, std::initializer_list<void*> args) const {
    using namespace fake;
    auto n = methods.at(reinterpret_cast<uintptr_t>(m));
    auto a = args.begin();
    if (n == "xkj") return Box(sceneReady ? 1 : 0);
    if (n == "xkd") return currentMapObj;
    if (n == "bcdi") return Box(autopilotOn ? 1 : 0);
    if (n == "GetResourceLocations") {
        Check(self == implementation && args.size() == 3, "Location ABI");
        auto key = Get(a[0]).text; auto location = Make("Location"); Get(location).text = key;
        auto type = static_cast<Type*>(a[1]);
        const std::string prefix = std::to_string(expectedPack) + "x-";
        Check((key.starts_with("map_") && type->name == "ClientMapData") || (key.starts_with(prefix) && type->name == "Sprite"),
            "Exact resource type and active texture pack");
        *static_cast<Obj*>(a[2]) = List(unavailable ? std::vector<Obj>{} : ambiguous ? std::vector<Obj>{location, location} : std::vector<Obj>{location});
        return Box(!unavailable);
    }
    if (n == "get_ResourceManager") return rm;
    if (n == "ProvideResource") {
        Check(self == rm && args.size() == 3 && *static_cast<bool*>(a[2]), "ProvideResource ABI/release-on-failure");
        auto key = Get(a[0]).text; keys.push_back(key); auto h = Make("AsyncOperationHandle");
        Get(h).output = key.starts_with("map_") ? Map(wrongMap ? 999 : std::stoi(key.substr(4))) : Make("Sprite");
        operations.push_back(h); return h;
    }
    if (n == "Release") {
        Check(self == rm && args.size() == 1, "Release only own handle via retained manager");
        if (failRelease) throw std::runtime_error("Transient release failure");
        auto& op = *static_cast<Payload*>(a[0])->owner;
        Check(op.type->name == "AsyncOperationHandle" && op.references > 0, "Release receives unboxed handle once");
        --op.references; op.valid = false; ++released; return nullptr;
    }
    auto& op = *static_cast<Payload*>(self)->owner;
    Check(op.type->name == "AsyncOperationHandle", "Handle methods must receive unboxed struct, never object header");
    if (n == "IsValid") return Box(op.valid);
    if (n == "get_IsDone") return Box(op.done);
    if (n == "get_Status") return Box(op.state);
    if (n == "get_Result") return op.output;
    throw std::runtime_error("Unexpected invoke " + n);
}
}
Module* module = nullptr;
Module::Module(std::filesystem::path) {}
bool Module::InCombat() const { return fake::combat; }
bool MapTransitionLoading() { return fake::transitionLoading; }
managed::Obj Module::FindService(const char* n) const {
    const std::string name = n;
    if (name == "fnv") return fake::input;
    if (name == "fpm") return fake::sceneService;
    if (name == "fjs") return fake::routeService;
    fake::Check(false, "Unexpected service lookup");
    return nullptr;
}
void Log(const std::string& s) { fake::logs.push_back(s); }

int main() {
    using namespace fake;
    try {
        Setup(); InstallMapPreload();
        Module owner(std::filesystem::path{}); module = &owner;
        owner.cached.reset(cached); owner.ready = true; owner.servicesReady = true;

        // 1. Explicit opt-out does no work.
        owner.settings.preloadNextMap = false;
        Destination(123); TickAt(100); Check(keys.empty(), "Explicit opt-out does no preload work");

        // 2. Urgent edge preload with higher concurrency and deduplicated sprites.
        owner.settings.preloadNextMap = true; TickAt(200);
        Check(keys == std::vector<std::string>{"map_123.asset"} && mapCache.size() == 1, "Begin real async map load while destination pending");
        TickAt(205); Check(keys.size() == 1, "Never block or duplicate pending map operation");
        Complete(); TickAt(210);
        Check(spriteCache.size() > 1 && spriteCache.size() <= UrgentMaxStarts, "Urgent sprite batch starts without artificial 8-cap");
        for (ULONGLONG t = 220; t < 500; t += 10) { Complete(); TickAt(t); }
        Check(reportedReady && mapCache.size() == 1 && spriteCache.size() == 40, "Load map plus 40 deduplicated static sprites");

        // 3. Zone LRU cache hit: moving to map 124 sharing sprites 0..39 reuses cache without releasing map 123.
        customMapSprites[124] = {0, 1, 2, 10, 39, 99};
        const size_t keysBefore124 = keys.size();
        const int releasedBefore124 = released;
        Destination(124);
        for (ULONGLONG t = 520; t < 700; t += 10) { Complete(); TickAt(t); }
        Check(reportedReady && mapCache.size() == 2 && spriteCache.size() == 41, "Shared zone sprites hit LRU cache; only 1 new sprite loaded");
        Check(keys.size() == keysBefore124 + 2, "Only map_124.asset and 2x-99 were requested from Addressables");
        Check(released == releasedBefore124, "Zone LRU keeps previous map warm instead of immediately releasing");

        // 4. Autopilot lookahead: preloads next 3 upcoming maps even with dsvp == -1, without log spam or neighbor churn.
        Destination(-1);
        customMapSprites[201] = {101}; customMapSprites[202] = {102}; customMapSprites[203] = {103};
        Get(routeService).fields["dsjt"] = List({MakeEdge(200), MakeEdge(201), MakeEdge(202), MakeEdge(203), MakeEdge(204)});
        Get(routeService).fields["dsju"] = Box(1);
        autopilotOn = true;
        const size_t logsBeforeAuto = logs.size();
        for (ULONGLONG t = 800; t < 1200; t += 20) { Complete(); TickAt(t); }
        Check(mapCache.count(201) && mapCache.count(202) && mapCache.count(203) && !mapCache.count(204),
            "Autopilot preloads next 3 upcoming maps on route");
        Check(spriteCache.count(101) && spriteCache.count(102) && spriteCache.count(103), "Autopilot maps also preload their sprites");
        const size_t logsAfterAuto = logs.size();
        for (ULONGLONG t = 1220; t < 1500; t += 20) { Complete(); TickAt(t); }
        Check(logs.size() == logsAfterAuto && (logsAfterAuto - logsBeforeAuto) <= 6, "Steady autopilot emits zero repeated BEGIN/READY log spam");
        autopilotOn = false;

        // 4b. Active map transition pauses all preload work to avoid Addressables contention.
        transitionLoading = true;
        const size_t keysDuringTransition = keys.size();
        Destination(299); TickAt(1520);
        Check(keys.size() == keysDuringTransition, "Active map transition pauses preload work");
        transitionLoading = false; Destination(-1);

        // 5. Current map + 4 adjacent neighbors preload in background via epf.xkd().
        customMapSprites[300] = {300}; customMapSprites[301] = {301}; customMapSprites[302] = {302};
        customMapSprites[303] = {303}; customMapSprites[304] = {304};
        currentMapObj = Map(300, 0, 301, 302, 303, 304);
        sceneReady = true;
        for (ULONGLONG t = 1300; t < 2000; t += 20) { Complete(); TickAt(t); }
        Check(spriteCache.count(300), "Current live map sprites are pinned into zone LRU without reloading map_300.asset");
        Check(!mapCache.count(300), "Current live map does not redundantly reload its own ClientMapData");
        Check(mapCache.count(301) && mapCache.count(302) && mapCache.count(303) && mapCache.count(304), "All 4 adjacent neighbors preloaded");
        Check(spriteCache.count(301) && spriteCache.count(302) && spriteCache.count(303) && spriteCache.count(304), "Neighbor sprites preloaded");
        sceneReady = false;

        // 6. Zaap/TP hint via module->preloadHintMap triggers urgent preload.
        customMapSprites[401] = {401};
        owner.preloadHintMap = 401;
        for (ULONGLONG t = 2100; t < 2300; t += 20) { Complete(); TickAt(t); }
        Check(owner.preloadHintMap == -1 && mapCache.count(401) && spriteCache.count(401), "Zaap hint preloads target map and clears hint");

        // 7. Texture pack change cleanly releases old pack and switches to 4x-.
        const int releasedBeforePack = released;
        SetPack(4);
        customMapSprites[402] = {402};
        Destination(402);
        for (ULONGLONG t = 2400; t < 2600; t += 20) { Complete(); TickAt(t); }
        Check(released > releasedBeforePack && mapCache.size() == 1 && spriteCache.size() == 1 && keys.back() == "4x-402",
            "Pack switch releases previous handles and preloads with new texture pack");

        // 8. Bounded LRU eviction when exceeding MaxCachedMaps.
        const int releasedBeforeLru = released;
        for (int m = 500; m < 530; ++m) {
            customMapSprites[m] = {m};
            Destination(m);
            for (ULONGLONG t = 3000 + (m - 500) * 100; t < 3080 + (m - 500) * 100; t += 20) { Complete(); TickAt(t); }
        }
        Check(mapCache.size() <= MaxCachedMaps && released > releasedBeforeLru, "LRU evicts oldest completed maps beyond MaxCachedMaps");

        // 9. Combat pauses new prefetching while preserving warm cache.
        const size_t keysBeforeCombat = keys.size();
        combat = true; Destination(600); TickAt(9000);
        Check(keys.size() == keysBeforeCombat && MapPreloadCleanupPending(), "Combat pauses new prefetching while keeping warm LRU");
        combat = false;

        // 10. Unavailable / ambiguous fallback, wrongMap rejection, and failRelease retry.
        unavailable = true; Destination(601); TickAt(9100); Check(!mapCache.count(601), "Unavailable map skipped cleanly"); unavailable = false;
        ambiguous = true; Destination(602); TickAt(9200); Check(!mapCache.count(602), "Ambiguous map skipped cleanly"); ambiguous = false;

        failRelease = true; RestoreMapPreload(); Check(MapPreloadCleanupPending(), "Failed cleanup retains ownership");
        failRelease = false; RestoreMapPreload(); Check(!MapPreloadCleanupPending(), "Cleanup retries and drains");

        wrongMap = true; Destination(603); TickAt(9300); Complete();
        bool rejected = false;
        try { TickAt(9320); } catch (const std::exception&) { rejected = true; }
        Check(rejected, "Wrong map result must not preload its graphics");
        wrongMap = false; RestoreMapPreload();

        // 11. Opt-out frees everything and leaves zero GC roots.
        owner.settings.preloadNextMap = false; TickAt(9400);
        Check(!MapPreloadCleanupPending(), "Disabling frees all owned resources");
        owner.cached.reset(); module = nullptr;
        Check(liveRoots == 0, "No managed GC roots retained after stop");

        std::cout << "PASS: zone LRU cache, autopilot lookahead, 4-neighbor preload, zaap hint, pack switch, eviction, combat gate and cleanup retry\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}

#include "ui/monster-target.hpp"
#include "ui/monster-target-policy.hpp"
#include "glow/monster-glow-entities.hpp"
#include "ui/native-click.hpp"
#include "core/module.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace {
using namespace managed;
using namespace monsterTarget;
constexpr const char* Ui = "UnityEngine.UIElementsModule.dll";
constexpr const char* UiSpace = "UnityEngine.UIElements";
constexpr const char* Engine = "UnityEngine.CoreModule.dll";
constexpr const char* Figma = "Core.UILogic.Components.Figma";
constexpr int IconArchimonster = 10; // FigmaIcons.archimonster, the game's own badge.
constexpr float Violet[4] = {0.78f, 0.38f, 1.f, 1.f};
constexpr float ButtonViolet[4] = {0.50f, 0.20f, 0.78f, 1.f};
constexpr float BadgeBack[4] = {0.10f, 0.04f, 0.18f, 0.88f};
constexpr float BadgeIcon[4] = {0.96f, 0.62f, 1.f, 1.f};
constexpr float BadgeInset = 5.f;
constexpr uint64_t ScanMs = 300;
constexpr size_t MaxBadges = 32;
// BestiaryTabUI: its binding (a struct at 16) holds the monster card and its header.
constexpr size_t TabList = 232, TabDetails = 240, TabInfo = 248, WrapperData = 32, MonsterId = 20;
constexpr int StatusStrong = 2; // ButtonStatusEnum.strong: a targeted monster's row button.
constexpr size_t MaxRowButtons = 96;
constexpr const char* TargetTip = "Cibler ce monstre : icône violette au-dessus de ses groupes";
constexpr const char* UntargetTip = "Ne plus cibler ce monstre";
// A row's button, the monster its row shows now (the list reuses its rows), and the
// status of the row's own buttons, given back when the monster is not targeted.
struct RowButton { Ref button, tooltip, stripe; const char* tip = nullptr; int shownAs = -1; int monster = 0, baseStatus = 0; };
constexpr int IconTarget = 307; // FigmaIcons.target: the row's own link button already shows the archimonster.
constexpr float RowGap = 6.f;   // As between the row's own buttons.
struct Vec2 { float x, y; };
struct Vec3 { float x, y, z; };
struct Bounds { Vec3 center, extents; };
struct Group { int64_t id = 0; std::vector<Ref> renderers; };
struct State {
    Ref checkbox, details;
    int monster = 0;
    bool shown = false;
    Ref overlay, root;
    std::vector<Ref> badges;
    std::vector<Group> groups;
    std::vector<RowButton> rows;
    uint64_t nextScan = 0;
    bool cleanupPending = false;
} state;
using RefreshFn = void (*)(Obj, Obj, Method);
RefreshFn originalRefresh = nullptr;
using BindFn = void (*)(Obj, Obj, int, Method);
BindFn originalBind = nullptr;
Klass buttonClass{}, tooltipClass{};
Method itemsSource{}, tooltipCtor{}, hideTooltip{}, addManipulator{}, removeManipulator{};
Method rootGetter{}, toPanel{}, toLocal{}, cameraGetter{}, toScreen{}, exists{}, groupStore{}, iconSet{}, iconColor{};
Klass checkboxClass{}, iconClass{}, cameraServiceClass{}, layerServiceClass{}, layerRootClass{}, storeServiceClass{}, visualClass{};
bool installed = false, reported = false;

bool Session() { return installed && module && module->ready && module->servicesReady && !module->stopped && !module->stopRequested; }
void Report(const char* where, const std::exception& error) {
    if (!reported) Log(std::string("MONSTER_TARGET_ERROR ") + where + ": " + error.what());
    reported = true;
}
void Field(Klass type, const char* name, size_t offset) {
    const auto field = api.class_get_field_from_name(type, name);
    if (!field || api.field_get_offset(field) != offset) throw std::runtime_error(std::string("Monster target field layout: ") + name);
}
Obj ReadStyle(Obj element, const char* name) {
    Ref style(api.Call(element, "get_style"));
    return api.Call(style.get(), (std::string("UnityEngine.UIElements.IStyle.get_") + name).c_str());
}
void WriteStyle(Obj element, const char* name, Obj value) {
    Ref style(api.Call(element, "get_style"));
    api.Call(style.get(), (std::string("UnityEngine.UIElements.IStyle.set_") + name).c_str(), {api.object_unbox(value)});
}
void EnumStyle(Obj element, const char* name, int value) {
    Ref box(ReadStyle(element, name)); api.Call(box.get(), "set_value", {&value}); WriteStyle(element, name, box.get());
}
void Pixels(Obj element, const char* name, float value) {
    Ref box(ReadStyle(element, name)); int unit = 0;
    Ref length(api.New(api.Class(Ui, UiSpace, "Length"), {&value, &unit}));
    api.Call(box.get(), "set_value", {api.object_unbox(length.get())}); WriteStyle(element, name, box.get());
}
void ColorStyle(Obj element, const char* name, const float (&color)[4]) {
    Ref box(ReadStyle(element, name)); float value[4] = {color[0], color[1], color[2], color[3]};
    api.Call(box.get(), "set_value", {value}); WriteStyle(element, name, box.get());
}
// Back to the style sheet's value (StyleKeyword.Null).
void ResetStyle(Obj element, const char* name) {
    Ref box(ReadStyle(element, name)); int keyword = 1;
    api.Call(box.get(), "set_keyword", {&keyword}); WriteStyle(element, name, box.get());
}
void FloatStyle(Obj element, const char* name, float value) {
    Ref box(ReadStyle(element, name)); api.Call(box.get(), "set_value", {&value}); WriteStyle(element, name, box.get());
}
// A border all around, rounded.
void Frame(Obj element, float width, const float (&color)[4], float radius) {
    for (const char* side : {"Left", "Right", "Top", "Bottom"}) {
        FloatStyle(element, (std::string("border") + side + "Width").c_str(), width);
        ColorStyle(element, (std::string("border") + side + "Color").c_str(), color);
    }
    for (const char* corner : {"borderTopLeftRadius", "borderTopRightRadius", "borderBottomLeftRadius", "borderBottomRightRadius"})
        Pixels(element, corner, radius);
}
void Passive(Obj element) {
    int ignore = 1; api.Call(element, "set_pickingMode", {&ignore});
    EnumStyle(element, "position", 1);
}
void Detach(Ref& element) {
    if (element.get() && api.Call(element.get(), "get_parent")) api.Call(element.get(), "RemoveFromHierarchy");
    element.reset();
}

// The bestiary: a checkbox under the monster card's header, ticked for a target.
int SelectedMonster(Obj wrapper) {
    if (!wrapper) return 0;
    const auto data = Read<Obj>(wrapper, WrapperData);
    return data ? Read<uint16_t>(data, MonsterId) : 0;
}
void Decorate(Obj tab, Obj wrapper) {
    const auto details = Read<Obj>(tab, TabDetails), info = Read<Obj>(tab, TabInfo);
    if (!details || !info || !api.class_is_assignable_from(visualClass, api.object_get_class(details)) ||
        api.Call(info, "get_parent") != details) return;
    const int monster = SelectedMonster(wrapper);
    if (monster <= 0) return;
    if (!state.checkbox.get() || api.Call(state.checkbox.get(), "get_parent") != details) {
        Detach(state.checkbox);
        state.checkbox.reset(api.New(checkboxClass));
        Ref text(api.string_new("Cibler ce monstre : icône violette au-dessus de ses groupes"));
        api.Call(state.checkbox.get(), "set_rightText", {text.get()});
        for (const char* side : {"marginLeft", "marginTop", "marginBottom"}) Pixels(state.checkbox.get(), side, 8);
        int index = api.Value<int>(api.Call(details, "IndexOf", {info})) + 1;
        api.Call(details, "Insert", {&index, state.checkbox.get()});
        state.details.reset(details);
    }
    state.monster = monster;
    bool value = state.shown = Contains(module->settings.targetMonsters, monster);
    api.Call(state.checkbox.get(), "set_value", {&value});
}
void RefreshHook(Obj tab, Obj wrapper, Method method) {
    originalRefresh(tab, wrapper, method);
    if (!tab || !Session()) return;
    try { Decorate(tab, wrapper); } catch (const std::exception& error) { Report("bestiary", error); }
}
// The bestiary's list: a button beside each row's own (location, achievements, link).
// The game's own text tooltip, replaced when the text changes.
void ClearTip(RowButton& row) {
    if (!row.tooltip.get()) return;
    api.Invoke(hideTooltip, row.tooltip.get());
    if (row.button.get()) api.Invoke(removeManipulator, nullptr, {row.button.get(), row.tooltip.get()});
    row.tooltip.reset(); row.tip = nullptr;
}
void ShowRow(RowButton& row) {
    const bool on = Contains(module->settings.targetMonsters, row.monster);
    if (row.shownAs != static_cast<int>(on)) {
        int status = on ? StatusStrong : row.baseStatus;
        api.Call(row.button.get(), "set_status", {&status});
        if (on) ColorStyle(row.button.get(), "backgroundColor", ButtonViolet);
        else ResetStyle(row.button.get(), "backgroundColor");
        if (row.stripe.get()) EnumStyle(row.stripe.get(), "display", on ? 0 : 1);
        row.shownAs = on;
    }
    const char* tip = on ? UntargetTip : TargetTip;
    if (tip == row.tip) return;
    Ref service(module->FindService("fqy"));
    if (!service.get()) return;
    ClearTip(row);
    Ref text(api.string_new(tip));
    row.tooltip.reset(api.object_new(tooltipClass));
    int origin = 1, source = 7, behavior = 1; bool front = false;
    api.Invoke(tooltipCtor, row.tooltip.get(), {service.get(), text.get(), &origin, &source, &behavior, &front});
    api.Invoke(addManipulator, nullptr, {row.button.get(), row.tooltip.get()});
    row.tip = tip;
}
void ShowRows(int monster) {
    for (auto& row : state.rows)
        if (row.monster == monster && row.button.get()) ShowRow(row);
}
void SetTarget(int monster, bool on) {
    auto next = module->settings;
    next.targetMonsters = Toggle(next.targetMonsters, monster, on);
    if (next.targetMonsters == module->settings.targetMonsters) return;
    module->Change(next);
    state.nextScan = 0;
    ShowRows(monster);
    if (state.monster == monster && state.checkbox.get()) {
        state.shown = on;
        bool value = on; api.Call(state.checkbox.get(), "set_value", {&value});
    }
    Log("MONSTER_TARGET " + std::string(on ? "ADD " : "REMOVE ") + std::to_string(monster) +
        " count=" + std::to_string(next.targetMonsters.size()));
}
Obj Child(Obj parent, int index) {
    Ref hierarchy(api.Call(parent, "get_hierarchy"));
    const int count = api.Value<int>(api.Call(hierarchy.get(), "get_childCount"));
    return index >= 0 && index < count ? api.Call(hierarchy.get(), "get_Item", {&index}) : nullptr;
}
// The row's button bar, found by its name in the row's template.
Obj Named(Obj root, const char* name, int depth = 0) {
    if (!root || depth > 6) return nullptr;
    Ref hierarchy(api.Call(root, "get_hierarchy"));
    const int count = api.Value<int>(api.Call(hierarchy.get(), "get_childCount"));
    for (int i = 0; i < count && i < 64; ++i) {
        Ref child(api.Call(hierarchy.get(), "get_Item", {&i}));
        if (!child.get()) continue;
        if (api.String(api.Call(child.get(), "get_name")) == name) return child.get();
        if (const auto found = Named(child.get(), name, depth + 1)) return found;
    }
    return nullptr;
}
// Else the first element with two of the game's buttons as children.
Obj ButtonBar(Obj root, int depth = 0) {
    if (!root || depth > 6) return nullptr;
    Ref hierarchy(api.Call(root, "get_hierarchy"));
    const int count = api.Value<int>(api.Call(hierarchy.get(), "get_childCount"));
    int buttons = 0;
    for (int i = 0; i < count && i < 64; ++i) {
        Ref child(api.Call(hierarchy.get(), "get_Item", {&i}));
        if (child.get() && api.object_get_class(child.get()) == buttonClass && ++buttons == 2) return root;
    }
    for (int i = 0; i < count && i < 64; ++i) {
        Ref child(api.Call(hierarchy.get(), "get_Item", {&i}));
        if (const auto found = ButtonBar(child.get(), depth + 1)) return found;
    }
    return nullptr;
}
void DecorateRow(Obj tab, Obj element, int index) {
    const auto list = Read<Obj>(tab, TabList);
    if (!list || !element || index < 0) return;
    Ref source(api.Invoke(itemsSource, list));
    if (!source.get()) return;
    Ref wrapper(api.Call(source.get(), "get_Item", {&index}));
    const int monster = SelectedMonster(wrapper.get());
    Ref buttons(Named(element, "ctr_buttons"));
    if (!buttons.get()) buttons.reset(ButtonBar(element));
    if (monster <= 0 || !buttons.get()) {
        static bool logged = false;
        if (!logged) Log("MONSTER_TARGET_ROW_UNMATCHED monster=" + std::to_string(monster));
        logged = true;
        return;
    }
    auto found = std::find_if(state.rows.begin(), state.rows.end(),
        [&](const RowButton& row) { return row.button.get() && api.Call(row.button.get(), "get_parent") == buttons.get(); });
    if (found == state.rows.end()) {
        // Rows of a closed window: their buttons went with it.
        if (state.rows.size() >= MaxRowButtons)
            state.rows.erase(std::remove_if(state.rows.begin(), state.rows.end(),
                [](const RowButton& row) { return !row.button.get() || !api.Call(row.button.get(), "get_panel"); }), state.rows.end());
        if (state.rows.size() >= MaxRowButtons) return;
        // Dressed as the row's first button, the location one.
        Ref model(Child(buttons.get(), 0));
        if (!model.get() || api.object_get_class(model.get()) != buttonClass) return;
        RowButton row;
        row.button.reset(api.New(buttonClass));
        int size = api.Value<int>(api.Call(model.get(), "get_size")), style = api.Value<int>(api.Call(model.get(), "get_mainStyle"));
        row.baseStatus = api.Value<int>(api.Call(model.get(), "get_status"));
        api.Call(row.button.get(), "set_size", {&size}); api.Call(row.button.get(), "set_mainStyle", {&style});
        int icon = IconTarget; api.Call(row.button.get(), "set_icon", {&icon});
        Pixels(row.button.get(), "marginRight", RowGap);
        int first = 0; api.Call(buttons.get(), "Insert", {&first, row.button.get()});
        // A violet band on the row's left edge, shown while its monster is targeted.
        Ref line(Named(element, "ctr_bestiaryLine"));
        if (!line.get()) line.reset(element);
        row.stripe.reset(api.New(visualClass)); Passive(row.stripe.get());
        Pixels(row.stripe.get(), "left", 0); Pixels(row.stripe.get(), "top", 0); Pixels(row.stripe.get(), "bottom", 0);
        Pixels(row.stripe.get(), "width", 5); ColorStyle(row.stripe.get(), "backgroundColor", Violet);
        api.Call(line.get(), "Add", {row.stripe.get()});
        state.rows.push_back(std::move(row));
        found = std::prev(state.rows.end());
    }
    found->monster = monster;
    ShowRow(*found);
}
void BindHook(Obj tab, Obj element, int index, Method method) {
    originalBind(tab, element, index, method);
    if (!tab || !Session()) return;
    try { DecorateRow(tab, element, index); } catch (const std::exception& error) { Report("bestiary-row", error); }
}
bool RowClicked(Obj button) {
    const auto found = std::find_if(state.rows.begin(), state.rows.end(), [&](const RowButton& row) { return row.button.get() == button; });
    if (found == state.rows.end()) return false;
    try { if (Session() && found->monster > 0) SetTarget(found->monster, !Contains(module->settings.targetMonsters, found->monster)); }
    catch (const std::exception& error) { Report("bestiary-click", error); }
    return true;
}
void PollCheckbox() {
    if (!state.checkbox.get() || state.monster <= 0 || !api.Call(state.checkbox.get(), "get_panel")) return;
    const bool value = api.Value<bool>(api.Call(state.checkbox.get(), "get_value"));
    if (value == state.shown) return;
    state.shown = value;
    SetTarget(state.monster, value);
}

// The map: the groups of a targeted monster, read every ScanMs, then their badge each frame.
std::vector<int> GroupMonsters(Obj group) {
    std::vector<int> ids;
    if (const auto main = api.Field(group, "dsuq")) ids.push_back(*static_cast<int*>(api.FieldAddress(main, "ddvr")));
    Ref others(api.Field(group, "dsur"));
    const int count = others.get() ? api.Value<int>(api.Call(others.get(), "get_Count")) : 0;
    if (count < 0 || count > 64) throw std::runtime_error("Monster target group bounds");
    for (int i = 0; i < count; ++i) {
        Ref monster(api.Call(others.get(), "get_Item", {&i}));
        if (monster.get()) ids.push_back(*static_cast<int*>(api.FieldAddress(monster.get(), "ddvr")));
    }
    return ids;
}
void Scan() {
    state.groups.clear();
    Ref statics(module->FindService("fuv"));
    if (!statics.get() || api.object_get_class(statics.get()) != storeServiceClass) return;
    Ref store(api.Invoke(groupStore, statics.get()));
    if (!store.get()) return;
    const auto find = api.FindVerified(api.object_get_class(store.get()), "bbgf", 2, 0x37083F0);
    auto snapshot = monsterGlow::ReadMonsterGroups();
    if (!snapshot.valid) return;
    for (auto& target : snapshot.targets) {
        if (state.groups.size() >= MaxBadges) break;
        Obj group = nullptr;
        int64_t id = target.id;
        if (!api.Value<bool>(api.Invoke(find, store.get(), {&id, &group})) || !group) continue;
        if (!Targeted(module->settings.targetMonsters, GroupMonsters(group))) continue;
        state.groups.push_back({id, std::move(target.renderers)});
    }
}
Obj HudRoot() {
    Ref document(api.Invoke(rootGetter, nullptr));
    Ref layerService(module->FindService("fss"));
    if (!document.get() || !layerService.get() || api.object_get_class(layerService.get()) != layerServiceClass) return nullptr;
    Ref layers(api.Field(layerService.get(), "ebrh"));
    if (!layers.get() || !api.class_is_assignable_from(layerRootClass, api.object_get_class(layers.get())) ||
        api.Call(layers.get(), "get_parent") != document.get()) return nullptr;
    // Below the windows, menus and tooltips, as the glow's contours.
    Ref hierarchy(api.Call(layers.get(), "get_hierarchy"));
    const int count = api.Value<int>(api.Call(hierarchy.get(), "get_childCount"));
    for (int i = 0; i < count && i < 64; ++i) {
        Ref child(api.Call(hierarchy.get(), "get_Item", {&i}));
        if (child.get() && api.String(api.Call(child.get(), "get_name")) == "RootLow") return child.get();
    }
    return nullptr;
}
void HideBadges(size_t from = 0) {
    for (size_t i = from; i < state.badges.size(); ++i) EnumStyle(state.badges[i].get(), "display", 1);
}
// The top centre of the group's sprites, in the HUD root's coordinates.
bool Anchor(const Group& group, Obj camera, Obj panel, Obj root, Vec2& point) {
    float left = std::numeric_limits<float>::infinity(), right = -left, top = -left, depth = 0;
    for (const auto& renderer : group.renderers) {
        if (!renderer.get() || !api.Value<bool>(api.Invoke(exists, nullptr, {renderer.get()}))) return false;
        const auto bounds = api.Value<Bounds>(api.Call(renderer.get(), "get_bounds"));
        left = std::min(left, bounds.center.x - bounds.extents.x); right = std::max(right, bounds.center.x + bounds.extents.x);
        top = std::max(top, bounds.center.y + bounds.extents.y); depth = bounds.center.z;
    }
    if (!(right >= left) || !std::isfinite(top)) return false;
    Vec3 world{(left + right) / 2, top, depth};
    const auto screen = api.Value<Vec3>(api.Invoke(toScreen, camera, {&world}));
    if (!std::isfinite(screen.x) || !std::isfinite(screen.y) || screen.z <= 0) return false;
    Vec2 flat{screen.x, screen.y};
    const auto onPanel = api.Value<Vec2>(api.Invoke(toPanel, nullptr, {&flat, panel}));
    point = api.Value<Vec2>(api.Invoke(toLocal, nullptr, {root, const_cast<Vec2*>(&onPanel)}));
    return std::isfinite(point.x) && std::isfinite(point.y);
}
void DrawBadges() {
    Ref root(HudRoot());
    Ref cameraService(module->FindService("fro"));
    if (!root.get() || !cameraService.get() || !api.class_is_assignable_from(cameraServiceClass, api.object_get_class(cameraService.get()))) { HideBadges(); return; }
    Ref camera(api.Invoke(cameraGetter, cameraService.get()));
    Ref panel(api.Call(root.get(), "get_panel"));
    if (!camera.get() || !panel.get()) { HideBadges(); return; }
    if (!state.overlay.get() || state.root.get() != root.get() || api.Call(state.overlay.get(), "get_parent") != root.get()) {
        Detach(state.overlay); state.badges.clear();
        state.overlay.reset(api.New(visualClass)); Passive(state.overlay.get());
        Pixels(state.overlay.get(), "left", 0); Pixels(state.overlay.get(), "top", 0);
        api.Call(root.get(), "Add", {state.overlay.get()});
        state.root.reset(root.get());
    }
    size_t shown = 0;
    for (const auto& group : state.groups) {
        Vec2 point{};
        if (!Anchor(group, camera.get(), panel.get(), root.get(), point)) continue;
        if (shown == state.badges.size()) {
            // A dark disc ringed in violet, the archimonster icon inside.
            Ref frame(api.New(visualClass)); Passive(frame.get());
            Pixels(frame.get(), "width", BadgeSize); Pixels(frame.get(), "height", BadgeSize);
            ColorStyle(frame.get(), "backgroundColor", BadgeBack); Frame(frame.get(), 2.f, Violet, BadgeSize / 2);
            Ref icon(api.New(iconClass));
            int figma = IconArchimonster; api.Invoke(iconSet, icon.get(), {&figma});
            float color[4] = {BadgeIcon[0], BadgeIcon[1], BadgeIcon[2], BadgeIcon[3]}; api.Invoke(iconColor, icon.get(), {color});
            Passive(icon.get());
            Pixels(icon.get(), "left", BadgeInset - 2); Pixels(icon.get(), "top", BadgeInset - 2);
            Pixels(icon.get(), "width", BadgeSize - 2 * BadgeInset); Pixels(icon.get(), "height", BadgeSize - 2 * BadgeInset);
            api.Call(frame.get(), "Add", {icon.get()});
            api.Call(state.overlay.get(), "Add", {frame.get()});
            state.badges.push_back(std::move(frame));
        }
        const auto rect = Badge(point.x, point.y - Bob(GetTickCount64()));
        const auto badge = state.badges[shown++].get();
        Pixels(badge, "left", rect.x); Pixels(badge, "top", rect.y);
        EnumStyle(badge, "display", 0);
    }
    HideBadges(shown);
}
}

void InstallMonsterTarget() {
    if (installed) return;
    try {
        // The bestiary rows' button is clicked through nativeClick.
        if (!nativeClick::Available()) throw std::runtime_error("Native click unavailable");
        monsterGlow::InstallEntities();
        visualClass = api.Class(Ui, UiSpace, "VisualElement");
        api.FindVerified(visualClass, "Insert", 2, 0x50DE0E0); api.FindVerified(visualClass, "IndexOf", 1, 0x50DDF80);
        api.FindVerified(visualClass, "Add", 1, 0x50D84A0); api.FindVerified(visualClass, "RemoveFromHierarchy", 0, 0x50E05A0);
        api.FindVerified(visualClass, "set_pickingMode", 1, 0x50F2180); api.FindVerified(visualClass, "get_parent", 0, 0x50EFB50);
        api.FindVerified(visualClass, "get_panel", 0, 0x50EFB40); api.FindVerified(visualClass, "get_hierarchy", 0, 0x18EDE30);
        api.FindVerified(visualClass, "get_name", 0, 0x4E77820);
        const auto hierarchy = api.NestedClass(visualClass, "Hierarchy");
        api.FindVerified(hierarchy, "get_childCount", 0, 0x50F8450); api.FindVerified(hierarchy, "get_Item", 1, 0x50F7040);
        checkboxClass = api.Class("Core.dll", Figma, "CheckboxCustom");
        api.FindVerified(checkboxClass, "get_value", 0, 0x1782990); api.FindVerified(checkboxClass, "set_value", 1, 0x1782FB0);
        api.FindVerified(checkboxClass, "set_rightText", 1, 0x1782ED0);
        iconClass = api.Class("Core.dll", Figma, "DofusIcon");
        api.FindVerified(iconClass, ".ctor", 0, 0x179B5E0);
        iconSet = api.FindVerified(iconClass, "set_icon", 1, 0x179BE90);
        iconColor = api.FindVerified(iconClass, "set_color", 1, 0x179BC40);
        const auto utility = api.Class("Core.dll", "", "pv");
        rootGetter = api.FindVerified(utility, "piw", 0, 0x2D90F00);
        toPanel = api.FindVerified(utility, "pjk", 2, 0x2D920F0);
        toLocal = api.FindVerified(api.Class(Ui, UiSpace, "VisualElementExtensions"), "WorldToLocal", 2, 0x5170010);
        cameraServiceClass = api.Class("Core.dll", "", "eqw");
        cameraGetter = api.FindVerified(cameraServiceClass, "xxf", 0, 0x6702B0);
        toScreen = api.FindVerified(api.Class(Engine, "UnityEngine", "Camera"), "WorldToScreenPoint", 1, 0x4EB5B80);
        api.FindVerified(api.Class(Engine, "UnityEngine", "Renderer"), "get_bounds", 0, 0x4EF1090);
        exists = api.FindVerified(api.Class(Engine, "UnityEngine", "Object"), "op_Implicit", 1, 0x4F37B20);
        layerServiceClass = api.Class("Core.dll", "", "gpm");
        // gpm.ebrh is declared as a plain VisualElement: the host has no class of its own.
        layerRootClass = visualClass;
        storeServiceClass = api.Class("Core.dll", "", "exz");
        groupStore = api.FindVerified(storeServiceClass, "bbft", 0, 0x719280);
        Field(api.Class("Core.dll", "", "eyc"), "dsuq", 16); Field(api.Class("Core.dll", "", "eyc"), "dsur", 24);
        Field(api.Class("Core.dll", "", "fh"), "ddvr", 16);
        const auto bindings = api.Class("Core.dll", "Core.UILogic.Bindings", "BestiaryTabBinding");
        Field(bindings, "_ctr_monsterDetails", TabDetails); Field(bindings, "_ctr_monsterInfo", TabInfo);
        Field(api.Class("Core.dll", "Core.UILogic.Bestiary", "MonsterInfoWrapper"), "data", WrapperData);
        Field(api.Class("Ankama.Dofus.Core.DataCenter.dll", "Core.DataCenter.Metadata.Monster", "MonsterData"), "id", MonsterId);
        buttonClass = api.Class("Core.dll", Figma, "DofusButtonCustom");
        api.FindVerified(buttonClass, ".ctor", 0, 0x179A030); api.FindVerified(buttonClass, "set_icon", 1, 0x179A9D0);
        api.FindVerified(buttonClass, "set_size", 1, 0x179AD20); api.FindVerified(buttonClass, "get_size", 0, 0x179A630);
        api.FindVerified(buttonClass, "set_mainStyle", 1, 0x179AC00); api.FindVerified(buttonClass, "get_mainStyle", 0, 0x1784340);
        api.FindVerified(buttonClass, "set_status", 1, 0x179ADF0); api.FindVerified(buttonClass, "get_status", 0, 0x179A640);
        itemsSource = api.FindVerified(api.Class(Ui, UiSpace, "BaseVerticalCollectionView"), "get_itemsSource", 0, 0x50AFE40);
        Field(bindings, "_gd_list", TabList);
        const auto tab = api.Class("Core.dll", "Core.UILogic.Bestiary", "BestiaryTabUI");
        AddHook(api.FindVerified(tab, "BindBestiaryItem", 2, 0x15ADE10), 0x15ADE10, reinterpret_cast<void*>(&BindHook), reinterpret_cast<void**>(&originalBind));
        tooltipClass = api.Class("Core.dll", "Core.UILogic.Components.Tooltips", "TooltipManipulator");
        tooltipCtor = api.FindVerified(tooltipClass, ".ctor", 6, 0x1646260);
        hideTooltip = api.FindVerified(api.Class("Core.dll", "Core.UILogic.Components.Tooltips", "BaseTooltipManipulator"), "HideTooltip", 0, 0x1637DA0);
        const auto extensions = api.Class(Ui, UiSpace, "VisualElementExtensions");
        addManipulator = api.FindVerified(extensions, "AddManipulator", 2, 0x516DF60);
        removeManipulator = api.FindVerified(extensions, "RemoveManipulator", 2, 0x516F400);
        AddHook(api.FindVerified(tab, "RefreshMonsterDetails", 1, 0x15B81B0), 0x15B81B0, reinterpret_cast<void*>(&RefreshHook), reinterpret_cast<void**>(&originalRefresh));
        nativeClick::AddHandler(&RowClicked);
        installed = true;
        Log("MONSTER_TARGET_READY targets=" + std::to_string(module ? module->settings.targetMonsters.size() : 0));
    } catch (const std::exception& error) { Log(std::string("MONSTER_TARGET_UNAVAILABLE ") + error.what()); throw; }
}
void TickMonsterTarget() {
    if (!installed || !Session()) return;
    try {
        PollCheckbox();
        if (module->settings.targetMonsters.empty() || module->InCombat()) {
            state.groups.clear(); if (!state.badges.empty()) HideBadges(); return;
        }
        const auto now = GetTickCount64();
        if (now >= state.nextScan) { state.nextScan = now + ScanMs; Scan(); }
        if (state.groups.empty()) { HideBadges(); return; }
        DrawBadges();
    } catch (const std::exception& error) {
        Report("tick", error);
        state.groups.clear();
        try { HideBadges(); } catch (...) {}
    }
}
void RestoreMonsterTarget() {
    state.cleanupPending = false;
    try {
        Detach(state.checkbox); state.details.reset(); state.monster = 0;
        for (auto& row : state.rows) { ClearTip(row); Detach(row.button); Detach(row.stripe); }
        state.rows.clear();
        Detach(state.overlay); state.badges.clear(); state.groups.clear(); state.root.reset();
    } catch (const std::exception& error) { Report("restore", error); state.cleanupPending = true; }
}
bool MonsterTargetCleanupPending() { return state.cleanupPending; }

#include "ui/boss-achievements.hpp"
#include "ui/boss-achievements-policy.hpp"
#include "ui/item-search-policy.hpp"
#include "ui/native-click.hpp"
#include "appearance/context-display.hpp"
#include "ui/native-style.hpp"
#include "ui/tools-ui.hpp"
#include "core/module.hpp"
#include "jobs/recipe-native.hpp"
#include "maps/resource-map-icons.hpp"
#include "souls/soul-combat.hpp"
#include "souls/soul-group-menu.hpp"
#include "souls/soul-panel.hpp"
#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <set>

namespace {
using namespace managed;
using namespace bossAchievements;
constexpr const char* DataImage = "Ankama.Dofus.Core.DataCenter.dll";
constexpr const char* QuestSpace = "Core.DataCenter.Metadata.Quest";
constexpr const char* Ui = "UnityEngine.UIElementsModule.dll";
constexpr const char* UiSpace = "UnityEngine.UIElements";
constexpr const char* Key = "bossachievements";
constexpr int IconFlag = 145, AlignRight = 5;
constexpr float PointsWidth = 60;
constexpr uint64_t RefreshMs = 2000, FightRetryMs = 1000;

struct RowView { Ref line, card, name, points, description, icon, objectivesBox; std::vector<Ref> objectives; int shownIcon = 0, achievement = 0; bool clickable = false; };
struct State {
    Ref root, window, header, dragger, dependencies, cached, compositor, closeButton;
    Ref status, todoHead, todoBox, doneHead, doneBox, showDone;
    std::array<Ref, 4> inputEvents;
    std::vector<Ref> manipulators;
    std::vector<RowView> todo, done;
    uint64_t nextRefresh = 0;
    bool cleanup = false, doneShown = true;
} state;
struct Target { std::string boss; std::vector<int> ids; };
Target shown; // What the window shows.
struct MenuRow { Ref item, callback; Target target; bool armed = false; } row;

Method achievementsRoot = nullptr, monstersRoot = nullptr, dungeonsRoot = nullptr, achievementById = nullptr, monsterById = nullptr, dungeonByMap = nullptr;
Method isBoss = nullptr, monsterName = nullptr, achievementName = nullptr, achievementDescription = nullptr, finishedAccount = nullptr, finishedCharacter = nullptr;
Method currentMap = nullptr, append = nullptr, unsubscribe = nullptr;
Method categoryOf = nullptr, categoryVisible = nullptr, settingsOf = nullptr, cardAsset = nullptr, cloneTree = nullptr, loadIcon = nullptr;
void* iconTypeField = nullptr;
std::set<int> hiddenLogged;
// The window as opened from a fight: only what is left at first, closed with the fight.
bool fightWindow = false;
uint64_t nextFightRead = 0;
// The icons of the fight's challenge panel (UIChallengeSelectionDisplay).
constexpr size_t SuccessListOffset = 0x10 + 72 - 16; // Its binding's field, in the object.
constexpr size_t MaxPanelIcons = 6;
constexpr int TipTooltipLeft = 3, TipSourceRight = 5, TipLeave = 0;
// nativeHidden: the game has no achievement to show. It hides the list without emptying
// it: what is left there comes from an earlier fight.
struct Panel { Ref display; std::vector<Ref> icons; std::vector<int> enemies; Target target; bool dirty = false, nativeHidden = false; } panel;
using DisplayFn = void (*)(Obj, Method);
DisplayFn originalDisplay = nullptr;
Method updateIcon = nullptr, addManipulator = nullptr, clickableCtor = nullptr, tooltipCtor = nullptr, objectivesRoot = nullptr, objectiveName = nullptr;
Klass iconClass = nullptr, clickableClass = nullptr, tooltipClass = nullptr;
// What is known of each achievement's objectives: its data, and the game's answer. The
// game only learns these from the server, as when its own window opens an achievement.
// Hovering asks at most once in ten minutes per achievement; a fight's end forgets them.
constexpr uint64_t RequestSpacingMs = 400, AnswerLifeMs = 600000, RetryMs = 10000;
struct Answer { std::set<int> finished; uint64_t at = 0; };
std::map<int, std::vector<Objective>> objectiveData;
std::map<int, Answer> answers;
std::map<int, uint64_t> asked;
std::vector<int> toAsk;
uint64_t nextAsk = 0;
bool answersUnavailable = false;
Ref detailsSender, detailsConnection;
Method sendDetails = nullptr, answerOf = nullptr, linkCtor = nullptr, linkOpen = nullptr, createArray = nullptr, setArray = nullptr;
Klass senderClass = nullptr, requestClass = nullptr, linkClass = nullptr;
Ref stringType;
struct NullableColor { bool hasValue = false; float r = 0, g = 0, b = 0, a = 0; };
struct Vec2 { float x = 0, y = 0; };
struct TooltipView { Ref builder; bool dirty = false; } tooltipView;
using SetupFn = void (*)(Obj, Method);
SetupFn originalTooltipSetup = nullptr;
Method questObjectivesRoot = nullptr, questObjectiveById = nullptr, questsRoot = nullptr, questById = nullptr, questName = nullptr, objectiveText = nullptr, objectiveStep = nullptr, iconCtor = nullptr, iconSet = nullptr, iconColor = nullptr;
Klass questServiceClass = nullptr, statusIconClass = nullptr;
// item: what the objective asks to bring, 0 for any other kind.
struct ActiveObjective { std::vector<int> parameters; std::string text, folded, quest, itemName; int item = 0, quantity = 0, itemIcon = 0; };
std::map<int, ActiveObjective> activeObjectives;
std::map<int, std::set<int>> monsterDrops;
Klass bringItemClass = nullptr;
Method bringItemId = nullptr, bringQuantity = nullptr, bringItem = nullptr;
bool tooltipReported = false, questsReported = false, questsSummarized = false, questsShownLogged = false, wasInFight = false;
Method arrayGetValue = nullptr;
Ref shortType;
constexpr const char* TooltipBlockName = "better_dofus_monster_block";
constexpr const char* TooltipMarkName = "better_dofus_monster_mark";
constexpr const char* TooltipFooterName = "better_dofus_monster_footer";
constexpr int KeyRightControl = 305, KeyLeftControl = 306, KeyRightAlt = 307, KeyLeftAlt = 308; // UnityEngine.KeyCode.
Method keyHeld = nullptr;
bool ctrlHeld = false, altHeld = false;
constexpr int AlignLeft = 3, AlignStart = 1; // TextAnchor.MiddleLeft, Align.FlexStart.
constexpr int IconTick = 311, IconTrophy = 304, IconExclamation = 130; // FigmaIcons: tick, success, exclamationMark.
using AnswerFn = void (*)(Obj, Obj, Method);
// ffb's three copies of the achievement details' handler (miv): the build's obfuscation
// keeps them apart, and which ones the game subscribes is not visible in the files.
constexpr std::array<std::pair<const char*, uintptr_t>, 3> AnswerHandlers{{
    {"bdmi", 0x1B1FD30}, {"dpd", 0x1B23AF0}, {"gsv", 0x1B24DB0}}};
std::array<AnswerFn, AnswerHandlers.size()> originalAnswer{};
// fcv's handler of a finished achievement always adds it to the account's set, and to
// the character's set only when it was achieved by the character in play.
Klass serviceClass = nullptr;
bool installed = false, wanted = false, newTarget = false;

void Field(Klass type, const char* name, size_t offset) {
    const auto field = api.class_get_field_from_name(type, name);
    if (!field || api.field_get_offset(field) != offset) throw std::runtime_error(std::string("Boss achievements field layout: ") + name);
}
bool Session() { return module && module->ready && module->servicesReady && !module->stopped && !module->stopRequested; }
bool Enabled() { return Session() && module->settings.bossAchievements; }
bool TooltipEnabled() { return Session() && module->settings.monsterTooltip; }
// The element type of these lists is not in the dump: read it from the value.
int Number(Obj box) {
    const std::string type = api.class_get_name(api.object_get_class(box));
    if (type == "Int32" || type == "UInt32") return api.Value<int>(box);
    if (type == "Int16") return api.Value<short>(box);
    if (type == "UInt16") return api.Value<unsigned short>(box);
    throw std::runtime_error("Boss achievements list of " + type);
}
std::vector<int> Numbers(Obj list) {
    std::vector<int> result;
    const int count = list ? api.Value<int>(api.Call(list, "get_Count")) : 0;
    if (count < 0 || count > 512) throw std::runtime_error("Boss achievements list bounds");
    for (int i = 0; i < count; ++i) { Ref value(api.Call(list, "get_Item", {&i})); result.push_back(Number(value.get())); }
    return result;
}
// What this character has finished. The account's set only tells that the game has
// received the lists: a character without any achievement has an empty set of its own.
struct Finished { Ref character; bool known = false; };
Finished ReadFinished() {
    Finished finished;
    Obj service = module->FindService("flf");
    if (!service || api.object_get_class(service) != serviceClass) return finished;
    Ref account(api.Invoke(finishedAccount, service));
    finished.character.reset(api.Invoke(finishedCharacter, service));
    const auto count = [](Obj set) { return set ? api.Value<int>(api.Call(set, "get_Count")) : 0; };
    finished.known = count(account.get()) + count(finished.character.get()) > 0;
    return finished;
}
// As the game before it shows an achievement: its category's visibility for this
// character (LobbyTab.SetMainInformations). When that cannot be read, it stays.
bool Visible(Obj data, int id) {
    try {
        int category = api.Value<int>(api.Field(data, "categoryId"));
        Ref wrapper(api.Invoke(categoryOf, nullptr, {&category}));
        Ref provider(module->FindService("fmu"));
        if (!wrapper.get() || !provider.get()) return true;
        const bool visible = api.Value<bool>(api.Invoke(categoryVisible, wrapper.get(), {provider.get()}));
        if (!visible && hiddenLogged.insert(id).second) Log("BOSS_ACHIEVEMENTS_HIDDEN id=" + std::to_string(id) + " category=" + std::to_string(category));
        return visible;
    } catch (const std::exception& error) {
        if (hiddenLogged.insert(-id).second) Log(std::string("BOSS_ACHIEVEMENTS_VISIBILITY_ERROR ") + error.what());
        return true;
    }
}
bool Contains(Obj set, int id) { return set && api.Value<bool>(api.Call(set, "Contains", {&id})); }
std::vector<Item> ReadItems(const std::vector<int>& ids, const Finished& finished) {
    std::vector<Item> items;
    Ref root(api.Invoke(achievementsRoot, nullptr));
    if (!root.get()) return items;
    for (const int id : ids) {
        int64_t key = id;
        Ref data(api.Invoke(achievementById, root.get(), {&key}));
        if (!data.get() || !Visible(data.get(), id)) continue;
        Item item;
        item.id = id;
        item.points = api.Value<int>(api.Field(data.get(), "points"));
        item.level = api.Value<int>(api.Field(data.get(), "level"));
        item.icon = api.Value<int>(api.Field(data.get(), "iconId"));
        Ref name(api.Invoke(achievementName, data.get())), description(api.Invoke(achievementDescription, data.get()));
        item.name = name.get() ? api.String(name.get()) : "Succès " + std::to_string(id);
        item.description = description.get() ? Plain(api.String(description.get())) : "";
        item.done = Contains(finished.character.get(), id);
        items.push_back(std::move(item));
    }
    return items;
}

const std::vector<Objective>& ObjectivesOf(int id) {
    const auto found = objectiveData.find(id);
    if (found != objectiveData.end()) return found->second;
    std::vector<Objective> result;
    try {
        Ref root(api.Invoke(achievementsRoot, nullptr));
        int64_t key = id;
        Ref data(root.get() ? api.Invoke(achievementById, root.get(), {&key}) : nullptr);
        Ref objectives(api.Invoke(objectivesRoot, nullptr));
        if (data.get() && objectives.get()) {
            Ref list(api.Field(data.get(), "objectiveIds"));
            for (const int objectiveId : Numbers(list.get())) {
                int64_t objectiveKey = objectiveId;
                Ref objective(api.Call(objectives.get(), "GetObjectById", {&objectiveKey}));
                if (!objective.get()) continue;
                Ref name(api.Invoke(objectiveName, objective.get())), criterion(api.Field(objective.get(), "criterion"));
                result.push_back({objectiveId, criterion.get() ? MonsterOf(api.String(criterion.get())) : 0, name.get() ? Plain(api.String(name.get())) : ""});
            }
        }
    } catch (const std::exception& error) { Log(std::string("BOSS_ACHIEVEMENTS_OBJECTIVE_ERROR ") + error.what()); }
    return objectiveData.emplace(id, std::move(result)).first->second;
}
// Asks at most once in a while, one at a time: the window's or the fight's achievements.
void Ask(int id) {
    if (answersUnavailable || id <= 0 || id > 32767) return;
    const auto now = GetTickCount64();
    const auto answer = answers.find(id);
    if (answer != answers.end() && now - answer->second.at < AnswerLifeMs) return;
    const auto before = asked.find(id);
    if (before != asked.end() && now - before->second < RetryMs) return;
    if (std::find(toAsk.begin(), toAsk.end(), id) == toAsk.end()) toAsk.push_back(id);
}
void PumpQuestions() {
    const auto now = GetTickCount64();
    if (toAsk.empty() || now < nextAsk) return;
    nextAsk = now + RequestSpacingMs;
    const int id = toAsk.front();
    toAsk.erase(toAsk.begin());
    asked[id] = now;
    Ref connection(module->FindService("fmr")), bus(module->FindService("fpd")), service(module->FindService("flf"));
    if (!connection.get() || !bus.get() || !service.get() || api.object_get_class(service.get()) != serviceClass) {
        answersUnavailable = true; toAsk.clear(); panel.dirty = true;
        Log("BOSS_ACHIEVEMENTS_DETAILS_UNAVAILABLE");
        return;
    }
    if (detailsConnection.get() != connection.get() || !detailsSender.get()) {
        detailsConnection.reset(connection.get());
        detailsSender.reset(api.New(senderClass, {bus.get(), connection.get(), service.get()}));
    }
    short key = static_cast<short>(id);
    Ref request(api.New(requestClass, {&key}));
    api.Invoke(sendDetails, detailsSender.get(), {request.get()});
}
template <size_t Index> void AnswerHook(Obj self, Obj message, Method method) {
    originalAnswer[Index](self, message, method);
    try {
        Ref achievement(api.Field(message, "fjde"));
        Ref details(achievement.get() ? api.Invoke(answerOf, nullptr, {achievement.get()}) : nullptr);
        if (!details.get()) return;
        const int id = api.Value<int>(api.Field(details.get(), "debm"));
        Answer answer;
        answer.at = GetTickCount64();
        Ref finished(api.Field(details.get(), "debn"));
        const int count = finished.get() ? api.Value<int>(api.Call(finished.get(), "get_Count")) : 0;
        for (int i = 0; i < count && i < 512; ++i) {
            Ref objective(api.Call(finished.get(), "get_Item", {&i}));
            if (objective.get()) answer.finished.insert(api.Value<int>(api.Field(objective.get(), "debj")));
        }
        Log("BOSS_ACHIEVEMENTS_DETAILS id=" + std::to_string(id) + " finished=" + std::to_string(answer.finished.size()));
        answers[id] = std::move(answer);
        panel.dirty = true; state.nextRefresh = 0; tooltipView.dirty = true;
    } catch (const std::exception& error) { Log(std::string("BOSS_ACHIEVEMENTS_DETAILS_ERROR ") + error.what()); }
}
template <size_t... I> void HookAnswers(Klass handler, std::index_sequence<I...>) {
    (AddHook(api.FindVerified(handler, AnswerHandlers[I].first, 1, AnswerHandlers[I].second), AnswerHandlers[I].second,
             reinterpret_cast<void*>(&AnswerHook<I>), reinterpret_cast<void**>(&originalAnswer[I])), ...);
}
// The menu.
int HereMap() {
    Ref character(module->FindService("fpk"));
    if (!character.get() || api.object_get_class(character.get()) != api.Class("Core.dll", "", "eue")) return 0;
    Ref location(api.Invoke(currentMap, character.get()));
    if (!location.get() || api.object_get_class(location.get()) != api.Class("Core.dll", "", "tq")) return 0;
    const int64_t map = *static_cast<int64_t*>(api.FieldAddress(location.get(), "m_mapId"));
    return map > 0 && map <= INT32_MAX ? static_cast<int>(map) : 0;
}
// The group's monsters.
std::vector<int> GroupMonsters(Obj group) {
    std::vector<Ref> monsters;
    monsters.emplace_back(api.Field(group, "dsuq"));
    Ref others(api.Field(group, "dsur"));
    const int count = others.get() ? api.Value<int>(api.Call(others.get(), "get_Count")) : 0;
    if (count < 0 || count > 64) throw std::runtime_error("Boss achievements group bounds");
    for (int i = 0; i < count; ++i) monsters.emplace_back(api.Call(others.get(), "get_Item", {&i}));
    std::vector<int> ids;
    for (const auto& monster : monsters)
        if (monster.get()) ids.push_back(*static_cast<int*>(api.FieldAddress(monster.get(), "ddvr")));
    return ids;
}
// The monsters' achievements, then the dungeon's when this map is in the dungeon of a
// boss among them.
std::optional<Target> FromMonsters(const std::vector<int>& monsterIds, bool quiet = false) {
    Ref root(api.Invoke(monstersRoot, nullptr));
    if (!root.get()) return std::nullopt;
    Target target;
    std::vector<std::vector<int>> lists;
    std::vector<int> seen, bosses;
    std::vector<std::string> bossNames, otherNames;
    for (int id : monsterIds) {
        if (std::find(seen.begin(), seen.end(), id) != seen.end()) continue;
        seen.push_back(id);
        Ref data(api.Invoke(monsterById, root.get(), {&id}));
        if (!data.get()) continue;
        const bool boss = api.Value<bool>(api.Invoke(isBoss, data.get()));
        if (boss) bosses.push_back(id);
        Ref list(api.Field(data.get(), "achievements"));
        auto numbers = Numbers(list.get());
        if (numbers.empty() && !boss) continue;
        Ref name(api.Invoke(monsterName, data.get()));
        (boss ? bossNames : otherNames).push_back(name.get() ? api.String(name.get()) : "Monstre " + std::to_string(id));
        lists.push_back(std::move(numbers));
    }
    size_t own = 0;
    for (const auto& list : lists) own += list.size();
    size_t fromDungeon = 0;
    if (int map = bosses.empty() ? 0 : HereMap()) {
        Ref dungeons(api.Invoke(dungeonsRoot, nullptr));
        Ref dungeon(dungeons.get() ? api.Invoke(dungeonByMap, dungeons.get(), {&map}) : nullptr);
        if (dungeon.get()) {
            Ref listed(api.Field(dungeon.get(), "bosses"));
            const auto dungeonBosses = Numbers(listed.get());
            if (std::any_of(bosses.begin(), bosses.end(), [&](int id) { return std::find(dungeonBosses.begin(), dungeonBosses.end(), id) != dungeonBosses.end(); })) {
                Ref list(api.Field(dungeon.get(), "achievements"));
                lists.push_back(Numbers(list.get()));
                fromDungeon = lists.back().size();
            }
        }
    }
    target.ids = Merge(lists);
    bossNames.insert(bossNames.end(), otherNames.begin(), otherNames.end());
    target.boss = Title(bossNames);
    if (target.ids.empty() || seen.empty()) return std::nullopt;
    if (!quiet) Log("BOSS_ACHIEVEMENTS monster=" + std::to_string(seen.front()) + " bosses=" + std::to_string(bosses.size()) + " own=" + std::to_string(own) + " dungeon=" + std::to_string(fromDungeon) + " total=" + std::to_string(target.ids.size()));
    return target;
}
void Extend(Obj menu, Obj group) {
    row.armed = false;
    if (!Enabled()) return;
    auto target = FromMonsters(GroupMonsters(group));
    if (!target) return;
    const auto finished = ReadFinished();
    const auto sorted = Sort(ReadItems(target->ids, finished));
    const auto text = MenuLabel(target->boss, sorted, finished.known);
    Ref rows(api.Call(menu, "get_menuItems"));
    int index = api.Value<int>(api.Call(rows.get(), "get_Count"));
    Ref label(api.string_new(text.c_str())), help(api.string_new("Les succès de ces monstres : ceux à faire, et ceux que ce personnage a déjà faits.")), empty(api.string_new(""));
    Ref asset(api.object_new(api.class_from_type(api.method_get_param(append, 7))));
    Ref color(api.object_new(api.class_from_type(api.method_get_param(append, 10))));
    bool disabled = false, close = true; unsigned delay = 1000; int style = 1, icon = IconFlag;
    api.Invoke(append, menu, {label.get(), nullptr, &disabled, &close, help.get(), &delay, empty.get(),
        api.object_unbox(asset.get()), &style, &icon, api.object_unbox(color.get()), empty.get(), empty.get()});
    row.item.reset(api.Call(rows.get(), "get_Item", {&index}));
    row.callback.reset(api.Call(row.item.get(), "get_m_callback"));
    row.target = std::move(*target);
    row.armed = row.callback.get() != nullptr;
}
bool NoPopulate(Obj, Obj) { return false; }
bool Clicked(Obj callback, Obj view) {
    if (!callback || callback != row.callback.get()) return false;
    try {
        if (!row.armed || !view || api.Call(view, "get_itemData") != row.item.get() || !Enabled()) return true;
        shown = row.target;
        wanted = true; newTarget = true; fightWindow = false;
    } catch (const std::exception& error) { Log(std::string("BOSS_ACHIEVEMENTS_ERROR ") + error.what()); }
    return true;
}

// The window.
Obj Style(Obj element, const char* property) {
    Ref style(api.Call(element, "get_style"));
    return api.Call(style.get(), (std::string("UnityEngine.UIElements.IStyle.get_") + property).c_str());
}
void WriteStyle(Obj element, const char* property, Obj box) {
    Ref style(api.Call(element, "get_style"));
    api.Call(style.get(), (std::string("UnityEngine.UIElements.IStyle.set_") + property).c_str(), {api.object_unbox(box)});
}
template <class T> void Set(Obj element, const char* property, T value) {
    Ref box(Style(element, property)); api.Call(box.get(), "set_value", {&value}); WriteStyle(element, property, box.get());
}
void Pixels(Obj element, const char* property, float value) {
    int unit = 0; Ref length(api.New(api.Class(Ui, UiSpace, "Length"), {&value, &unit}));
    Ref box(Style(element, property)); api.Call(box.get(), "set_value", {api.object_unbox(length.get())}); WriteStyle(element, property, box.get());
}
void Text(Obj element, const std::string& text, const char* setter = "set_text") {
    Ref value(api.string_new(text.c_str())); api.Call(element, setter, {value.get()});
}
void Add(Obj parent, Obj child) { api.Call(parent, "Add", {child}); }
void Show(Obj element, bool visible) { Set<int>(element, "display", visible ? 0 : 1); }
Obj Label(Obj parent, const std::string& text, void (*style)(Obj)) {
    Ref label(nativeStyle::NewLabel());
    Set<int>(label.get(), "whiteSpace", 0);
    style(label.get());
    Text(label.get(), text);
    Add(parent, label.get());
    return label.get();
}
Obj Element(Obj parent) {
    Ref element(api.New(api.Class(Ui, UiSpace, "VisualElement")));
    Add(parent, element.get());
    return element.get();
}
Obj Named(Obj parent, const char* name, int depth = 0) {
    if (!parent || depth > 12) return nullptr;
    Ref hierarchy(api.Call(parent, "get_hierarchy"));
    const int count = api.Value<int>(api.Call(hierarchy.get(), "get_childCount"));
    for (int i = 0; i < count && i < 64; ++i) {
        Ref child(api.Call(hierarchy.get(), "get_Item", {&i}));
        if (api.String(api.Call(child.get(), "get_name")) == name) return child.get();
        if (Obj found = Named(child.get(), name, depth + 1)) return found;
    }
    return nullptr;
}
// The card is laid out for the game's wide window: everything around a text may shrink
// here, and the text wraps instead of being cut by the card's edge.
void FitToWidth(Obj label, Obj stop) {
    int percent = 1; float full = 100;
    Ref length(api.New(api.Class(Ui, UiSpace, "Length"), {&full, &percent}));
    Ref box(Style(label, "maxWidth")); api.Call(box.get(), "set_value", {api.object_unbox(length.get())}); WriteStyle(label, "maxWidth", box.get());
    Set<int>(label, "whiteSpace", 0);
    bool multiline = false;
    api.Call(label, "set_isSingleLine", {&multiline});
    Ref current(label);
    for (int depth = 0; depth < 12 && current.get() && current.get() != stop; ++depth) {
        Pixels(current.get(), "minWidth", 0);
        Set<float>(current.get(), "flexShrink", 1.f);
        current.reset(api.Call(current.get(), "get_parent"));
    }
}
// The game's own card of its achievements window; plain labels if it cannot be had.
bool NativeCard(RowView& view) {
    try {
        Ref settings(api.Invoke(settingsOf, nullptr));
        Ref asset(settings.get() ? api.Invoke(cardAsset, settings.get()) : nullptr);
        if (!asset.get()) return false;
        api.Invoke(cloneTree, asset.get(), {view.line.get()});
        view.card.reset(Named(view.line.get(), "ctr_item"));
        view.name.reset(Named(view.line.get(), "lbl_name"));
        view.points.reset(Named(view.line.get(), "lbl_pointsAchievement"));
        view.description.reset(Named(view.line.get(), "lbl_description"));
        view.icon.reset(Named(view.line.get(), "tx_iconAchievement"));
        if (view.card.get() && view.name.get() && view.points.get() && view.description.get()) {
            FitToWidth(view.description.get(), view.line.get());
            FitToWidth(view.name.get(), view.line.get());
            return true;
        }
        Log("BOSS_ACHIEVEMENTS_CARD_ERROR template");
    } catch (const std::exception& error) { Log(std::string("BOSS_ACHIEVEMENTS_CARD_ERROR ") + error.what()); }
    return false;
}
RowView& RowAt(std::vector<RowView>& rows, Obj box, size_t index) {
    while (rows.size() <= index) {
        RowView view;
        view.line.reset(Element(box));
        Pixels(view.line.get(), "marginBottom", 6);
        if (!NativeCard(view)) {
            view.card.reset();
            Ref head(Element(view.line.get()));
            Set<int>(head.get(), "flexDirection", 2);
            view.name.reset(Label(head.get(), "", nativeStyle::Strong));
            Set<float>(view.name.get(), "flexGrow", 1.f); Set<float>(view.name.get(), "flexShrink", 1.f);
            view.points.reset(Label(head.get(), "", nativeStyle::Secondary));
            Pixels(view.points.get(), "width", PointsWidth); Set<float>(view.points.get(), "flexShrink", 0.f);
            Set<int>(view.points.get(), "unityTextAlign", AlignRight);
            view.description.reset(Label(view.line.get(), "", nativeStyle::Secondary));
        }
        rows.push_back(std::move(view));
    }
    return rows[index];
}
void Fill(std::vector<RowView>& rows, Obj box, const std::vector<Item>& items, bool done) {
    for (size_t i = 0; i < items.size(); ++i) {
        auto& view = RowAt(rows, box, i);
        Show(view.line.get(), true);
        Text(view.name.get(), items[i].name);
        Text(view.description.get(), items[i].description);
        if (view.card.get()) {
            Text(view.points.get(), std::to_string(items[i].points));
            Text(view.description.get(), items[i].description, "set_tooltip");
            // In this build, a finished achievement is told by its section's title only.
            if (view.icon.get() && iconTypeField && items[i].icon > 0 && view.shownIcon != items[i].icon) {
                view.shownIcon = items[i].icon;
                Ref address(resourceMap::IconAddress(iconTypeField, items[i].icon));
                bool yes = true;
                api.Invoke(loadIcon, nullptr, {view.icon.get(), api.object_unbox(address.get()), nullptr, nullptr, nullptr, &yes, &yes});
            }
        } else {
            nativeStyle::Tone(view.name.get(), done, false);
            Text(view.points.get(), std::to_string(items[i].points) + " pts");
            Show(view.description.get(), !items[i].description.empty());
        }
    }
    for (size_t i = items.size(); i < rows.size(); ++i) { rows[i].achievement = 0; Show(rows[i].line.get(), false); }
    // Which monsters: each objective, ticked once the game has told.
    for (size_t i = 0; i < items.size(); ++i) {
        auto& view = rows[i];
        view.achievement = items[i].id;
        if (!view.clickable) {
            view.clickable = true;
            Ref clickable(api.object_new(clickableClass));
            Obj none = nullptr;
            api.Invoke(clickableCtor, clickable.get(), {none});
            api.Invoke(addManipulator, nullptr, {view.line.get(), clickable.get()});
        }
        if (!done) Ask(items[i].id);
        const auto answer = answers.find(items[i].id);
        const bool known = done || answer != answers.end();
        if (!view.objectivesBox.get()) {
            view.objectivesBox.reset(Element(view.line.get()));
            Pixels(view.objectivesBox.get(), "marginTop", 4); Pixels(view.objectivesBox.get(), "marginLeft", 8);
        }
        const auto& objectives = ObjectivesOf(items[i].id);
        for (size_t k = 0; k < objectives.size() && k < 24; ++k) {
            if (view.objectives.size() <= k) view.objectives.emplace_back(Label(view.objectivesBox.get(), "", nativeStyle::Secondary));
            const bool finished = done || (answer != answers.end() && answer->second.finished.count(objectives[k].id));
            Show(view.objectives[k].get(), true);
            Text(view.objectives[k].get(), ObjectiveLine(objectives[k].name, known, finished));
            nativeStyle::Toggle(view.objectives[k].get(), nativeStyle::ColorPositive, known && finished);
        }
        for (size_t k = objectives.size(); k < view.objectives.size(); ++k) Show(view.objectives[k].get(), false);
    }
}
void Refresh() {
    const auto finished = ReadFinished();
    auto sorted = Sort(ReadItems(shown.ids, finished));
    const auto doneCount = sorted.done.size();
    if (!state.doneShown) sorted.done.clear();
    Text(state.window.get(), "Succès : " + shown.boss, "set_headerTitle");
    Text(state.todoHead.get(), "À faire (" + std::to_string(sorted.todo.size()) + ")");
    Text(state.doneHead.get(), "Déjà faits (" + std::to_string(doneCount) + ")");
    Text(state.showDone.get(), "Afficher ceux déjà faits (" + std::to_string(doneCount) + ")", "set_rightText");
    Show(state.todoHead.get(), !sorted.todo.empty());
    Show(state.doneHead.get(), !sorted.done.empty());
    Fill(state.todo, state.todoBox.get(), sorted.todo, false);
    Fill(state.done, state.doneBox.get(), sorted.done, true);
    Show(state.status.get(), !finished.known);
}
// The checkbox says what the player chose last, but opened from a fight, only what is left.
void SyncShowDone() {
    bool value = state.doneShown = !fightWindow && module->settings.bossAchievementsShowDone;
    api.Call(state.showDone.get(), "set_value", {&value});
}
// Through the game's own link: it opens its achievements window on that achievement.
void OpenInGameWindow(int id) {
    Ref bus(module->FindService("fpd")), tooltips(module->FindService("fqy")), theme(module->FindService("ftm"));
    if (!bus.get() || !tooltips.get() || !theme.get()) throw std::runtime_error("Achievement link services unavailable");
    int count = 1, index = 0;
    Ref parameters(api.Invoke(createArray, nullptr, {stringType.get(), &count}));
    Ref value(api.string_new(std::to_string(id).c_str())), title(api.string_new(""));
    api.Invoke(setArray, parameters.get(), {value.get(), &index});
    NullableColor color;
    Vec2 position;
    Ref link(api.object_new(linkClass));
    api.Invoke(linkCtor, link.get(), {title.get(), parameters.get(), bus.get(), tooltips.get(), theme.get(), &color, &color});
    api.Invoke(linkOpen, link.get(), {&position});
    Log("BOSS_ACHIEVEMENTS_OPEN_GAME id=" + std::to_string(id));
}
bool Action(Obj owner) {
    if (!owner) return false;
    if (owner == state.closeButton.get() && state.window.get()) { wanted = false; return true; }
    for (auto* rows : {&state.todo, &state.done})
        for (const auto& row : *rows) {
            if (!row.achievement || row.line.get() != owner) continue;
            try { OpenInGameWindow(row.achievement); }
            catch (const std::exception& error) { Log(std::string("BOSS_ACHIEVEMENTS_OPEN_GAME_ERROR ") + error.what()); }
            return true;
        }
    for (const auto& icon : panel.icons) {
        if (icon.get() != owner) continue;
        shown = panel.target;
        wanted = true; newTarget = true; fightWindow = true;
        return true;
    }
    return false;
}
Obj Root() {
    Ref hud(soul::GetUiRoot()); if (!hud.get()) return nullptr;
    Ref parent(api.Call(hud.get(), "get_parent"));
    Ref hierarchy(api.Call(parent.get(), "get_hierarchy"));
    const int count = api.Value<int>(api.Call(hierarchy.get(), "get_childCount"));
    if (count < 0 || count > 64) throw std::runtime_error("Boss achievements UI layer bounds");
    Obj result = nullptr;
    for (int i = 0; i < count; ++i) {
        Obj child = api.Call(hierarchy.get(), "get_Item", {&i});
        if (api.String(api.Call(child, "get_name")) == "RootMedium") {
            if (result) throw std::runtime_error("Ambiguous native window layer");
            result = child;
        }
    }
    return result;
}
bool Current() {
    return Session() && state.window.get() && !state.cleanup && state.cached.get() == module->cached.get() &&
        state.compositor.get() == module->compositor.get() && state.dependencies.get() == module->FindService("frw") &&
        api.Call(state.window.get(), "get_parent") == state.root.get() && api.Call(state.window.get(), "get_panel");
}
void Retain(const char* field) {
    Ref items(api.Field(state.window.get(), field));
    const int count = api.Value<int>(api.Call(items.get(), "get_Count"));
    if (count < 0 || count > 32) throw std::runtime_error("Boss achievements native manipulator bounds");
    for (int i = 0; i < count; ++i) state.manipulators.emplace_back(api.Call(items.get(), "get_Item", {&i}));
}
void Create(Obj root) {
    state.root.reset(root); state.dependencies.reset(module->FindService("frw"));
    if (!state.dependencies.get() || api.object_get_class(state.dependencies.get()) != api.Class("Core.dll", "", "gqy"))
        throw std::runtime_error("Boss achievements native dependencies unavailable");
    state.cached.reset(api.Call(state.dependencies.get(), "bghz")); state.compositor.reset(module->compositor.get());
    Ref input(api.Call(state.dependencies.get(), "bghv"));
    if (state.cached.get() != module->cached.get() || !input.get() || api.object_get_class(input.get()) != api.Class("Core.dll", "", "esm"))
        throw std::runtime_error("Boss achievements native session mismatch");
    state.window.reset(api.New(api.Class("Core.dll", "Core.UILogic.Components", "MagneticDragWindow")));
    Text(state.window.get(), "", "set_name"); Text(state.window.get(), "Succès", "set_headerTitle");
    bool yes = true; int icon = IconFlag, size = 1;
    api.Call(state.window.get(), "set_headerIcon", {&icon}); api.Call(state.window.get(), "set_headerSize", {&size});
    api.Call(state.window.get(), "set_headerShowCloseButton", {&yes});
    for (const auto* setter : {"set_verticalResizable", "set_horizontalResizable", "set_cornerResizable"})
        api.Call(state.window.get(), setter, {&yes});
    api.Call(state.window.get(), "set_hasBackground", {&yes});
    Set<int>(state.window.get(), "position", 1); Set<float>(state.window.get(), "flexGrow", 0.f);
    Pixels(state.window.get(), "width", 460); Pixels(state.window.get(), "height", 420);
    Pixels(state.window.get(), "minWidth", 280); Pixels(state.window.get(), "minHeight", 180);
    Pixels(state.window.get(), "left", 200); Pixels(state.window.get(), "top", 140);
    state.header.reset(api.Call(state.window.get(), "get_headerWidget"));
    state.closeButton.reset(api.Field(state.header.get(), "closeButton"));
    if (!state.closeButton.get()) throw std::runtime_error("Boss achievements native close button unavailable");
    toolsUi::AttachHeader(Key, state.window.get());
    Ref draggers(api.Field(state.window.get(), "m_registeredElementDraggers"));
    state.dragger.reset(api.Call(draggers.get(), "get_Item", {state.header.get()}));
    Retain("m_elementDraggers"); Retain("m_resizerList");
    const char* getters[] = {"yta", "ytc", "yte", "ytg"};
    for (size_t i = 0; i < 4; ++i) state.inputEvents[i].reset(api.Call(input.get(), getters[i]));
    api.Call(state.window.get(), "Init", {state.dependencies.get()});
    Ref content(toolsUi::ScrollBody(state.window.get(), root, true));
    Set<float>(content.get(), "flexGrow", 1.f);
    for (const auto* side : {"paddingLeft", "paddingRight", "paddingTop", "paddingBottom"}) Pixels(content.get(), side, 10);
    state.showDone.reset(api.New(api.Class("Core.dll", "Core.UILogic.Components.Figma", "CheckboxCustom")));
    Pixels(state.showDone.get(), "marginBottom", 8);
    Add(content.get(), state.showDone.get());
    state.status.reset(Label(content.get(), "Le jeu n’a pas encore donné les succès terminés : ouvre une fois la fenêtre des succès.", nativeStyle::Secondary));
    Pixels(state.status.get(), "marginBottom", 8);
    state.todoHead.reset(Label(content.get(), "", nativeStyle::Heading));
    Pixels(state.todoHead.get(), "marginBottom", 6);
    state.todoBox.reset(Element(content.get()));
    state.doneHead.reset(Label(content.get(), "", nativeStyle::Heading));
    Pixels(state.doneHead.get(), "marginTop", 4); Pixels(state.doneHead.get(), "marginBottom", 6);
    state.doneBox.reset(Element(content.get()));
    SyncShowDone();
    Refresh();
    Add(root, state.window.get());
    Log("BOSS_ACHIEVEMENTS_OPEN items=" + std::to_string(shown.ids.size()));
}
void ClearPanelIcons() {
    for (const auto& icon : panel.icons) {
        try { if (icon.get()) api.Call(icon.get(), "RemoveFromHierarchy"); }
        catch (const std::exception& error) { Log(std::string("BOSS_ACHIEVEMENTS_PANEL_ERROR ") + error.what()); }
    }
    panel.icons.clear();
}
void AddPanelIcon(Obj list, const Item& item) {
    Ref icon(api.New(iconClass));
    if (iconTypeField && item.icon > 0) {
        Ref address(resourceMap::IconAddress(iconTypeField, item.icon));
        api.Invoke(updateIcon, icon.get(), {api.object_unbox(address.get())});
    }
    Ref service(module->FindService("fqy"));
    if (service.get()) {
        std::vector<std::string> lines;
        const auto answer = answers.find(item.id);
        for (const auto& objective : ObjectivesOf(item.id))
            lines.push_back(ObjectiveLine(objective.name, answer != answers.end(), answer != answers.end() && answer->second.finished.count(objective.id)));
        Ref tip(api.string_new(Tip(item, lines).c_str()));
        Ref manipulator(api.object_new(tooltipClass));
        int origin = TipTooltipLeft, source = TipSourceRight, behavior = TipLeave;
        bool front = false;
        api.Invoke(tooltipCtor, manipulator.get(), {service.get(), tip.get(), &origin, &source, &behavior, &front});
        api.Invoke(addManipulator, nullptr, {icon.get(), manipulator.get()});
    }
    if (!api.Call(icon.get(), "get_clickable")) {
        Ref clickable(api.object_new(clickableClass));
        Obj none = nullptr;
        api.Invoke(clickableCtor, clickable.get(), {none});
        api.Invoke(addManipulator, nullptr, {icon.get(), clickable.get()});
    }
    api.Call(list, "Add", {icon.get()});
    panel.icons.emplace_back(icon.get());
}
void DisplayHook(Obj self, Method method) {
    originalDisplay(self, method);
    try {
        panel.display.reset(self); panel.dirty = true;
        Ref list(*reinterpret_cast<Obj*>(reinterpret_cast<char*>(self) + SuccessListOffset));
        Ref display(list.get() ? Style(list.get(), "display") : nullptr);
        panel.nativeHidden = display.get() && api.Value<int>(api.Call(display.get(), "get_value")) == 1;
    } catch (const std::exception& error) { Log(std::string("BOSS_ACHIEVEMENTS_PANEL_ERROR ") + error.what()); }
}
// The panel's list of achievements, for what the enemies still have to give. The game
// empties it whenever it redraws the panel: the next look draws them again.
void WatchFight() {
    if (!module->InCombat()) {
        // What this fight advanced is known again from the server when next needed.
        if (wasInFight) { answers.clear(); asked.clear(); }
        wasInFight = false;
        ClearPanelIcons();
        if (fightWindow && wanted) wanted = false;
        fightWindow = false; panel.display.reset(); panel.enemies.clear(); panel.dirty = false;
        return;
    }
    wasInFight = true;
    if (!module->settings.combatAchievements) { ClearPanelIcons(); panel.enemies.clear(); return; }
    const auto now = GetTickCount64();
    if (now < nextFightRead || !panel.display.get()) return;
    nextFightRead = now + FightRetryMs;
    const auto enemies = soul::ReadEnemyMonsters(module->fight.get());
    if (enemies.ids.empty() || (!panel.dirty && enemies.ids == panel.enemies)) return;
    Ref list(*reinterpret_cast<Obj*>(reinterpret_cast<char*>(panel.display.get()) + SuccessListOffset));
    if (!list.get() || !api.Call(list.get(), "get_panel") || api.String(api.Call(list.get(), "get_name")) != "success_list") return;
    const auto finished = ReadFinished();
    if (!finished.known) return; // Tried again at the next look.
    panel.dirty = false; panel.enemies = enemies.ids;
    ClearPanelIcons();
    if (panel.nativeHidden) {
        // An earlier fight's achievements: they stay out of sight until the game empties them.
        Ref hierarchy(api.Call(list.get(), "get_hierarchy"));
        const int children = api.Value<int>(api.Call(hierarchy.get(), "get_childCount"));
        for (int i = 0; i < children && i < 64; ++i) { Ref child(api.Call(hierarchy.get(), "get_Item", {&i})); Show(child.get(), false); }
    }
    auto target = FromMonsters(enemies.ids);
    if (!target) return;
    const auto sorted = Sort(ReadItems(target->ids, finished));
    // What the panel shows already, from the fight's challenges.
    Ref native(panel.nativeHidden ? nullptr : api.Field(panel.display.get(), "m_successList"));
    for (const auto& item : sorted.todo) {
        if (panel.icons.size() >= MaxPanelIcons) break;
        int id = item.id;
        if (native.get() && api.Value<bool>(api.Call(native.get(), "ContainsKey", {&id}))) continue;
        // Shown once the game has told it: only if one of these monsters is still missing.
        const auto answer = answers.find(id);
        if (!answersUnavailable) {
            Ask(id);
            if (answer == answers.end() || !Advances(ObjectivesOf(id), answer->second.finished, enemies.ids)) continue;
        }
        AddPanelIcon(list.get(), item);
    }
    panel.target = std::move(*target);
    if (!panel.icons.empty()) Show(list.get(), true);
    Log("BOSS_ACHIEVEMENTS_PANEL icons=" + std::to_string(panel.icons.size()) + " todo=" + std::to_string(sorted.todo.size()));
}
// The keys of a Dictionary<short, ...> of the game: copied to an array, as they cannot be
// walked from here without its generic enumerator.
std::vector<int> ShortKeys(Obj dictionary) {
    std::vector<int> result;
    if (!dictionary) return result;
    Ref keys(api.Call(dictionary, "get_Keys"));
    int count = api.Value<int>(api.Call(keys.get(), "get_Count"));
    if (count <= 0 || count > 1024) return result;
    Ref items(api.Invoke(createArray, nullptr, {shortType.get(), &count}));
    int start = 0;
    api.Call(keys.get(), "CopyTo", {items.get(), &start});
    for (int i = 0; i < count; ++i) {
        Ref value(api.Invoke(arrayGetValue, items.get(), {&i}));
        result.push_back(api.Value<short>(value.get()));
    }
    return result;
}
// The game's tooltip of a group, on the map. Its own lines are found again by the
// monsters' names, as nothing else ties them to a monster.
const ActiveObjective* ReadActiveObjective(int id) {
    const auto found = activeObjectives.find(id);
    if (found != activeObjectives.end()) return &found->second;
    ActiveObjective objective;
    Ref root(api.Invoke(questObjectivesRoot, nullptr));
    Ref data(root.get() ? api.Invoke(questObjectiveById, root.get(), {&id}) : nullptr);
    if (!data.get()) return nullptr;
    Ref parameters(api.Field(data.get(), "parameters"));
    if (parameters.get())
        for (const char* name : {"parameter0", "parameter1", "parameter2", "parameter3", "parameter4"})
            objective.parameters.push_back(api.Value<int>(api.Field(parameters.get(), name)));
    // Through the object's own class, never the base's method: each kind of objective
    // overrides it to fill its #1 #2, and they all return m_text once it is set. The base
    // writes its raw template there, and the game would then show that everywhere.
    Ref words(api.Call(data.get(), "get_text"));
    objective.text = words.get() ? Plain(api.String(words.get())) : "";
    objective.folded = itemSearch::Fold(objective.text);
    if (api.object_get_class(data.get()) == bringItemClass) {
        objective.item = api.Value<int>(api.Invoke(bringItemId, data.get()));
        objective.quantity = api.Value<int>(api.Invoke(bringQuantity, data.get()));
        Ref item(api.Invoke(bringItem, data.get()));
        if (item.get()) objective.itemIcon = api.Value<int>(api.Field(item.get(), "iconId"));
        objective.itemName = recipeNative::ItemName(objective.item);
    }
    Ref step(api.Invoke(objectiveStep, data.get()));
    if (step.get()) {
        int quest = api.Value<int>(api.Field(step.get(), "questId"));
        Ref quests(api.Invoke(questsRoot, nullptr));
        Ref questData(quests.get() ? api.Invoke(questById, quests.get(), {&quest}) : nullptr);
        Ref name(questData.get() ? api.Invoke(questName, questData.get()) : nullptr);
        objective.quest = name.get() ? api.String(name.get()) : "";
    }
    return &activeObjectives.emplace(id, std::move(objective)).first->second;
}
// What this monster can drop, from the game's data.
const std::set<int>& DropsOf(int monster, Obj data) {
    const auto found = monsterDrops.find(monster);
    if (found != monsterDrops.end()) return found->second;
    std::set<int> items;
    Ref drops(api.Field(data, "drops"));
    const int count = drops.get() ? api.Value<int>(api.Call(drops.get(), "get_Count")) : 0;
    for (int i = 0; i < count && i < 256; ++i) {
        Ref drop(api.Call(drops.get(), "get_Item", {&i}));
        if (drop.get()) items.insert(api.Value<int>(api.Field(drop.get(), "objectId")));
    }
    return monsterDrops.emplace(monster, std::move(items)).first->second;
}
Obj StatusIcon(int figma, float r, float g, float b) {
    Ref icon(api.New(statusIconClass));
    api.Invoke(iconSet, icon.get(), {&figma});
    float color[4] = {r, g, b, 1.f};
    api.Invoke(iconColor, icon.get(), {color});
    Pixels(icon.get(), "width", 14); Pixels(icon.get(), "height", 14); Pixels(icon.get(), "marginRight", 4);
    Set<float>(icon.get(), "flexShrink", 0.f);
    return icon.get();
}
using Tint = std::array<float, 4>;
constexpr Tint BandGreen{0.25f, 0.40f, 0.14f, 1.f}, BandEdge{0.50f, 0.72f, 0.24f, 1.f}, BadgeDark{0.13f, 0.20f, 0.08f, 0.9f}, FrameGold{0.98f, 0.78f, 0.22f, 1.f};
constexpr Tint HeaderOlive{0.42f, 0.44f, 0.16f, 1.f}, HeaderSlate{0.27f, 0.28f, 0.33f, 1.f}, RewardGreen{0.14f, 0.22f, 0.12f, 1.f}, RewardDark{0.15f, 0.17f, 0.21f, 1.f}, FooterDark{0.10f, 0.11f, 0.15f, 1.f}, Lime{0.80f, 0.92f, 0.20f, 1.f};
constexpr const char* TitleSize = "textShort_largeBold";
// A colour the game's style sheets do not have. A style it refuses leaves the band plain.
void Paint(Obj element, const char* property, Tint color) {
    try { Set<Tint>(element, property, color); }
    catch (const std::exception& error) {
        if (!tooltipReported) Log(std::string("MONSTER_TOOLTIP_STYLE ") + property + " " + error.what());
        tooltipReported = true;
    }
}
// Back to what the game's style sheets say: the tooltip may be used again undecorated.
void Unpaint(Obj element, const char* property) {
    try {
        Ref box(Style(element, property));
        int styleNull = 1; // StyleKeyword.Null
        api.Call(box.get(), "set_keyword", {&styleNull});
        WriteStyle(element, property, box.get());
    } catch (const std::exception& error) {
        if (!tooltipReported) Log(std::string("MONSTER_TOOLTIP_STYLE ") + property + " " + error.what());
        tooltipReported = true;
    }
}
void Larger(Obj label) {
    nativeStyle::Toggle(label, nativeStyle::SizeStrong, false);
    nativeStyle::Add(label, TitleSize);
}
void Framed(Obj element, float width, Tint color, float radius) {
    for (const char* side : {"Top", "Right", "Bottom", "Left"}) {
        Set<float>(element, (std::string("border") + side + "Width").c_str(), width);
        Paint(element, (std::string("border") + side + "Color").c_str(), color);
    }
    for (const char* corner : {"TopLeft", "TopRight", "BottomLeft", "BottomRight"}) Pixels(element, (std::string("border") + corner + "Radius").c_str(), radius);
}
// A band as wide as the tooltip, lit along its edges.
Obj Band(Obj parent) {
    Ref band(Element(parent));
    Set<int>(band.get(), "flexDirection", 2);
    Paint(band.get(), "backgroundColor", BandGreen);
    for (const char* side : {"Top", "Bottom"}) {
        Set<float>(band.get(), (std::string("border") + side + "Width").c_str(), 1.f);
        Paint(band.get(), (std::string("border") + side + "Color").c_str(), BandEdge);
    }
    for (const char* side : {"paddingLeft", "paddingRight"}) Pixels(band.get(), side, 12);
    for (const char* side : {"paddingTop", "paddingBottom"}) Pixels(band.get(), side, 8);
    return band.get();
}
// "26 sur 50"; once reached, a tick before it: there is nothing left to gather here.
void AddCounter(Obj parent, int64_t gathered, int64_t needed) {
    Ref row(Element(parent));
    Set<int>(row.get(), "flexDirection", 2); Set<int>(row.get(), "alignItems", 2);
    if (gathered >= needed) {
        Ref tick(StatusIcon(IconTick, 0.85f, 0.95f, 0.2f));
        Add(row.get(), tick.get());
    }
    Ref count(Label(row.get(), std::to_string(GatheredCount(gathered, needed)), nativeStyle::Strong));
    Paint(count.get(), "color", Lime);
    Ref rest(Label(row.get(), GatheredRest(needed), nativeStyle::Body));
}
// One half of the tooltip's footer: the key, lit while what it shows is shown.
void AddShortcut(Obj footer, const char* key, const char* caption, bool on) {
    Ref chip(nativeStyle::NewLabel());
    nativeStyle::Add(chip.get(), nativeStyle::SizeStrong);
    Text(chip.get(), key);
    Paint(chip.get(), "backgroundColor", on ? Lime : Tint{0.28f, 0.29f, 0.36f, 1.f});
    Paint(chip.get(), "color", on ? Tint{0.09f, 0.11f, 0.05f, 1.f} : Tint{0.82f, 0.84f, 0.90f, 1.f});
    for (const char* side : {"paddingLeft", "paddingRight"}) Pixels(chip.get(), side, 6);
    Framed(chip.get(), 0.f, BadgeDark, 4.f);
    Add(footer, chip.get());
    Ref words(Label(footer, caption, nativeStyle::Secondary));
    Pixels(words.get(), "marginLeft", 5); Pixels(words.get(), "marginRight", 14);
    if (on) Paint(words.get(), "color", Lime);
}
void DecorateTooltip(Obj builder) {
    Ref binding(api.Field(builder, "m_binding"));
    Ref group(api.Field(builder, "m_monstersInfo"));
    if (!binding.get() || !group.get()) return;
    Ref content(api.Call(binding.get(), "get_ctr_content")), list(api.Call(binding.get(), "get_ctr_monsterList"));
    if (!content.get() || !list.get()) return;
    if (Ref old(Named(content.get(), TooltipBlockName)); old.get()) api.Call(old.get(), "RemoveFromHierarchy");
    if (Ref old(Named(content.get(), TooltipFooterName)); old.get()) api.Call(old.get(), "RemoveFromHierarchy");
    Ref header(api.Call(binding.get(), "get_tooltipHeader")), rewards(api.Call(binding.get(), "get_ctr_rewards"));
    if (header.get()) Unpaint(header.get(), "backgroundColor");
    if (rewards.get()) Unpaint(rewards.get(), "backgroundColor");
    const auto monsters = GroupMonsters(group.get());
    Ref monstersData(api.Invoke(monstersRoot, nullptr));
    if (!monstersData.get()) return;
    std::map<int, std::string> monsterNames;
    std::map<int, const std::set<int>*> dropsByMonster;
    for (int id : monsters) {
        Ref data(api.Invoke(monsterById, monstersData.get(), {&id}));
        Ref name(data.get() ? api.Invoke(monsterName, data.get()) : nullptr);
        if (name.get()) monsterNames[id] = api.String(name.get());
        if (data.get()) dropsByMonster[id] = &DropsOf(id, data.get());
    }
    std::set<int> questMonsters, missing, done;
    Ref block(api.New(api.Class(Ui, UiSpace, "VisualElement")));
    Text(block.get(), TooltipBlockName, "set_name");
    Ref questBlock(Element(block.get())), achievementBlock(Element(block.get()));
    bool any = false, anyQuest = false, anyAchievement = false, hasAchievements = false;
    const bool showQuests = module->settings.monsterTooltipQuests, showAchievements = module->settings.monsterTooltipAchievements;
    // The active quests: what the game holds of them, per objective, without asking. Each
    // part has its own failure: the achievements stay if the quests cannot be read.
    try {
        Ref service(module->FindService("fpu"));
        if (service.get() && api.object_get_class(service.get()) == questServiceClass) {
            Ref details(api.Field(service.get(), "<duzk>k__BackingField"));
            const auto quests = ShortKeys(details.get());
            size_t shown = 0, objectives = 0;
            for (int questKey : quests) {
                short key = static_cast<short>(questKey);
                Ref quest(api.Call(details.get(), "get_Item", {&key}));
                Ref statuses(quest.get() ? api.Field(quest.get(), "duyb") : nullptr);
                for (const int id : ShortKeys(statuses.get())) {
                    short objectiveKey = static_cast<short>(id);
                    Ref status(api.Call(statuses.get(), "get_Item", {&objectiveKey}));
                    if (!status.get() || !api.Value<bool>(status.get())) continue; // Done already.
                    ++objectives;
                    const auto* objective = ReadActiveObjective(id);
                    if (!objective) continue;
                    bool concerned = false;
                    for (const auto& [monster, name] : monsterNames)
                        if (ObjectiveOnMonster(objective->parameters, monster, objective->folded, itemSearch::Fold(name))) { questMonsters.insert(monster); concerned = true; }
                    // The quest's own counter, as the game's quest list reads it (fff.duyc); an
                    // item to bring without one counts what the bag holds, what it gives back.
                    int64_t gathered = 0, needed = 0;
                    Ref completions(api.Field(quest.get(), "duyc"));
                    if (completions.get() && api.Value<bool>(api.Call(completions.get(), "ContainsKey", {&objectiveKey}))) {
                        Ref completion(api.Call(completions.get(), "get_Item", {&objectiveKey}));
                        if (completion.get()) {
                            gathered = api.Value<short>(api.Field(completion.get(), "current"));
                            needed = api.Value<short>(api.Field(completion.get(), "duye"));
                        }
                    }
                    if (objective->item) {
                        if (needed <= 0) { gathered = recipeNative::Owned(objective->item).bag; needed = objective->quantity; }
                        // The monsters that drop it, while some is still missing.
                        for (const auto& [monster, drops] : dropsByMonster)
                            if (drops->count(objective->item)) {
                                concerned = true;
                                if (gathered < needed) questMonsters.insert(monster);
                            }
                    }
                    if (!concerned || shown >= 3) continue;
                    ++shown; anyQuest = true;
                    Ref line(Band(questBlock.get()));
                    Set<int>(line.get(), "alignItems", 2);
                    Ref mark(StatusIcon(IconExclamation, 0.85f, 0.95f, 0.2f));
                    Pixels(mark.get(), "width", 34); Pixels(mark.get(), "height", 34); Pixels(mark.get(), "marginRight", 10);
                    Add(line.get(), mark.get());
                    Ref words(Element(line.get()));
                    Set<float>(words.get(), "flexShrink", 1.f); Set<float>(words.get(), "flexGrow", 1.f);
                    Ref title(Label(words.get(), objective->quest, nativeStyle::Strong));
                    Larger(title.get());
                    if (objective->item) {
                        Ref row(Element(words.get()));
                        Set<int>(row.get(), "flexDirection", 2); Set<int>(row.get(), "alignItems", 2); Pixels(row.get(), "marginTop", 2);
                        Ref picture(Element(row.get()));
                        Pixels(picture.get(), "width", 30); Pixels(picture.get(), "height", 30); Pixels(picture.get(), "marginRight", 8);
                        Set<float>(picture.get(), "flexShrink", 0.f);
                        Paint(picture.get(), "backgroundColor", BadgeDark);
                        Framed(picture.get(), 1.f, BandEdge, 4.f);
                        if (objective->itemIcon > 0) {
                            Ref address(resourceMap::ItemIconAddress(objective->itemIcon));
                            bool yes = true;
                            api.Invoke(loadIcon, nullptr, {picture.get(), api.object_unbox(address.get()), nullptr, nullptr, nullptr, &yes, &yes});
                        }
                        Ref texts(Element(row.get()));
                        Ref itemLabel(Label(texts.get(), objective->itemName, nativeStyle::Secondary));
                        AddCounter(texts.get(), gathered, needed);
                    } else {
                        Label(words.get(), objective->text, nativeStyle::Secondary);
                        if (needed > 0) AddCounter(words.get(), gathered, needed);
                    }
                }
            }
            if (!questsSummarized || (shown && !questsShownLogged)) {
                questsSummarized = true;
                if (shown) questsShownLogged = true;
                Log("MONSTER_TOOLTIP_QUESTS quests=" + std::to_string(quests.size()) + " activeObjectives=" + std::to_string(objectives) + " shown=" + std::to_string(shown));
            }
        }
    } catch (const std::exception& error) {
        if (!questsReported) Log(std::string("MONSTER_TOOLTIP_QUESTS_ERROR ") + error.what());
        questsReported = true;
    }
    // The achievements still missing one of these monsters.
    if (auto target = FromMonsters(monsters, true)) {
        const auto finished = ReadFinished();
        if (finished.known) {
            const auto sorted = Sort(ReadItems(target->ids, finished));
            hasAchievements = !sorted.todo.empty();
            const Item* best = nullptr;
            Progress bestProgress;
            int others = 0;
            for (const auto& item : sorted.todo) {
                const auto& objectives = ObjectivesOf(item.id);
                if (answersUnavailable) continue;
                if (showAchievements) Ask(item.id); // Hidden, nothing is asked of the server.
                const auto answer = answers.find(item.id);
                if (answer == answers.end()) continue;
                for (int monster : monsters) {
                    const auto mark = MarkOf(monster, objectives, answer->second.finished);
                    if (mark == Mark::Missing) missing.insert(monster);
                    else if (mark == Mark::Done) done.insert(monster);
                }
                if (!Advances(objectives, answer->second.finished, monsters)) continue;
                const auto progress = Measure(objectives, answer->second.finished);
                if (!best || Percent(progress) > Percent(bestProgress)) { if (best) ++others; best = &item; bestProgress = progress; }
                else ++others;
            }
            if (best) {
                anyAchievement = true;
                // Not the window's card: its width would become the tooltip's.
                Ref card(Band(achievementBlock.get()));
                Set<int>(card.get(), "alignItems", 2);
                Ref picture(Element(card.get()));
                Pixels(picture.get(), "width", 54); Pixels(picture.get(), "height", 54); Pixels(picture.get(), "marginRight", 12);
                Set<float>(picture.get(), "flexShrink", 0.f);
                Framed(picture.get(), 2.f, FrameGold, 4.f);
                if (iconTypeField && best->icon > 0) {
                    Ref address(resourceMap::IconAddress(iconTypeField, best->icon));
                    bool yes = true;
                    api.Invoke(loadIcon, nullptr, {picture.get(), api.object_unbox(address.get()), nullptr, nullptr, nullptr, &yes, &yes});
                }
                Ref words(Element(card.get()));
                Set<float>(words.get(), "flexGrow", 1.f); Set<float>(words.get(), "flexShrink", 1.f);
                Ref name(Label(words.get(), best->name, nativeStyle::Strong));
                Larger(name.get());
                if (bestProgress.total) {
                    Ref validated(Label(words.get(), Validated(bestProgress), nativeStyle::Body));
                    Paint(validated.get(), "color", Lime);
                    Ref left(Label(words.get(), Remaining(bestProgress), nativeStyle::Secondary));
                } else Label(words.get(), best->description, nativeStyle::Secondary);
                Ref level(Label(words.get(), "Niveau " + std::to_string(best->level) + (others ? (others == 1 ? " (+ 1 autre succès)" : " (+ " + std::to_string(others) + " autres succès)") : ""), nativeStyle::Secondary));
                Ref badge(Element(card.get()));
                Set<int>(badge.get(), "flexDirection", 2); Set<int>(badge.get(), "alignItems", 2); Set<int>(badge.get(), "alignSelf", AlignStart);
                Set<float>(badge.get(), "flexShrink", 0.f); Pixels(badge.get(), "marginLeft", 10);
                for (const char* side : {"paddingLeft", "paddingRight"}) Pixels(badge.get(), side, 6);
                for (const char* side : {"paddingTop", "paddingBottom"}) Pixels(badge.get(), side, 2);
                Paint(badge.get(), "backgroundColor", BadgeDark);
                Framed(badge.get(), 0.f, BadgeDark, 4.f);
                Ref points(Label(badge.get(), std::to_string(best->points), nativeStyle::Strong));
                Paint(points.get(), "color", Lime);
                Ref trophy(StatusIcon(IconTrophy, Lime[0], Lime[1], Lime[2]));
                Pixels(trophy.get(), "width", 16); Pixels(trophy.get(), "height", 16); Pixels(trophy.get(), "marginLeft", 3); Pixels(trophy.get(), "marginRight", 0);
                Add(badge.get(), trophy.get());
            }
        }
    }
    const bool hasQuests = anyQuest || !questMonsters.empty();
    if (hasQuests || hasAchievements) {
        Ref footer(api.New(api.Class(Ui, UiSpace, "VisualElement")));
        Text(footer.get(), TooltipFooterName, "set_name");
        Set<int>(footer.get(), "flexDirection", 2); Set<int>(footer.get(), "alignItems", 2);
        Pixels(footer.get(), "marginTop", 8); Pixels(footer.get(), "paddingTop", 7); Pixels(footer.get(), "paddingBottom", 7); Pixels(footer.get(), "paddingLeft", 12);
        Paint(footer.get(), "backgroundColor", FooterDark);
        Set<float>(footer.get(), "borderTopWidth", 1.f);
        Paint(footer.get(), "borderTopColor", Tint{0.32f, 0.33f, 0.40f, 1.f});
        AddShortcut(footer.get(), "Ctrl", "Succès liés", showAchievements);
        AddShortcut(footer.get(), "Alt", "Quêtes liées", showQuests);
        api.Call(content.get(), "Add", {footer.get()});
    }
    if (!showQuests) questMonsters.clear();
    if (!showAchievements) { missing.clear(); done.clear(); }
    Show(questBlock.get(), showQuests); Show(achievementBlock.get(), showAchievements);
    any = (showQuests && anyQuest) || (showAchievements && anyAchievement);
    // The achievement's olive, the quest's slate, as in the two modes of the mockups.
    if (any) {
        const bool olive = showAchievements && anyAchievement;
        if (header.get()) Paint(header.get(), "backgroundColor", olive ? HeaderOlive : HeaderSlate);
        if (rewards.get()) Paint(rewards.get(), "backgroundColor", olive ? RewardDark : RewardGreen);
    }
    if (any) {
        Pixels(block.get(), "marginBottom", 8);
        int index = api.Value<int>(api.Call(content.get(), "IndexOf", {list.get()}));
        if (index < 0) index = 0;
        api.Call(content.get(), "Insert", {&index, block.get()});
    }
    // The group's lines: left-aligned in a column of marks once one of them has any.
    const bool marked = !questMonsters.empty() || !missing.empty() || !done.empty();
    if (!marked && !hasQuests && !hasAchievements) return;
    Set<int>(list.get(), "alignItems", AlignStart);
    Pixels(list.get(), "paddingLeft", 12); Pixels(list.get(), "paddingRight", 12);
    Ref hierarchy(api.Call(list.get(), "get_hierarchy"));
    const int lines = api.Value<int>(api.Call(hierarchy.get(), "get_childCount"));
    for (int i = 0; i < lines && i < 32; ++i) {
        Ref line(api.Call(hierarchy.get(), "get_Item", {&i}));
        Ref label(Named(line.get(), "lbl_monsterName"));
        if (!label.get()) continue;
        Ref parent(api.Call(label.get(), "get_parent"));
        if (!parent.get()) continue;
        const auto shownText = api.String(api.Call(label.get(), "get_text"));
        int monster = 0; size_t longest = 0;
        for (const auto& [id, name] : monsterNames)
            if (name.size() > longest && shownText.rfind(name, 0) == 0) { monster = id; longest = name.size(); }
        Set<int>(parent.get(), "flexDirection", 2); Set<int>(parent.get(), "alignItems", 2);
        Pixels(parent.get(), "marginBottom", 3);
        Set<int>(label.get(), "unityTextAlign", AlignLeft);
        const bool quest = monster && questMonsters.count(monster), lacking = monster && missing.count(monster), finished = monster && !lacking && done.count(monster);
        int at = api.Value<int>(api.Call(parent.get(), "IndexOf", {label.get()}));
        if (at < 0) at = 0;
        const auto put = [&](int figma, float r, float g, float b) {
            Ref icon(StatusIcon(figma, r, g, b));
            Pixels(icon.get(), "width", 16); Pixels(icon.get(), "height", 16);
            Text(icon.get(), TooltipMarkName, "set_name");
            api.Call(parent.get(), "Insert", {&at, icon.get()});
            ++at;
        };
        if (quest) put(IconExclamation, Lime[0], Lime[1], Lime[2]);
        if (lacking) put(IconTrophy, 0.62f, 0.62f, 0.62f);
        if (finished) { put(IconTrophy, Lime[0], Lime[1], Lime[2]); put(IconTick, Lime[0], Lime[1], Lime[2]); }
        if (marked && !quest && !lacking && !finished) {
            // Nothing to say on this one: it stays in line with the others.
            Ref spacer(Element(parent.get()));
            Text(spacer.get(), TooltipMarkName, "set_name");
            Pixels(spacer.get(), "width", 18);
            Ref moved(spacer.get());
            api.Call(moved.get(), "RemoveFromHierarchy");
            api.Call(parent.get(), "Insert", {&at, moved.get()});
        }
        if (quest || finished) Paint(label.get(), "color", Lime); else Unpaint(label.get(), "color");
    }
}
void TooltipSetupHook(Obj builder, Method method) {
    originalTooltipSetup(builder, method);
    if (!TooltipEnabled() || module->InCombat()) return;
    try { tooltipView.builder.reset(builder); tooltipView.dirty = false; DecorateTooltip(builder); }
    catch (const std::exception& error) {
        if (!tooltipReported) Log(std::string("MONSTER_TOOLTIP_ERROR ") + error.what());
        tooltipReported = true;
    }
}
// While the tooltip is there: Ctrl shows or hides the achievements, Alt the quests. A key
// counts once per press, and the choice stays.
void PollTooltipKeys() {
    if (!tooltipView.builder.get() || !keyHeld) { ctrlHeld = altHeld = false; return; }
    Ref binding(api.Field(tooltipView.builder.get(), "m_binding"));
    Ref content(binding.get() ? api.Call(binding.get(), "get_ctr_content") : nullptr);
    if (!content.get() || !api.Call(content.get(), "get_panel")) { tooltipView.builder.reset(); ctrlHeld = altHeld = false; return; }
    const auto held = [](int a, int b) {
        return api.Value<bool>(api.Invoke(keyHeld, nullptr, {&a})) || api.Value<bool>(api.Invoke(keyHeld, nullptr, {&b}));
    };
    const bool ctrl = held(KeyLeftControl, KeyRightControl), alt = held(KeyLeftAlt, KeyRightAlt);
    const bool toggleAchievements = ctrl && !ctrlHeld, toggleQuests = alt && !altHeld;
    ctrlHeld = ctrl; altHeld = alt;
    if (!toggleAchievements && !toggleQuests) return;
    Settings next = module->settings;
    if (toggleAchievements) next.monsterTooltipAchievements = !next.monsterTooltipAchievements;
    if (toggleQuests) next.monsterTooltipQuests = !next.monsterTooltipQuests;
    const bool withMetamobSync = module->KeepSharedMetamobSync(next);
    module->settings = next;
    module->SaveSettings(withMetamobSync);
    tooltipView.dirty = true;
}
// The server's answer has come while the tooltip is shown.
void RefreshTooltip() {
    if (!tooltipView.dirty || !tooltipView.builder.get()) return;
    tooltipView.dirty = false;
    Ref binding(api.Field(tooltipView.builder.get(), "m_binding"));
    Ref content(binding.get() ? api.Call(binding.get(), "get_ctr_content") : nullptr);
    if (!content.get() || !api.Call(content.get(), "get_panel")) { tooltipView.builder.reset(); return; }
    Ref list(api.Call(binding.get(), "get_ctr_monsterList"));
    // The marks of the lines are drawn again with them.
    Ref hierarchy(api.Call(list.get(), "get_hierarchy"));
    const int lines = api.Value<int>(api.Call(hierarchy.get(), "get_childCount"));
    for (int i = 0; i < lines && i < 32; ++i) {
        Ref line(api.Call(hierarchy.get(), "get_Item", {&i}));
        Ref label(Named(line.get(), "lbl_monsterName"));
        Ref parent(label.get() ? api.Call(label.get(), "get_parent") : nullptr);
        if (!parent.get()) continue;
        Ref children(api.Call(parent.get(), "get_hierarchy"));
        for (int k = api.Value<int>(api.Call(children.get(), "get_childCount")); k-- > 0;) {
            Ref child(api.Call(children.get(), "get_Item", {&k}));
            if (child.get() && api.String(api.Call(child.get(), "get_name")) == TooltipMarkName) api.Call(child.get(), "RemoveFromHierarchy");
        }
    }
    DecorateTooltip(tooltipView.builder.get());
}
}

void InstallBossAchievements() {
    try {
        // Its window is the soul panel's; its buttons are clicked through nativeClick; its header and body come from toolsUi.
        if (!soul::PanelReady()) throw std::runtime_error("Soul panel unavailable");
        if (!nativeClick::Available()) throw std::runtime_error("Native click unavailable");
        if (!toolsUi::Available()) throw std::runtime_error("Tool panels unavailable");
        // Its menu row is clicked through context-display's dispatch.
        if (!ContextMenuCallbacksAvailable()) throw std::runtime_error("Context menu callbacks unavailable");
        const auto data = api.Class(DataImage, "Core.DataCenter", "DataCenterModule");
        achievementsRoot = api.FindVerified(data, "get_achievementsDataRoot", 0, 0x79B9A0);
        monstersRoot = api.FindVerified(data, "get_monstersDataRoot", 0, 0x7A0B80);
        dungeonsRoot = api.FindVerified(data, "get_dungeonsDataRoot", 0, 0x79DDE0);
        achievementById = api.FindVerified(api.Class(DataImage, QuestSpace, "AchievementsDataRoot"), "GetAchievementById", 1, 0x799730);
        const auto achievement = api.Class(DataImage, QuestSpace, "AchievementData");
        Field(achievement, "points", 36); Field(achievement, "level", 40); Field(achievement, "categoryId", 24); Field(achievement, "iconId", 32);
        const auto category = api.Class("Core.dll", "", "ob");
        categoryOf = api.FindVerified(category, "pbt", 1, 0x2D70F70);
        categoryVisible = api.FindVerified(category, "pbu", 1, 0x2D71090);
        const auto settings = api.Class("Core.dll", "Core.UILogic.Components", "DofusUISettings");
        settingsOf = api.FindVerified(settings, "GetSettings", 0, 0x15F3BF0);
        cardAsset = api.FindVerified(settings, "get_achievementItem", 0, 0x15F4FD0);
        cloneTree = api.FindVerified(api.Class(Ui, UiSpace, "VisualTreeAsset"), "CloneTree", 1, 0x5176DB0);
        loadIcon = api.FindVerified(api.Class("Core.dll", "", "pv"), "phz", 7, 0x2D8E5B0);
        resourceMap::InstallIcons();
        // The achievements' entry type of the icon catalog, as AchievementItem.Init
        // reads it (sf + 0x3A0 in 3.8.4.8). 3.8 added entries to this catalog: the
        // one at 800 now holds another kind of image (the game's « ? » placeholder).
        iconTypeField = api.class_get_field_from_name(api.Class("Core.dll", "", "sf"), "dgkg");
        if (!iconTypeField || api.field_get_offset(iconTypeField) != 928) throw std::runtime_error("Achievement icon catalog layout");
        const auto display = api.Class("Core.dll", "Core.UILogic.Fight", "UIChallengeSelectionDisplay");
        Field(display, "m_successList", 312);
        Field(api.Class("Core.dll", "Core.UILogic.Bindings", "ChallengeSelectionDisplayBinding"), "_success_list", 72);
        iconClass = api.Class("Core.dll", "Core.UILogic.Components.Figma", "ChallengeIcon");
        api.FindVerified(iconClass, ".ctor", 0, 0x1780C30);
        api.FindVerified(iconClass, "get_clickable", 0, 0x15EDA50);
        updateIcon = api.FindVerified(iconClass, "UpdateChallengeIcon", 1, 0x1780850);
        addManipulator = api.FindVerified(api.Class(Ui, UiSpace, "VisualElementExtensions"), "AddManipulator", 2, 0x516DF60);
        clickableClass = api.Class("Core.dll", "Core.UILogic.Components.Figma", "ExtendedClickable");
        clickableCtor = api.FindVerified(clickableClass, ".ctor", 1, 0x17B7E10);
        tooltipClass = api.Class("Core.dll", "Core.UILogic.Components.Tooltips", "TooltipManipulator");
        tooltipCtor = api.FindVerified(tooltipClass, ".ctor", 6, 0x1646260);
        Field(achievement, "objectiveIds", 56);
        objectivesRoot = api.FindVerified(data, "get_achievementObjectivesDataRoot", 0, 0x79B860);
        const auto objective = api.Class(DataImage, QuestSpace, "AchievementObjectiveData");
        Field(objective, "criterion", 32);
        objectiveName = api.FindVerified(objective, "get_name", 0, 0x799340);
        const auto checkbox = api.Class("Core.dll", "Core.UILogic.Components.Figma", "CheckboxCustom");
        api.FindVerified(checkbox, ".ctor", 0, 0x1782650); api.FindVerified(checkbox, "get_value", 0, 0x1782990);
        api.FindVerified(checkbox, "set_value", 1, 0x1782FB0); api.FindVerified(checkbox, "set_rightText", 1, 0x1782ED0);
        // As AchievementsUI.OnAchievementSelected: cvo, handled by fcr, which sends mdk. Many
        // one-short messages share this constructor's address: the class is named here by
        // what the window allocates, and checked on the handler's own parameter.
        senderClass = api.Class("Core.dll", "", "fex");
        api.FindVerified(senderClass, ".ctor", 3, 0xDEF260);
        sendDetails = api.FindVerified(senderClass, "bdls", 1, 0x1B1CC30);
        requestClass = api.Class("Core.dll", "", "cwx");
        api.FindVerified(requestClass, ".ctor", 1, 0x26B2200);
        if (api.class_from_type(api.method_get_param(sendDetails, 0)) != requestClass) throw std::runtime_error("Achievement details request class");
        const auto links = "Core.UILogic.Components.Hyperlink";
        linkClass = api.Class("Core.dll", links, "HyperlinkShowAchievement");
        linkCtor = api.FindVerified(linkClass, ".ctor", 7, 0x1703E10);
        linkOpen = api.FindVerified(linkClass, "OnHyperlinkLeftClick", 1, 0x1703D60);
        const auto array = api.Class("mscorlib.dll", "System", "Array");
        createArray = api.FindVerified(array, "CreateInstance", 2, 0x3DEA250);
        setArray = api.FindVerified(array, "SetValue", 2, 0x3DECB90);
        stringType.reset(api.type_get_object(api.class_get_type(api.Class("mscorlib.dll", "System", "String"))));
        const auto details = api.Class("Core.dll", "", "gy");
        answerOf = api.FindVerified(details, "nef", 1, 0x263A290);
        Field(details, "debm", 16); Field(details, "debn", 24);
        Field(api.Class("Core.dll", "", "gx"), "debj", 16);
        Field(api.Class("Ankama.Dofus.Protocol.Game.dll", "", "miv"), "fjde", 24);
        const auto questSpace = "Core.DataCenter.Metadata.Quest";
        questObjectivesRoot = api.FindVerified(data, "get_questObjectivesDataRoot", 0, 0X7A1940);
        questObjectiveById = api.FindVerified(api.Class(DataImage, "Core.DataCenter.Metadata.Quest", "QuestObjectivesDataRoot"), "GetQuestObjectiveById", 1, 0X7AC5D0);
        questsRoot = api.FindVerified(data, "get_questsDataRoot", 0, 0X7A1B20);
        questById = api.FindVerified(api.Class(DataImage, "Core.DataCenter.Metadata.Quest", "QuestsDataRoot"), "GetQuestById", 1, 0X7ACB80);
        const auto questData = api.Class(DataImage, questSpace, "QuestData");
        questName = api.FindVerified(questData, "get_name", 0, 0x7A9F40);
        const auto questObjective = api.Class(DataImage, questSpace, "QuestObjectiveData");
        Field(questObjective, "parameters", 32);
        objectiveText = api.FindVerified(questObjective, "get_text", 0, 0x7AB1C0);
        objectiveStep = api.FindVerified(questObjective, "get_questStep", 0, 0x7AB130);
        Field(api.Class(DataImage, questSpace, "QuestStepData"), "questId", 20);
        keyHeld = api.FindVerified(api.Class("UnityEngine.InputLegacyModule.dll", "UnityEngine", "Input"), "GetKey", 1, 0x4FCB7C0);
        bringItemClass = api.Class(DataImage, "Core.DataCenter.Metadata.Quest.Objective", "QuestObjectiveBringItemToNpcData");
        bringItemId = api.FindVerified(bringItemClass, "get_itemId", 0, 0x7AA2E0);
        bringQuantity = api.FindVerified(bringItemClass, "get_quantity", 0, 0x7AA420);
        bringItem = api.FindVerified(bringItemClass, "get_item", 0, 0x7AA2F0);
        Field(api.Class(DataImage, "Core.DataCenter.Metadata.Monster", "MonsterData"), "drops", 56);
        Field(api.Class(DataImage, "Core.DataCenter.Metadata.Monster", "MonsterDropData"), "objectId", 24);
        Field(api.Class(DataImage, "Core.DataCenter.Metadata.Item", "ItemData"), "iconId", 36);
        const auto questParameters = api.Class(DataImage, "Core.DataCenter.Metadata.Quest.Objective", "QuestObjectiveParametersData");
        Field(questParameters, "parameter0", 20); Field(questParameters, "parameter4", 36);
        questServiceClass = api.Class("Core.dll", "", "ffo");
        Field(questServiceClass, "<duzk>k__BackingField", 88); // Its quests' details, by quest (ffo.bdrn).
        Field(api.Class("Core.dll", "", "fff"), "duyb", 24); // By objective, its status (ffk.bdpw).
        Field(api.Class("Core.dll", "", "fff"), "duyc", 32); // By objective, its counter (QuestList.BindQuest).
        Field(api.Class("Core.dll", "", "ffg"), "current", 16); Field(api.Class("Core.dll", "", "ffg"), "duye", 18);
        arrayGetValue = api.FindVerified(array, "GetValue", 1, 0X3DEAF30);
        shortType.reset(api.type_get_object(api.class_get_type(api.Class("mscorlib.dll", "System", "Int16"))));
        statusIconClass = api.Class("Core.dll", "Core.UILogic.Components.Figma", "DofusIcon");
        iconCtor = api.FindVerified(statusIconClass, ".ctor", 0, 0x179B5E0);
        iconSet = api.FindVerified(statusIconClass, "set_icon", 1, 0x179BE90);
        iconColor = api.FindVerified(statusIconClass, "set_color", 1, 0x179BC40);
        api.FindVerified(statusIconClass, "get_icon", 0, 0x15F3A80);
        const auto visual = api.Class(Ui, UiSpace, "VisualElement");
        api.FindVerified(visual, "Insert", 2, 0x50DE0E0); api.FindVerified(visual, "IndexOf", 1, 0x50DDF80);
        const auto tooltipBinding = api.Class("Core.dll", "Core.UI.Bindings", "WorldRpMonstersGroupTooltipBinding");
        api.FindVerified(tooltipBinding, "get_ctr_content", 0, 0x176C170); api.FindVerified(tooltipBinding, "get_ctr_monsterList", 0, 0x176C4F0);
        api.FindVerified(tooltipBinding, "get_tooltipHeader", 0, 0x176CD70); api.FindVerified(tooltipBinding, "get_ctr_rewards", 0, 0x176C5B0);
        const auto groupTooltip = api.Class("Core.dll", "Core.UILogic.Components.Tooltips.Builder", "WorldRpMonstersGroupTooltipBuilder");
        Field(groupTooltip, "m_monstersInfo", 320);
        AddHook(api.FindVerified(groupTooltip, "SetupViewWithContent", 0, 0x16BDDC0), 0x16BDDC0, reinterpret_cast<void*>(&TooltipSetupHook), reinterpret_cast<void**>(&originalTooltipSetup));
        const auto handler = api.Class("Core.dll", "", "ffb");
        HookAnswers(handler, std::make_index_sequence<AnswerHandlers.size()>{});
        AddHook(api.FindVerified(display, "DisplayChallenges", 0, 0x2D62920), 0x2D62920, reinterpret_cast<void*>(&DisplayHook), reinterpret_cast<void**>(&originalDisplay));
        achievementName = api.FindVerified(achievement, "get_name", 0, 0x798EF0);
        achievementDescription = api.FindVerified(achievement, "get_description", 0, 0x798F70);
        monsterById = api.FindVerified(api.Class(DataImage, "Core.DataCenter.Metadata.Monster", "MonstersDataRoot"), "GetMonsterById", 1, 0x7C99C0);
        const auto monster = api.Class(DataImage, "Core.DataCenter.Metadata.Monster", "MonsterData");
        Field(monster, "achievements", 176);
        isBoss = api.FindVerified(monster, "get_isBoss", 0, 0x7A5C00);
        monsterName = api.FindVerified(monster, "get_name", 0, 0x7C8C50);
        dungeonByMap = api.FindVerified(api.Class(DataImage, "Core.DataCenter.Metadata.World", "DungeonsDataRoot"), "GetDungeonByMapId", 1, 0x7A3EB0);
        const auto dungeon = api.Class(DataImage, "Core.DataCenter.Metadata.World", "DungeonData");
        Field(dungeon, "achievements", 72); Field(dungeon, "bosses", 80);
        serviceClass = api.Class("Core.dll", "", "ffd");
        finishedAccount = api.FindVerified(serviceClass, "bdnx", 0, 0x67D820);
        finishedCharacter = api.FindVerified(serviceClass, "bdod", 0, 0x71D190);
        currentMap = api.FindVerified(api.Class("Core.dll", "", "eue"), "zux", 0, 0x73E870);
        append = api.FindVerified(api.Class("Core.dll", "Core.UILogic.Components.ContextMenu", "DofusContextualMenu"), "AppendDefaultItem", 13, 0x173EBC0);
        unsubscribe = api.FindVerified(api.Class("Core.dll", "Core.Engine.Inputs.Events", "InputCustomEvent"), "UnSubscribe", 1, 0x218E790);
        soul::SetAuxiliaryPanelMenus(NoPopulate, Clicked);
        soul::SetAuxiliaryPanelAction(Action); nativeClick::AddHandler(Action);
        toolsUi::Register(Key, "Succès du monstre", IconFlag, [] { return wanted; }, [] { wanted = !wanted && !shown.ids.empty(); return true; }, {},
            [] { return false; });
        SetSoulGroupMenuExtension(Extend);
        installed = true;
        Log("BOSS_ACHIEVEMENTS_READY");
        Log("MONSTER_TOOLTIP_READY");
    } catch (const std::exception& error) {
        Log(std::string("BOSS_ACHIEVEMENTS_UNAVAILABLE ") + error.what());
        throw; // InstallFeature removes the hooks prepared so far
    }
}

void RestoreBossAchievements() {
    wanted = false; newTarget = false; row.armed = false; fightWindow = false;
    if (!Session()) ClearPanelIcons();
    if (!state.window.get()) { state = State{}; return; }
    state.cleanup = true;
    try {
        Set<int>(state.window.get(), "display", 1);
        toolsUi::DetachHeader(Key);
        const auto mouse = api.Class(Ui, UiSpace, "MouseCaptureController");
        if (state.header.get() && api.Value<bool>(api.Invoke(api.Find(mouse, "HasMouseCapture", 1), nullptr, {state.header.get()}))) {
            *static_cast<bool*>(api.FieldAddress(state.dragger.get(), "m_active")) = false;
            api.Invoke(api.Find(mouse, "ReleaseMouse", 1), nullptr, {state.header.get()});
            reinterpret_cast<void (*)(bool, Method)>(api.NativeAt(0x16BF1F0))(false, nullptr);
        }
        if (state.dragger.get()) api.Call(state.dragger.get(), "RemoveSnapPreview");
        bool locked = true; int none = 0;
        api.Call(state.window.get(), "set_isUILocked", {&locked});
        api.Call(state.window.get(), "set_dragPosition", {&none});
        for (const auto& event : state.inputEvents) {
            if (!event.get()) continue;
            Ref listeners(api.Field(event.get(), "m_input")); if (!listeners.get()) continue;
            const int count = api.Value<int>(api.Call(listeners.get(), "get_Count"));
            if (count < 0 || count > 16384) throw std::runtime_error("Boss achievements input subscriber bounds");
            for (int i = count; i-- > 0;) {
                Ref callback(api.Call(listeners.get(), "get_Item", {&i}));
                if (!callback.get()) continue;
                Obj target = api.Call(callback.get(), "get_Target");
                if (std::any_of(state.manipulators.begin(), state.manipulators.end(), [&](const Ref& item) { return item.get() == target; }))
                    api.Invoke(unsubscribe, event.get(), {callback.get()});
            }
        }
        api.Call(state.window.get(), "RemoveFromHierarchy");
        state = State{};
    } catch (const std::exception& error) { Log(std::string("BOSS_ACHIEVEMENTS_CLEANUP_ERROR ") + error.what()); }
}
bool BossAchievementsCleanupPending() { return state.cleanup; }
void CloseBossAchievementsOffWorld() { if (installed && (wanted || state.window.get())) RestoreBossAchievements(); }

void TickBossAchievements() {
    if (!installed) return;
    if (Enabled()) {
        try { WatchFight(); }
        catch (const std::exception& error) { Log(std::string("BOSS_ACHIEVEMENTS_FIGHT_ERROR ") + error.what()); }
    }
    if (Session()) {
        try { PumpQuestions(); PollTooltipKeys(); RefreshTooltip(); }
        catch (const std::exception& error) {
            if (!tooltipReported) Log(std::string("MONSTER_TOOLTIP_ERROR ") + error.what());
            tooltipReported = true;
        }
    }
    if (!wanted || !Session() || state.cleanup || (state.window.get() && !Current())) {
        if (wanted || state.window.get() || state.cleanup) RestoreBossAchievements();
        return;
    }
    if (!state.window.get()) {
        Ref root(Root()); if (!root.get() || !api.Call(root.get(), "get_panel")) return;
        try { Create(root.get()); newTarget = false; state.nextRefresh = GetTickCount64() + RefreshMs; }
        catch (const std::exception& error) { Log(std::string("BOSS_ACHIEVEMENTS_CREATE_ERROR ") + error.what()); RestoreBossAchievements(); }
        return;
    }
    try {
        const auto now = GetTickCount64();
        if (newTarget) { SyncShowDone(); state.nextRefresh = 0; }
        const bool chosen = api.Value<bool>(api.Call(state.showDone.get(), "get_value"));
        if (chosen != state.doneShown) {
            state.doneShown = chosen; state.nextRefresh = 0;
            if (!fightWindow && module->settings.bossAchievementsShowDone != chosen) {
                Settings next = module->settings;
                next.bossAchievementsShowDone = chosen;
                const bool withMetamobSync = module->KeepSharedMetamobSync(next);
                module->settings = next;
                module->SaveSettings(withMetamobSync);
            }
        }
        if (newTarget || now >= state.nextRefresh) {
            newTarget = false; state.nextRefresh = now + RefreshMs;
            Refresh();
        }
    } catch (const std::exception& error) { Log(std::string("BOSS_ACHIEVEMENTS_ERROR ") + error.what()); RestoreBossAchievements(); }
}

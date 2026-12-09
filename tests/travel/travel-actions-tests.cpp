#include "travel/game-travel.hpp"
#include "travel/map-travel.hpp"
#include "ui/chat-notice.hpp"
#include "stats/stats-travel.hpp"
#include "notebook/notebook-native.hpp"
#include "notebook/notebook-panel.hpp"
#include "souls/soul-group-menu.hpp"
#include "souls/soul-spell.hpp"
#include "souls/soul-combat.hpp"
#include "souls/soul-inventory.hpp"
#include "core/module.hpp"
#include "appearance/features.hpp"
#include "ui/options-ui.hpp"
#include <array>
#include <algorithm>
#include <cstring>
#include <iostream>
#include <memory>
#include <limits>
#include <unordered_map>

namespace fake {
using namespace managed;
struct Node { std::array<unsigned char,256> raw{}; std::string type,text; std::unordered_map<std::string,Obj> fields; std::unordered_map<std::string,int64_t> numbers; std::vector<Obj> items; };
struct MethodData { std::string type,name; uintptr_t rva=0; };
std::vector<std::unique_ptr<Node>> nodes;
std::vector<std::unique_ptr<MethodData>> methods;
std::unordered_map<Obj,Node*> objects;
std::unordered_map<std::string,std::unique_ptr<std::string>> classes;
std::unordered_map<GCHandle,Obj> handles;
std::unordered_map<std::string,Obj> services;
std::unordered_map<int64_t,Obj> mapInfos;
std::unordered_map<int64_t,Obj> monsterInfos;
int inventoryReads=0;
GCHandle serial=1;
Obj group{}, entity{}, collection{}, groupStore{}, variants{}, spell{}, spellList{};
Obj lastMenu{}, lastView{}, localCharacter{}, banner{};
int64_t localId=7,controlled=7;
bool combat=false,ready=true,allowed=true,eligible=true,mapValid=true;
int cast=0,equipped=0;
bool failAppend=false;
std::vector<int64_t> resolvedMaps{123};
// eue.zyh, the game's autopilot to a position: each call's x, y, world and
// immediate; and the trips counted for the statistics (StatsModTrip).
struct Autopilot { int x=0,y=0,world=0; bool immediate=false; bool operator==(const Autopilot&) const=default; };
std::vector<Autopilot> autopilots;
int eligibleChecks=0,modTrips=0;
bool failAutopilot=false;
struct Point { float x,y; };
void (*mapMenuHook)(Obj,Obj,Point,Point,Method)=nullptr;
int nativeMenus=0;
Point nativeCoordinates{},nativeMouse{};
// « Réglages des cartes au clic droit »: both maps' menu builders (the game's
// rows faked by OriginalBuild), the settings saved (Module::Change counts them),
// and the native checkbox append that fails after adding its nth row (0: never).
Obj (*miniBuildHook)(Obj,Point,Method)=nullptr;
Obj (*bigBuildHook)(Obj,Point,Method)=nullptr;
int nativeBuilds=0,changes=0,failCheckbox=0,checkboxes=0;
std::vector<std::string> notices,logs;
bool failSpellEligibility=false;
int allowedChecks=0;
ChatTpTarget resolvedFor{};
soul::CombatSnapshot fightState{soul::CombatState::Fighting,17,51};
soul::InventorySnapshot inventory{true,0,{{55,9687,3,true}}};
Obj (*createHook)(Obj,Method)=nullptr;
void (*spellClick)(Obj)=nullptr;
void Check(bool condition,const char* message) { if (!condition) throw std::runtime_error(message); }
Obj Make(const std::string& type) { auto node=std::make_unique<Node>();node->type=type;auto ptr=node->raw.data();objects[ptr]=node.get();nodes.push_back(std::move(node));return ptr; }
Node& Get(Obj obj) { if (!objects.contains(obj)) throw std::runtime_error("Unknown fake object");return *objects.at(obj); }
template<class T> Obj Box(T value) { auto result=Make("Box");std::memcpy(result,&value,sizeof(value));return result; }
template<class T> void Raw(Obj obj,size_t offset,T value) { std::memcpy(static_cast<unsigned char*>(obj)+offset,&value,sizeof(value)); }
Obj List(std::initializer_list<Obj> values={}) { auto list=Make("List");Get(list).items=values;return list; }
Obj Info(int64_t id,int x,int y,int world) { auto info=Make("MapInformationData"),area=Make("SubAreaData");Raw<int16_t>(info,0x18,static_cast<int16_t>(x));Raw<int16_t>(info,0x1A,static_cast<int16_t>(y));Get(info).fields["area"]=area;Get(area).numbers["world"]=world;mapInfos[id]=info;return info; }
Obj OriginalCreate(Obj,Method) { lastMenu=Make("DofusContextualMenu");auto rows=List({Make("NativeBestiary"),Make("NativeShare")});Get(lastMenu).fields["rows"]=rows;auto root=Make("Root");Get(root).fields["data"]=lastMenu;Get(root).fields["panel"]=root;Get(lastMenu).fields["dofusContextualMenuRoot"]=root;return lastMenu; }
void OriginalMapMenu(Obj,Obj,Point point,Point mouse,Method){++nativeMenus;nativeCoordinates=point;nativeMouse=mouse;}
// A map view's right-click menu builder (CartographyBannerView.bedm, fkb.beul):
// the menu, fkb.bfkp first (MenuHook), then the game's other rows; only the
// mini-map's ends with the filters sub-menu (fkb.bfkl).
Obj OriginalBuild(Obj owner,Point mouse,Method){
    ++nativeBuilds;auto menu=OriginalCreate(nullptr,nullptr);mapMenuHook(owner,menu,{9,10},mouse,nullptr);
    auto& rows=Get(Get(menu).fields["rows"]).items;rows.push_back(Make("NativeFlag"));rows.push_back(Make("NativeTravel"));
    if(Get(owner).type!="CartographyMapView")rows.push_back(Make("NativeFilters"));
    return menu;
}
Obj Invoke(Method method,Obj self,std::initializer_list<void*> args) {
    const auto& m=*static_cast<const MethodData*>(method);std::vector<void*> a(args);const auto& name=m.name;
    if (name==".ctor") {
        if(m.type=="cxx"){
            Check(a.size()==12&&*static_cast<unsigned*>(a[0])==0x200&&*static_cast<unsigned*>(a[11])==4,"Native local error/status channel and display flags");
            Check(*static_cast<int64_t*>(a[2])==0&&*static_cast<int64_t*>(a[3])==0&&*static_cast<int64_t*>(a[4])==0&&!a[5]&&!a[6]&&!a[10],"Local notice has no sender or recipient");
            Get(self).text=Get(a[1]).text;
        }
        if (m.type=="DofusContextualMenu") Get(self).fields["rows"]=List();
        return nullptr;
    }
    if(name=="bnyc"){auto msg=Make("ChatMessage");Get(msg).text=Get(a[0]).text;return msg;}
    if(name=="bntg"){Check(Get(self).type=="hdk","Only the local chat history receives feedback");notices.push_back(Get(a[0]).text);return nullptr;}
    if (name=="GetMapInformationById") return mapInfos.contains(*static_cast<int64_t*>(a[0]))?mapInfos[*static_cast<int64_t*>(a[0])]:nullptr;
    if (name=="GetById"&&m.type=="MonsterData") {auto id=*static_cast<int64_t*>(a[0]);return monsterInfos.contains(id)?monsterInfos[id]:nullptr;}
    auto& n=Get(self);
    if (name=="get_isBoss") return Box(bool(n.numbers["boss"]));
    if (name=="get_isMiniBoss") return Box(bool(n.numbers["arch"]));
    if (name=="get_soulCaptureForbidden") return Box(bool(n.numbers["forbidden"]));
    if (name=="get_Count") return Box(static_cast<int>(n.items.size()));
    if (name=="get_Item") return n.items.at(*static_cast<int*>(a[0]));
    if (name=="get_Target") return n.fields["target"];
    if (name=="get_panel") return n.fields["panel"];
    if (name=="get_menuData"||name=="get_itemData") return n.fields["data"];
    if (name=="get_menuItems") return n.fields["rows"];
    if (name=="get_m_callback") return n.fields["callback"];
    if (name=="get_disabled") return Box(bool(n.numbers["disabled"]));
    if (name=="RemoveItemAt") { Get(n.fields["rows"]).items.erase(Get(n.fields["rows"]).items.begin()+*static_cast<int*>(a[0]));return nullptr; }
    if (name=="RemoveMenu") { n.fields["panel"]=nullptr;return nullptr; }
    if (name=="AppendDefaultItem") { Check(a.size()==13&&!a[1]&&*static_cast<bool*>(a[3]),"Owned native row uses inert managed action and native close");auto item=Make("ContextMenuItem");Get(item).text=Get(a[0]).text;Get(item).numbers["disabled"]=*static_cast<bool*>(a[2]);Get(item).numbers["icon"]=*static_cast<int*>(a[9]);Get(item).fields["callback"]=Make("ClickCallbackHandler");Get(n.fields["rows"]).items.push_back(item);lastView=Make("ContextMenuItemView");Get(lastView).fields["data"]=item;Get(lastView).fields["panel"]=lastView;if(failAppend)throw std::runtime_error("Append failed after adding row");return nullptr; }
    // The settings rows: native checkboxes and radio rows that keep the menu
    // open, a separator and a sub-menu entry, all with inert managed actions.
    if (name=="AppendSeparator") { Check(a.empty(),"Native separator ABI");Get(n.fields["rows"]).items.push_back(Make("ContextMenuSeparatorItem"));return self; }
    if (name=="AppendCheckboxItem") {
        Check(a.size()==9&&!a[1]&&!*static_cast<bool*>(a[3])&&!*static_cast<bool*>(a[4])&&!Get(a[5]).text.empty()&&*static_cast<unsigned*>(a[6])==1000&&
            *static_cast<int*>(a[7])==0&&Get(a[8]).text.empty(),"Owned checkbox: inert action, enabled, menu kept open, its help, no icon nor shortcut");
        auto item=Make("ContextMenuItem");Get(item).text=Get(a[0]).text;Get(item).numbers["kind"]=1;Get(item).numbers["isOn"]=*static_cast<bool*>(a[2]);
        Get(item).fields["help"]=a[5];Get(item).fields["callback"]=Make("ClickCallbackHandler");Get(n.fields["rows"]).items.push_back(item);
        if(++checkboxes==failCheckbox)throw std::runtime_error("Checkbox append failed after adding row");
        return self;
    }
    if (name=="AppendRadioButtonItem") {
        Check(a.size()==12&&!a[1]&&*static_cast<int*>(a[3])==0&&a[4]&&!*static_cast<bool*>(a[5])&&!*static_cast<bool*>(a[6])&&!*static_cast<bool*>(a[7])&&
            !Get(a[8]).text.empty()&&Get(a[9]).text.empty()&&*static_cast<unsigned*>(a[10])==1000&&!*static_cast<bool*>(a[11]),
            "Owned radio row: inert action, its sub-menu's own group, menu kept open, its help, no shortcut");
        auto item=Make("ContextMenuItem");Get(item).text=Get(a[0]).text;Get(item).numbers["kind"]=2;Get(item).numbers["isOn"]=*static_cast<bool*>(a[2]);
        Get(item).fields["help"]=a[8];Get(item).fields["callback"]=Make("ClickCallbackHandler");Get(n.fields["rows"]).items.push_back(item);
        return self;
    }
    if (name=="AppendSubMenu") {
        Check(a.size()==6&&Get(a[1]).type=="DofusContextualMenu"&&!a[2]&&!*static_cast<bool*>(a[3])&&*static_cast<int*>(a[4])==1&&*static_cast<int*>(a[5])==0,
            "Owned sub-menu entry: the mod's own menu, inert action, enabled, action style without icon, as the game's");
        auto item=Make("ContextMenuItem");Get(item).text=Get(a[0]).text;Get(item).fields["subMenu"]=a[1];Get(item).fields["callback"]=Make("ClickCallbackHandler");
        Get(n.fields["rows"]).items.push_back(item);
        return self;
    }
    if (name=="set_isOn") { n.numbers["isOn"]=*static_cast<bool*>(a[0]);++n.numbers["isOnSets"];return nullptr; }
    if (name=="GetChildItemsInMenu") return n.fields["views"];
    if (name=="bfhq") return n.fields["world"];
    // eue.zyg: the character may travel automatically; eue.zyh: the game's own
    // autopilot to a position, only ever asked on the character service.
    if (name=="zyg") {++eligibleChecks;return Box(eligible);}
    if (name=="zyh") {
        Check(self==services["fpk"]&&n.type=="eue"&&a.size()==4,"The game's autopilot to a position: eue.zyh(x, y, world, immediate) on the character service");
        if(failAutopilot)throw std::runtime_error("Autopilot refused");
        autopilots.push_back({*static_cast<int*>(a[0]),*static_cast<int*>(a[1]),*static_cast<int*>(a[2]),*static_cast<bool*>(a[3])});
        return nullptr;
    }
    if (name=="zym") {resolvedFor={*static_cast<int*>(a[0]),*static_cast<int*>(a[1]),*static_cast<int*>(a[2])};auto result=List();if(mapValid)for(auto map:resolvedMaps)Get(result).items.push_back(Box<int64_t>(map));return result;}
    if (name=="zta") return Box<int64_t>(localId);
    if (name=="get_subArea") return n.fields["area"];
    if (name=="get_worldmapId") return Box(static_cast<int>(n.numbers["world"]));
    if (name=="bazl") return Box<int64_t>(99);
    if (name=="bbft") return groupStore;
    if (name=="bbgf") {*static_cast<Obj*>(a[1])=group;return Box(group!=nullptr);}
    if (name=="ybv") return collection;
    if (name=="yce") return services["fpx"];
    if (name=="ybx") return services["fuv"];
    if (name=="bbcq") {*static_cast<Obj*>(a[1])=entity;return Box(entity!=nullptr);}
    if (name=="bawf") return variants;
    if (name=="bgkq") return Box(controlled);
    if (name=="bidk") {Check(a.size()==2&&*static_cast<int64_t*>(a[0])==localId&&*static_cast<int*>(a[1])==2,"Read only the local participant's native preferred spell list");return spellList;}
    if (name=="nog") return Box(static_cast<unsigned>(n.numbers["id"]));
    if (name=="noj") return Box(n.numbers["owner"]);
    if (name=="nod") return n.fields["level"];
    if (name=="npg") return Box(0);
    if (name=="nnc") return Box<unsigned>(1);
    if (name=="bgks") {++allowedChecks;if(failSpellEligibility)throw std::runtime_error("Cast state not ready");Check(*static_cast<unsigned*>(a[0])==413&&*static_cast<int64_t*>(a[2])==localId&&a[3]==nullptr,"Native selfcast validation ABI");return Box(allowed);}
    if (name=="bgrd") {Check(a[0]==spell&&*static_cast<int64_t*>(a[1])==localId,"Native selfcast ABI");++cast;return nullptr;}
    throw std::runtime_error("Unexpected call "+m.type+"."+name);
}
void Initialize() {
    api.object_get_class=[](Obj obj)->Klass{return api.Class("","",Get(obj).type.c_str());};
    api.class_get_name=[](Klass c){return static_cast<std::string*>(c)->c_str();};
    api.object_new=[](Klass c)->Obj{return Make(*static_cast<std::string*>(c));};
    api.object_unbox=[](Obj obj)->void*{return obj;};
    api.string_new=[](const char* value)->Obj{auto s=Make("String");Get(s).text=value;return s;};
    api.gchandle_new=[](Obj obj,bool)->GCHandle{auto id=serial++;handles[id]=obj;return id;};
    api.gchandle_get_target=[](GCHandle id)->Obj{return handles.at(id);};
    api.gchandle_free=[](GCHandle id){handles.erase(id);};
    api.method_get_param=[](Method,uint32_t)->const void*{return api.Class("","","ValueStruct");};
    api.class_from_type=[](const void* type)->Klass{return const_cast<void*>(type);};
    // The two map views derive from fhw; any other class only from itself.
    api.class_is_assignable_from=[](Klass expected,Klass actual){
        const auto& base=*static_cast<std::string*>(expected);const auto& type=*static_cast<std::string*>(actual);
        return expected==actual||(base=="fkb"&&(type=="CartographyBannerView"||type=="CartographyMapView"));};
    api.class_is_valuetype=[](Klass c){return *static_cast<std::string*>(c)=="ValueStruct";};
    api.class_get_field_from_name=[](Klass,const char*)->void*{return nullptr;};
    api.field_get_offset=[](void* field)->size_t{return *static_cast<size_t*>(field);};
}
struct Fixture {
    Module owner{"offline"};
    Fixture() {
        services.clear();mapInfos.clear();module=&owner;owner.ready=true;owner.servicesReady=true;owner.settings.soulReminder=true;owner.cached.reset(Make("Cached"));owner.compositor.reset(Make("Compositor"));owner.fight.reset(Make("Fight"));
        monsterInfos.clear();inventoryReads=0;auto monster=Make("MonsterData");Get(monster).numbers["boss"]=1;Get(monster).fields["souls"]=List({Make("MonsterSoulData")});monsterInfos[1]=monster;
        combat=false;ready=true;allowed=true;eligible=true;mapValid=true;controlled=localId=7;fightState={soul::CombatState::Fighting,17,51};inventory={true,0,{{55,9687,3,true}}};
        cast=equipped=0;failAppend=false;resolvedMaps={123};nativeMenus=0;
        nativeBuilds=changes=failCheckbox=checkboxes=0;
        notices.clear();logs.clear();resolvedFor={};
        autopilots.clear();eligibleChecks=modTrips=0;failAutopilot=false;
        // The statistics' side of a trip (stats-travel.cpp), counted here.
        stats_travel::modTrip=[]() noexcept {++modTrips;};
        for(auto name:{"fmh","frq","fts","frv","fuq","fpd","fpq","fnk","fnr","fjx","ftw","fuj","fya","fpx","fuv","fos"}) services[name]=Make(name);
        services["fpk"]=Make("eue");services["hdl"]=Make("hdk");
        localCharacter=services["fpk"];
        banner=Make("BannerMenu");auto callback=Make("Action");Get(callback).fields["target"]=banner;auto event=Make("InputCustomEvent");Get(event).fields["m_input"]=List({callback});Get(services["frq"]).fields["event"]=event;
        entity=Make("EntityInfo");collection=Make("exu");groupStore=Make("ewi");group=Make("eyc");auto leader=Make("fh");Get(leader).numbers={{"ddvr",1},{"ddvt",51}};Get(group).fields["dsuq"]=leader;Get(group).fields["dsur"]=List();Get(group).fields["dsus"]=List();variants=nullptr;
        auto context=Make("erk");Get(services["fpx"]).fields["dsou"]=context;
        spell=Make("hv");Get(spell).numbers={{"id",413},{"owner",localId}};Get(spell).fields["level"]=Make("ht");spellList=List({spell});
        failSpellEligibility=false;allowedChecks=0;
    }
    Obj Maker() { auto maker=Make("MonsterGroupMenuMaker");Get(maker).fields={{"m_data",entity},{"m_rolePlayEntitiesService",services["fpx"]},{"m_staticInfoService",services["fuv"]}};return maker; }
    Obj MapOwner(int world=1,const char* type="CartographyBannerView") {auto cartographer=Make(type),root=Make("MapRoot"),data=Make("WorldMapData");Get(root).fields["panel"]=root;Get(data).fields["id"]=Box(world);Get(cartographer).fields={{"dwcv",localCharacter},{"dwcs",services["fmh"]},{"dwcn",root},{"world",data}};return cartographer;}
    Obj MapMenu(Obj cartographer) {auto menu=OriginalCreate(nullptr,nullptr);mapMenuHook(cartographer,menu,{9,10},{30,40},nullptr);return menu;}
    // The game's right-click on a map: its builder (OriginalBuild, hooked for each map).
    Obj Build(Obj cartographer) {return (Get(cartographer).type=="CartographyMapView"?bigBuildHook:miniBuildHook)(cartographer,{30,40},nullptr);}
    // A shown menu's views, one per item, as its root lists them.
    std::vector<Obj> Show(Obj menu) {
        auto root=Get(menu).fields["dofusContextualMenuRoot"];
        if(!root){root=Make("Root");Get(root).fields["data"]=menu;Get(root).fields["panel"]=root;Get(menu).fields["dofusContextualMenuRoot"]=root;}
        std::vector<Obj> views;
        for(auto item:Get(Get(menu).fields["rows"]).items){
            auto view=Make("ContextMenuItemView");Get(view).fields["data"]=item;Get(view).fields["panel"]=view;Get(view).numbers["isOn"]=Get(item).numbers["isOn"];views.push_back(view);
        }
        auto list=List();Get(list).items=views;Get(root).fields["views"]=list;
        return views;
    }
    ~Fixture(){RestoreMapTravel();RestoreSoulGroupMenu();stats_travel::modTrip=nullptr;owner.cached.reset();owner.compositor.reset();owner.fight.reset();module=nullptr;}
};
}
namespace managed {
Api api{};uintptr_t gameBase=0;
Klass Api::Class(const char*,const char*,const char* name)const{auto& value=fake::classes[name];if(!value)value=std::make_unique<std::string>(name);return value.get();}
Method Api::Find(Klass c,const char* name,int)const{auto m=std::make_unique<fake::MethodData>();m->type=*static_cast<std::string*>(c);m->name=name;auto ptr=m.get();fake::methods.push_back(std::move(m));return ptr;}
Method Api::FindVerified(Klass c,const char* name,int argc,uintptr_t rva)const{auto method=Find(c,name,argc);const_cast<fake::MethodData*>(static_cast<const fake::MethodData*>(method))->rva=rva;return method;}
void* Api::Native(Method method,uintptr_t rva)const{const_cast<fake::MethodData*>(static_cast<const fake::MethodData*>(method))->rva=rva;return reinterpret_cast<void*>(rva);}
Obj Api::Invoke(Method method,Obj self,std::initializer_list<void*> args)const{return fake::Invoke(method,self,args);}
Obj Api::Call(Obj self,const char* name,std::initializer_list<void*> args)const{return Invoke(Find(object_get_class(self),name,static_cast<int>(args.size())),self,args);}
Obj Api::New(Klass c,std::initializer_list<void*> args)const{auto self=object_new(c);Invoke(Find(c,".ctor",static_cast<int>(args.size())),self,args);return self;}
Klass Api::NestedClass(Klass,const char* name)const{return Class("","",name);}
Obj Api::Field(Obj self,const char* name)const{return fake::Get(self).fields[name];}
void* Api::FieldAddress(Obj self,const char* name)const{return &fake::Get(self).numbers[name];}
}
Module* module=nullptr;
bool ContextMenuCallbacksAvailable(){return true;} // the rows' click dispatch (context-display.cpp), not linked here
Module::Module(std::filesystem::path p):folder(p){}
bool Module::InCombat()const{return fake::combat;}
void Module::Change(Settings next,bool){++fake::changes;settings=next;} // Saved at once: the fixture counts each save.
managed::Obj Module::FindService(const char* name)const{return fake::services[name];}
void Log(const std::string& text){fake::logs.push_back(text);}
void AddHook(managed::Method,uintptr_t rva,void* replacement,void** original){
    if(rva==0x174F4E0){fake::createHook=reinterpret_cast<decltype(fake::createHook)>(replacement);*original=reinterpret_cast<void*>(&fake::OriginalCreate);}
    else if(rva==0x1C63E90){fake::mapMenuHook=reinterpret_cast<decltype(fake::mapMenuHook)>(replacement);*original=reinterpret_cast<void*>(&fake::OriginalMapMenu);}
    else if(rva==0x1C020D0){fake::miniBuildHook=reinterpret_cast<decltype(fake::miniBuildHook)>(replacement);*original=reinterpret_cast<void*>(&fake::OriginalBuild);}
    else if(rva==0x1C59070){fake::bigBuildHook=reinterpret_cast<decltype(fake::bigBuildHook)>(replacement);*original=reinterpret_cast<void*>(&fake::OriginalBuild);}
    else throw std::runtime_error("Unexpected hook");
}
namespace soul {
CombatSnapshot ReadCombat(managed::Obj,managed::Obj){return fake::fightState;}
int64_t CaptureParticipant(managed::Obj,managed::Obj){return fake::ready?fake::localId:0;}
InventorySnapshot ReadInventory(managed::Obj){++fake::inventoryReads;return fake::inventory;}
bool EquipExactStone(managed::Obj,uint64_t uid,int id){fake::Check(uid==55&&id==9687,"Exact tier/UID");++fake::equipped;return true;}
void SetSpellClick(void(*click)(managed::Obj)){fake::spellClick=click;}
}
// « Ajouter aux positions »: the notebook's side (notebook-native), recorded.
namespace fake {
struct AddedPosition {int x=0,y=0,world=0;int64_t map=0;};
std::vector<AddedPosition> addedPositions;bool duplicatePosition=false;std::string positionError,positionTitle;int panelChecks=0;
void PositionReset(const std::string& title){addedPositions.clear();duplicatePosition=false;positionError.clear();positionTitle=title;panelChecks=0;}
}
void CheckNotebookPanel(){++fake::panelChecks;}
namespace notebook {
Added AddMapPosition(int x,int y,int world,int64_t map){
    if(!fake::positionError.empty())throw std::runtime_error(fake::positionError);
    Entry entry;entry.kind=Kind::Position;entry.x=x;entry.y=y;entry.world=world;entry.map=map;entry.title=fake::positionTitle;
    if(fake::duplicatePosition)return {entry,false};
    fake::addedPositions.push_back({x,y,world,map});entry.id=fake::addedPositions.size();return {entry,true};
}
}
void MapTravelTests() {
    using namespace fake;
    const auto run=[](auto scenario) {const auto before=handles.size();{Fixture f;scenario(f);}Check(handles.size()==before,"Map travel must release managed references");};
    // fkb.bfkp, the first fragment of a map's right-click menu: always the game's
    // own first, with its arguments; opening a menu starts nothing.
    run([](Fixture& f){f.MapMenu(f.MapOwner());
        Check(nativeMenus==1&&nativeMouse.x==30&&nativeMouse.y==40&&nativeCoordinates.x==9&&nativeCoordinates.y==10,"The game's own menu fragment is built first, with its arguments");
        Check(autopilots.empty()&&!eligibleChecks&&!modTrips&&notices.empty(),"Opening a map menu never starts a trip");});
    for(int invalid=0;invalid<5;++invalid)run([invalid](Fixture& f){auto owner=f.MapOwner();
        if(invalid==0)f.owner.ready=false;
        if(invalid==1)f.owner.servicesReady=false;
        if(invalid==2)f.owner.stopped=true;
        if(invalid==3)f.owner.stopRequested=true;
        if(invalid==4)combat=true;
        auto menu=f.MapMenu(owner);
        Check(nativeMenus==1&&nativeCoordinates.x==9&&nativeMouse.x==30&&Get(Get(menu).fields["rows"]).items.size()==2,
            "Inactive or in combat, the game's fragment keeps all its arguments and the menu its own rows");});
    // « Ajouter aux positions » (Settings::mapAddPosition, on by default): the
    // right-clicked cell into the notebook, on both map views, after the game's
    // own fragment; told in the local chat. The notebook's side
    // (notebook::AddMapPosition) is recorded above.
    run([](Fixture& f){Check(f.owner.settings.mapAddPosition,"« Ajouter aux positions » is on by default");});
    for(const char* type:{"CartographyBannerView","CartographyMapView"})run([type](Fixture& f){
        PositionReset(std::string("Zone ")+type);resolvedMaps={83104256,82313729};
        auto owner=f.MapOwner(1,type);auto menu=f.MapMenu(owner);auto& rows=Get(Get(menu).fields["rows"]).items;
        Check(nativeMenus==1&&rows.size()==3&&Get(rows.back()).text=="Ajouter aux positions"&&Get(rows.back()).numbers["icon"]==225&&!Get(rows.back()).numbers["disabled"],
            "The game's own fragment, then « Ajouter aux positions »");
        Check(addedPositions.empty()&&autopilots.empty()&&notices.empty(),"Opening the menu adds and starts nothing");
        auto callback=Get(rows.back()).fields["callback"];auto view=lastView;
        Check(HandleMapTravelCallback(callback,view)&&addedPositions.size()==1&&addedPositions[0].x==9&&addedPositions[0].y==10&&addedPositions[0].world==1&&addedPositions[0].map==82313729,
            "The click adds the right-clicked cell, in the displayed world, with the game's own map for it");
        Check(resolvedFor==ChatTpTarget{9,10,1}&&autopilots.empty()&&!modTrips,"Adding never travels");
        Check(!notices.empty()&&notices.back()==std::string("Carnet : [9,10] « Zone ")+type+" » ajoutée aux positions."&&panelChecks==1,"Told in the local chat; an open notebook lists it at once");
        Check(HandleMapTravelCallback(callback,view)&&addedPositions.size()==1,"A second click on the same row adds nothing more");});
    run([](Fixture& f){PositionReset("Zone");resolvedMaps={104};f.owner.settings.mapAddPosition=false;
        auto menu=f.MapMenu(f.MapOwner());const auto rows=Get(Get(menu).fields["rows"]).items;
        Check(nativeMenus==1&&rows.size()==2&&std::none_of(rows.begin(),rows.end(),[](Obj row){return Get(row).text=="Ajouter aux positions";}),"Option off: no « Ajouter aux positions » row");
        f.owner.settings.mapAddPosition=true;menu=f.MapMenu(f.MapOwner());
        Check(nativeMenus==2&&Get(Get(menu).fields["rows"]).items.size()==3,"Switched back on, the very next right-click has it again");});
    run([](Fixture& f){PositionReset("Zone");auto owner=f.MapOwner();auto first=f.MapMenu(owner);auto cb=Get(Get(Get(first).fields["rows"]).items.back()).fields["callback"];auto view=lastView;
        f.MapMenu(owner);Check(!HandleMapTravelCallback(cb,view)&&addedPositions.empty(),"A replaced menu's row stays inert with its null native action");
        Check(Get(Get(first).fields["rows"]).items.size()==2,"The replaced menu keeps its native rows only");});
    run([](Fixture& f){PositionReset("Zone connue");duplicatePosition=true;auto menu=f.MapMenu(f.MapOwner());auto rows=Get(Get(menu).fields["rows"]).items;
        Check(HandleMapTravelCallback(Get(rows.back()).fields["callback"],lastView)&&!notices.empty()&&notices.back()=="Carnet : [9,10] est déjà dans tes positions (« Zone connue »).",
            "A cell already in the notebook is told, not added twice");Check(!panelChecks,"Nothing new for the notebook to list");});
    run([](Fixture& f){PositionReset("Zone");positionError="Le carnet est plein (256 entrées).";auto menu=f.MapMenu(f.MapOwner());auto rows=Get(Get(menu).fields["rows"]).items;
        Check(HandleMapTravelCallback(Get(rows.back()).fields["callback"],lastView)&&addedPositions.empty()&&!notices.empty()&&notices.back()=="Carnet : Le carnet est plein (256 entrées).",
            "A refused save is told in the local chat");});
    run([](Fixture& f){PositionReset("Hors carte");mapValid=false;auto menu=f.MapMenu(f.MapOwner());auto rows=Get(Get(menu).fields["rows"]).items;
        Check(HandleMapTravelCallback(Get(rows.back()).fields["callback"],lastView)&&addedPositions.size()==1&&addedPositions[0].map==0,"A cell without a map of the game is still added, by its coordinates");});
    for(int invalid=0;invalid<6;++invalid)run([invalid](Fixture& f){PositionReset("Zone");auto owner=f.MapOwner();auto menu=f.MapMenu(owner);
        auto cb=Get(Get(Get(menu).fields["rows"]).items.back()).fields["callback"];auto view=lastView;
        if(invalid==0)combat=true;
        if(invalid==1)services["fpk"]=Make("AnotherCharacter");
        if(invalid==2)Get(owner).fields["world"]=Make("OtherWorld");
        if(invalid==3)Get(view).fields["panel"]=nullptr;
        if(invalid==4)Get(Get(owner).fields["dwcn"]).fields["panel"]=nullptr;
        if(invalid==5)f.owner.cached.reset(Make("OtherCache"));
        Check(HandleMapTravelCallback(cb,view)&&addedPositions.empty()&&notices.empty(),"A stale, closed or changed map menu row is consumed without adding");});
    run([](Fixture& f){PositionReset("Zone");combat=true;auto menu=f.MapMenu(f.MapOwner());
        Check(nativeMenus==1&&Get(Get(menu).fields["rows"]).items.size()==2,"In combat the menu stays the game's");});
    run([](Fixture& f){PositionReset("Zone");failAppend=true;auto menu=f.MapMenu(f.MapOwner());
        Check(nativeMenus==1&&Get(Get(menu).fields["rows"]).items.size()==2,"A failed append leaves the game's rows only");});
    run([](Fixture& f){PositionReset("Zone");auto menu=f.MapMenu(f.MapOwner());auto& rows=Get(Get(menu).fields["rows"]).items;
        TickMapTravel();Check(rows.size()==3,"The shown menu keeps its row");
        Get(Get(menu).fields["dofusContextualMenuRoot"]).fields["panel"]=nullptr;TickMapTravel();Check(rows.size()==2,"Closed, the menu loses its owned row");});
}
// « Réglages des cartes au clic droit » (Settings::mapMenuSettings, on by
// default): below the game's rows and the mod's own, a separator, then the
// right-clicked map's settings as native checkboxes that keep the menu open,
// and its dimension as a native sub-menu of three radio rows. A click saves at
// once (Module::Change) and the rows show it; a change made elsewhere shows at
// the next tick. OriginalBuild fakes both maps' builders.
namespace fake {
// A menu's rows in order: an item by its text, the game's fake rows and the separator by type.
std::vector<std::string> Labels(Obj menu) {
    std::vector<std::string> labels;
    for(auto row:Get(Get(menu).fields["rows"]).items)labels.push_back(Get(row).text.empty()?Get(row).type:Get(row).text);
    return labels;
}
Obj RowNamed(Obj menu,const std::string& label) {
    for(auto row:Get(Get(menu).fields["rows"]).items)if(Get(row).text==label)return row;
    throw std::runtime_error("No menu row "+label);
}
// A shown row's view, among those its menu's root lists (Fixture::Show).
Obj ViewOf(Obj menu,Obj item) {
    for(auto view:Get(Get(Get(menu).fields["dofusContextualMenuRoot"]).fields["views"]).items)if(Get(view).fields["data"]==item)return view;
    throw std::runtime_error("Menu row not shown");
}
// A click on a shown row as the game's view handles it (ContextMenuItemView.
// SimulateClicked): a checkbox flips its view then its item, a radio row not on
// yet turns on and the others of its menu off; then the row's handler runs.
bool ClickRow(Obj menu,Obj item) {
    auto view=ViewOf(menu,item);
    if(Get(item).numbers["kind"]==1){const bool on=!Get(view).numbers["isOn"];Get(view).numbers["isOn"]=on;Get(item).numbers["isOn"]=on;}
    if(Get(item).numbers["kind"]==2&&!Get(view).numbers["isOn"]){
        for(auto other:Get(Get(Get(menu).fields["dofusContextualMenuRoot"]).fields["views"]).items)Get(other).numbers["isOn"]=0;
        Get(view).numbers["isOn"]=1;Get(item).numbers["isOn"]=1;
    }
    return HandleMapTravelCallback(Get(item).fields["callback"],view);
}
}
void MapMenuSettingsTests() {
    using namespace fake;
    const auto run=[](auto scenario) {const auto before=handles.size();{Fixture f;scenario(f);}Check(handles.size()==before,"Map menu settings must release managed references");};
    // Each map's checkboxes in row order, its dimension (and the other map's), and the game's own rows.
    struct Toggle { const char* label; bool Settings::* field; };
    struct MapCase { const char* type; std::vector<Toggle> toggles; int Settings::* dimension; int Settings::* other; std::vector<std::string> game; };
    const std::vector<std::string> dimensions{"Non","Oui, sauf dans le Monde des Douze","Oui"};
    const MapCase maps[]={
        {"CartographyBannerView",{{"Ressources",&Settings::resourceMiniMapEnabled},{"Barre des ressources",&Settings::resourceMiniMapBar},
            {"Bouton de recentrage",&Settings::miniMapCenterButton},{"Nom de la zone au survol",&Settings::miniMapZoneName},
            {"Archimonstres manquants",&Settings::archiZonesMiniMap}},&Settings::coordsWorldMiniMapMode,&Settings::coordsWorldMapMode,
            {"NativeBestiary","NativeShare","NativeFlag","NativeTravel","NativeFilters"}},
        {"CartographyMapView",{{"Ressources",&Settings::resourceMapEnabled},{"Archimonstres manquants",&Settings::archiZonesMap}},
            &Settings::coordsWorldMapMode,&Settings::coordsWorldMiniMapMode,{"NativeBestiary","NativeShare","NativeFlag","NativeTravel"}}};
    // The rows expected: the game's (« Ajouter aux positions » after its first two, where betw adds it), then the map's settings.
    const auto expected=[](const MapCase& map,bool position,bool settings) {
        auto rows=map.game;if(position)rows.insert(rows.begin()+2,"Ajouter aux positions");
        if(settings){rows.push_back("ContextMenuSeparatorItem");for(const auto& toggle:map.toggles)rows.push_back(toggle.label);rows.push_back("Dimension avec les coordonnées");}
        return rows;};
    run([](Fixture& f){Check(f.owner.settings.mapMenuSettings,"Each map's settings are in its right-click menu by default");});
    // The two maps told apart by the owner's exact class: the mini-map's five
    // checkboxes and its own dimension, the big map's two and its own, each row
    // showing the saved state (away from the defaults here), each with its help.
    for(const auto& map:maps)run([&](Fixture& f){
        for(const auto& toggle:map.toggles)f.owner.settings.*toggle.field=!(Settings{}.*toggle.field);
        f.owner.settings.*map.dimension=2;f.owner.settings.*map.other=0;const auto saved=f.owner.settings;
        auto menu=f.Build(f.MapOwner(1,map.type));
        Check(nativeBuilds==1&&nativeMenus==1&&Labels(menu)==expected(map,true,true),
            "After the game's rows and « Ajouter aux positions »: a separator, this map's checkboxes, then its dimension's sub-menu");
        for(const auto& toggle:map.toggles){auto row=RowNamed(menu,toggle.label);const auto help=Get(Get(row).fields["help"]).text;
            Check(Get(row).numbers["kind"]==1&&Get(row).numbers["isOn"]==(saved.*toggle.field?1:0),"Each setting is a native checkbox showing its saved state");
            Check(!help.empty()&&help.find('\'')==std::string::npos&&std::string(toggle.label).find("carte")==std::string::npos,
                "Each checkbox has its short help (typographic apostrophes) and no map in its label: the menu is the map's own");}
        auto sub=Get(RowNamed(menu,"Dimension avec les coordonnées")).fields["subMenu"];const auto choices=Get(Get(sub).fields["rows"]).items;
        Check(sub&&Get(sub).type=="DofusContextualMenu"&&sub!=menu&&Labels(sub)==dimensions,"The dimension: the mod's own native sub-menu of the options' three choices");
        for(size_t choice=0;choice<choices.size();++choice)
            Check(Get(choices[choice]).numbers["kind"]==2&&Get(choices[choice]).numbers["isOn"]==(choice==2?1:0)&&!Get(Get(choices[choice]).fields["help"]).text.empty(),
                "Its radio rows show this map's saved choice, not the other map's, each with its help");
        Check(!changes&&f.owner.settings==saved,"Opening the menu saves nothing");});
    // Each checkbox: a click saves its setting alone, at once (the other map's
    // untouched), the row shows it and the menu stays open; a second click undoes it.
    for(const auto& map:maps)for(const auto& toggle:map.toggles)run([&](Fixture& f){
        auto menu=f.Build(f.MapOwner(1,map.type));f.Show(menu);const auto rows=Labels(menu);auto wanted=f.owner.settings;
        for(int click=1;click<=2;++click){
            wanted.*toggle.field=!(wanted.*toggle.field);auto row=RowNamed(menu,toggle.label);
            Check(ClickRow(menu,row)&&changes==click&&f.owner.settings==wanted,"A click saves this map's setting alone, at once");
            Check(Get(row).numbers["isOn"]==(wanted.*toggle.field?1:0)&&Get(ViewOf(menu,row)).numbers["isOn"]==(wanted.*toggle.field?1:0),
                "The checkbox and its row show the new state");
            Check(Labels(menu)==rows&&Get(Get(menu).fields["dofusContextualMenuRoot"]).fields["panel"],"The menu stays open with all its rows");
        }});
    // Each dimension choice: saved alone, at once, for this map only; the radio
    // moves; the choice already saved is not saved again; the sub-menu stays open.
    for(const auto& map:maps)for(int choice=0;choice<3;++choice)run([&](Fixture& f){
        f.owner.settings.*map.dimension=(choice+1)%3;auto wanted=f.owner.settings;wanted.*map.dimension=choice;
        auto menu=f.Build(f.MapOwner(1,map.type));f.Show(menu);
        auto sub=Get(RowNamed(menu,"Dimension avec les coordonnées")).fields["subMenu"];f.Show(sub);const auto choices=Get(Get(sub).fields["rows"]).items;
        Check(ClickRow(sub,choices[choice])&&changes==1&&f.owner.settings==wanted,"A dimension choice saves this map's dimension alone, at once");
        for(int row=0;row<3;++row)
            Check(Get(choices[row]).numbers["isOn"]==(row==choice?1:0)&&Get(ViewOf(sub,choices[row])).numbers["isOn"]==(row==choice?1:0),"The radio moves to the new choice");
        Check(ClickRow(sub,choices[choice])&&changes==1&&f.owner.settings==wanted,"The choice already saved is not saved again");
        Check(Labels(sub)==dimensions&&Get(Get(sub).fields["dofusContextualMenuRoot"]).fields["panel"],"The sub-menu stays open");});
    // Option off: no such rows, with or without « Ajouter aux positions »; back
    // on, the very next right-click has them, even alone.
    for(const auto& map:maps)run([&](Fixture& f){
        auto owner=f.MapOwner(1,map.type);f.owner.settings.mapMenuSettings=false;
        Check(Labels(f.Build(owner))==expected(map,true,false),"Option off: the game's rows and « Ajouter aux positions » only");
        f.owner.settings.mapAddPosition=false;
        Check(Labels(f.Build(owner))==expected(map,false,false),"Both options off: the menu stays the game's");
        f.owner.settings.mapMenuSettings=true;
        Check(Labels(f.Build(owner))==expected(map,false,true),"Switched back on, the very next right-click has this map's settings");
        Check(!changes,"Building menus saves nothing");});
    run([&](Fixture& f){auto menu=f.Build(f.MapOwner());f.Show(menu);auto item=RowNamed(menu,"Ressources");auto view=ViewOf(menu,item);
        f.owner.settings.mapMenuSettings=false;TickMapTravel();
        Check(Labels(menu)==expected(maps[0],true,false),"Unticked while a menu is shown: it loses the settings rows only");
        Check(!HandleMapTravelCallback(Get(item).fields["callback"],view)&&!changes,"Their handlers are no longer the mod's");});
    // A stale, closed or mismatched settings row is consumed without saving.
    for(int invalid=0;invalid<11;++invalid)run([invalid](Fixture& f){
        auto owner=f.MapOwner();auto menu=f.Build(owner);f.Show(menu);
        auto sub=Get(RowNamed(menu,"Dimension avec les coordonnées")).fields["subMenu"];f.Show(sub);
        auto item=RowNamed(menu,"Ressources");auto view=ViewOf(menu,item);
        if(invalid==0)view=ViewOf(menu,RowNamed(menu,"Barre des ressources"));
        if(invalid==1)Get(view).fields["panel"]=nullptr;
        if(invalid==2)view=Make("OtherView");
        if(invalid==3)combat=true;
        if(invalid==4)Get(item).numbers["disabled"]=1;
        if(invalid==5)f.owner.settings.mapMenuSettings=false;
        if(invalid==6){auto& rows=Get(Get(menu).fields["rows"]).items;rows.erase(std::find(rows.begin(),rows.end(),item));}
        if(invalid==7)Get(Get(owner).fields["dwcn"]).fields["panel"]=nullptr;
        if(invalid==8)Get(owner).fields["world"]=Make("OtherWorld");
        if(invalid==9)services["fpk"]=Make("AnotherCharacter");
        if(invalid==10)item=Get(Get(sub).fields["rows"]).items[0]; // a radio row's handler with a checkbox's view
        const auto saved=f.owner.settings;
        Check(HandleMapTravelCallback(Get(item).fields["callback"],view)&&!changes&&f.owner.settings==saved,
            "A stale, closed or mismatched settings row is consumed without saving");});
    // A replaced or restored menu's rows leave it and stay inert; a foreign handler is not the mod's.
    run([&](Fixture& f){auto owner=f.MapOwner();auto first=f.Build(owner);f.Show(first);auto old=RowNamed(first,"Ressources");
        auto second=f.Build(owner);f.Show(second);auto row=RowNamed(second,"Ressources");
        Check(!HandleMapTravelCallback(Get(old).fields["callback"],ViewOf(first,old))&&!changes,"A replaced menu's settings rows stay inert");
        Check(Labels(first)==maps[0].game,"The replaced menu keeps the game's rows only");
        Check(!HandleMapTravelCallback(Make("ClickCallbackHandler"),ViewOf(second,row))&&!changes,"A foreign handler is not the mod's");
        RestoreMapTravel();
        Check(Labels(second)==maps[0].game&&!HandleMapTravelCallback(Get(row).fields["callback"],ViewOf(second,row))&&!changes,
            "Restored: every owned row leaves the menu and its handler stays inert");});
    run([&](Fixture& f){auto menu=f.Build(f.MapOwner(1,"CartographyMapView"));TickMapTravel();
        Check(Labels(menu)==expected(maps[1],true,true),"The shown menu keeps its rows");
        Get(Get(menu).fields["dofusContextualMenuRoot"]).fields["panel"]=nullptr;TickMapTravel();
        Check(Labels(menu)==maps[1].game,"Closed, the menu loses every owned row");});
    // A change made elsewhere (the options page) shows at the next tick in the
    // open menu and in its sub-menu, this map's choice; nothing is saved for it.
    for(const auto& map:maps)run([&](Fixture& f){auto menu=f.Build(f.MapOwner(1,map.type));f.Show(menu);
        auto sub=Get(RowNamed(menu,"Dimension avec les coordonnées")).fields["subMenu"];f.Show(sub);const auto choices=Get(Get(sub).fields["rows"]).items;
        for(const auto& toggle:map.toggles)f.owner.settings.*toggle.field=!(f.owner.settings.*toggle.field);
        f.owner.settings.*map.dimension=0;f.owner.settings.*map.other=2;TickMapTravel();
        for(const auto& toggle:map.toggles){auto row=RowNamed(menu,toggle.label);const int on=f.owner.settings.*toggle.field?1:0;
            Check(Get(row).numbers["isOn"]==on&&Get(ViewOf(menu,row)).numbers["isOn"]==on,"A change made elsewhere shows in the open menu");}
        for(int row=0;row<3;++row)
            Check(Get(choices[row]).numbers["isOn"]==(row==0?1:0)&&Get(ViewOf(sub,choices[row])).numbers["isOn"]==(row==0?1:0),"It shows in the sub-menu too, this map's choice");
        Check(!changes,"Showing it saves nothing");});
    // Only the banner's and the window's exact classes count: another cartography view gets no settings.
    run([](Fixture& f){auto menu=bigBuildHook(f.MapOwner(1,"fkb"),{30,40},nullptr);
        Check(Labels(menu)==std::vector<std::string>({"NativeBestiary","NativeShare","Ajouter aux positions","NativeFlag","NativeTravel","NativeFilters"}),
            "Another cartography view gets no map settings");});
    run([&](Fixture& f){combat=true;Check(Labels(f.Build(f.MapOwner()))==maps[0].game,"In combat the menu stays the game's");});
    // A failed native append takes every settings row back; the game's rows and
    // « Ajouter aux positions » stay and still work.
    for(int failing=1;failing<=5;failing+=2)run([&,failing](Fixture& f){PositionReset("Zone");failCheckbox=failing;auto menu=f.Build(f.MapOwner());
        Check(Labels(menu)==expected(maps[0],true,false),"A failed append takes every settings row back");
        Check(std::any_of(logs.begin(),logs.end(),[](const std::string& l){return l.find("MAP_MENU_SETTINGS_ERROR")!=std::string::npos;}),"The failure is logged");
        Check(HandleMapTravelCallback(Get(RowNamed(menu,"Ajouter aux positions")).fields["callback"],lastView)&&addedPositions.size()==1,
            "« Ajouter aux positions » still works");});
    // The settings need no valid cell.
    run([&](Fixture& f){auto owner=f.MapOwner();Get(Get(owner).fields["world"]).fields["id"]=Box(-1);
        Check(nativeMenus==0&&Labels(f.Build(owner))==expected(maps[0],false,true)&&nativeMenus==1,"Without a valid cell: the game's fragment, the map's settings, no « Ajouter aux positions »");});
}
// Every trip the mod starts is one call of the game's own autopilot to a
// position (eue.zyh on the character service, immediate), which chooses the
// way itself, zaaps included: no quote, no teleport, no route of the mod.
void GameTravelTests() {
    using namespace fake;
    const auto run=[](auto scenario) {const auto before=handles.size();{Fixture f;scenario(f);}Check(handles.size()==before,"Game travel must release managed references");};
    const auto logged=[](const std::string& text) {return std::any_of(logs.begin(),logs.end(),[&](const std::string& l){return l.find(text)!=std::string::npos;});};
    const auto idle=[] {return autopilots.empty()&&!modTrips;};
    // The normal trip: one request with the target's coordinates and world,
    // without the game's confirmation window; one trip counted; logged.
    run([&](Fixture&){StartGameTravel({10,-4,1});
        Check(autopilots==std::vector<Autopilot>{{10,-4,1,true}},"Exactly one eue.zyh(x, y, world, immediate=true)");
        Check(eligibleChecks==1&&modTrips==1,"The game's own eligibility is asked once and one trip is counted");
        Check(logged("GAME_TRAVEL x=10 y=-4 world=1")&&notices.empty(),"The request is logged; the game tells the rest itself");});
    run([&](Fixture&){StartGameTravel({7,8,14});StartGameTravel({-20,31,0});
        Check(autopilots==std::vector<Autopilot>{{7,8,14,true},{-20,31,0,true}}&&modTrips==2,"Each request is the game's, with its own world (Srambad's 14, world 0)");});
    // Not eligible (the game's own zhx): told in the local chat, nothing asked.
    run([&](Fixture&){eligible=false;StartGameTravel({10,10,1});
        Check(idle()&&eligibleChecks==1,"Not eligible: no autopilot call and no trip counted");
        Check(notices==std::vector<std::string>{"Trajet : voyage automatique indisponible dans l’état actuel du personnage."},"Not eligible is told in the local chat");
        eligible=true;StartGameTravel({10,10,1});Check(autopilots.size()==1&&modTrips==1,"Eligible again, the next request leaves");});
    // Combat, or a module not ready or stopping: nothing at all.
    for(int invalid=0;invalid<5;++invalid)run([&,invalid](Fixture& f){
        if(invalid==0)combat=true;
        if(invalid==1)f.owner.ready=false;
        if(invalid==2)f.owner.servicesReady=false;
        if(invalid==3)f.owner.stopped=true;
        if(invalid==4)f.owner.stopRequested=true;
        StartGameTravel({10,10,1});
        Check(idle()&&!eligibleChecks&&notices.empty()&&logs.empty(),"In combat or with an inactive module: nothing is read, asked, told or logged");});
    // No character service, another class than esg, or a negative world: no request.
    for(int invalid=0;invalid<3;++invalid)run([&,invalid](Fixture&){
        if(invalid==0)services["fpk"]=nullptr;
        if(invalid==1)services["fpk"]=Make("OtherCharacter");
        StartGameTravel({10,10,invalid==2?-1:1});
        Check(idle()&&!eligibleChecks&&notices.empty(),"Without the exact character service or a valid world: no eligibility read, no request");});
    // A native failure is caught, logged and told; no trip is counted.
    run([&](Fixture&){failAutopilot=true;StartGameTravel({10,10,1});
        Check(idle()&&logged("GAME_TRAVEL_ERROR Autopilot refused"),"A failed request is logged and counts no trip");
        Check(notices==std::vector<std::string>{"Trajet : échec de la demande de trajet. Le détail est enregistré dans module.log."},"A failed request is told in the local chat");
        failAutopilot=false;StartGameTravel({10,10,1});Check(autopilots.size()==1&&modTrips==1,"The next request leaves again");});
    // The local chat notice: the native local history only, same text within 2 s once.
    run([&](Fixture&){PostChatNotice("Carnet : essai.");PostChatNotice("Carnet : essai.");PostChatNotice("Carnet : autre.");
        Check(notices==std::vector<std::string>{"Carnet : essai.","Carnet : autre."},"The same notice within 2 s is shown once");
        services["hdl"]=Make("OtherChat");PostChatNotice("Carnet : perdu.");Check(notices.size()==2,"Only the game's chat history class receives notices");});
    run([&](Fixture& f){f.owner.servicesReady=false;PostChatNotice("Carnet : inactif.");f.owner.servicesReady=true;f.owner.stopped=true;PostChatNotice("Carnet : arrêté.");
        Check(notices.empty(),"No notice while the module is not ready or is stopping");});
}
int main(){using namespace fake;try{
    Initialize();
    // Before their installation: a trip throws the message its callers show, a notice does nothing.
    {Fixture f;bool thrown=false;
        Check(!GameTravelAvailable(),"Game travel is unavailable until installed");
        try{StartGameTravel({10,10,1});}catch(const std::runtime_error& e){thrown=std::string(e.what())=="Trajet indisponible avec cette version du jeu.";}
        Check(thrown&&autopilots.empty()&&!eligibleChecks&&!modTrips,"Not installed: StartGameTravel throws and asks nothing");
        PostChatNotice("Carnet : trop tôt.");Check(notices.empty(),"Not installed: a notice does nothing");}
    InstallChatNotice();InstallGameTravel();InstallMapTravel();InstallSoulGroupMenu();soul::InstallSpell();
    Check(GameTravelAvailable(),"Game travel installs on its two natives");
    Check(std::none_of(logs.begin(),logs.end(),[](const std::string& l){return l.find("UNAVAILABLE")!=std::string::npos;}),"The maps' menu settings install");
    MapTravelTests();
    MapMenuSettingsTests();
    GameTravelTests();
    {Fixture f;Get(monsterInfos.at(1)).numbers["boss"]=0;Get(monsterInfos.at(1)).fields["souls"]=List();createHook(f.Maker(),nullptr);Check(Get(Get(lastMenu).fields["rows"]).items.size()==2&&inventoryReads==0&&equipped==0,"Ordinary Piou group must retain only native menu rows without inventory access");}
    {Fixture f;Get(monsterInfos.at(1)).fields["souls"]=List();createHook(f.Maker(),nullptr);Check(Get(Get(lastMenu).fields["rows"]).items.size()==2,"Boss without capture definition must not offer equip");}
    {Fixture f;Get(monsterInfos.at(1)).numbers["forbidden"]=1;createHook(f.Maker(),nullptr);Check(Get(Get(lastMenu).fields["rows"]).items.size()==2,"Forbidden boss must not offer equip");}
    {Fixture f;monsterInfos.clear();createHook(f.Maker(),nullptr);Check(Get(Get(lastMenu).fields["rows"]).items.size()==2,"Unknown monster metadata must not offer equip");}
    {Fixture f;auto data=monsterInfos.at(1);Get(data).numbers["boss"]=0;Get(data).numbers["arch"]=1;createHook(f.Maker(),nullptr);Check(Get(Get(lastMenu).fields["rows"]).items.size()==3,"Archimonster retains exact-tier menu action");auto callback=Get(Get(lastView).fields["data"]).fields["callback"];Get(data).numbers["arch"]=0;HandleSoulGroupMenuCallback(callback,lastView);Check(equipped==0,"Stale action must recheck capture eligibility before equipping");}
    {Fixture f;createHook(f.Maker(),nullptr);Check(equipped==0&&Get(Get(lastMenu).fields["rows"]).items.size()==3,"Menu preserves native entries and has no equip side effect");auto item=Get(lastView).fields["data"];Check(Get(item).numbers["icon"]==128,"Native equip icon");auto callback=Get(item).fields["callback"];Check(HandleSoulGroupMenuCallback(callback,lastView)&&equipped==1,"Explicit exact-tier action");HandleSoulGroupMenuCallback(callback,lastView);Check(equipped==1,"Duplicate equip is gated");}
    {Fixture f;createHook(f.Maker(),nullptr);auto callback=Get(Get(lastView).fields["data"]).fields["callback"];entity=Make("ReplacementEntity");HandleSoulGroupMenuCallback(callback,lastView);Check(equipped==0,"Same ID with replaced entity is stale");}
    {Fixture f;inventory.equippedGenericId=9687;createHook(f.Maker(),nullptr);auto item=Get(lastView).fields["data"];Check(Get(item).numbers["disabled"]&&Get(item).numbers["icon"]==91,"Already equipped native state");HandleSoulGroupMenuCallback(Get(item).fields["callback"],lastView);Check(equipped==0,"Disabled row never equips");}
    {Fixture f;createHook(f.Maker(),nullptr);auto callback=Get(Get(lastView).fields["data"]).fields["callback"];auto adjusted=Make("fh");Get(adjusted).numbers={{"ddvr",1},{"ddvt",40}};variants=List({adjusted});Get(group).fields["dsus"]=List({Make("eyd")});HandleSoulGroupMenuCallback(callback,lastView);Check(equipped==0&&Get(variants).items.size()==1,"Party-size tier change rechecked without mutating native variants");createHook(f.Maker(),nullptr);auto item=Get(lastView).fields["data"];Check(Get(item).text.find("50")!=std::string::npos&&Get(item).numbers["disabled"],"Native variant uses exact required tier, not a larger bag stone");}
    {Fixture f;combat=true;bool enabled=false;
        Get(spell).numbers["owner"]=0;
        Check(soul::CaptureSpell(enabled)==spell&&enabled&&cast==0,"Local learned wrapper with default owner0 must be visible before its first cast");
        controlled=8;
        Check(soul::CaptureSpell(enabled)==spell&&!enabled,"Keep the local icon visible when another fighter is controlled");
        spellClick(spell);Check(cast==0,"Controlled ally cannot cast local spell");
        controlled=7;failSpellEligibility=true;
        Check(soul::CaptureSpell(enabled)==spell&&!enabled,"Unavailable cast state must not hide the learned icon");
        spellClick(spell);Check(cast==0,"Unavailable cast state cannot dispatch");failSpellEligibility=false;
        auto casting=services["fuj"];services.erase("fuj");
        Check(soul::CaptureSpell(enabled)==spell&&!enabled,"Late casting service only disables the displayed action");services["fuj"]=casting;
        Get(spell).numbers["owner"]=8;Check(!soul::CaptureSpell(enabled)&&!enabled,"Foreign explicit owner cannot supply the capture icon");
        Get(spell).numbers["owner"]=0;Get(spellList).items.push_back(spell);
        Check(!soul::CaptureSpell(enabled),"Ambiguous list cannot authorize a spell");Get(spellList).items.pop_back();
        Get(spellList).items.clear();Check(!soul::CaptureSpell(enabled),"Unknown/unlearned spell is not synthesized");Get(spellList).items.push_back(spell);
        Get(spell).numbers["owner"]=localId;
        Check(soul::CaptureSpell(enabled)==spell&&enabled&&cast==0,"Owned wrapper remains visible without a cast side effect");
        allowed=false;Check(soul::CaptureSpell(enabled)==spell&&!enabled,"Native PA/cooldowns disable but do not hide");spellClick(spell);Check(cast==0,"Recheck native PA/cooldowns on click");
        allowed=true;fightState.fightIdentity=18;spellClick(spell);Check(cast==0,"New fight rejects stale displayed slot");
        Get(spell).numbers["owner"]=0;
        soul::CaptureSpell(enabled);spellClick(Make("ForeignSpell"));Check(cast==0,"Wrong slot binding cannot cast");
        spellClick(spell);spellClick(spell);Check(cast==1,"Explicit validated selfcast, reentry/duplicate gate");
        Get(spell).numbers["owner"]=localId;
        Check(soul::CaptureSpell(enabled)==spell&&!enabled,"Successful click leaves the icon visible during cooldown");
        fightState.state=soul::CombatState::Ready;Check(!soul::CaptureSpell(enabled),"Placement cannot display a cast action");
    }
    Check(handles.empty(),"All managed roots released");
    std::cout<<"PASS: every trip of the mod as one call of the game's autopilot (not installed, combat, eligibility, exact request, one trip counted, failure told), the local chat notice, the maps' menus always built by the game first, « Ajouter aux positions », each map's settings in its right-click menu (checkboxes, dimension sub-menu, option, sync, stale guards), and selfcast\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}}

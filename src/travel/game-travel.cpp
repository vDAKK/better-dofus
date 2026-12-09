#include "travel/game-travel.hpp"
#include "ui/chat-notice.hpp"
#include "stats/stats-travel.hpp"
#include "core/module.hpp"

// Every trip the mod starts (notebook, treasure hunt, quests, party button,
// chat [x,y] links) is one call of the game's own autopilot to a position.
// The mod plans nothing: since Dofus 3.8 that autopilot takes zaaps by itself.
namespace {
using namespace managed;
Klass characterClass{};
Method eligible{}, autopilot{};
bool installed=false, dispatching=false;
bool Available() { return module && module->ready && module->servicesReady && !module->stopped && !module->stopRequested && !module->InCombat(); }
void Notice(const std::string& message) { PostChatNotice("Trajet : "+message); }
}
bool GameTravelAvailable() { return installed; }
void StartGameTravel(ChatTpTarget target) {
    if (!installed) throw std::runtime_error("Trajet indisponible avec cette version du jeu.");
    if (dispatching || !Available()) return;
    dispatching=true; struct Guard { ~Guard(){dispatching=false;} } guard;
    try {
        Ref character(module->FindService("fpk"));
        if (!character.get() || api.object_get_class(character.get())!=characterClass || target.world<0) {
            Log("GAME_TRAVEL destination context unavailable"); return;
        }
        if (!api.Value<bool>(api.Invoke(eligible,character.get()))) {
            Log("GAME_TRAVEL native automatic travel unavailable");
            Notice("voyage automatique indisponible dans l’état actuel du personnage."); return;
        }
        // eue.zyh resolves the coordinates (eue.zym, its last map) and sends the
        // game's autopilot request, without the confirmation window.
        int x=target.x, y=target.y, world=target.world; bool immediate=true;
        api.Invoke(autopilot,character.get(),{&x,&y,&world,&immediate});
        StatsModTrip();
        Log("GAME_TRAVEL x="+std::to_string(x)+" y="+std::to_string(y)+" world="+std::to_string(world));
    } catch (const std::exception& e) {
        Log(std::string("GAME_TRAVEL_ERROR ")+e.what());
        Notice("échec de la demande de trajet. Le détail est enregistré dans module.log.");
    }
}
void InstallGameTravel() {
    characterClass=api.Class("Core.dll","","eue");
    eligible=api.FindVerified(characterClass,"zyg",0,0x19290B0);
    autopilot=api.FindVerified(characterClass,"zyh",4,0x1929120);
    installed=true;
}

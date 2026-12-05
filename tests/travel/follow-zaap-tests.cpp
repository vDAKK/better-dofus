#include "travel/follow-zaap-policy.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace follow_zaap;

void Check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

Sample BaseSample(uint64_t now) {
    Sample s;
    s.now = now;
    s.enabled = true;
    s.following = true;
    s.inCombat = false;
    s.inBag = false;
    s.chatTravelBusy = false;
    s.hereMap = 1000;
    s.hereX = 0;
    s.hereY = 0;
    s.hereWorld = 1;
    s.routeActive = true;
    s.routeTarget = {2000, 15, -20, 1}; // 35 maps away
    return s;
}

} // namespace

int main() {
    try {
        {
            // Disabled or not following: never triggers.
            Policy p;
            auto s = BaseSample(1000);
            s.enabled = false;
            Check(p.Observe(s).action == Action::None, "Disabled must never trigger");
            s.enabled = true;
            s.following = false;
            Check(p.Observe(s).action == Action::None, "Not following must never trigger");
        }

        {
            // Short distance (< MinDistance) on same world: leave to native walk.
            Policy p;
            auto s = BaseSample(1000);
            s.routeTarget = {2001, 3, -4, 1}; // distance = 7 < 8
            Check(p.Observe(s).action == Action::None, "Short walk t=1000");
            s.now = 5000;
            Check(p.Observe(s).action == Action::None, "Short walk must stay native even after settle");
        }

        {
            // Distant target: waits SettleMs then triggers once, never duplicates on same map.
            Policy p;
            auto s = BaseSample(1000);
            Check(p.Observe(s).action == Action::None, "First observation arms settle timer");
            s.now = 1000 + SettleMs - 1;
            Check(p.Observe(s).action == Action::None, "Before SettleMs must not fire");
            s.now = 1000 + SettleMs;
            auto d = p.Observe(s);
            Check(d.action == Action::TriggerZaap && d.target.key == 2000 && d.target.x == 15 && d.target.y == -20,
                "Must trigger after SettleMs");
            // Same target even after cooldown must NOT re-trigger.
            s.now = 50000;
            Check(p.Observe(s).action == Action::None, "Same map must never re-trigger");
        }

        {
            // Different target respects cooldown, then triggers after cooldown + settle.
            Policy p;
            auto s = BaseSample(1000);
            p.Observe(s);
            s.now = 1000 + SettleMs;
            Check(p.Observe(s).action == Action::TriggerZaap, "First jump triggers");

            s.routeTarget = {3000, -25, 10, 1};
            s.now = 1000 + SettleMs + 2000;
            Check(p.Observe(s).action == Action::None, "Inside cooldown must wait");
            s.now = 1000 + SettleMs + CooldownMs;
            Check(p.Observe(s).action == Action::None, "First tick after cooldown starts settle");
            s.now = 1000 + SettleMs + CooldownMs + SettleMs;
            auto d = p.Observe(s);
            Check(d.action == Action::TriggerZaap && d.target.key == 3000, "Triggers after cooldown + settle");
        }

        {
            // Different world triggers even when coordinates happen to be numerically close.
            Policy p;
            auto s = BaseSample(1000);
            s.routeActive = false;
            s.partyFallback = {999999, 1, 0, 2}; // distance = 1, but world 2 != 1
            Check(p.Observe(s).action == Action::None, "Cross-world arms settle");
            s.now = 1000 + SettleMs;
            auto d = p.Observe(s);
            Check(d.action == Action::TriggerZaap && d.target.world == 2, "Cross-world fallback triggers");
        }

        {
            // Combat, Havenbag, or active chat-travel suppresses and resets settle timer.
            Policy p;
            auto s = BaseSample(1000);
            p.Observe(s);
            s.now = 1500;
            s.inCombat = true;
            Check(p.Observe(s).action == Action::None, "Combat suppresses");
            s.inCombat = false;
            s.now = 2000;
            Check(p.Observe(s).action == Action::None, "Settle restarted after combat");
            s.now = 2000 + SettleMs;
            Check(p.Observe(s).action == Action::TriggerZaap, "Fires once settled after combat");
        }

        std::cout << "FollowZaapTests OK\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}

#pragma once
#include <cmath>
#include <cstdint>
#include <cstdlib>

namespace follow_zaap {

// Minimum Manhattan distance (in maps) before considering a Zaap during party follow.
// Short walks (1..7 maps) are left to Dofus's native follow autopilot.
inline constexpr int MinDistance = 8;
// Stability delay after the target changes, so transient map updates or immediate
// cancels by the leader do not trigger an unwanted teleport.
inline constexpr uint64_t SettleMs = 300;
// Minimum interval between two automatic Zaap triggers (also prevents loops on
// insufficient kamas or rejected teleports).
inline constexpr uint64_t CooldownMs = 8000;

struct Target {
    int64_t key = 0; // mapId (from routeService) or synthetic member/coord key (fallback)
    int x = 0;
    int y = 0;
    int world = -1;
    bool valid() const { return key != 0 && world >= 0; }
};

struct Sample {
    uint64_t now = 0;
    bool enabled = false;        // Settings::followAutoZaap
    bool following = false;      // Character is currently following a party member
    bool inCombat = false;
    bool inBag = false;
    bool chatTravelBusy = false; // A BetterDofus route is already active
    int64_t hereMap = 0;
    int hereX = 0;
    int hereY = 0;
    int hereWorld = -1;
    // Primary destination: active/pending native autopilot target map (routeService.dsjs).
    bool routeActive = false;
    Target routeTarget{};
    // Fallback destination when the game's native walk autopilot gave up (e.g. leader
    // took a Zaap to another island or worldmap): the party member that jumped far away.
    Target partyFallback{};
};

enum class Action { None, TriggerZaap };

struct Decision {
    Action action = Action::None;
    Target target{};
};

class Policy {
public:
    void Reset() {
        pendingKey_ = 0;
        pendingSince_ = 0;
        lastAttemptedKey_ = 0;
        cooldownUntil_ = 0;
    }

    Decision Observe(const Sample& s) {
        if (!s.enabled || !s.following) {
            pendingKey_ = 0;
            pendingSince_ = 0;
            lastAttemptedKey_ = 0;
            return {};
        }
        if (s.inCombat || s.inBag || s.chatTravelBusy || s.hereWorld < 0) {
            pendingKey_ = 0;
            pendingSince_ = 0;
            return {};
        }

        Target chosen{};
        if (s.routeActive && s.routeTarget.valid() && s.routeTarget.key != s.hereMap) {
            chosen = s.routeTarget;
        } else if (!s.routeActive && s.partyFallback.valid()) {
            chosen = s.partyFallback;
        }

        if (!chosen.valid()) {
            pendingKey_ = 0;
            pendingSince_ = 0;
            return {};
        }

        const bool otherWorld = (chosen.world != s.hereWorld);
        const int dist = std::abs(chosen.x - s.hereX) + std::abs(chosen.y - s.hereY);
        if (!otherWorld && dist < MinDistance) {
            pendingKey_ = 0;
            pendingSince_ = 0;
            if (chosen.key != lastAttemptedKey_) lastAttemptedKey_ = 0;
            return {};
        }

        if (chosen.key == lastAttemptedKey_) {
            pendingKey_ = 0;
            pendingSince_ = 0;
            return {};
        }

        if (cooldownUntil_ > 0 && s.now < cooldownUntil_) {
            return {};
        }

        if (chosen.key != pendingKey_) {
            pendingKey_ = chosen.key;
            pendingSince_ = s.now;
            return {};
        }

        if (s.now - pendingSince_ < SettleMs) {
            return {};
        }

        lastAttemptedKey_ = chosen.key;
        pendingKey_ = 0;
        pendingSince_ = 0;
        cooldownUntil_ = s.now + CooldownMs;
        return {Action::TriggerZaap, chosen};
    }

private:
    int64_t pendingKey_ = 0;
    uint64_t pendingSince_ = 0;
    int64_t lastAttemptedKey_ = 0;
    uint64_t cooldownUntil_ = 0;
};

} // namespace follow_zaap

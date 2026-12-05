#pragma once
#include "travel/chat-tp-links.hpp"
#include <cstdint>
#include <string>
void InstallChatTravel();
// False when InstallChatTravel did not complete: no trip can be planned.
bool ChatTravelAvailable();
// True while a BetterDofus trip is being planned or executed.
bool ChatTravelActive();
// Throws when chat travel is not installed (the callers show or log the
// message); in any other state where no trip can start, does nothing.
void StartChatTravel(ChatTpTarget target);
// Party-follow auto-zaap: plans silently and teleports ONLY when a Zaap is
// genuinely shorter than walking from the current map; otherwise leaves the
// game's native follow autopilot untouched.
void StartFollowZaapTravel(ChatTpTarget target);
// Explicit map-menu selection: use this exact zaap, with no onward route.
void StartHavenbagZaap(int64_t map);
void TickChatTravel();
// Each frame: the phases where the trip only waits for a reply or a settled map.
void TickChatTravelFrame();
// The stability window of an arrival (chat_travel::SettleGapMs; the tests' sample by sample).
void SetChatTravelSettleGap(uint64_t milliseconds);
void RestoreChatTravel();
// A line in the native local chat history (no send, no network action), with
// its own prefix ("TP : ", "Metamob : "); same text within 2 s is shown once.
void PostChatNotice(const std::string& text);

#pragma once
#include "travel/chat-tp-links.hpp"
void InstallGameTravel();
// False when InstallGameTravel did not complete: no trip can be asked for.
bool GameTravelAvailable();
// Asks the game's own autopilot for a trip to a position (eue.zyh, the call
// behind the map's « Voyager jusqu’à cette position » and /travel): the game
// chooses the way, zaaps included. Throws when game travel is not installed
// (the callers show or log the message); in any other state where no trip can
// start, does nothing or says why in the local chat.
void StartGameTravel(ChatTpTarget target);

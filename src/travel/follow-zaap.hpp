#pragma once

// « Zaap auto en suivi de groupe » (Settings::followAutoZaap, off by default):
// when the character is following a party member (esg.zcl) and the followed
// target jumps far away (or to another worldmap), triggers BetterDofus's
// zaap-only route planner so the follower takes the fastest known Zaap instead
// of walking dozens of maps on foot.
void InstallFollowZaap();
bool FollowZaapAvailable();
void TickFollowZaap();
void RestoreFollowZaap();

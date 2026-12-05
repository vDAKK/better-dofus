#pragma once

// Auction house sell tab: pre-fills the lot price input with the lowest active
// listing price for the selected item and quantity minus 1 kama (matching own
// cheapest listing instead of self-undercutting).
void InstallAuctionHousePrice();

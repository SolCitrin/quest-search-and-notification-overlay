#pragma once

#include <cstdint>
#include <string>
#include <vector>

// 1.3.0: the player's bounty (DESIGN-BOUNTY.md, user answers 2026-11-29).
//   - Arrival: arriving in a town or settlement of a hold where the player has a bounty -> "Wanted · The Rift / Bounty:
//     50 gold" (rides on Nearby's town arrival; hold borders are not used, see CHANGELOG 0.10.4).
//   - Changes: every crime faction's gold is read once a second; a change that has been still for 2 s gives one box
//     ("Bounty · The Rift / 1,040 gold / +1,000"). More than 3 factions in one go -> one summary box.
//   - The game's own "... bounty added to ..." / "... bounty removed from ..." line is replaced (Capture asks
//     IsGameBountyLine) while bNotifyBountyChange is on.
namespace QSO::Bounty
{
    // kDataLoaded, main thread: reads the game's bounty-line strings and starts the poll thread.
    void Install();

    // A save was loaded or a new game started (main thread): builds the faction list the first time, and takes a silent
    // baseline at the next poll (no "+50" box for gold that was already there).
    void OnGameLoaded();

    // 1.3.1, main thread: the main menu opened or a save is about to load (kPreLoadGame). Stops reading until
    // OnGameLoaded, forgets changes still settling, and drops bounty boxes still waiting in the box queue (they belong
    // to the game that was left). Without it, the unloaded world read as 0 everywhere and gave "Bounties cleared".
    void Pause(const char* a_why);

    // Main thread. The arrival box for a town (area) the player just entered: empty when there is no bounty there or the
    // option is off. a_vanilla gets the one-line text for the game's own notification.
    std::vector<std::string> ArrivalBoxes(std::uint32_t a_area, const std::string& a_areaName, std::uint32_t a_hold,
        std::string& a_vanilla);

    // Any thread (the capture hook): is this notification the game's own bounty line?
    bool IsGameBountyLine(const char* a_text) noexcept;

    // Main thread: the sample boxes for "Show test notifications".
    std::vector<std::string> TestBoxes();
}

#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace QSO::Nearby
{
    // Listens for the player's location changes (TESActorLocationChangeEvent). Call once at kDataLoaded.
    void Install();

    // A save was loaded or a new game started: forget where the player was and check the new place.
    void OnGameLoaded();

    // The Journal key's name for the messages ("J", "F3", ... or "your journal key").
    std::string KeyLabel();

    // 1.3.0 (main thread): show a message from another part (the bounty boxes) the same way: held behind a loading
    // screen, boxes or the game's own line per the box style.
    void Post(std::string a_vanilla, std::vector<std::string> a_boxes);

    // 1.3.2 (main thread): drop the messages held behind a loading screen whose boxes all start with a_prefix
    // (the bounty boxes, when the bounty check pauses). Returns how many boxes went.
    std::size_t DropPending(std::string_view a_prefix);
}

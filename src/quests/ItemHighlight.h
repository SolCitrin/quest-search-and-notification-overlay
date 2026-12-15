#pragma once

#include <cstdint>
#include <string>
#include <vector>

// 1.7.0 item highlight: marks the items an open quest asks for (Ready::Wanted; quests hidden in QSNO don't count).
// Setting iItemHighlight: 0 off, 1 the item menus, 2 the item menus and QuickLoot IE (default). Read live everywhere.
//  - InventoryMenu / ContainerMenu / BarterMenu / GiftMenu: when one opens, SkyUI's row function
//    InventoryListEntry.prototype.setEntry is wrapped in that menu's movie (the original is kept as _qsoSetEntry and always
//    runs first), so a row whose item is wanted gets a bar at its left edge in the colour preset's frame colour, drawn
//    under the row's icons and text. While you still need more of the item, a glow beside the bar pulses slowly (wide and
//    strong when one of those quests is tracked or pinned, short and soft otherwise). When you carry enough the mark is dim
//    and still. No SkyUI: nothing changes.
//  - 1.7.0-test9: the open key on a marked row opens a list of only the quests that want it (InputHook takes the press,
//    Overlay::OpenForItem shows it), in the inventory, container and barter menus.
//  - 1.7.0-test10: while that key would open the list, SkyUI's own button bar at the bottom of those three menus shows it:
//    the key's icon and "Open Quests", added and laid out by the bar itself, after the menu's own buttons.
//  - QuickLoot IE 4.1 or newer (API v2.1): its ModifyItemData event gives a wanted item's name that colour.
//  - 1.7.0-test11, QuickLoot IE before 4.1 (LoreRim has 3.4.1): the row function of its popup's own movie is wrapped the same
//    way as SkyUI's. Never both. The path in use is in the log and on the Settings page (Settings::SetQuickLoot).
//  - 1.7.0-test11: each item is dim once you carry enough of IT, and the marks follow the player's bags while a menu is open.
//  - An item the game itself protects as a quest item (an alias with "Quest Object") is left plain in both.
// No code patch anywhere (a Scaleform prototype member and an API callback): INPUT-HOOK-RULES R1 does not apply.
namespace QSO::ItemHighlight
{
    // kPostLoad: QuickLoot IE's API (its DLL is loaded by then).
    void PostLoad();
    // kDataLoaded: the menu watcher.
    void DataLoaded();
    // kPostLoadGame / kNewGame: rebuild the wanted list (for QuickLoot, which opens without a menu).
    void OnGameLoaded();
    // Main thread, after the Settings page changed something: redraws an open item menu or popup.
    void OnSettingsChanged();

    // ---- 1.7.0-test9: the open key on a marked item ----
    // The inventory, container or barter menu that is open, or nullptr (also while marks are Off). Any thread.
    const char* KeyMenu();
    // The marked item under the cursor there (base form), 0 = none or not marked. Kept up to date by SkyUI's own row
    // updates, so the input thread never touches the menu's movie. Any thread.
    std::uint32_t MarkedUnderCursor() noexcept;
    // Any thread. Looks at the menu once more on its own thread, then opens the list for the item under the cursor.
    void OpenList(std::uint32_t a_form, bool a_byPad);
    // Main thread: tracking, pins or hides changed, or the list closed: the marks of an open item menu are drawn again.
    void OnQuestsChanged(const char* a_why);
    // 1.9.0: quests, tracking, pins, hides or settings changed: QuickLoot's next popup reads the wanted list afresh (it is
    // read again there only after a change, or when it is kMaxAge old). Any thread.
    void ListChanged() noexcept;
    // The quests that want a base form; false = not wanted. Any thread.
    bool QuestsWanting(std::uint32_t a_form, std::string& a_item, std::vector<std::uint32_t>& a_quests);

}

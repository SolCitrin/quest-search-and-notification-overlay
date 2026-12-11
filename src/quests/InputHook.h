#pragma once

namespace QSO::InputHook
{
    // Hooks the call where BSInputDeviceManager hands each frame's input events to every
    // listener (the game's menu/player controls AND every SKSE input sink). Same call site
    // Wheeler, dMenu, PhotoMode and others hook: RELOCATION_ID(67315, 68617) + 0x7B.
    // Returns false (and installs nothing) if the call site does not look like a call.
    bool Install();

    // Logs Journal Menu open/close (shows in the log that Esc still opens it). Call after kDataLoaded.
    void RegisterMenuWatcher();

    // DirectInput scan code bound to Journal in gameplay (0x24 = J by default; 0xFF if none). Read live, so a
    // rebind in the Controls menu is followed.
    std::uint32_t CurrentJournalKey();

    // 1.1.0: opens the vanilla Journal Menu (the pause menu: Quests / General Stats / System) and, once the game has
    // set its own tab, switches to a_tab (1 General Stats, 2 System; -1 leaves the game's choice). Main thread.
    void OpenGameMenu(int a_tab, const char* a_reason);

    // rc9: false if this game version's Address Library lacks the journal functions (then hold Start acts as a tap and
    // the page hides System / General Stats). Valid after RegisterMenuWatcher().
    bool GameMenuAvailable();

    // 1.6.1 (INPUT-HOOK-RULES.md R2): Install() runs at kInputLoaded; until SetReady() (the last step of kDataLoaded)
    // both hooks pass every key on untouched.
    void SetReady();
}

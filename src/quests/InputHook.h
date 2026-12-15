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

    // 1.7.0-test2: the key that opens the overlay in gameplay (the Journal binding, or iHotkey with
    // bInterceptJournalKey=0); 0xFF or 0 = none.
    std::uint32_t OverlayKey();

    // 1.7.0-test3: the game's own Journal key in gameplay (0xFF = unbound), whatever bInterceptJournalKey says.
    std::uint32_t GameJournalKey();

    // 1.7.0-test3: the keyboard close key in force in gameplay: {scan code, modifier 0 none / 1 Shift / 2 Ctrl / 3 Alt},
    // {0, 0} when off or not usable (no open key, or the open key alone). CloseComboCode = modifier * 0x100 + scan code
    // (0 = none), what the clash check remembers. ComboName: "Shift + J", "K", "Off" (key names as the clash check's).
    std::pair<std::uint32_t, int> CloseCombo();
    int                           CloseComboCode();
    std::string                   ComboName(std::uint32_t a_key, int a_mod);
    // 1.9.0, for the key card on the oldest box: what closes it with the device used last: "Shift + J", "LB + A" (hold the
    // first, press the second), or "" when that is off or not usable there. Main thread.
    std::string CloseKeyText(bool a_onMap);

    // 1.7.0-test10, for the button hint in the item menus (ItemHighlight.cpp). Any thread.
    // Why the open key would be left to the game in an item menu right now, whatever is under the cursor; nullptr = free.
    const char* ListKeyBlocked();
    // The key (a_pad: the controller button) that opens an item's list, as an SKSE key code (what SkyUI's button icons
    // use); 0 = none: no key bound, or a custom open key while the controller is in use.
    std::uint32_t ListKeyIcon(bool a_pad);

    // 1.7.0-test9: an item's quest list (Overlay::OpenForItem) is about to close. Main thread.
    void OnItemListClosing();

    // 1.7.0-test3: why the Settings page's press-to-bind refuses a key ("" = taken). a_open: the Open key row (one key,
    // a_mod ignored), else the close key row. The page (overlay.js bindRefusal) keeps the same rules and texts; the AI
    // hook `bindkey` uses this. Codes: esc, modifier, menu-key, game-journal, close-key, open-alone.
    std::string BindRefusal(bool a_open, std::uint32_t a_key, int a_mod);

    // 1.7.0-test4: the page's press-to-bind waits for a key ("bind:on" / "bind:off"): while on, every key down the input
    // hook sees with the overlay open goes to the page as qsoBindKey("<scan>,<mods>") (Shift 1, Ctrl 2, Alt 4), since
    // Alt + key and Ctrl + Shift + key never reach the page itself.
    void SetBindWait(bool a_on);
    // 1.7.0-test4: the overlay closed: the press-to-bind ends, held modifiers are forgotten. Main thread.
    void OnOverlayClosed();
    // 1.7.0-test4: the modifiers the close key sees as held now ("LShift+RAlt", "none"), for Sense("state").
    std::string HeldModsText();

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

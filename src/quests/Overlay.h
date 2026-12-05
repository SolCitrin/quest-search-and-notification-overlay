#pragma once

#include <string>

namespace QSO::Overlay
{
    // 0.16.0: registers the overlay's page commands with the core view (View::Initialize must have run). Main thread,
    // kDataLoaded.
    void Initialize();

    // True from Open() until Close(): the input hook keeps every keyboard event from the game and
    // other mods while this is set (the page still receives typing through PrismaUI's own window hook).
    bool IsOpen() noexcept;

    // Main thread only. a_byPad: opened with the gamepad (1.1.0): the page starts with the list selected, not the
    // search box, and shows pad button hints.
    void Open(bool a_byPad = false);
    void Close(const char* a_reason);
    // 1.5.0 R2 (B8): Esc while the overlay is open. The page steps back one level: an open preset list closes, Settings
    // goes back to the quest list, the quest list closes the overlay (the page then asks for "close"). Main thread.
    void Escape();

    // A save was loaded or a new game started: the page forgets what it had seen (for its NEW badges).
    void OnGameLoaded();

    // Counts keyboard events the input hook kept away from the game while the overlay was open.
    void CountBlocked(unsigned a_events) noexcept;

    // 0.11.0 notification boxes, since 0.16.0 through the core's shared stack (Boxes::PushQuest). Main thread only. a_fields: the box's JSON members without braces, e.g.
    // "kind":"near","head":"Nearby · 150 m","quest":"...","line":"...","key":"J". The page shows it (same view as the
    // overlay; the view is shown only while a box is up, and boxes wait while a menu is open). False = the page
    // cannot show boxes (no PrismaUI, or the page has not loaded): use the game's own notification instead.
    bool Toast(const std::string& a_fields);
}

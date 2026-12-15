#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// core (0.16.0): ONE box stack for every notification box, quest boxes (quests part) and game lines (capture part).
// The hold rules apply to every box:
// - while the J overlay, Dialogue, the journal, a loading screen, the Fader or any pausing / cursor / modal menu is
//   open, new boxes wait here (FIFO, cap 50, the rest folded into one "+N more" box); boxes already on screen pause;
// - after a loading screen or a fade, the release waits 2 s more;
// - a box is DELAYED, NEVER DROPPED. At the box limit the page lets new boxes wait and hurries the oldest one out
//   once it has been up 3 s, and then one box per second while others wait (0.16.1; boxes.js MIN_MS / PACE_MS).
// Everything here runs on the MAIN thread, except Ready() and LinesActive().
namespace QSO::Boxes
{
    // kDataLoaded, after View::Initialize: watch menus (and count the ones open right now, e.g. the main menu).
    void Initialize();

    // Any thread: the page can show boxes.
    bool Ready() noexcept;

    // A quest box: its JSON members without braces ("kind":"near","head":"...","quest":"...", ...). False = the page
    // cannot show boxes (no UI mod to draw the page, or not loaded yet): the caller uses the game's own notification.
    bool PushQuest(std::string a_fields);
    // A game line the capture part took (raw Flash-HTML text). The hook already decided the page is ready.
    void PushLine(std::uint64_t a_seq, std::string a_text);
    // 1.3.1, main thread: drops the WAITING quest boxes whose JSON starts with a_prefix (bounty boxes from a game that was
    // just left). Boxes already on screen stay. Returns how many were dropped.
    std::size_t DropHeldQuests(std::string_view a_prefix);
    // 1.7.0-test10, main thread: a waiting quest box or notice whose JSON ends with a_end is held here (Notices.cpp).
    bool Holds(std::string_view a_end);

    // The J overlay opened / closed (the view is shown while it is open; boxes wait).
    void SetPanelOpen(bool a_open);
    // 1.3.3: another mod holds the input (an ImGui window such as IED, Outfit Distributor or SKSE Menu Framework hands
    // the game an empty input list). Boxes wait as for a menu. Main thread (the input dispatch).
    void SetInputHeldElsewhere(bool a_held);
    // The page reported "nothing on screen or waiting" for box id a_id.
    // True = a_id is the newest box sent, so the page really has nothing left.
    bool OnIdle(std::uint64_t a_id);
    // 1.9.0, main thread: the page was loaded again (Magelight UI only): it forgot the pause and every box on it.
    void OnPageReloaded();
    // 1.9.0, main thread: the page is gone for this game session (Magelight UI only). No box is on screen any more, so the
    // close key is the game's again.
    void OnPageGone();

    // 1.7.0 Shift+J (and the pad's dismiss button): asks the page to close the oldest box on screen. a_how names the input
    // for the log. False = no box can be on screen now (nothing sent): the J overlay is open, boxes are held behind a
    // menu, or the page reported nothing pending. The page itself ignores the call if no box is on screen.
    bool DismissOldest(const char* a_how);
    // 1.7.0-test3: a box may be on screen now (the same test as DismissOldest): a close key that is not the open key is
    // taken from the game only then. Main thread.
    bool AnyOnScreen();

    // 1.9.0, the key card on the oldest box (boxes.js qsoCloseKey). The quests part says what closes a box right now ("" =
    // nothing does: no card); a_onMap: the world map is open. Without a source (notifications-only build) there is no card.
    void SetCloseKeySource(std::string (*a_fn)(bool a_onMap));
    // Main thread: the setting, the key or the input device changed while a box may be on screen.
    void CloseKeyChanged();

    std::string StateText();

    // The capture part installed its hook (kDataLoaded). With the hook in and bCaptureEnabled on, game lines become
    // boxes, and quest messages always use boxes too (the Style choice is greyed out on the Settings page).
    void SetCaptureHooked(bool a_hooked) noexcept;
    bool CaptureHooked() noexcept;
    // Any thread: hooked and switched on right now.
    bool LinesActive() noexcept;

    // 0.16.1: B612 NotificationManager is installed (capture part, kDataLoaded). Its lines stay the game's own text,
    // and the Settings page says so only when this is true.
    void SetB612Present(bool a_present) noexcept;
    bool B612Present() noexcept;
}

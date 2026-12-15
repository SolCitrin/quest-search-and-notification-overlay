#pragma once

#include <cstdint>
#include <string>

// 1.7.0-test2: update notices, a box kind of its own ("kind":"notice", boxes.css .kind-notice): one-time messages about
// QSNO itself ("this was turned off because ...", later "this changed in 1.x"). Its background colour is unlike every
// colour preset, on purpose, so the player looks at it. Each notice has an id and shows once: the ids already shown are
// kept in the player's settings file ([Update notices] sShown). Shown in the same stack as every other box (it waits
// for menus and loading screens like them) and listed in the Notifications tab.
//
// Adding a "this changed" notice later: one line in kChangeNotices (Notices.cpp). The id must never be reused.
namespace QSO::Notices
{
    // Main thread. Shows the notice once: now, if a game is loaded and the page is ready, else once both are true.
    // a_text = the main line, a_where = where to change it (may be empty). Nothing happens if a_id was shown already.
    void Queue(const std::string& a_id, const std::string& a_text, const std::string& a_where);

    // kPostLoadGame / kNewGame: from now on notices show at once; the waiting ones (and the "this changed" table) go out.
    void OnGameLoaded();
    // 1.9.0, main thread (Magelight UI only): the page has loaded, perhaps after the save: notices that waited for it go out.
    void OnPageReady();

    // 1.7.0-test10: notices from other mods. The DLL exports
    //     extern "C" bool QSNO_ShowNotice(const char* sender, const char* text, const char* where);
    // (UTF-8; packaging README "For mod authors"). Any thread, never throws, null pointers are safe, the texts are copied.
    // Shown in the notice box, headed with the sender's name, every time (never remembered). true = QSNO has it: it shows
    // now or, behind a menu or a loading screen, as soon as boxes may show; it is never folded into "+N more". The same
    // text from the same sender while its box is up or waiting: true, no second box. false = it cannot be shown: no game
    // is loaded, the page is not ready, the text is empty, or kMaxActive notices are already up or waiting.
    bool ShowFromMod(const char* a_sender, const char* a_text, const char* a_where) noexcept;
    // Any thread: the main menu opened: no game is loaded any more. (Waiting notices stay; they show in the next game.)
    void OnMainMenu() noexcept;
    // Any thread: a save is loaded or a new game began (OnGameLoaded, the notices themselves, follows as a task).
    void OnInGame() noexcept;
    // Main thread, from the page: this notice's box left the screen / no box is on screen or waiting in the page.
    void OnBoxGone(std::uint64_t a_id);
    void OnPageIdle();

}

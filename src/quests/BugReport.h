#pragma once

#include <string>

// 1.6.0 bug report (MENU-STYLE-GUIDE section 16, modelled on NPC Builder 0.7.122): Settings > Help has a "Bug report"
// box. Create bug report copies QSNO's own log (this and the previous launch), the three newest Crash Logger files and a
// summary.txt into Documents/My Games/Skyrim Special Edition/SKSE/QSNO Reports/<date time>/, packs them into one stored
// .zip next to that folder and shows it selected in Windows Explorer. QSNO has no Papyrus scripts and no plugin file, so
// NPCB's Papyrus lines and load-slot parts are left out. The Windows user name in copied text becomes <user>.
// The crash notice: at kDataLoaded the newest Crash Logger file is checked once; if QuestSearchOverlay.dll is in its
// CALL STACK, every overlay opening shows a banner until the player dismisses it. Which crash was seen is kept in the player's settings file
// ([Bug report] sLastCrashSeen) once the player presses Dismiss or Go to Settings, so it is gone for good, in every save.
namespace QSO::BugReport
{
    // Plugin load: SKSE's packed version (LoadInterface::SKSEVersion) for summary.txt.
    void SetSkseVersion(unsigned int a_packed) noexcept;

    // kDataLoaded, main thread: check the newest crash file once.
    void DataLoaded();

    // Main thread, at an overlay opening: the crash notice text ("" = none). rc3: it stays until the page sends
    // "crashseen" (Dismiss / Go to Settings), which marks that crash as seen (saved).
    std::string CrashNotice();

    // For qsoOpened: {"log":..,"previousLog":..,"crashes":..,"reports":..,"settings":..,"busy":..,"issue":..} (real paths:
    // shown to the player only, never written into a report).
    std::string PathsJson();

    // 1.7.0 (review S1): the overlay opened (true) or closed (false). The focus watch runs only while it is open, or after a
    // Help button press until that press is settled.
    void OverlayShown(bool a_open);

    // Page commands: "bugreport", "openfolder:reports", "openfolder:logs", "openfolder:github", "crashseen". Main thread. True =
    // handled. The answer goes to the page as qsoReport({"busy":bool,"text":"..."}).
    bool OnCommand(const std::string& a_text);
}

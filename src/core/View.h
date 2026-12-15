#pragma once

#include <functional>
#include <string>

// core (0.16.0): the one view (page) of the plugin. 1.9.0: drawn by Prisma UI or Magelight UI, whichever is there (Host.h).
// Prisma UI's docs say "Create only one PrismaView per plugin", so the J overlay (quests part) and the notification boxes
// (core Boxes) share this page. Commands from the page come in through one JS listener, `qsoCommand`; the core handles its own ("toasts:idle:", "log:", "settings:") and hands the
// rest to the handler a part registered.
namespace QSO::View
{
    // Main thread, true = the command was handled.
    using CommandHandler = bool (*)(const std::string&);
    // 1.9.0, main thread: the host took the keyboard back, or never gave it after Focus() said yes. Never with Prisma UI.
    using FocusLostHandler = void (*)(const std::string& a_why);
    // 1.9.0, main thread: the host cannot show the page any more in this game session. Never with Prisma UI.
    using HostFailedHandler = void (*)();

    // kDataLoaded, main thread: picks the host (iPageHost) and creates the (hidden) view. a_page = "QuestSearchOverlay/index.html" etc.
    void Initialize(const char* a_page);
    void SetCommandHandler(CommandHandler a_handler);
    void SetFocusLostHandler(FocusLostHandler a_handler);
    void SetHostFailedHandler(HostFailedHandler a_handler);

    // Any thread: the page has loaded.
    bool Ready() noexcept;
    // Main thread: the view exists (the page may still be loading).
    bool Exists() noexcept;
    // 1.9.0, main thread: the overlay can be opened now. Prisma UI: the same as Ready(). Magelight UI: also while the page
    // is still loading (it loads at once when it is shown), but no more once it could not show it (HostEvents::Failed).
    bool CanOpen() noexcept;
    // 1.9.0: "Prisma UI", "Magelight UI" or "none"; why there is none ("" = there is one); "none" / "pending" / "held".
    const char*        HostName() noexcept;
    // 1.9.0: 1 = Prisma UI, 2 = Magelight UI (the numbers of iPageHost), 0 = none; and whether both were found at this
    // game start (then the Settings page offers the choice).
    int                HostNumber() noexcept;
    bool               BothHosts() noexcept;
    std::string        Missing();
    // 1.9.0: Magelight UI failed in this game session, Prisma UI is installed too and is used from the next game start.
    bool               PrismaNext() noexcept;
    std::string        FocusText();

    // Main thread. Each does nothing without a view.
    void Call(const char* a_function, const std::string& a_argument);
    void SetShown(bool a_shown);
    bool Focus();
    void Unfocus();
    bool OtherViewHasFocus();
    // 1.9.0: runs a_fn after Unfocus(), once the game's controls are free again. Prisma UI: the next task, as always.
    void AfterUnfocus(std::function<void()> a_fn);
}

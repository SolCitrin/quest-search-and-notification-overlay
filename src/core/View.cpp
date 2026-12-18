#include "View.h"
#include "Boxes.h"
#include "History.h"
#if QSO_PART_QUESTS
#    include "Notices.h"
#endif
#include "Host.h"
#include "Settings.h"

namespace QSO::View
{
    namespace
    {
        Host*            host = nullptr;  // the one that draws the page; set once, at kDataLoaded
        bool             bothHosts = false;
        std::string      missing;         // why there is none, for the player
        CommandHandler   handler = nullptr;
        FocusLostHandler onFocusLost = nullptr;
        HostFailedHandler onHostFailed = nullptr;
        std::string      failed;          // why the host cannot show the page any more, for the player

        bool TryHost(Host& a_host, const char* a_page, std::string& a_whys)
        {
            std::string why;
            if (a_host.Start(a_page, why)) {
                host = &a_host;
                return true;
            }
            logger::info("{}: {}.", a_host.Name(), why);
            a_whys += std::format("{}{}: {}", a_whys.empty() ? "" : "; ", a_host.Name(), why);
            return false;
        }
    }

    void Initialize(const char* a_page)
    {
        if (host) {
            return;
        }
        // WantedHost: 0 and 1 = Prisma UI first (every QSNO before 1.9.0 ran on it), 2 = Magelight UI first. The other one is
        // tried when the first cannot be used.
        std::string whys;
#if QSO_HOST_MAGELIGHT
        bothHosts = PrismaHost().Found() && MagelightHost().Found();
        const int  wanted = Settings::WantedHost();
        const bool magelightFirst = wanted == 2;
        Host&      first = magelightFirst ? MagelightHost() : PrismaHost();
        Host&      second = magelightFirst ? PrismaHost() : MagelightHost();
        if (TryHost(first, a_page, whys) || TryHost(second, a_page, whys)) {
            logger::info("The page runs on {} (iPageHost={}, {}).", host->Name(), wanted,
                bothHosts ? "Prisma UI and Magelight UI are both installed" : "only one UI mod is installed");
            return;
        }
#else
        if (TryHost(PrismaHost(), a_page, whys)) {
            return;
        }
#endif
        missing = whys;
        logger::error("No UI mod to draw the page ({}): no overlay and no boxes (the game's own notifications and journal are used).", whys);
    }

    void SetCommandHandler(CommandHandler a_handler) { handler = a_handler; }
    void SetFocusLostHandler(FocusLostHandler a_handler) { onFocusLost = a_handler; }
    void SetHostFailedHandler(HostFailedHandler a_handler) { onHostFailed = a_handler; }

    bool Ready() noexcept { return host && host->Ready(); }
    bool Exists() noexcept { return host && host->Exists(); }
    bool CanOpen() noexcept { return host && host->CanOpen(); }

    const char*        HostName() noexcept { return host ? host->Name() : "none"; }
    int                HostNumber() noexcept { return !host ? 0 : host == &PrismaHost() ? 1 : 2; }
    bool               BothHosts() noexcept { return bothHosts; }
    std::string        Missing()
    {
        return host && !failed.empty() ? std::format("{} {}.", host->Name(), failed) : missing;
    }
    bool               PrismaNext() noexcept { return bothHosts && !failed.empty(); }
    std::string        FocusText() { return Exists() ? host->FocusText() : "none"; }

    void Call(const char* a_function, const std::string& a_argument)
    {
        if (Exists()) {
            host->Call(a_function, a_argument.c_str());
        }
    }

    void SetShown(bool a_shown)
    {
        if (Exists()) {
            host->SetShown(a_shown);
        }
    }

    bool Focus() { return Exists() && host->Focus(); }

    void Unfocus()
    {
        if (host) {  // also after a failure, so that nothing is left held
            host->Unfocus();
        }
    }

    bool OtherViewHasFocus()
    {
        if (Exists() && host->OtherViewHasFocus()) {
            return true;
        }
        // With both UI mods installed neither knows about the other's pages: the other one's focus menu tells.
        const auto ui = RE::UI::GetSingleton();
        return ui && ui->IsMenuOpen(host == &PrismaHost() ? "MagelightFocus" : "PrismaUI_FocusMenu");
    }

    void AfterUnfocus(std::function<void()> a_fn)
    {
        if (host) {
            host->AfterUnfocus(std::move(a_fn));
        } else {
            SKSE::GetTaskInterface()->AddTask(std::move(a_fn));
        }
    }
}

namespace QSO::HostEvents
{
    using namespace QSO::View;

    void Command(const std::string& text)
    {
        unsigned long long idle = 0;
        if (text.starts_with("toasts:idle:") && std::sscanf(text.c_str(), "toasts:idle:%llu", &idle) == 1) {
#if QSO_PART_QUESTS
            if (Boxes::OnIdle(idle)) {
                Notices::OnPageIdle();
            }
        } else if (text.starts_with("toasts:gone:") && std::sscanf(text.c_str(), "toasts:gone:%llu", &idle) == 1) {
            Notices::OnBoxGone(idle);  // 1.7.0-test10: another mod's notice left the screen
#else
            Boxes::OnIdle(idle);
#endif
        } else if (text == "history") {
            Call("qsoHistory", History::Json());  // 0.17.0: the Notifications tab asks when it opens
        } else if (text.starts_with("log:")) {
            logger::info("Page: {}", text.substr(4));
        } else if (text == "settings:reset") {
            Settings::ResetToIni();
            Call("qsoSettings", Settings::PageJson());
        } else if (text.starts_with("settings:")) {
            Settings::ApplyFromPage(text.substr(9));
        } else if (!handler || !handler(text)) {
            logger::warn("The page sent an unknown command '{}'.", text);
        }
    }

    void FocusLost(const std::string& a_why)
    {
        if (onFocusLost) {
            onFocusLost(a_why);
        } else {
            View::Unfocus();
        }
    }

    void PageReady()
    {
        Call("qsoLook", Settings::PageJson());  // 1.8.0: the picked look, before the first box or opening
#if QSO_PART_QUESTS && QSO_HOST_MAGELIGHT
        if (host == &MagelightHost()) {
            Notices::OnPageReady();  // its page may load after the save: notices that came too early go out now
        }
#endif
    }

    void Failed(const std::string& a_why)
    {
        if (!host) {
            return;  // 1.9.1: no page of ours runs on it
        }
        failed = a_why;
        logger::error("{} {}.", host->Name(), a_why);
        if (!Exists()) {
            Boxes::OnPageGone();
#if QSO_PART_QUESTS
            Notices::OnPageIdle();  // no notice from another mod is up or waiting any more
#endif
        }
        if (bothHosts) {
            Settings::UsePrismaNext();
        }
        if (onHostFailed) {
            onHostFailed();
        }
    }

    void Recovered()
    {
        logger::info("{} shows the page after all.", host ? host->Name() : "none");
        failed.clear();
        Settings::UndoPrismaNext();
    }

    void PageReloaded()
    {
        Boxes::OnPageReloaded();
    }
}

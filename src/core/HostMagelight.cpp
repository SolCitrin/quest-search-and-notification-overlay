#include "Host.h"

#include "MagelightUI_API.h"

#include <filesystem>
#include <memory>
#include <thread>
#include <utility>

// Magelight UI (API v4). What differs from Prisma UI (docs/NOTES-MAGELIGHT.md):
// - "UI mode" (cursor + keyboard) is asked for and comes a moment later, or is refused; it can also end by itself (its own
//   Page Up key, a save loading, a render fault). So Focus() says yes when the request is in, and FocusLost follows if it
//   comes to nothing.
// - While a page has UI mode the game's keyboard is silent: QSNO's input hook sees no key, and the page reads Esc, the open
//   key and the press-to-bind key itself. SetEscapeCapture hands it Esc.
// - The page loads after the save has loaded, or at once when it is shown.
// - A hidden page may be dropped when memory is short and loaded again later (ViewReloaded).
// The state below belongs to the main thread: every event comes as an SKSE task (CallbackThread::GameThread).
namespace QSO
{
    namespace
    {
        namespace ML = MAGELIGHT_API;

        // 1.10.0: GetUIModeView; below it also lack fixes QSNO needs (1.9.3: invisible pages with Community Shaders HDR).
        constexpr std::uint32_t kMinHost = ML::PackVersion(1, 10, 0);
        constexpr auto          kAnswerTime = std::chrono::seconds(5);

        const ML::MagelightApi4* api = nullptr;
        ML::ModId                mod = 0;
        ML::ViewId               view = 0;
        std::atomic<bool>        domReady{ false };
        std::atomic<bool>        broken{ false };  // the page failed to load, or Magelight switched itself off

        bool     wanted = false;   // the overlay wants UI mode
        bool     pending = false;  // asked for, not answered yet
        bool     shown = false;    // what QSNO asked for last; leaving UI mode may hide the view on its own
        unsigned request = 0;      // counts Focus() calls, for the answer timer
        bool     menuOurs = false; // the last page with UI mode was QSNO's: an open focus menu is its own, still closing
        int      misses = 0;       // openings in a row that came to nothing (a command from the page ends the row)
        std::atomic<bool> gaveUp{ false };  // HostEvents::Failed was sent: the open key gives the game's own journal

        constexpr int  kMaxMisses = 3;
        constexpr auto kMissTime = std::chrono::seconds(10);  // and over at least this long: it refuses while it still starts up
        std::chrono::steady_clock::time_point firstMiss;

        std::string VersionText(std::uint32_t a_v) { return std::format("{}.{}.{}", a_v / 10000, a_v / 100 % 100, a_v % 100); }

        std::string LastError()
        {
            const char* text = api && mod ? api->GetLastErrorMessage(mod) : nullptr;
            return text && *text ? text : "no reason given";
        }

        bool WeHoldIt() { return api->IsUIModeActive() && api->GetUIModeView() == view; }

        // Magelight UI cannot show QSNO's window: the player is told and, with Prisma UI installed too, the next game start
        // uses that one. Without this the Settings page, the only place in the game to switch, could never be opened again.
        void GiveUp(const std::string& a_why)
        {
            if (!gaveUp.exchange(true)) {
                HostEvents::Failed(a_why);
            }
        }

        // The page is of no use for the rest of the session. The overlay has closed by now (it hides the view itself).
        void Break(const std::string& a_why)
        {
            if (std::exchange(shown, false) && api && view) {
                api->ShowView(view, false);
            }
            broken = true;
            GiveUp(a_why);
        }

        void Lost(const std::string& a_why)
        {
            if (!wanted) {
                return;
            }
            logger::info("Magelight UI: the overlay does not have the keyboard ({}).", a_why);
            HostEvents::FocusLost(a_why);  // closes the overlay, which calls Unfocus()
        }

        // An opening that came to nothing. One can be bad luck (another page was faster, memory was short); several in a row
        // are the lock-out GiveUp is for.
        void Missed(const std::string& a_why)
        {
            const auto now = std::chrono::steady_clock::now();
            if (++misses == 1) {
                firstMiss = now;
            }
            logger::warn("Magelight UI: the window could not be opened, {} time(s) in a row ({}).", misses, a_why);
            Lost(a_why);
            if (misses >= kMaxMisses && now - firstMiss >= kMissTime) {
                GiveUp(std::format("could not open QSNO's window {} times in a row ({})", misses, a_why));
            }
        }

        // The overlay keeps every key from the game while it is open, so an answer that never comes must not leave it open.
        void WatchAnswer(unsigned a_request, int a_tries)
        {
            std::thread([a_request, a_tries] {
                std::this_thread::sleep_for(kAnswerTime);
                SKSE::GetTaskInterface()->AddTask([a_request, a_tries] {
                    if (a_request != request || !wanted) {
                        return;
                    }
                    const bool held = WeHoldIt();
                    if (held && domReady.load()) {
                        misses = 0;
                        return;
                    }
                    if (held && a_tries > 0) {
                        WatchAnswer(a_request, a_tries - 1);  // it has the keyboard, the page is still loading
                        return;
                    }
                    if (held) {
                        Lost("the page did not load in time");
                        Break("did not load QSNO's page in time");  // if it does load later, ViewDomReady takes this back
                    } else {
                        Missed("no answer in time");
                    }
                });
            }).detach();
        }

        void OnEvent(const ML::EventData* a_event, void*)
        {
            if (!a_event || !api) {
                return;  // 1.9.1: an event may still come after UnregisterMod, or Start() gave up on Magelight UI
            }
            if (a_event->type == ML::Event::RenderDead) {
                logger::error("Magelight UI switched itself off for this session: the game's own notifications and journal are used.");
                Lost("Magelight UI switched itself off");
                Break("switched itself off for this game session");
                return;
            }
            if (a_event->view != view) {
                return;
            }
            const std::string detail = a_event->detail ? a_event->detail : "";
            switch (a_event->type) {
            case ML::Event::ViewDomReady:
                domReady = true;
                broken = false;
                misses = 0;
                if (gaveUp.exchange(false)) {
                    HostEvents::Recovered();  // it works after all, if late
                }
                // Esc goes to the page (it steps back one level). Only once there is a page: until then Esc leaves UI mode.
                api->SetEscapeCapture(view, true);
                logger::info("Page loaded (DOM ready): boxes and the overlay can show now.");
                HostEvents::PageReady();
                break;
            case ML::Event::ViewLoadFailed:
                logger::error("Magelight UI could not load the page: {}.", detail);
                if (!domReady.load()) {
                    Lost("the page could not be loaded");
                    Break("could not load QSNO's page");
                } else if (wanted) {  // loaded before, but not this time: Magelight had dropped it (memory was short)
                    Missed("the page could not be loaded again");
                }
                break;
            case ML::Event::ViewReloaded:
                logger::info("Magelight UI loaded the page again; sending it its state.");
                HostEvents::PageReloaded();
                break;
            case ML::Event::UIModeEntered:
                pending = false;
                menuOurs = true;
                if (!wanted) {
                    api->ReleaseUIMode(mod);  // closed before the answer came
                }
                break;
            case ML::Event::UIModeRefused:
                if (pending) {
                    pending = false;
                    if (wanted) {
                        Missed("refused: " + detail);
                    }
                }
                break;
            case ML::Event::UIModeExited:
                if (!pending) {  // pending: the end of the opening before this one
                    Lost("Magelight UI ended it (Page Up, a save loading, or another reason of its own)");
                }
                if (shown) {
                    api->ShowView(view, true);
                }
                break;
            default:
                break;
            }
        }

        // Runs on Magelight's page thread: copy and hand over.
        void OnCommand(const char* a_text)
        {
            auto       text = std::make_unique<std::string>(a_text ? a_text : "");
            const auto run = [](void* a_user) {
                const std::unique_ptr<std::string> t(static_cast<std::string*>(a_user));
                if (wanted && WeHoldIt()) {
                    misses = 0;  // the window is up and its page answers
                }
                HostEvents::Command(*t);
            };
            if (api->PostGameTask(run, text.get()) == ML::Result::Ok) {
                (void)text.release();
            }
        }

        // Magelight wants a full path. The page is the one Prisma UI uses: Data/PrismaUI/views/<page>.
        std::string PagePath(const char* a_page)
        {
            wchar_t exe[MAX_PATH]{};
            GetModuleFileNameW(nullptr, exe, MAX_PATH);
            const auto path = (std::filesystem::path(exe).parent_path() / L"Data" / L"PrismaUI" / L"views" / a_page).make_preferred().u8string();
            return std::string(reinterpret_cast<const char*>(path.data()), path.size());
        }

        class Magelight final : public Host
        {
        public:
            bool Found() override
            {
                const auto* found = ML::RequestApi4();
                return found && found->hostVersionNumber >= kMinHost;
            }

            bool Start(const char* a_page, std::string& a_why) override
            {
                if (!GetModuleHandleW(L"Magelight.dll")) {
                    a_why = "not installed";
                    return false;
                }
                api = ML::RequestApi4();
                if (!api || api->hostVersionNumber < kMinHost) {
                    a_why = std::format("version {} is too old, QSNO needs {} or newer", api ? VersionText(api->hostVersionNumber) : "?",
                        VersionText(kMinHost));
                    api = nullptr;
                    return false;
                }
                ML::ModDesc desc{};
                desc.size = sizeof(desc);
                desc.modId = "QSNO";
                desc.displayName = QSO_DISPLAY_NAME;
                desc.minHostVersion = kMinHost;
                desc.callbackThread = ML::CallbackThread::GameThread;
                desc.onEvent = OnEvent;
                if (const auto r = api->RegisterMod(&desc, &mod); r != ML::Result::Ok || !mod) {
                    a_why = std::format("it refused QSNO (result {})", static_cast<int>(r));
                    mod = 0;
                    api = nullptr;
                    return false;
                }
                const auto   path = PagePath(a_page);
                ML::ViewDesc v{};
                v.size = sizeof(v);
                v.name = "qsno";
                v.htmlPath = path.c_str();
                v.fullscreen = true;
                v.layer = ML::Layer::Panel;  // the HUD layer can never take the keyboard
                if (const auto r = api->CreateViewEx(mod, &v, &view); r != ML::Result::Ok || !view) {
                    a_why = std::format("it refused to create the view {} (result {}: {})", a_page, static_cast<int>(r), LastError());
                    // 1.9.1: without this its later events (RenderDead) reached a QSNO that has no page on Magelight UI, and
                    // with no Prisma UI either the game crashed
                    api->UnregisterMod(mod);
                    mod = 0;
                    view = 0;
                    api = nullptr;
                    return false;
                }
                api->RegisterJSListener(view, "qsoCommand", OnCommand);
                logger::info("View {} created (Magelight UI {}); the overlay and every notification box share it.", a_page,
                    VersionText(api->hostVersionNumber));
                return true;
            }

            const char* Name() const noexcept override { return "Magelight UI"; }
            bool        Exists() const noexcept override { return api && view && !broken.load(); }
            bool        Ready() const noexcept override { return Exists() && domReady.load(); }
            bool        CanOpen() const noexcept override { return Exists() && !gaveUp.load(); }

            void Call(const char* a_function, const char* a_argument) override { api->InteropCall(view, a_function, a_argument); }
            void SetShown(bool a_shown) override
            {
                shown = a_shown;
                api->ShowView(view, a_shown);
            }

            bool Focus() override
            {
                wanted = true;
                pending = true;
                ++request;
                // Reclaim: a reopening right after a close keeps UI mode instead of losing it to that close.
                const auto r = api->RequestUIMode(view, ML::kUIModeFlagPause | ML::kUIModeFlagReclaim);
                if (r != ML::Result::Ok) {
                    const auto why = std::format("no keyboard for the overlay, result {}: {}", static_cast<int>(r), LastError());
                    wanted = pending = false;  // so Missed only counts: the overlay closes itself on "false"
                    Missed(why);
                    return false;
                }
                WatchAnswer(request, 2);
                return true;
            }

            void Unfocus() override
            {
                wanted = false;
                if (pending && api->CancelUIModeRequest(mod) == ML::Result::Ok) {
                    pending = false;  // it never began, and no answer follows
                    return;
                }
                api->ReleaseUIMode(mod);
            }

            // Another mod's page has UI mode, or its focus menu is still closing. QSNO's own closing menu does not count:
            // Focus() takes UI mode back then (kUIModeFlagReclaim).
            bool OtherViewHasFocus() override
            {
                if (api->IsUIModeActive()) {
                    menuOurs = api->GetUIModeView() == view;
                    return !menuOurs;
                }
                const auto ui = RE::UI::GetSingleton();
                return !menuOurs && ui && ui->IsMenuOpen("MagelightFocus");
            }

            void AfterUnfocus(std::function<void()> a_fn) override { WaitUntilFree(std::move(a_fn), 40); }

            std::string FocusText() override { return pending ? "pending" : WeHoldIt() ? "held" : "none"; }

        private:
            // Every 50 ms, up to 2 s: until Magelight's focus menu is gone.
            static void WaitUntilFree(std::function<void()> a_fn, int a_tries)
            {
                SKSE::GetTaskInterface()->AddTask([fn = std::move(a_fn), a_tries]() mutable {
                    if (wanted) {
                        logger::info("Magelight UI: the overlay was opened again first; the step after its close is dropped.");
                        return;
                    }
                    const auto ui = RE::UI::GetSingleton();
                    if (a_tries <= 0 || !(api->IsUIModeActive() || (ui && ui->IsMenuOpen("MagelightFocus")))) {
                        fn();
                        return;
                    }
                    std::thread([fn = std::move(fn), a_tries]() mutable {
                        std::this_thread::sleep_for(std::chrono::milliseconds(50));
                        WaitUntilFree(std::move(fn), a_tries - 1);
                    }).detach();
                });
            }
        };
    }

    Host& MagelightHost()
    {
        static Magelight host;
        return host;
    }

}

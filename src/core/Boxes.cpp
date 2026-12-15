#include "Boxes.h"
#include "Look.h"
#include "History.h"
#include "Settings.h"
#include "View.h"

#include <deque>
#include <set>
#include <thread>

// The box stack: one view shown only while a box is up (a shown Prisma view is drawn every frame over everything), the
// blocking-menu set, stale blockers dropped, the page's idle handshake, and the hold rules (Fader too, the 2 s settle
// after a load or fade, the FIFO with its cap).
namespace QSO::Boxes
{
    namespace
    {
        bool                  viewShown = false;
        bool                  pausedSent = false;
        bool                  panelOpen = false;    // the J overlay is open
        bool                  pagePending = false;  // the page has boxes on screen or waiting
        std::uint64_t         boxSeq = 0;           // id of the newest box sent to the page
        std::set<std::string> blockers;             // open menus that hold the boxes
        bool                  settling = false;     // the 2 s after a loading screen / fade
        bool                  inputHeld = false;    // 1.3.3: another mod holds the input (an ImGui window is open)
        bool                  hookQuiet = false;
        std::uint32_t         settleGen = 0;
        // 1.7.0-test12: everything above belongs to the SKSE tasks. The input thread asks AnyOnScreen() at a press of the
        // close key: it reads this copy, never the menu list itself (a task may be changing that at the same moment).
        std::atomic<bool>     onScreen{ false };
        std::atomic<bool>     captureHooked{ false };
        std::atomic<bool>     b612Present{ false };

        struct Held
        {
            bool          line;  // a game line (else a quest box)
            std::uint64_t seq;   // the capture's line number (lines only)
            std::string   payload;
        };
        std::deque<Held>      held;
        std::uint32_t         overflow = 0;
        std::string (*closeKeyFn)(bool) = nullptr;  // 1.9.0: the key card
        std::string           closeKeySent;         // what the page shows on it; a new page starts with ""
        constexpr std::size_t kHoldCap = 50;

        bool Verbose() { return Settings::Get().captureVerbose; }

        bool IsLoadOrFade(std::string_view a_name)
        {
            return a_name == RE::LoadingMenu::MENU_NAME || a_name == RE::FaderMenu::MENU_NAME;
        }

        // The named set includes the Fader Menu (vanilla loses a line shown during a load door's fade), Dialogue and the
        // Journal. The HUD and the cursor never count.
        bool Blocks(const std::string& a_name)
        {
            static const std::set<std::string_view> named = { RE::LoadingMenu::MENU_NAME, RE::FaderMenu::MENU_NAME,
                RE::DialogueMenu::MENU_NAME, RE::Console::MENU_NAME, RE::MapMenu::MENU_NAME, RE::InventoryMenu::MENU_NAME,
                RE::MagicMenu::MENU_NAME, RE::ContainerMenu::MENU_NAME, RE::BarterMenu::MENU_NAME, RE::GiftMenu::MENU_NAME,
                RE::StatsMenu::MENU_NAME, RE::TweenMenu::MENU_NAME, RE::JournalMenu::MENU_NAME, RE::BookMenu::MENU_NAME,
                RE::LockpickingMenu::MENU_NAME, RE::CraftingMenu::MENU_NAME, RE::TrainingMenu::MENU_NAME,
                RE::SleepWaitMenu::MENU_NAME, RE::MessageBoxMenu::MENU_NAME, RE::FavoritesMenu::MENU_NAME,
                RE::LevelUpMenu::MENU_NAME, RE::RaceSexMenu::MENU_NAME, RE::MainMenu::MENU_NAME, RE::TutorialMenu::MENU_NAME,
                "PrismaUI_FocusMenu"sv, "CustomMenu"sv,
                "MagelightFocus"sv };  // 1.1.0: Magelight UI's focus menu (a Magelight page such as SkyrimNet's chat)
            if (a_name == RE::HUDMenu::MENU_NAME || a_name == RE::CursorMenu::MENU_NAME) {
                return false;
            }
            if (named.contains(a_name)) {
                return true;
            }
            const auto ui = RE::UI::GetSingleton();
            const auto menu = ui ? ui->GetMenu(a_name) : nullptr;
            using F = RE::IMenu::Flag;
            return menu && menu->menuFlags.any(F::kPausesGame, F::kUsesCursor, F::kModal);
        }

        // 1.5.0 bBoxesOverMenus (player request, Ma7ice): the gameplay menus a player sits in while notifications keep
        // coming (talking, crafting, looting, trading). With the option on they no longer hold the boxes; the box view
        // is drawn over them like over the HUD and is never focused, so it takes no input. Everything else still holds:
        // loading screens and fades, the console, message boxes, the main menu, character creation, level-up,
        // tutorials, books, the journal, the tween menu, sleep/wait, the J overlay and other mods' menus.
        // 1.5.0 R2 iOverMenuStyle: 1 = every menu holds (the 1.5.0 option off); 2 = the list above passes (the 1.5.0 option
        // on); 3 = everything passes except the loading screen and the main menu (no game behind it: boxes there would be
        // leftovers of the game just left). The J overlay itself still holds in every style (its page pauses the boxes).
        bool PassesOver(std::string_view a_name)
        {
            static const std::set<std::string_view> over = { RE::DialogueMenu::MENU_NAME, RE::CraftingMenu::MENU_NAME,
                RE::InventoryMenu::MENU_NAME, RE::BarterMenu::MENU_NAME, RE::ContainerMenu::MENU_NAME, RE::GiftMenu::MENU_NAME,
                RE::TrainingMenu::MENU_NAME, RE::LockpickingMenu::MENU_NAME, RE::FavoritesMenu::MENU_NAME,
                RE::MagicMenu::MENU_NAME, RE::MapMenu::MENU_NAME };
            switch (Settings::Get().overMenuStyle) {
            case 2: return over.contains(a_name);
            case 3: return a_name != RE::LoadingMenu::MENU_NAME && a_name != RE::MainMenu::MENU_NAME;
            default: return false;
            }
        }

        bool OverEverything() { return Settings::Get().overMenuStyle >= 3; }

        bool Holding()
        {
            return panelOpen || settling || hookQuiet || (inputHeld && !OverEverything()) ||
                   std::ranges::any_of(blockers, [](const std::string& b) { return !PassesOver(b); });
        }

        // 1.5.0 R2 bGroupTimers: on = iBoxSeconds for every kind; off = quest boxes iBoxSeconds, bounty boxes
        // iBountySeconds, game lines iLineSeconds.
        int QuestSeconds(const std::string& a_fields)
        {
            const auto& o = Settings::Get();
            return !o.groupTimers && a_fields.starts_with(R"("kind":"bounty)") ? o.bountySeconds : o.boxSeconds;
        }
        int LineSeconds()
        {
            const auto& o = Settings::Get();
            return o.groupTimers ? o.boxSeconds : o.lineSeconds;
        }

        std::string HoldList()
        {
            std::string out = panelOpen ? "the J overlay" : "";
            if (inputHeld) {
                const char* w = OverEverything() ? "another mod's window (shown over it)" : "another mod's window (it holds the input)";
                out += out.empty() ? w : std::string(", ") + w;
            }
            for (const auto& b : blockers) {
                const auto name = PassesOver(b) ? b + " (shown over it)" : b;
                out += out.empty() ? name : ", " + name;
            }
            if (settling) {
                out += out.empty() ? "2 s after loading/fade" : ", 2 s after loading/fade";
            }
            return out.empty() ? "nothing" : out;
        }

        // A menu whose close event never came would hold the boxes forever: drop blockers that are not open now.
        void DropStaleBlockers()
        {
            const auto ui = RE::UI::GetSingleton();
            if (!ui) {
                return;
            }
            for (auto it = blockers.begin(); it != blockers.end();) {
                if (!ui->IsMenuOpen(*it)) {
                    logger::warn("Boxes: '{}' was still counted as open but is not; no longer holding for it.", *it);
                    it = blockers.erase(it);
                } else {
                    ++it;
                }
            }
        }

        // 1.9.0: tells the page what closes the oldest box, when that changed. Over any menu but the world map (Over menu
        // style) and over another mod's window the close key is not read, so the card goes.
        void SyncCloseKey()
        {
            if (!closeKeyFn || !View::Ready()) {
                return;
            }
            const bool onMap = blockers.contains(std::string(RE::MapMenu::MENU_NAME));
            const bool free = !inputHeld && blockers.size() == (onMap ? 1u : 0u);
            auto       text = free ? closeKeyFn(onMap) : std::string();
            if (text != closeKeySent) {
                View::Call("qsoCloseKey", text);
                closeKeySent = std::move(text);
            }
        }

        void UpdateVisibility()
        {
            if (!View::Exists()) {
                onScreen = false;  // nothing to close: the close key is the game's
                return;
            }
            const bool paused = Holding();
            if (paused != pausedSent) {
                pausedSent = paused;
                View::Call("qsoToastPause", paused ? "1" : "0");
            }
            const bool want = panelOpen || (pagePending && !paused);
            if (want != viewShown) {
                View::SetShown(want);
                viewShown = want;
                if (Verbose()) {
                    logger::info("Boxes: view {}.", want ? "shown" : "hidden");
                }
            }
            onScreen = View::Ready() && !panelOpen && pagePending && !paused;
            if (onScreen) {
                SyncCloseKey();
            }
        }

        std::string JsonString(std::string_view a_s)
        {
            std::string out = "\"";
            for (const char c : a_s) {
                switch (c) {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (static_cast<unsigned char>(c) < 0x20) {
                        out += std::format("\\u{:04x}", static_cast<unsigned>(static_cast<unsigned char>(c)));
                    } else {
                        out += c;  // UTF-8 bytes pass through (game lines arrive as UTF-8)
                    }
                }
            }
            return out + "\"";
        }

        constexpr const char* TestTag() { return ""; }  // release: the box JSON is exactly as before rc5

        // Position, size and the box limit are shared by both kinds (one stack); the seconds are per kind.
        void SendQuest(const std::string& a_fields)
        {
            SyncCloseKey();
            const auto& o = Settings::Get();
            View::Call("qsoToast", std::format(R"({{{}"id":{},"pos":{},"secs":{},"min":{},"scale":{},"max":{},"theme":{},"merge":{},"long":{},{}}})", TestTag(), ++boxSeq,
                                       o.boxPosition, QuestSeconds(a_fields), o.minBoxSeconds, o.boxScale, o.maxBoxes, Look::Theme(),
                                       o.mergeSame ? 1 : 0, o.longNoteTime ? 1 : 0, a_fields));
            pagePending = true;
        }

        // The text is sent raw; the page turns it into DOM nodes itself (font colours, b, i, u, br kept; every other tag
        // dropped; never innerHTML).
        void SendLine(const std::string& a_text, bool a_fold)
        {
            SyncCloseKey();
            const auto& o = Settings::Get();
            View::Call("qsoToast", std::format(R"({{{}"id":{},"pos":{},"secs":{},"min":{},"scale":{},"max":{},"theme":{},"merge":{},"long":{},"box":"game","fold":{},"text":{}}})",
                                       TestTag(), ++boxSeq, o.boxPosition, LineSeconds(), o.minBoxSeconds, o.boxScale, o.maxBoxes, Look::Theme(),
                                       o.mergeSame && !a_fold ? 1 : 0, o.longNoteTime ? 1 : 0, a_fold ? "true" : "false", JsonString(a_text)));
            pagePending = true;
        }

        void Release(const std::string& a_why)
        {
            if (Holding() || (held.empty() && !overflow)) {
                UpdateVisibility();
                return;
            }
            // Unpause the page FIRST (sending the backlog to a still-paused page was a bug): a paused page lets
            // everything wait, and with 50 held + the "+N more" box it would fold the OLDEST held line into a second
            // "+1 more" box. Unpaused, it shows up to the box limit at once and the rest wait under its own cap of 50.
            UpdateVisibility();
            const auto lines = std::ranges::count_if(held, [](const Held& h) { return h.line; });
            logger::info("Boxes: released {} held box(es) ({} game line(s), {} quest box(es)){} ({}).", held.size(), lines,
                held.size() - lines, overflow ? std::format(" + {} folded", overflow) : "", a_why);
            for (const auto& h : held) {
                if (h.line) {
                    SendLine(h.payload, false);
                    logger::info("Capture: #{} shown as box {} (released).", h.seq, boxSeq);
                } else {
                    SendQuest(h.payload);
                }
            }
            held.clear();
            if (overflow) {
                SendLine(std::format("+{} more notifications, not shown (all in " QSO_FILE_STEM ".log)", overflow), true);
                overflow = 0;
            }
            UpdateVisibility();
        }

        void EndSettle(std::uint32_t a_gen)
        {
            if (a_gen != settleGen || !settling) {
                return;
            }
            settling = false;
            Release("2 s after loading/fade");
        }

        // Shown now or held. a_line: a game line (a_seq = the capture's line number).
        void Push(bool a_line, std::uint64_t a_seq, std::string a_payload)
        {
            if (!blockers.empty()) {
                DropStaleBlockers();
            }
            if (Holding()) {
                // 1.7.0-test10: a notice (QSNO's own or another mod's) is never folded into "+N more": its sender was told
                // that it will show. Notices.cpp caps how many can wait.
                if (held.size() >= kHoldCap && (a_line || !a_payload.starts_with(R"("kind":"notice")"))) {
                    ++overflow;
                    if (a_line) {
                        History::MarkFolded(a_seq);  // still listed in the Notifications tab, marked "not shown"
                    }
                    logger::info("{} held, queue full ({} boxes): folded into the \"+N more\" box (holding for: {}).",
                        a_line ? std::format("Capture: #{}", a_seq) : "Boxes: a quest box", kHoldCap, HoldList());
                } else {
                    held.push_back({ a_line, a_seq, std::move(a_payload) });
                    logger::info("{} held ({} waiting; holding for: {}).", a_line ? std::format("Capture: #{}", a_seq) : "Boxes: a quest box",
                        held.size(), HoldList());
                }
                UpdateVisibility();
                return;
            }
            if (!held.empty() || overflow) {
                Release("blockers turned out stale");  // older boxes first: keep the order
            }
            if (a_line) {
                SendLine(a_payload, false);
                logger::info("Capture: #{} shown as box {}.", a_seq, boxSeq);
            } else {
                SendQuest(a_payload);
            }
            UpdateVisibility();
        }

        class MenuSink : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
        {
        public:
            RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
            {
                if (!a_event || a_event->menuName.empty()) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                std::string name(a_event->menuName.c_str());
                const bool  opening = a_event->opening;
                SKSE::GetTaskInterface()->AddTask([name, opening] {
                    if (opening) {
                        if (!Blocks(name)) {
                            return;
                        }
                        blockers.insert(name);
                        if (IsLoadOrFade(name)) {
                            settling = false;
                            ++settleGen;  // a release scheduled by an earlier load is void now
                        }
                        if (Verbose()) {
                            logger::info("Boxes: {} opened (holding for: {}).", name, HoldList());
                        }
                    } else {
                        if (!blockers.erase(name)) {
                            return;
                        }
                        // 1.5.0 R2: Over menu style #3 settles only after a loading screen (boxes show over fades too).
                        const bool settles = IsLoadOrFade(name) && (!OverEverything() || name == RE::LoadingMenu::MENU_NAME);
                        if (settles && std::ranges::none_of(blockers, [](const std::string& b) { return IsLoadOrFade(b); })) {
                            settling = true;
                            const auto gen = ++settleGen;
                            std::thread([gen] {
                                std::this_thread::sleep_for(std::chrono::seconds(2));
                                SKSE::GetTaskInterface()->AddTask([gen] { EndSettle(gen); });
                            }).detach();
                        }
                        if (Verbose()) {
                            logger::info("Boxes: {} closed (still holding for: {}).", name, HoldList());
                        }
                        Release(std::format("{} closed", name));
                    }
                    UpdateVisibility();
                });
                return RE::BSEventNotifyControl::kContinue;
            }
        };
        MenuSink g_menuSink;
    }

    void Initialize()
    {
        static bool done = false;
        if (done || !View::Exists()) {
            return;
        }
        done = true;
        if (const auto ui = RE::UI::GetSingleton()) {
            ui->AddEventSink<RE::MenuOpenCloseEvent>(&g_menuSink);
            // Menus already open now (the main menu at kDataLoaded) never send us an "opened" event.
            for (const auto& [name, entry] : ui->menuMap) {
                if (entry.menu && entry.menu->OnStack() && name.c_str() && Blocks(name.c_str())) {
                    blockers.insert(name.c_str());
                }
            }
        }
        logger::info("Boxes: one stack for quest boxes and game lines; holding at start for: {}.", HoldList());
    }

    bool Ready() noexcept { return View::Ready(); }

    bool PushQuest(std::string a_fields)
    {
        if (!View::Ready()) {
            return false;
        }
        History::AddQuest(a_fields, "box");
        Push(false, 0, std::move(a_fields));
        return true;
    }

    void PushLine(std::uint64_t a_seq, std::string a_text) { Push(true, a_seq, std::move(a_text)); }

    std::size_t DropHeldQuests(std::string_view a_prefix)
    {
        const auto n = std::erase_if(held, [&](const Held& h) { return !h.line && h.payload.starts_with(a_prefix); });
        if (n) {
            UpdateVisibility();
        }
        return n;
    }

    bool Holds(std::string_view a_end)
    {
        return std::ranges::any_of(held, [&](const Held& h) { return !h.line && h.payload.ends_with(a_end); });
    }

    void SetPanelOpen(bool a_open)
    {
        panelOpen = a_open;
        if (a_open) {
            UpdateVisibility();
        } else {
            Release("the J overlay closed");  // waits on for the focus menu's own close event, if it is still open
        }
    }

    void SetInputHeldElsewhere(bool a_held)
    {
        if (a_held == inputHeld) {
            return;
        }
        inputHeld = a_held;
        logger::info("Boxes: another mod's window {} the input{}.", a_held ? "holds" : "no longer holds",
            a_held ? " (boxes wait; on-screen boxes pause)" : "");
        if (a_held) {
            UpdateVisibility();
        } else {
            Release("another mod's window let go of the input");
        }
    }

    bool OnIdle(std::uint64_t a_id)
    {
        if (a_id != boxSeq) {  // an older "idle" that crossed a newer box on the way is ignored
            return false;
        }
        pagePending = false;
        UpdateVisibility();
        return true;
    }

    void OnPageReloaded()
    {
        View::Call("qsoToastPause", pausedSent ? "1" : "0");
        closeKeySent.clear();  // 1.9.0: a new page shows no key card until it is told
        SyncCloseKey();
        if (boxSeq == 0) {
            return;  // no box yet this session
        }
        if (pagePending) {
            // Boxes sent since the page was dropped are on the new page (the host kept them waiting), older ones are gone
            // (the Notifications tab still lists them). The page answers "idle" if it has none, or once they have left.
            logger::info("Boxes: the page was loaded again while boxes were out (newest: {}); asking it what is left.", boxSeq);
        }
        View::Call("qsoToastSync", std::to_string(boxSeq));
    }

    void OnPageGone()
    {
        if (pagePending || !held.empty()) {
            logger::info("Boxes: the page is gone; {} and {} waiting box(es) are only in the Notifications tab and this log.",
                pagePending ? "the boxes on it" : "no box on it", held.size());
        }
        pagePending = false;
        viewShown = false;
        held.clear();
        overflow = 0;
        onScreen = false;
        closeKeySent.clear();
    }

    bool AnyOnScreen() { return onScreen.load(); }

    void SetCloseKeySource(std::string (*a_fn)(bool)) { closeKeyFn = a_fn; }

    void CloseKeyChanged()
    {
        if (pagePending) {  // else the next box brings it
            SyncCloseKey();
        }
    }

    bool DismissOldest(const char* a_how)
    {
        if (!View::Ready() || panelOpen || !pagePending || Holding()) {
            logger::info("Boxes: {} pressed; no box on screen to close{}.", a_how,
                panelOpen ? " (the J overlay is open)" : pagePending ? " (boxes are held: " + HoldList() + ")" : "");
            return false;
        }
        View::Call("qsoBoxDismiss", "");
        logger::info("Boxes: {} pressed; the oldest box on screen closes.", a_how);
        return true;
    }


    std::string StateText()
    {
        return std::format("pending={} held={} holding={} shown={} panel={} closekey=\"{}\"", pagePending ? 1 : 0, held.size(), Holding() ? 1 : 0,
            viewShown ? 1 : 0, panelOpen ? 1 : 0, closeKeySent);
    }

    void SetCaptureHooked(bool a_hooked) noexcept { captureHooked = a_hooked; }
    bool CaptureHooked() noexcept { return captureHooked.load(); }
    bool LinesActive() noexcept { return captureHooked.load() && Settings::CaptureOn(); }
    void SetB612Present(bool a_present) noexcept { b612Present = a_present; }
    bool B612Present() noexcept { return b612Present.load(); }
}

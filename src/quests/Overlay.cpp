#include "Overlay.h"
#include "InputHook.h"
#include "ItemHighlight.h"
#include "Nearby.h"
#include "Pins.h"
#include "QuestReader.h"
#include "Settings.h"

#include "Bounty.h"
#include "BugReport.h"
#include "Boxes.h"
#include "View.h"

#include <chrono>
#include <fstream>
#include <iterator>
#include <thread>
#include <utility>

namespace QSO::Overlay
{
    namespace
    {
        std::atomic<bool>     open{ false };
        std::atomic<bool>     itemList{ false };  // 1.7.0-test9: what is open is an item's quest list (OpenForItem)
        std::atomic<unsigned> blocked{ 0 };
        std::uint32_t         loadId = 0;  // bumped on every save load / new game

        // 0.16.0: the view, the box stack and its hold rules moved to core (View.cpp, Boxes.cpp), shared with the
        // capture part's game lines. This file keeps the J overlay and its commands.

        // Sends the current list to the page without resetting its search box or filters.
        void Refresh()
        {
            if (!open.load() || !View::Exists()) {
                return;
            }
            const auto snapshot = Quests::Read();
            View::Call("qsoRefresh", Quests::ToJson(snapshot));
        }

        // Runs when the Papyrus call finished (or failed). The VM may run it while the overlay is still open or,
        // if the VM is paused by the overlay, only after it closed: both are logged so the test shows which.
        class TrackDone : public RE::BSScript::IStackCallbackFunctor
        {
        public:
            TrackDone(std::uint32_t a_formID, bool a_on) : formID(a_formID), on(a_on) {}
            void operator()(RE::BSScript::Variable) override
            {
                const auto id = formID;
                const auto want = on;
                SKSE::GetTaskInterface()->AddTask([id, want] {
                    const auto quest = RE::TESForm::LookupByID<RE::TESQuest>(id);
                    const bool now = quest && quest->IsActive();
                    logger::info("Track call finished for {:08X}: asked {}, quest is now {} (overlay {}).", id,
                        want ? "track" : "untrack", now ? "TRACKED" : "not tracked", open.load() ? "still open" : "closed");
                    Refresh();
                    if (!open.load()) {
                        ItemHighlight::OnQuestsChanged("tracking changed");  // the item's list closed before this call ended
                    }
                });
            }
            void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

        private:
            std::uint32_t formID;
            bool          on;
        };

        // 1.3.2 (player report 2026-12-02, TESTING-MISC-TRACK.md): misc quests have two tracking layers. Each quest's
        // own active flag (Quest.SetActive below) AND the journal's "Miscellaneous" master switch, one global byte
        // (Address Library ID 406692) that the journal's ToggleShowMiscObjectives callback (ID 53173) writes. The
        // compass (ID 40511) hides every misc marker while it is 0; the game sets it to 1 itself when a new misc
        // quest starts (ID 23933). A player who unticked Miscellaneous once then saw no marker for a misc quest
        // tracked here. Other quest types have no such switch. Fix: tracking a misc quest sets it to 1, as the game
        // does. Resolved once, never fatal: the ID is looked up without REL::ID, and the address is used only if
        // the game's own callback really writes there (its 3rd instruction, `mov byte ptr [rip+X], dl`).
        constexpr std::uint64_t kMiscSwitchID = 406692;
        constexpr std::uint64_t kMiscToggleID = 53173;
        std::uint8_t*           g_miscSwitch = nullptr;

        void ResolveMiscSwitch()
        {
            std::uint64_t switchOff = 0;
            std::uint64_t toggleOff = 0;
            {
                const REL::Offset2ID ids;
                for (const auto& m : ids) {
                    if (m.id == kMiscSwitchID) {
                        switchOff = m.offset;
                    } else if (m.id == kMiscToggleID) {
                        toggleOff = m.offset;
                    }
                }
            }
            if (switchOff == 0 || toggleOff == 0) {
                logger::warn("Misc switch: Address Library ID {} or {} is missing on this game version; tracking a misc "
                             "quest will not turn the journal's Miscellaneous switch on.",
                    kMiscSwitchID, kMiscToggleID);
                return;
            }
            const auto base = REL::Module::get().base();
            const auto code = reinterpret_cast<const std::uint8_t*>(base + static_cast<std::uintptr_t>(toggleOff));
            // mov rax,[rcx+28h] (48 8B 41 28); movzx edx,byte ptr [rax+10h] (0F B6 50 10); mov [rip+rel32],dl (88 15)
            constexpr std::uint8_t kExpect[] = { 0x48, 0x8B, 0x41, 0x28, 0x0F, 0xB6, 0x50, 0x10, 0x88, 0x15 };
            if (std::memcmp(code, kExpect, sizeof(kExpect)) != 0) {
                logger::warn("Misc switch: the journal's Miscellaneous callback (SkyrimSE+{:X}) does not look as expected; "
                             "the switch is left alone.", toggleOff);
                return;
            }
            std::int32_t rel = 0;
            std::memcpy(&rel, code + 10, sizeof(rel));
            const auto target = reinterpret_cast<std::uintptr_t>(code) + 14 + static_cast<std::intptr_t>(rel);
            if (target != base + static_cast<std::uintptr_t>(switchOff)) {
                logger::warn("Misc switch: the callback writes SkyrimSE+{:X}, not ID {} (SkyrimSE+{:X}); the switch is left "
                             "alone.", target - base, kMiscSwitchID, switchOff);
                return;
            }
            g_miscSwitch = reinterpret_cast<std::uint8_t*>(target);
            logger::info("Misc switch: SkyrimSE+{:X} (checked against the journal's callback), now {}.", switchOff,
                *g_miscSwitch ? "on" : "off");
        }

        void MiscSwitchOnFor(RE::TESQuest* a_quest)
        {
            if (!a_quest || a_quest->GetType() != RE::QUEST_DATA::Type::kMiscellaneous || !g_miscSwitch) {
                return;
            }
            if (*g_miscSwitch == 0) {
                *g_miscSwitch = 1;
                logger::info("Misc switch: was off (Miscellaneous unticked in the journal); turned on so the tracked misc "
                             "quest shows on the compass.");
            }
        }

        // 1.3.2 (user 2026-12-02, after TESTING-MISC-TRACK F): unticking Miscellaneous in the vanilla journal hides every
        // misc marker while QSNO still lists those quests as tracked. Each open re-ticks it when a misc quest is tracked.
        void MiscSwitchCheckOnOpen(const Quests::Snapshot& a_snapshot)
        {
            if (!g_miscSwitch || *g_miscSwitch != 0) {
                return;
            }
            for (const auto& e : a_snapshot.entries) {
                if (e.active && !e.completed &&
                    e.type == static_cast<std::uint8_t>(RE::QUEST_DATA::Type::kMiscellaneous)) {
                    *g_miscSwitch = 1;
                    logger::info("Misc switch: was off with a misc quest tracked ({:08X}); turned back on at open.", e.formID);
                    return;
                }
            }
        }

        // "track:<8 hex digits>:<1|0>" from the page. Same engine path as the journal's own toggle: Papyrus
        // Quest.SetActive (a native function), dispatched through the VM on the main thread.
        void Track(const std::string& a_text)
        {
            std::uint32_t formID = 0;
            int           on = -1;
            if (std::sscanf(a_text.c_str(), "track:%8x:%d", &formID, &on) != 2 || (on != 0 && on != 1)) {
                logger::warn("Bad track command '{}'.", a_text);
                return;
            }
            const auto quest = RE::TESForm::LookupByID<RE::TESQuest>(formID);
            if (!quest) {
                logger::warn("Track: {:08X} is not a quest.", formID);
                return;
            }
            if (quest->IsCompleted() || !quest->IsRunning()) {
                logger::info("Track: '{}' {:08X} is completed or not running; ignored.", quest->GetFullName(), formID);
                Refresh();
                return;
            }
            const auto vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
            const auto policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
            const auto handle = policy ? policy->GetHandleForObject(RE::FormType::Quest, quest) : 0;
            if (!handle || handle == policy->EmptyHandle()) {
                logger::error("Track: no Papyrus handle for '{}' {:08X}; not changed.", quest->GetFullName(), formID);
                Refresh();
                return;
            }
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback{ new TrackDone(formID, on == 1) };
            const auto args = RE::MakeFunctionArguments(static_cast<bool>(on == 1));
            const bool sent = vm->DispatchMethodCall(handle, "Quest", "SetActive", args, callback);
            logger::info("Track: '{}' {:08X} -> {} ({}).", quest->GetFullName(), formID, on ? "track" : "untrack",
                sent ? "sent to Papyrus" : "Papyrus REFUSED the call");
            if (!sent) {
                Refresh();
            } else if (on == 1) {
                MiscSwitchOnFor(quest);
            }
        }

        void UntrackAll()
        {
            const auto snapshot = Quests::Read();
            int        sent = 0;
            for (const auto& e : snapshot.entries) {
                if (e.active) {
                    Track(std::format("track:{:08X}:0", e.formID));
                    ++sent;
                }
            }
            logger::info("Untrack all: {} quest(s) sent.", sent);
            if (sent == 0) {
                Refresh();
            }
        }

        // "map:<quest formID hex>:<instance>:<objective index>" from the page. The target is recomputed now (the
        // page's copy may be stale), the overlay closes, and on the next frame the journal's own ShowTargetOnMap
        // opens the world map centred on it, exactly as the vanilla journal's "Show on Map" does.
        void ShowOnMap(const std::string& a_text)
        {
            std::uint32_t formID = 0;
            unsigned      instance = 0;
            unsigned      index = 0;
            if (std::sscanf(a_text.c_str(), "map:%8x:%u:%u", &formID, &instance, &index) != 3 || index > 0xFFFF) {
                logger::warn("Bad map command '{}'.", a_text);
                return;
            }
            const auto quest = RE::TESForm::LookupByID<RE::TESQuest>(formID);
            const auto name = quest ? std::string(quest->GetFullName()) : std::string("?");
            const auto controls = RE::ControlMap::GetSingleton();
            if (controls && !controls->IsMenuControlsEnabled()) {
                logger::info("Show on map: '{}' {:08X} refused, menu controls are disabled right now.", name, formID);
                View::Call("qsoNotice", "The map cannot be opened right now.");
                return;
            }
            const auto target = Quests::FindMapTarget(formID, instance, static_cast<std::uint16_t>(index));
            if (!target) {
                logger::info("Show on map: '{}' {:08X} objective {} has no map target any more.", name, formID, index);
                View::Call("qsoNotice", "This objective has nothing to show on the map.");
                Refresh();
                return;
            }
            const auto ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(target);
            logger::info("Show on map: '{}' {:08X} objective {} -> reference {:08X} ({}).", name, formID, index, target,
                ref && ref->GetBaseObject() && ref->GetBaseObject()->GetName() ? ref->GetBaseObject()->GetName() : "?");
            // 0.12.0: opened from the world map, the map is still open underneath; the journal's handler then sends the
            // open map an update (recentre in place) instead of opening it.
            const auto ui = RE::UI::GetSingleton();
            const bool mapOpen = ui && ui->IsMenuOpen(RE::MapMenu::MENU_NAME);
            Close(mapOpen ? "Show on map, map already open" : "Show on map");
            View::AfterUnfocus([target, mapOpen] {
                const bool sent = Quests::ShowOnMap(target);
                logger::info("Show on map: {} for reference {:08X}.",
                    !sent   ? "FAILED (handler faulted or not AE)" :
                    mapOpen ? "open map recentred through the journal's handler" :
                              "map opened through the journal's handler",
                    target);
            });
        }

        // Three sample boxes for the Settings page's "Show test notifications": the overlay closes so they show as in
        // play, at the chosen position, size and duration.
        void TestToasts()
        {
            const auto key = Quests::JsonString(Nearby::KeyLabel());
            Close("Settings page: test notifications");
            const char* samples[] = {
                R"("kind":"arrive","head":"Here in Whiterun","quest":"Test: Hunt and Gather","line":"Bring venison to Anoriath","where":"The Drunken Huntsman")",
                R"("kind":"near","head":"Nearby · 150 m","quest":"Test: Bleak Falls Barrow","line":"Retrieve the Dragonstone","where":"Bleak Falls Barrow")",
                R"("kind":"updated","head":"Updated · here in Whiterun","quest":"Test: The Golden Claw","line":"Talk to Lucan Valerius","where":"Riverwood Trader")",
            };
            const bool boxes = Settings::Get().boxStyle != 0 || Boxes::LinesActive();
            for (const auto* s : samples) {
                if (!boxes || !Toast(std::string(s) + R"(,"key":)" + key)) {
                    RE::SendHUDMessage::ShowHUDMessage("Quest Search and Notification Overlay: test notification (vanilla style)");
                }
            }
            // 1.3.0: the two bounty boxes (a change, and a cleared bounty), so each colour preset can be checked.
            for (const auto& b : Bounty::TestBoxes()) {
                if (!boxes || !Toast(b)) {
                    RE::SendHUDMessage::ShowHUDMessage("Test: Bounty in The Rift: 1,040 gold (+1,000)");
                    break;
                }
            }
            // 0.16.0: with game notifications on, one real game line too: it goes through the game's own notification
            // call, so the hook catches it like any other line and it lands in the same stack.
            if (Boxes::LinesActive()) {
                RE::SendHUDMessage::ShowHUDMessage("Test: a game notification, caught from the game's own top-left line");
            }
            logger::info("Settings page: 5 test notifications sent ({} style){}.", boxes ? "QSO boxes" : "vanilla",
                Boxes::LinesActive() ? " + 1 game line through the capture hook" : "");
        }

        // The quests part's commands (core View handles toasts:idle, log: and settings:). Main thread.
        // 1.7.0 Thank You tab: the names and lines live in thanks.txt beside the page, so adding a name needs no DLL
        // build. Read at every request (a few hundred bytes); the page parses it. Missing file = empty text.
        void SendThanks()
        {
            std::ifstream in("Data/PrismaUI/views/QuestSearchOverlay/thanks.txt", std::ios::binary);
            std::string   text;
            if (in) {
                text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
                if (text.size() > 64 * 1024) {
                    text.resize(64 * 1024);
                }
            } else {
                logger::warn("Thank You tab: thanks.txt not found beside the page.");
            }
            View::Call("qsoThanks", Quests::JsonString(text));
        }

        // 1.9.0 (Magelight UI only): the page lost the keyboard, or never got it. Without it the overlay is of no use.
        void OnFocusLost(const std::string& a_why)
        {
            Close(std::format("{}: {}", View::HostName(), a_why).c_str());
        }

        bool OnCommand(const std::string& text)
        {
            if (itemList.load() && (text == "toasttest" || text.starts_with("map:") || text.starts_with("gamemenu:"))) {
                // 1.7.0-test9: over an item menu the map and the game's journal cannot open (the page offers none of these).
                logger::info("Item list: '{}' ignored, it does not work over an item menu.", text);
                View::Call("qsoNotice", "Not possible from here: close your items first.");
            } else if (text == "toasttest") {
                TestToasts();
            } else if (text == "close" || text.starts_with("close:")) {
                const auto why = text.size() > 6 ? text.substr(6) : std::string();
                const bool known = why == "esc" || why == "key" || why == "pad";
                Close("page asked (Esc or J outside the search box)", known ? why.c_str() : nullptr);
            } else if (text.starts_with("track:")) {
                Track(text);
            } else if (text.starts_with("pin:") || text.starts_with("hide:")) {
                Pins::Command(text);
            } else if (text.starts_with("map:")) {
                ShowOnMap(text);
            } else if (text == "untrackall") {
                UntrackAll();
            } else if (BugReport::OnCommand(text)) {
                // 1.6.0: "bugreport", "openfolder:<reports|logs|github>" (Settings > Help > Bug report)
            } else if (text == "bind:on" || text == "bind:off") {
                InputHook::SetBindWait(text == "bind:on");  // 1.7.0-test4: the page's press-to-bind waits for a key
            } else if (text == "thanks") {
                SendThanks();  // 1.7.0: the Thank You tab asks when it opens
            } else if (text == "refresh") {
                Refresh();  // 1.4.0: the page switched bShowReady on: READY needs a fresh read
            } else if (text == "gamemenu:system" || text == "gamemenu:stats") {
                // 1.1.0: the SYSTEM / GENERAL STATS entries: close, then the vanilla Journal Menu on that tab.
                const bool system = text == "gamemenu:system";
                Close(system ? "SYSTEM entry" : "GENERAL STATS entry");
                View::AfterUnfocus([system] {
                    InputHook::OpenGameMenu(system ? 2 : 1, system ? "SYSTEM entry" : "GENERAL STATS entry");
                });
            } else {
                return false;
            }
            return true;
        }
    }

    static void TellMissing();

    void Initialize()
    {
        View::SetCommandHandler(OnCommand);
        View::SetFocusLostHandler(OnFocusLost);
        View::SetHostFailedHandler(TellMissing);
        ResolveMiscSwitch();
        if (!View::Exists()) {
            logger::error("No view: J opens the game's own journal.");
        }
    }

    // 1.9.0: what the player reads when no UI mod can show the window (View::Missing has the reason).
    static std::string MissingText()
    {
        if (View::PrismaNext()) {
            return "Quest Search and Notification Overlay cannot show its window right now.\n\n" + View::Missing() +
                   "\n\nYou also have Prisma UI. Restart the game, and the overlay uses Prisma UI. Until then its key opens the game's own "
                   "journal.\n\nTo try Magelight UI again later: Settings > Display > UI mod.";
        }
        if (View::HostNumber() != 0) {  // there was one, the only one, and it failed
            return "Quest Search and Notification Overlay cannot show its window right now.\n\n" + View::Missing() +
                   "\n\nRestart the game to try again. If it keeps happening, install Prisma UI: the overlay uses it when Magelight UI "
                   "cannot be used. Until then its key opens the game's own journal.";
        }
        return "Quest Search and Notification Overlay needs Prisma UI or Magelight UI to draw its window, and neither can be "
               "used.\n\n" + View::Missing() + "\n\nInstall one of them. Until then the game's own journal and notifications are used.";
    }

    // 1.9.0: once per game session, a few seconds after the first save has loaded (over the loading screen it would be lost)
    // or after Magelight UI failed later.
    static void TellMissing()
    {
        static bool told = false;
        if (loadId == 0 || std::exchange(told, true)) {
            return;  // no save loaded yet: OnGameLoaded comes back here
        }
        std::thread([] {
            std::this_thread::sleep_for(std::chrono::seconds(3));
            SKSE::GetTaskInterface()->AddTask([] {
                if (View::CanOpen()) {
                    told = false;  // 1.9.1: the page loaded in the meantime: nothing to tell
                    return;
                }
                RE::DebugMessageBox(MissingText().c_str());
            });
        }).detach();
    }

    bool IsOpen() noexcept { return open.load(); }

    bool ItemListOpen() noexcept { return itemList.load(); }

    void OnGameLoaded()
    {
        ++loadId;
        Quests::ClearCache();
        if (!View::Exists()) {
            TellMissing();
        }
    }

    void CountBlocked(unsigned a_events) noexcept { blocked += a_events; }

    // a_item: "" = a normal opening, else the page's "item" member (OpenForItem).
    static void DoOpen(bool a_byPad, const char* a_why, const std::string& a_item)
    {
        const bool magelightFailed = View::HostNumber() == 2 && !View::CanOpen();
        if ((!View::Exists() || magelightFailed) && InputHook::GameMenuAvailable()) {
            // 1.9.0: no Prisma UI and no Magelight UI, or it cannot show the page: the key is not lost, the game's journal opens
            logger::info("No UI mod draws the overlay: opening the game's own journal instead.");
            InputHook::OpenGameMenu(0, "no UI mod");
            return;
        }
        static bool firstDump = true;
        const auto  snapshot = Quests::Read();
        Quests::DumpToLog(snapshot, firstDump);  // full rows once per session, then summary lines only
        firstDump = false;
        MiscSwitchCheckOnOpen(snapshot);

        if (!View::CanOpen()) {
            logger::warn("Overlay not ready (view {}, page loaded {}); quest list written to the log only.", View::Exists(),
                View::Ready());
            RE::SendHUDMessage::ShowHUDMessage("Quest Search and Notification Overlay: overlay not ready, see log");
            return;
        }
        if (open.load()) {
            return;
        }
        if (View::OtherViewHasFocus()) {
            logger::info("Overlay not opened: another mod's page has focus.");
            return;
        }
        blocked.store(0);
        itemList.store(!a_item.empty());
        open.store(true);  // set before Focus so no keystroke slips through between the two
        Boxes::SetPanelOpen(true);  // shows the view and holds the boxes
        if (!View::Focus()) {
            open.store(false);
            itemList.store(false);
            Boxes::SetPanelOpen(false);
            logger::error("{} refused focus; overlay closed again.", View::HostName());
            return;
        }
        // {"build":..,"journalKey":<DirectInput scan code>,"list":{"valid":..,"problem":..,"quests":[...]}}
        const auto& opt = Settings::Get();
        const auto  data = std::format(
            R"({{"build":"{}","loadId":{},"journalKey":{},"gameJournalKey":{},"options":{{"showCompleted":{},"rememberSearch":{},"maxObjectives":{}}},"settings":{},"captureHooked":{},"b612":{},"pins":{},"hidden":{},"pad":{},"gameMenu":{},"report":{},"crashNotice":{},{}"list":{}}})",
            QSO_VERSION_STRING, loadId, InputHook::CurrentJournalKey(), InputHook::GameJournalKey(), opt.showCompleted, opt.rememberSearch, opt.maxObjectives,
            Settings::PageJson(), Boxes::CaptureHooked(), Boxes::B612Present(), Pins::Json(), Pins::HiddenJson(), a_byPad,
            InputHook::GameMenuAvailable(), BugReport::PathsJson(), Quests::JsonString(BugReport::CrashNotice()), a_item,  // 1.6.0
            Quests::ToJson(snapshot));
        View::Call("qsoOpened", data);
        BugReport::OverlayShown(true);  // 1.7.0 (review S1): the click-back watch, also for a plain Alt+Tab
        logger::info("Overlay opened{} with {} quests ({} bytes of list data sent to the page).", a_byPad ? " by the gamepad" : "",
            snapshot.entries.size(), data.size());
        (void)a_why;
    }

    void Open(bool a_byPad, const char* a_why) { DoOpen(a_byPad, a_why, {}); }

    void OpenForItem(bool a_byPad, const std::string& a_item, const std::vector<std::uint32_t>& a_quests)
    {
        if (open.load() || a_quests.empty()) {
            return;
        }
        std::string ids;
        for (const auto q : a_quests) {
            ids += std::format("{}\"{:08X}\"", ids.empty() ? "" : ",", q);
        }
        logger::info("Item list: opening for '{}' ({} quest(s): {}) over {}.", a_item, a_quests.size(), ids,
            ItemHighlight::KeyMenu() ? ItemHighlight::KeyMenu() : "no item menu");
        DoOpen(a_byPad, nullptr, std::format(R"("item":{{"name":{},"quests":[{}]}},)", Quests::JsonString(a_item), ids));
    }

    void Escape()
    {
        if (!open.load() || !View::Exists()) {
            return;
        }
        View::Call("qsoEsc", "");
        logger::info("Overlay: Esc (the page steps back: Settings -> quest list -> closed).");
    }

    void Close(const char* a_reason, const char* a_why)
    {
        if (!open.load()) {
            return;
        }
        const bool wasItemList = itemList.load();
        if (wasItemList) {
            InputHook::OnItemListClosing();  // before `open` drops: the closing key must not reach the item menu
        }
        View::Call("qsoClosed", "");
        View::Unfocus();
        open.store(false);
        itemList.store(false);
        InputHook::OnOverlayClosed();  // 1.7.0-test4: press-to-bind ends; held modifiers are forgotten
        BugReport::OverlayShown(false);
        Boxes::SetPanelOpen(false);  // hidden again unless boxes are waiting (they resume once the focus menu has closed)
        logger::info("Overlay closed ({}); {} keyboard input events (down + every held frame + up + typed character, not "
                     "presses) were kept from the game and other mods while it was open.",
            a_reason, blocked.load());
        if (wasItemList) {
            ItemHighlight::OnQuestsChanged("item list closed");  // tracking, pins and hides change the marks
        }
        (void)a_why;
    }

    bool Toast(const std::string& a_fields) { return Boxes::PushQuest(a_fields); }

}

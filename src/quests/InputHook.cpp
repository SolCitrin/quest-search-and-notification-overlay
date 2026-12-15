#include "InputHook.h"
#include "Boxes.h"
#include "ItemHighlight.h"
#include "KeyScan.h"
#include "Notices.h"
#include "Overlay.h"
#include "QuestReader.h"
#include "Settings.h"
#include "View.h"
#include "SolCitrinInput.h"  // 1.6.1: shared input-hook helper (INPUT-HOOK-RULES.md R5), copied unchanged

#ifndef NOMINMAX
#    define NOMINMAX
#endif
#include <Windows.h>

#include <chrono>
#include <thread>
#include <unordered_map>

namespace QSO::InputHook
{
    namespace
    {
        // 1.6.1 (launch crash at SkyrimSE+CD8FBB, INPUT-HOOK-RULES.md R2): the hooks are written at kInputLoaded, before
        // the rest of QSNO is set up. Until main.cpp opens this gate (last thing in kDataLoaded), both thunks hand every
        // event on untouched.
        SolCitrinInput::Gate g_gate;

        // True from a swallowed J press until its release, so the held/up events of the
        // same press are swallowed too and the game never sees half a key press.
        std::atomic<bool>          g_swallowing{ false };
        std::atomic<std::uint32_t> g_interceptCount{ 0 };
        std::atomic<bool>          g_firstDispatchLogged{ false };
        std::atomic<bool>          g_lastOnMap{ false };  // where the last intercepted press happened (for the log)
        std::atomic<bool>          g_mapKeysLogged{ false };

        // The key the player has bound to the Journal action in a context. Read from the control map each time, so
        // a remapped key works (default J = 0x24). 0xFF = not bound.
        std::uint32_t JournalKeyIn(RE::ControlMap::InputContextID a_context)
        {
            const auto controlMap = RE::ControlMap::GetSingleton();
            const auto userEvents = RE::UserEvents::GetSingleton();
            if (!controlMap || !userEvents) {
                return 0xFF;
            }
            return controlMap->GetMappedKey(userEvents->journal.c_str(), RE::INPUT_DEVICE::kKeyboard, a_context);
        }

        // 0.12.0: the world map has its own "Journal" row in the control map (context kMap). Use it on the map, and
        // the gameplay key if the map row is unbound.
        std::uint32_t JournalKey(bool a_onMap)
        {
            if (a_onMap) {
                const auto mapKey = JournalKeyIn(RE::ControlMap::InputContextID::kMap);
                if (mapKey != 0xFF && mapKey != 0) {
                    return mapKey;
                }
            }
            return JournalKeyIn(RE::ControlMap::InputContextID::kGameplay);
        }

        // The key that opens the overlay: the player's Journal binding, or iHotkey when the INI de-couples them.
        std::uint32_t TriggerKey(bool a_onMap)
        {
            const auto& s = Settings::Get();
            if (s.interceptJournalKey) {
                return JournalKey(a_onMap);
            }
            return s.hotkey ? s.hotkey : 0xFF;
        }

        // The ControlMap context stack, or nullptr if it looks wrong (a layout mismatch): then J stays vanilla
        // instead of reading through a junk pointer.
        const RE::BSTArray<RE::ControlMap::InputContextID>* ContextStack()
        {
            static_assert(sizeof(RE::ControlMap) == 0x130, "build must define SKYRIM_SUPPORT_AE (AE layout)");
            const auto controlMap = RE::ControlMap::GetSingleton();
            if (!controlMap) {
                return nullptr;
            }
            const auto& stack = controlMap->contextPriorityStack;
            const auto  size = stack.size();
            if (size == 0 || size > 64 || stack.data() == nullptr) {
                static std::atomic<bool> warned{ false };
                if (size != 0 && !warned.exchange(true)) {
                    logger::error("ControlMap context stack looks invalid (size {}); J left vanilla.", size);
                }
                return nullptr;
            }
            return &stack;
        }

        // Only take over J during normal gameplay. Anywhere else (menus, console, dialogue,
        // main menu, loading) the key passes through untouched.
        bool InGameplay()
        {
            const auto ui = RE::UI::GetSingleton();
            const auto controlMap = RE::ControlMap::GetSingleton();
            const auto player = RE::PlayerCharacter::GetSingleton();
            if (!ui || !controlMap || !player || !player->Is3DLoaded()) {
                return false;
            }
            if (ui->GameIsPaused() || ui->IsMenuOpen(RE::Console::MENU_NAME) ||
                ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) || ui->IsMenuOpen(RE::MainMenu::MENU_NAME) ||
                ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME)) {
                return false;
            }
            const auto stack = ContextStack();
            return stack && stack->back() == RE::ControlMap::InputContextID::kGameplay;
        }

        // 0.12.0: the world map is open and is what takes input right now: no console, conversation, journal,
        // loading screen or other menu (another Prisma UI page included) on top of it. The map pauses the game, so
        // InGameplay() is false there. bOpenOnMap=0 turns this off.
        bool InMap()
        {
            if (!Settings::Get().openOnMap) {
                return false;
            }
            const auto ui = RE::UI::GetSingleton();
            const auto player = RE::PlayerCharacter::GetSingleton();
            if (!ui || !player || !player->Is3DLoaded() || !ui->IsMenuOpen(RE::MapMenu::MENU_NAME)) {
                return false;
            }
            if (ui->IsMenuOpen(RE::Console::MENU_NAME) || ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) ||
                ui->IsMenuOpen(RE::MainMenu::MENU_NAME) || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME) ||
                ui->IsMenuOpen(RE::JournalMenu::MENU_NAME)) {
                return false;
            }
            const auto stack = ContextStack();
            return stack && stack->back() == RE::ControlMap::InputContextID::kMap;
        }

        bool MapOpen()
        {
            const auto ui = RE::UI::GetSingleton();
            return ui && ui->IsMenuOpen(RE::MapMenu::MENU_NAME);
        }

        // ---- 1.1.0 gamepad ------------------------------------------------------------------------------------------
        // The pad's Journal button (Start by default) opens and closes the overlay. While the overlay is open, every pad
        // button and stick is kept from the game and turned into one page action (qsoPad). This works with any Prisma UI
        // version: the page never reads the pad itself. Button codes are the XInput masks (RE::BSWin32GamepadDevice::Key).
        constexpr std::uint32_t kPadUp = 0x0001, kPadDown = 0x0002, kPadLeft = 0x0004, kPadRight = 0x0008;
        constexpr std::uint32_t kPadBack = 0x0020, kPadRightThumb = 0x0080;
        constexpr std::uint32_t kPadLB = 0x0100, kPadRB = 0x0200, kPadLT = 0x0009, kPadRT = 0x000A;
        constexpr std::uint32_t kPadA = 0x1000, kPadB = 0x2000, kPadX = 0x4000, kPadY = 0x8000;
        constexpr float         kRepeatDelay = 0.4F;  // seconds held before a D-pad / trigger press repeats
        constexpr float         kRepeatEvery = 0.1F;  // seconds between repeats
        constexpr float         kStickOn = 0.5F;      // left stick: how far it must lean to count as a direction
        constexpr float         kScrollDeadzone = 0.2F;

        std::atomic<bool>          g_padSwallowing{ false };  // from a swallowed pad press (A that left the overlay) until its release
        std::atomic<std::uint32_t> g_padSwallowCode{ 0 };
        // 1.1.0 (pause fix): Start is the pad's pause menu too. A tap opens / closes the overlay, a hold of
        // kHoldForGameMenu opens the vanilla Journal Menu (Quests / General Stats / System). Decided on the release, so
        // neither the overlay nor the game sees half a press.
        constexpr auto                        kHoldForGameMenu = std::chrono::milliseconds(500);
        std::atomic<bool>                     g_startPending{ false };  // a swallowed Start press waiting for its release
        std::atomic<std::uint32_t>            g_startCode{ 0 };
        std::chrono::steady_clock::time_point g_startDownAt{};          // main thread only
        std::atomic<bool>          g_lastInputPad{ false };   // the last button event came from the gamepad
        std::atomic<bool>          g_openByPad{ false };      // the pending open came from the pad
        std::atomic<bool>          g_padMatchLogged{ false };
        std::atomic<bool>          g_pendingEventOpen{ false };  // a mod event asked to open; waiting for gameplay

        // Main-thread state of the held D-pad / trigger buttons and the sticks (the input dispatch runs on the main
        // thread).
        std::unordered_map<std::uint32_t, float> g_lastRepeat;
        int                                      g_leftDir = 0;
        std::chrono::steady_clock::time_point    g_leftNext{};
        std::chrono::steady_clock::time_point    g_rightNext{};

        std::uint32_t PadKey(const RE::BSFixedString& a_userEvent, RE::ControlMap::InputContextID a_context)
        {
            const auto controlMap = RE::ControlMap::GetSingleton();
            return controlMap ? controlMap->GetMappedKey(a_userEvent.c_str(), RE::INPUT_DEVICE::kGamepad, a_context) : 0xFF;
        }

        std::uint32_t PadKeyOr(const RE::BSFixedString& a_userEvent, RE::ControlMap::InputContextID a_context,
            std::uint32_t a_fallback)
        {
            const auto code = PadKey(a_userEvent, a_context);
            return code == 0xFF || code == 0 ? a_fallback : code;
        }

        // The pad's Journal binding in gameplay (on the map: the map row first).
        std::uint32_t PadJournal(bool a_onMap)
        {
            const auto userEvents = RE::UserEvents::GetSingleton();
            if (!userEvents) {
                return 0xFF;
            }
            if (a_onMap) {
                const auto code = PadKey(userEvents->journal, RE::ControlMap::InputContextID::kMap);
                if (code != 0xFF && code != 0) {
                    return code;
                }
            }
            return PadKey(userEvents->journal, RE::ControlMap::InputContextID::kGameplay);
        }

        // Is this pad press the player's Journal binding? Prefer the user event the game filled in from the control
        // map, so a combo such as B+Start (Wait in controller packs) is not taken; use the raw button only when the
        // game left the event name empty.
        bool IsPadJournal(const RE::ButtonEvent* a_button, bool a_onMap)
        {
            const auto userEvents = RE::UserEvents::GetSingleton();
            if (!userEvents) {
                return false;
            }
            const auto& name = a_button->QUserEvent();
            if (!name.empty()) {
                const bool match = name == userEvents->journal;
                if (match && !g_padMatchLogged.exchange(true)) {
                    logger::info("Gamepad: the Journal button (0x{:04X}) is recognised by its user event \"{}\".",
                        a_button->GetIDCode(), name.c_str());
                }
                return match;
            }
            const auto code = PadJournal(a_onMap);
            const bool match = code != 0xFF && code != 0 && a_button->GetIDCode() == code;
            if (match && !g_padMatchLogged.exchange(true)) {
                logger::info("Gamepad: the Journal button is recognised by its code 0x{:04X} (the game gave no user event).", code);
            }
            return match;
        }

        void SendPad(std::string a_action)
        {
            SKSE::GetTaskInterface()->AddTask([action = std::move(a_action)] {
                if (Overlay::IsOpen()) {
                    View::Call("qsoPad", action);
                }
            });
        }

        // ---- 1.1.0 (pause fix): the vanilla Journal Menu, opened the game's own way --------------------------------
        // Found in the 1.7.104 exe (static read, 2026-11-28):
        // - The game's Journal / Pause input handler calls OpenQuestsJournal (ID 53327; TweenMenu Overhaul calls it too)
        //   with false for a keyboard / mouse Journal press and true for everything else (the pad's Start, Esc). It
        //   sends "Journal Menu" kShow WITH a BSUIMessageData whose byte +0x20 is that flag (nothing if the journal is
        //   already open: then it closes it; nothing while an application menu is up).
        // - JournalMenu::ProcessMessage (kShow) does ALL its set-up only when the message has data: it calls the page's
        //   RestoreSavedSettings(flag ? savedTab : 0, tabsDisabled). A bare kShow (1.1.0-rc2) skipped that: no tab
        //   chosen, every tab lit, no pad focus.
        // - savedTab is the game global ID 406697 (uint32): written only by the page's RememberCurrentTabIndex callback
        //   (ID 53321) and read only there. 0 Quests, 1 General Stats, 2 System; the page clamps it.
        // So: a hold of Start = OpenQuestsJournal(true), exactly the pad's vanilla path; General Stats / System = write
        // savedTab first, then the same call, so the game itself opens on that tab.
        // rc9 (review S2): both IDs are looked up once, at kDataLoaded, without REL::ID: CommonLib's REL::ID ends the
        // game (report_and_fail) when an ID is missing from the Address Library, and nothing can catch that. A game
        // version that lacks either one gets no game-menu feature (hold Start acts as a tap; the page hides System /
        // General Stats) instead of a crash on the first press.
        constexpr std::uint64_t kOpenJournalID = 53327;  // OpenQuestsJournal(bool)
        constexpr std::uint64_t kSavedTabID = 406697;    // the journal's saved tab (uint32)
        std::uintptr_t          g_openJournalAddr = 0;
        std::uint32_t*          g_savedTabAddr = nullptr;
        std::atomic<bool>       g_gameMenuOk{ false };

        void ResolveGameMenu()
        {
            std::uint64_t openOff = 0;
            std::uint64_t tabOff = 0;
            {
                const REL::Offset2ID ids;  // every (ID, offset) the loaded Address Library has; never fatal
                for (const auto& m : ids) {
                    if (m.id == kOpenJournalID) {
                        openOff = m.offset;
                    } else if (m.id == kSavedTabID) {
                        tabOff = m.offset;
                    }
                }
            }
            if (openOff == 0 || tabOff == 0) {
                logger::warn("Game menu: Address Library ID {} or {} is missing on this game version; hold Start acts as "
                             "a tap and the System / General Stats entries are hidden.",
                    kOpenJournalID, kSavedTabID);
                return;
            }
            const auto base = REL::Module::get().base();
            g_openJournalAddr = base + static_cast<std::uintptr_t>(openOff);
            g_savedTabAddr = reinterpret_cast<std::uint32_t*>(base + static_cast<std::uintptr_t>(tabOff));
            g_gameMenuOk = true;
            logger::info("Game menu: OpenQuestsJournal at SkyrimSE+{:X}, saved tab at SkyrimSE+{:X}.", openOff, tabOff);
        }

        void GameOpenJournal(bool a_savedTab)
        {
            using func_t = void(bool);
            reinterpret_cast<func_t*>(g_openJournalAddr)(a_savedTab);
        }

        std::uint32_t* SavedJournalTab() { return g_savedTabAddr; }

        // Opens the vanilla Journal Menu the game's own way, on a_tab (1 General Stats, 2 System; -1: the saved tab, as
        // the pad's Start does). Waits until the overlay's own menu is gone and the game is back in gameplay or on the
        // map (checks every 50 ms, up to 2 s), because the game's call does nothing while another menu blocks it. Main
        // thread.
        void OpenJournal(int a_tab, const char* a_reason, int a_tries = 40)
        {
            const auto ui = RE::UI::GetSingleton();
            if (!ui || !g_gameMenuOk) {  // rc9: never call an unresolved address
                return;
            }
            if (ui->IsMenuOpen(RE::JournalMenu::MENU_NAME)) {
                logger::info("Journal Menu: already open ({}); left alone.", a_reason);  // the game's call would close it
                return;
            }
            if (Overlay::IsOpen() || !(InGameplay() || InMap())) {
                if (a_tries <= 0) {
                    logger::warn("Journal Menu not opened ({}): the game did not return to gameplay or the map within 2 s.",
                        a_reason);
                    return;
                }
                std::thread([a_tab, a_reason, a_tries] {
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                    SKSE::GetTaskInterface()->AddTask([a_tab, a_reason, a_tries] { OpenJournal(a_tab, a_reason, a_tries - 1); });
                }).detach();
                return;
            }
            static constexpr const char* names[] = { "Quests", "General Stats", "System" };
            if (a_tab >= 0 && a_tab <= 2) {
                *SavedJournalTab() = static_cast<std::uint32_t>(a_tab);
            }
            logger::info("Opening the vanilla Journal Menu the game's way ({}){}{}.", a_reason,
                a_tab >= 0 && a_tab <= 2 ? " on " : " on its saved tab", a_tab >= 0 && a_tab <= 2 ? names[a_tab] : "");
            GameOpenJournal(true);
        }

        // The Start press decided on its release: true = it was held long enough for the game menu.
        // rc9: without the game-menu functions a hold counts as a tap.
        bool StartWasHeld() { return g_gameMenuOk && std::chrono::steady_clock::now() - g_startDownAt >= kHoldForGameMenu; }

        // A press: true on the first frame; with a_repeats, again every kRepeatEvery once held kRepeatDelay.
        bool Fires(const RE::ButtonEvent* a_button, bool a_repeats)
        {
            const auto code = a_button->GetIDCode();
            if (a_button->IsDown()) {
                g_lastRepeat[code] = 0.0F;
                return true;
            }
            if (!a_repeats || !a_button->IsHeld()) {
                return false;
            }
            const float held = a_button->HeldDuration();
            float&      last = g_lastRepeat[code];
            if (held >= kRepeatDelay && held - last >= kRepeatEvery) {
                last = held;
                return true;
            }
            return false;
        }

        // A pad button while the overlay is open (the event is already kept from the game).
        void PadButton(const RE::ButtonEvent* a_button)
        {
            const auto userEvents = RE::UserEvents::GetSingleton();
            if (!userEvents) {
                return;
            }
            const auto code = a_button->GetIDCode();
            if (code == PadJournal(MapOpen()) || (g_startPending && code == g_startCode)) {
                // Start: a tap closes the overlay, a hold closes it and opens the game menu (decided on the release).
                if (a_button->IsDown()) {
                    g_startCode = code;
                    g_startDownAt = std::chrono::steady_clock::now();
                    g_startPending = true;
                } else if (g_startPending && !a_button->IsPressed()) {
                    g_startPending = false;
                    if (StartWasHeld() && !Overlay::ItemListOpen()) {  // over an item menu a hold only closes the list
                        SKSE::GetTaskInterface()->AddTask([] {
                            Overlay::Close("gamepad: Start held");
                            OpenJournal(-1, "gamepad: Start held in the overlay");
                        });
                    } else {
                        SKSE::GetTaskInterface()->AddTask([] { Overlay::Close("gamepad Journal button"); });
                    }
                }
                return;
            }
            const auto accept = PadKeyOr(userEvents->accept, RE::ControlMap::InputContextID::kMenuMode, kPadA);
            const auto cancel = PadKeyOr(userEvents->cancel, RE::ControlMap::InputContextID::kMenuMode, kPadB);
            if (code == cancel) {
                if (a_button->IsDown()) {
                    SendPad("cancel");
                }
                return;
            }
            if (code == accept) {
                if (a_button->IsDown()) {
                    // If this A leaves the overlay (a SYSTEM / GENERAL STATS entry opens the journal), its release
                    // must not reach the journal: keep the rest of this press.
                    g_padSwallowCode = code;
                    g_padSwallowing = true;
                    SendPad("accept");
                }
                return;
            }
            const char* action = nullptr;
            bool        repeats = false;
            switch (code) {
            case kPadUp: action = "up"; repeats = true; break;
            case kPadDown: action = "down"; repeats = true; break;
            case kPadLeft: action = "left"; repeats = true; break;
            case kPadRight: action = "right"; repeats = true; break;
            case kPadLT: action = "pageUp"; repeats = true; break;
            case kPadRT: action = "pageDown"; repeats = true; break;
            case kPadLB: action = "tabPrev"; break;
            case kPadRB: action = "tabNext"; break;
            case kPadX: action = "pin"; break;
            case kPadY: action = "map"; break;
            case kPadRightThumb: action = "hide"; break;
            case kPadBack: action = "settings"; break;
            default: break;
            }
            if (action && Fires(a_button, repeats)) {
                SendPad(action);
            }
        }

        // A stick while the overlay is open. Left: up/down/left/right with the same repeat as the D-pad. Right: scrolls
        // the details pane (rate-limited; the page scrolls by the amount sent).
        void PadStick(const RE::ThumbstickEvent* a_stick)
        {
            const auto now = std::chrono::steady_clock::now();
            if (a_stick->GetIDCode() == RE::ThumbstickEvent::InputType::kLeftThumbstick) {
                const float x = a_stick->xValue;
                const float y = a_stick->yValue;
                int         dir = 0;
                if (y > kStickOn) {
                    dir = 1;
                } else if (y < -kStickOn) {
                    dir = 2;
                } else if (x < -kStickOn) {
                    dir = 3;
                } else if (x > kStickOn) {
                    dir = 4;
                }
                if (dir == 0) {
                    g_leftDir = 0;
                    return;
                }
                static constexpr const char* names[] = { "", "up", "down", "left", "right" };
                if (dir != g_leftDir) {
                    g_leftDir = dir;
                    g_leftNext = now + std::chrono::milliseconds(400);
                    SendPad(names[dir]);
                } else if (now >= g_leftNext) {
                    g_leftNext = now + std::chrono::milliseconds(100);
                    SendPad(names[dir]);
                }
            } else if (a_stick->GetIDCode() == RE::ThumbstickEvent::InputType::kRightThumbstick) {
                const float y = a_stick->yValue;
                if ((y > kScrollDeadzone || y < -kScrollDeadzone) && now >= g_rightNext) {
                    g_rightNext = now + std::chrono::milliseconds(33);
                    SendPad(std::format("scroll:{}", static_cast<int>(-y * 40.0F)));
                }
            }
        }

        // 1.1.0: another mod (TweenMenu Overhaul's Quests entry, an MCM hotkey, Wheeler...) asked to open the overlay
        // with the mod event kOpenEvent. TweenMenu Overhaul closes its menu first (asynchronously), so wait until the
        // game is back in gameplay (or on the map), checking every 100 ms for up to 2 s.
        constexpr std::string_view kOpenEvent = "QSNO_OpenQuests";

        void OpenFromEvent(int a_tries)
        {
            if (Overlay::IsOpen()) {
                g_pendingEventOpen = false;
                return;
            }
            const auto ui = RE::UI::GetSingleton();
            const bool tween = ui && ui->IsMenuOpen(RE::TweenMenu::MENU_NAME);
            if (!tween && (InGameplay() || InMap())) {
                g_pendingEventOpen = false;
                logger::info("Mod event {}: opening the overlay{}.", kOpenEvent, g_lastInputPad.load() ? " (last input: gamepad)" : "");
                Overlay::Open(g_lastInputPad.load(), "code");
                return;
            }
            if (a_tries <= 0) {
                g_pendingEventOpen = false;
                logger::warn("Mod event {}: not opened, the game did not return to gameplay or the map within 2 s.", kOpenEvent);
                return;
            }
            std::thread([a_tries] {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                SKSE::GetTaskInterface()->AddTask([a_tries] { OpenFromEvent(a_tries - 1); });
            }).detach();
        }

        class ModEventSink : public RE::BSTEventSink<SKSE::ModCallbackEvent>
        {
        public:
            static ModEventSink* GetSingleton()
            {
                static ModEventSink singleton;
                return &singleton;
            }

            RE::BSEventNotifyControl ProcessEvent(const SKSE::ModCallbackEvent* a_event,
                RE::BSTEventSource<SKSE::ModCallbackEvent>*) override
            {
                if (a_event && a_event->eventName == kOpenEvent && !g_pendingEventOpen.exchange(true)) {
                    logger::info("Mod event {} received.", kOpenEvent);
                    SKSE::GetTaskInterface()->AddTask([] { OpenFromEvent(20); });
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };

        // ---- 1.3.3: the open trigger is read LATE (Sasspiria's report, 2026-12-02) ---------------------------------
        // The input hook sits outside every other input hook on purpose (main.cpp), so it sees keys before mods such as
        // SKSE Menu Framework (Outfit Distributor), IED and other ImGui windows can hold them back while the player
        // types there. Reading J there opened the overlay mid-typing. Now:
        // - The Journal binding (keyboard J, pad Start) is taken inside the game's own MenuOpenHandler::ProcessButton
        //   (ID 52249), the function vanilla J goes through (it checks the "Journal" user event and calls
        //   OpenQuestsJournal on the key-down; read from the 1.6.1170 code 2026-12-02). Whatever stops vanilla J stops
        //   the overlay too. The vtable slot differs (1.6.1170: 5, 1.7.104: 7), so it is found by the function's ID.
        //   Missing ID or slot: the 1.3.2 early read stays (logged).
        // - A custom key (iHotkey, bInterceptJournalKey=0) has no game handler: a plain input sink registered after the
        //   game's own sees it only when no mod held it back. It is no longer hidden from the game (README).
        // The early hook still owns everything while the overlay is open, and the release of a pad Start press.
        constexpr std::uint64_t kMenuOpenVtableID = 215783;  // MenuOpenHandler vtable
        constexpr std::uint64_t kMenuOpenButtonID = 52249;   // MenuOpenHandler::ProcessButton
        std::atomic<bool>       g_lateHook{ false };
        // Review fix: the key-down that opened the overlay late already reached other sinks (SKSE OnKeyDown, other
        // mods), so the rest of that press (held / up) must reach them too, or a mod sees a key that never comes up.
        // Main thread only (set and read during the input dispatch).
        std::uint32_t           g_passKey = 0xFF;
        // 1.3.3 (boxes over ImGui windows, TESTING-1.3.3-JKEY G): did this dispatch's input reach the late sink? An
        // input list that leaves our early hook non-empty but arrives empty means a mod inside us is holding the input
        // for its own window. Main thread only.
        bool                    g_lateSaw = false;
        std::atomic<bool>       g_inputHeld{ false };  // written on the main thread; the item menus' hint reads it too
        bool                    g_sinkAdded = false;  // the late sink is registered (without it, nothing is judged)

        bool MenuControlsOn()
        {
            const auto controlMap = RE::ControlMap::GetSingleton();
            return controlMap && controlMap->IsMenuControlsEnabled();
        }

        void OnJournalKeyIntercepted();

        // ---- 1.7.0 close the oldest notification box from the keyboard ------------------------------------------------
        // test3: the player sets the close key with a press-to-bind button (bKeyDismiss, iDismissKey, iDismissMod; default
        // Shift + the overlay's own key, test2's fixed Shift+J). It closes the oldest box on screen, one per press, with
        // the overlay closed. When it is a modifier + the open key it never opens the overlay, also while sprinting (Shift
        // is LoreRim's Sprint): that press is kept from the game's journal handler. Another key is taken only while a box
        // is on screen (else the game gets it as always). The modifier must be the only one held (Shift + K is not
        // Ctrl + Shift + K). Modifiers are read from the game's own input events (MENU-STYLE-GUIDE 12.4), so a key the
        // game never saw does not count. Main thread only.
        std::atomic<unsigned> g_modBits{ 0 };   // LShift 1, RShift 2, LCtrl 4, RCtrl 8, LAlt 0x10, RAlt 0x20
        std::uint32_t g_closeSwallow = 0;       // scan code of a close press (another key) still held, 0 = none

        // 0 none, 1 Shift, 2 Ctrl, 3 Alt; -1 more than one kind held
        int ModsNow()
        {
            const unsigned bits = g_modBits.load();
            const bool     shift = (bits & 0x3) != 0, ctrl = (bits & 0xC) != 0, alt = (bits & 0x30) != 0;
            const int      kinds = int(shift) + int(ctrl) + int(alt);
            return kinds == 0 ? 0 : kinds > 1 ? -1 : shift ? 1 : ctrl ? 2 : 3;
        }

        constexpr const char* kModNames[] = { "", "Shift", "Ctrl", "Alt" };

        // 1.7.0-test4: "LShift+RAlt", "none"
        std::string ModBitsText(unsigned a_bits)
        {
            constexpr const char* names[] = { "LShift", "RShift", "LCtrl", "RCtrl", "LAlt", "RAlt" };
            std::string           text;
            for (int i = 0; i < 6; ++i) {
                if (a_bits & (1u << i)) {
                    text += (text.empty() ? "" : "+");
                    text += names[i];
                }
            }
            return text.empty() ? "none" : text;
        }


        // 1.7.0-test4 (N5): a modifier's release the game never saw (Alt+Tab: the Alt up goes to the other window) left it
        // "held" for good, and the close key never matched. Held modifiers are forgotten when the game window has the
        // focus again, when the overlay closes and when a menu closes. Any thread.
        void ForgetMods(std::string_view a_why)
        {
            const unsigned was = g_modBits.exchange(0);
            if (was != 0) {
                logger::info("Held modifiers forgotten ({}): {}.", a_why, ModBitsText(was));
            }
        }

        // 1.7.0-test4: the page's press-to-bind waits for a key (Settings: Open key / close key). While it waits, every key
        // down that reaches us while the overlay is open goes to the page as qsoBindKey("<scan>,<mods>") (mods: Shift 1,
        // Ctrl 2, Alt 4), because Alt + key and Ctrl + Shift + key never reach the page (Windows sends them as system
        // keys; PrismaUI does not pass them on; Magelight UI does, and there this hook sees no key while the page is up).
        // The page keeps its own refusal rules.
        std::atomic<bool> g_bindWait{ false };

        bool IsModifierScan(std::uint32_t a_code)
        {
            return a_code == 0x2A || a_code == 0x36 || a_code == 0x1D || a_code == 0x9D || a_code == 0x38 || a_code == 0xB8;
        }

        void BindForward(std::uint32_t a_code)
        {
            const unsigned bits = g_modBits.load();
            const int      mask = ((bits & 0x3) ? 1 : 0) | ((bits & 0xC) ? 2 : 0) | ((bits & 0x30) ? 4 : 0);
            SKSE::GetTaskInterface()->AddTask([a_code, mask, bits] {
                logger::info("Press-to-bind: key 0x{:02X} with {} held sent to the page.", a_code, ModBitsText(bits));
                View::Call("qsoBindKey", std::format("{},{}", a_code, mask));
            });
        }

        // 1.7.0-test4 (N5): one log line when the close key goes down but no box closes: the modifiers held and the
        // check that failed. a_check: what failed.
        void LogCloseMiss(std::uint32_t a_key, int a_mod, const char* a_check)
        {
            logger::info("Close key {} went down but closed no box: {}. Held modifiers: {}.", InputHook::ComboName(a_key, a_mod), a_check,
                ModBitsText(g_modBits.load()));
        }

        // The close key in force where the player is (a_onMap: the open key may be the map's own Journal row): {key,
        // mod}, or {0, 0} when off or not usable (no open key, or the open key alone).
        std::pair<std::uint32_t, int> CloseComboAt(bool a_onMap)
        {
            const auto& s = Settings::Get();
            if (!s.keyDismiss) {
                return { 0, 0 };
            }
            const auto open = TriggerKey(a_onMap);
            const auto key = s.dismissKey ? s.dismissKey : open;
            const int  mod = std::clamp(s.dismissMod, 0, 3);
            if (key == 0 || key >= 0xFF || key == 0x01 || (mod == 0 && key == open)) {
                return { 0, 0 };
            }
            return { key, mod };
        }

        // a_code pressed (down) on the open key's paths: is it the close combo?
        bool IsCloseOnOpenKey(std::uint32_t a_code, bool a_onMap)
        {
            const auto [key, mod] = CloseComboAt(a_onMap);
            if (key == 0 || mod == 0 || a_code != key) {
                return false;
            }
            const int now = ModsNow();
            if (now == mod) {
                return true;
            }
            if (now != 0) {  // test4: a modifier is held, but not (only) the close key's one; a bare press just opens
                LogCloseMiss(key, mod, now < 0 ? "more than one of Shift, Ctrl, Alt held (the overlay opens)" :
                                                 "another modifier held (the overlay opens)");
            }
            return false;
        }

        const char* CloseHow(bool a_onMap)
        {
            static std::string how;  // main thread only
            const auto [key, mod] = CloseComboAt(a_onMap);
            how = InputHook::ComboName(key, mod);
            return how.c_str();
        }
        // 1.7.0-test2: the controller's dismiss is a two-button combo the player sets (Settings > Boxes, like Shift + a
        // key): hold iDismissPadHold, then press iDismissPadPress. Only the press is kept from the game (its held / up
        // rest too); the hold button already went to the game and does its own job. There is no single-button choice:
        // test1's single buttons (Back, one stick click) took a game function away (user 2026-12-10). Start is not in
        // the list (it opens this overlay and the pause menu). Ids are fixed for good (saved in the settings file).
        constexpr std::uint32_t kPadButtons[] = { 0,  // 0 None
            0x0040, 0x0080,                              // 1 LS click, 2 RS click
            0x0100, 0x0200, 0x0009, 0x000A,              // 3 LB, 4 RB, 5 LT, 6 RT
            0x0020,                                      // 7 Back
            0x1000, 0x2000, 0x4000, 0x8000,              // 8 A, 9 B, 10 X, 11 Y
            0x0001, 0x0002, 0x0004, 0x0008 };            // 12 D-pad Up, 13 Down, 14 Left, 15 Right
        constexpr const char* kPadButtonNames[] = { "None", "LS click", "RS click", "LB", "RB", "LT", "RT", "Back", "A", "B", "X",
            "Y", "D-pad Up", "D-pad Down", "D-pad Left", "D-pad Right" };
        constexpr int kPadButtonCount = static_cast<int>(std::size(kPadButtons));
        static_assert(std::size(kPadButtonNames) == std::size(kPadButtons));
        std::uint32_t g_padDismissSwallow = 0;          // XInput code of a dismiss press still held (0 = none)
        bool          g_padDown[kPadButtonCount] = {};  // which listed pad buttons are held now (from the game's events)

        int PadButtonId(std::uint32_t a_code)
        {
            for (int i = 1; i < kPadButtonCount; ++i) {
                if (kPadButtons[i] == a_code) {
                    return i;
                }
            }
            return 0;
        }

        // The combo in force: both set and different, else none (0, 0).
        std::pair<int, int> PadCombo()
        {
            const auto& s = Settings::Get();
            const int   hold = s.padHold, press = s.padPress;
            if (hold <= 0 || press <= 0 || hold >= kPadButtonCount || press >= kPadButtonCount || hold == press) {
                return { 0, 0 };
            }
            return { hold, press };
        }

        void TrackShift(RE::InputEvent* a_events)
        {
            for (auto e = a_events; e; e = e->next) {
                if (e->GetEventType() != RE::INPUT_EVENT_TYPE::kButton) {
                    continue;
                }
                const auto button = static_cast<RE::ButtonEvent*>(e);
                const auto code = button->GetIDCode();
                if (e->GetDevice() == RE::INPUT_DEVICE::kKeyboard) {
                    const unsigned bit = code == 0x2A ? 0x1 : code == 0x36 ? 0x2 : code == 0x1D ? 0x4 : code == 0x9D ? 0x8 :
                                         code == 0x38 ? 0x10 : code == 0xB8 ? 0x20 : 0;
                    if (bit) {
                        if (button->IsPressed()) {
                            g_modBits.fetch_or(bit);
                        } else {
                            g_modBits.fetch_and(~bit);
                        }
                    }
                } else if (e->GetDevice() == RE::INPUT_DEVICE::kGamepad) {
                    if (const int id = PadButtonId(code); id != 0) {
                        g_padDown[id] = button->IsPressed();
                    }
                }
            }
        }

        void DismissPressed(std::string a_how)  // a copy: the task runs later, on another thread
        {
            SKSE::GetTaskInterface()->AddTask([how = std::move(a_how)] { Boxes::DismissOldest(how.c_str()); });
        }

        struct MenuOpenProcessButton
        {
            static bool thunk(RE::MenuOpenHandler* a_this, RE::ButtonEvent* a_event)
            {
                if (!g_gate.IsOpen()) {
                    return func(a_this, a_event);  // 1.6.1: not set up yet, the game handles the key
                }
                const auto userEvents = RE::UserEvents::GetSingleton();
                if (a_event && userEvents && Settings::Get().interceptJournalKey && a_event->IsDown() &&
                    a_event->QUserEvent() == userEvents->journal && !Overlay::IsOpen() && MenuControlsOn()) {
                    const auto device = a_event->GetDevice();
                    const bool inGame = InGameplay();
                    const bool onMap = !inGame && InMap();
                    if (inGame || onMap) {
                        if (device == RE::INPUT_DEVICE::kGamepad) {
                            // Start: decided on its release (the early hook watches for it): tap = overlay, hold = game menu.
                            g_startCode = a_event->GetIDCode();
                            g_startDownAt = std::chrono::steady_clock::now();
                            g_lastOnMap = onMap;
                            g_startPending = true;
                            return true;
                        }
                        if (device == RE::INPUT_DEVICE::kKeyboard && IsCloseOnOpenKey(a_event->GetIDCode(), onMap)) {
                            DismissPressed(CloseHow(onMap));  // 1.7.0: never opens the overlay (test3: the player's close key)
                            return true;
                        }
                        if (device == RE::INPUT_DEVICE::kKeyboard) {
                            g_lastOnMap = onMap;
                            g_openByPad = false;
                            g_passKey = a_event->GetIDCode();
                            SKSE::GetTaskInterface()->AddTask(OnJournalKeyIntercepted);
                            return true;
                        }
                    }
                }
                return func(a_this, a_event);
            }
            static inline REL::Relocation<decltype(thunk)> func;
        };

        void InstallLateHook()
        {
            std::uint64_t vtOff = 0;
            std::uint64_t fnOff = 0;
            {
                const REL::Offset2ID ids;  // never fatal on a missing ID (unlike REL::ID)
                for (const auto& m : ids) {
                    if (m.id == kMenuOpenVtableID) {
                        vtOff = m.offset;
                    } else if (m.id == kMenuOpenButtonID) {
                        fnOff = m.offset;
                    }
                }
            }
            const auto base = REL::Module::get().base();
            if (vtOff == 0 || fnOff == 0) {
                logger::warn("Journal key: Address Library ID {} or {} is missing on this game version; J is read early "
                             "(as in 1.3.2), so it can open the overlay while another mod's window holds the keyboard.",
                    kMenuOpenVtableID, kMenuOpenButtonID);
                return;
            }
            const auto vtable = reinterpret_cast<const std::uintptr_t*>(base + vtOff);
            // Only the one known slot (review: a scan could match a neighbouring vtable): 5, or 7 from 1.7.99 on (two
            // virtuals were added before it; CommonLib's kAE1799AddedVFuncCount). Checked 1.6.1170: 5, 1.7.104: 7.
            const std::size_t slot = REL::Module::get().version() >= REL::Version(1, 7, 99, 0) ? 7 : 5;
            if (vtable[slot] != base + fnOff) {
                logger::warn("Journal key: MenuOpenHandler::ProcessButton (SkyrimSE+{:X}) is not in slot {} of its vtable "
                             "(SkyrimSE+{:X}) (another mod hooked it first?); J is read early, as in 1.3.2.",
                    fnOff, slot, vtOff);
                return;
            }
            // 1.6.1: written at kInputLoaded with one atomic pointer swap, the previous function stored first (R1, R5).
            auto* const entry = reinterpret_cast<std::uintptr_t*>(base + vtOff) + slot;
            if (!SolCitrinInput::WriteVfunc(entry, reinterpret_cast<const void*>(&MenuOpenProcessButton::thunk),
                    [](std::uintptr_t a_prev) { MenuOpenProcessButton::func = a_prev; })) {
                logger::warn("Journal key: could not write the MenuOpenHandler::ProcessButton slot; J is read early, as in 1.3.2.");
                return;
            }
            g_lateHook = true;
            logger::info("Journal key: read late, in the game's MenuOpenHandler::ProcessButton (vtable SkyrimSE+{:X} "
                         "slot {}); anything that keeps J from the game keeps it from the overlay too.",
                vtOff, slot);
        }

        // iHotkey (bInterceptJournalKey=0): an ordinary input sink, after the game's own and every mod's input hook.
        class HotkeySink : public RE::BSTEventSink<RE::InputEvent*>
        {
        public:
            static HotkeySink* GetSingleton()
            {
                static HotkeySink singleton;
                return &singleton;
            }

            RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_events,
                RE::BSTEventSource<RE::InputEvent*>*) override
            {
                if (a_events && *a_events) {
                    g_lateSaw = true;  // input got past every mod's input hook
                }
                const auto& s = Settings::Get();
                if (!a_events || s.interceptJournalKey || s.hotkey == 0 || Overlay::IsOpen()) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                for (auto e = *a_events; e; e = e->next) {
                    if (e->GetEventType() != RE::INPUT_EVENT_TYPE::kButton || e->GetDevice() != RE::INPUT_DEVICE::kKeyboard) {
                        continue;
                    }
                    const auto button = static_cast<RE::ButtonEvent*>(e);
                    if (button->GetIDCode() == s.hotkey && button->IsDown()) {
                        const bool inGame = InGameplay();
                        const bool onMap = !inGame && InMap();
                        if ((inGame || onMap) && IsCloseOnOpenKey(s.hotkey, onMap)) {
                            DismissPressed(CloseHow(onMap));  // 1.7.0 (test3: the player's close key on iHotkey)
                            break;
                        }
                        if (inGame || onMap) {
                            g_lastOnMap = onMap;
                            g_openByPad = false;
                            g_passKey = s.hotkey;
                            SKSE::GetTaskInterface()->AddTask(OnJournalKeyIntercepted);
                        }
                        break;
                    }
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };

        void OnJournalKeyIntercepted()
        {
            const auto n = ++g_interceptCount;
            const bool onMap = g_lastOnMap.load();
            if (g_openByPad.load()) {
                logger::info("Overlay button (gamepad 0x{:04X}, the Journal binding) tapped {} (#{}); {}.",
                    g_startCode.load(), onMap ? "on the map" : "in gameplay", n,
                    g_lateHook.load() ? "taken in the game's own Journal handler (the vanilla journal did not see it)"
                                      : "the game did not see it");
            } else if (!Settings::Get().interceptJournalKey) {
                logger::info("Overlay key (scan code 0x{:02X}, iHotkey) pressed {} (#{}); read after every mod's input "
                             "hook, so the game sees it too.",
                    TriggerKey(onMap), onMap ? "on the map" : "in gameplay", n);
            } else {
                logger::info("Overlay key (scan code 0x{:02X}, the Journal binding) pressed {} (#{}); {}.",
                    TriggerKey(onMap), onMap ? "on the map" : "in gameplay", n,
                    g_lateHook.load() ? "taken in the game's own Journal handler (the vanilla journal did not see it)"
                                      : "the game did not see it");
            }
            if (onMap && !g_mapKeysLogged.exchange(true)) {
                logger::info("Journal key rows: map 0x{:02X}, gameplay 0x{:02X} (0xFF = unbound; on the map the map row "
                             "is used, the gameplay row only if the map row is unbound).",
                    JournalKeyIn(RE::ControlMap::InputContextID::kMap), JournalKeyIn(RE::ControlMap::InputContextID::kGameplay));
            }
            // Open the overlay (it also writes the quest list to the log).
            Overlay::Open(g_openByPad.load());
        }

        // 1.7.0-test2 iDismissPadHold + iDismissPadPress: true = drop this event (the press of the combo, and its rest).
        // Gameplay and the map only; in menus both buttons do what they always did.
        bool PadDismiss(RE::ButtonEvent* a_button)
        {
            const auto code = a_button->GetIDCode();
            if (g_padDismissSwallow != 0) {
                if (code != g_padDismissSwallow) {
                    return false;
                }
                if (!a_button->IsPressed()) {
                    g_padDismissSwallow = 0;  // the release of the dismiss press
                }
                return true;
            }
            const auto [hold, press] = PadCombo();
            if (hold == 0 || !a_button->IsDown() || code != kPadButtons[press] || !g_padDown[hold] || !(InGameplay() || InMap())) {
                return false;
            }
            g_padDismissSwallow = code;
            static std::string how[kPadButtonCount][kPadButtonCount];  // "hold LB + press A" (main thread only)
            if (how[hold][press].empty()) {
                how[hold][press] = std::format("Controller hold {} + press {}", kPadButtonNames[hold], kPadButtonNames[press]);
            }
            DismissPressed(how[hold][press].c_str());
            return true;
        }

        // ---- 1.7.0-test9: the open key on a marked item (inventory, container, barter) ------------------------------
        // The key is compared by its code (the "Journal" user event is missing at a merchant, with the pad in use and for a
        // custom key), and the press is taken here, before the game sees it: in the inventory the game opens its own journal
        // on the press, Start included. On a row without a mark, with marks Off, while SkyUI's search takes the typing, or
        // while something else is on top, nothing is taken and the key does what it always did.
        // Presses that belong to the list: the one that opened it (true) and every key pressed while it is open (false).
        // Their held / released rest never reaches the item menu or the game, also when the list closed in between.
        // Input thread only.
        std::unordered_map<std::uint32_t, bool> g_listHeld;
        constexpr std::uint32_t                 kPadId = 0x10000;  // added to a pad button's code
        // The page can ask to close before the game's own copy of that key press arrives here. For a moment after the list
        // closed, Esc or the open key going down is that copy, unless it was already seen.
        std::atomic<std::uint64_t> g_listGraceUntil{ 0 };  // GetTickCount64
        std::atomic<std::uint32_t> g_listGraceSeen{ 0 };
        std::atomic<std::uint32_t> g_listLastDown{ 0 };
        std::atomic<std::uint64_t> g_listLastDownAt{ 0 };

        std::uint32_t ListKeyId(const RE::ButtonEvent* a_button)
        {
            return a_button->GetIDCode() + (a_button->GetDevice() == RE::INPUT_DEVICE::kGamepad ? kPadId : 0);
        }

        // What keeps the open key from opening a list, whatever is under the cursor (nullptr = nothing). The button hint in
        // the item menus asks the same question (1.7.0-test10), so hint and key agree.
        const char* ListKeyStop()
        {
            const auto ui = RE::UI::GetSingleton();
            const auto controlMap = RE::ControlMap::GetSingleton();
            if (!ui || !controlMap) {
                return "no menus";
            }
            if (controlMap->textEntryCount > 0) {
                return "typing in a text field";
            }
            for (const std::string_view name : { RE::Console::MENU_NAME, RE::MessageBoxMenu::MENU_NAME, RE::BookMenu::MENU_NAME,
                     RE::JournalMenu::MENU_NAME, RE::LoadingMenu::MENU_NAME }) {
                if (ui->IsMenuOpen(name)) {
                    return "another menu is on top";
                }
            }
            if (g_inputHeld || SolCitrinInput::OwnedByOther("QSNO") || ui->IsMenuOpen("PrismaUI_FocusMenu") ||
                ui->IsMenuOpen("MagelightFocus")) {
                return "another mod's window has the input";
            }
            // 1.9.0: Magelight UI may have given up on a page that did load (then the key is the game's, as everywhere else)
            return !View::Ready() ? "the page is not loaded" : !View::CanOpen() ? "the UI mod cannot show the page" : nullptr;
        }

        // Why the open key is left to the game right now (nullptr = it opens the list); a_form: the marked item.
        const char* ListKeyRefusal(std::uint32_t a_code, bool a_pad, std::uint32_t& a_form)
        {
            if (const auto* why = ListKeyStop()) {
                return why;
            }
            if (const auto [key, mod] = CloseComboAt(false); !a_pad && mod != 0 && a_code == key && ModsNow() == mod) {
                return "that is the close key";
            }
            a_form = ItemHighlight::MarkedUnderCursor();
            return a_form ? nullptr : "no marked item under the cursor";
        }

        // The key / controller button that opens an item's list, 0 = none.
        std::uint32_t ListKey(bool a_pad)
        {
            const auto key = !a_pad ? TriggerKey(false) : Settings::Get().interceptJournalKey ? PadJournal(false) : 0xFFu;
            return key == 0xFF ? 0 : key;
        }

        // A press (down) with the overlay closed: true = taken, the item's list opens.
        bool TakeListKey(const RE::ButtonEvent* a_button, bool a_pad)
        {
            const auto code = a_button->GetIDCode();
            const auto key = ListKey(a_pad);
            if (key == 0 || code != key) {
                return false;
            }
            const auto* menu = ItemHighlight::KeyMenu();
            if (!menu) {
                return false;
            }
            std::uint32_t form = 0;
            const auto*   why = ListKeyRefusal(code, a_pad, form);
            if (why) {
                return false;
            }
            ItemHighlight::OpenList(form, a_pad);
            return true;
        }

        bool IsLateCloseKey(std::uint32_t a_id)
        {
            return GetTickCount64() < g_listGraceUntil.load() && a_id != g_listGraceSeen.load() && (a_id == 0x01 || a_id == TriggerKey(false));
        }

        // Every key and pad button event comes here first. True = it belongs to an item's list: keep it from everyone.
        bool ListKeyEvent(const RE::ButtonEvent* a_button, bool a_overlayOpen)
        {
            const bool pad = a_button->GetDevice() == RE::INPUT_DEVICE::kGamepad;
            const auto id = ListKeyId(a_button);
            if (a_button->IsDown()) {
                g_listHeld.erase(id);  // a release that was never seen
                if (a_overlayOpen) {
                    if (Overlay::ItemListOpen()) {
                        g_listHeld[id] = false;
                        g_listLastDown = id;
                        g_listLastDownAt = GetTickCount64();
                    }
                    return false;  // the overlay's own handling below
                }
                if (IsLateCloseKey(id)) {
                    logger::info("Item list: the key that closed it (0x{:02X}) arrived after the close; kept from the item menu.", id);
                } else if (!TakeListKey(a_button, pad)) {
                    return false;
                }
                g_listHeld[id] = true;
                return true;
            }
            const auto it = g_listHeld.find(id);
            if (it == g_listHeld.end()) {
                return false;
            }
            const bool mine = it->second || !a_overlayOpen;
            if (!a_button->IsPressed()) {
                g_listHeld.erase(it);
            }
            return mine;
        }

        // Unlinks events the game must not see. Returns true if an intercept happened.
        bool FilterEvents(RE::InputEvent** a_events)
        {
            bool       intercepted = false;
            const bool overlayOpen = Overlay::IsOpen();
            // 1.3.3: with the late hook, keys that OPEN the overlay are read late (see InstallLateHook); here only the
            // early fallback (no late hook) reads them. A custom key (iHotkey) is always read late (HotkeySink).
            const bool late = g_lateHook.load();
            const bool earlyKeys = !late && Settings::Get().interceptJournalKey;
            const auto gameKey = earlyKeys ? TriggerKey(false) : 0xFFu;
            const auto mapKey = earlyKeys && Settings::Get().openOnMap ? TriggerKey(true) : 0xFFu;
            const bool padOpens = Settings::Get().interceptJournalKey;  // the pad's Journal button follows the same switch
            const bool dismissPad = PadCombo().first != 0;  // 1.7.0-test2 iDismissPadHold + iDismissPadPress
            // 1.7.0-test3: a close key that is not the open key (the open key's own paths take Shift + it and the like)
            const auto closeOther = [](bool a_onMap) {
                const auto c = CloseComboAt(a_onMap);
                return c.first != TriggerKey(a_onMap) ? c : std::pair<std::uint32_t, int>{ 0, 0 };
            };
            const bool closeKeys = closeOther(false).first != 0 || closeOther(true).first != 0;
            if (!overlayOpen && gameKey == 0xFF && mapKey == 0xFF && !padOpens && !g_padSwallowing && !g_startPending &&
                !dismissPad && g_padDismissSwallow == 0 && !closeKeys && g_closeSwallow == 0 && g_listHeld.empty() &&
                Settings::ItemHighlightMode() == 0) {
                return false;
            }
            unsigned   blockedNow = 0;

            RE::InputEvent* prev = nullptr;
            RE::InputEvent* event = *a_events;
            while (event) {
                RE::InputEvent* const next = event->next;
                bool                  drop = false;
                const auto            type = event->GetEventType();
                if (type == RE::INPUT_EVENT_TYPE::kButton) {
                    const bool pad = event->GetDevice() == RE::INPUT_DEVICE::kGamepad;
                    if (g_lastInputPad.exchange(pad) != pad && Boxes::AnyOnScreen()) {
                        SKSE::GetTaskInterface()->AddTask([] { Boxes::CloseKeyChanged(); });  // 1.9.0: the key card
                    }
                }

                if (type == RE::INPUT_EVENT_TYPE::kButton &&
                    (event->GetDevice() == RE::INPUT_DEVICE::kKeyboard || event->GetDevice() == RE::INPUT_DEVICE::kGamepad) &&
                    ListKeyEvent(static_cast<RE::ButtonEvent*>(event), overlayOpen)) {
                    drop = true;  // 1.7.0-test9: the open key on a marked item, or the rest of a press in that item's list
                    if (overlayOpen) {
                        ++blockedNow;
                    }
                } else if (overlayOpen && type == RE::INPUT_EVENT_TYPE::kButton && event->GetDevice() == RE::INPUT_DEVICE::kGamepad) {
                    // 1.1.0: pad buttons are the overlay's while it is open.
                    drop = true;
                    ++blockedNow;
                    const auto button = static_cast<RE::ButtonEvent*>(event);
                    if (g_padSwallowing && button->GetIDCode() == g_padSwallowCode && !button->IsDown()) {
                        if (!button->IsPressed()) {
                            g_padSwallowing = false;  // the release of the press that opened the overlay
                        }
                    } else {
                        PadButton(button);
                    }
                } else if (overlayOpen && type == RE::INPUT_EVENT_TYPE::kThumbstick) {
                    drop = true;
                    ++blockedNow;
                    PadStick(static_cast<RE::ThumbstickEvent*>(event));
                } else if (!overlayOpen && g_padSwallowing && type == RE::INPUT_EVENT_TYPE::kButton &&
                           event->GetDevice() == RE::INPUT_DEVICE::kGamepad &&
                           static_cast<RE::ButtonEvent*>(event)->GetIDCode() == g_padSwallowCode &&
                           !static_cast<RE::ButtonEvent*>(event)->IsDown()) {
                    // rc9 (review S3): the held / released rest of a pad press the overlay used (the A that opened
                    // System / General Stats) is kept from the game whatever bInterceptJournalKey says.
                    drop = true;
                    if (!static_cast<RE::ButtonEvent*>(event)->IsPressed()) {
                        g_padSwallowing = false;
                    }
                } else if (!overlayOpen && type == RE::INPUT_EVENT_TYPE::kButton && event->GetDevice() == RE::INPUT_DEVICE::kGamepad &&
                           PadDismiss(static_cast<RE::ButtonEvent*>(event))) {
                    drop = true;  // 1.7.0: the dismiss press (and its rest) is kept from the game
                } else if (!overlayOpen && padOpens && type == RE::INPUT_EVENT_TYPE::kButton &&
                           event->GetDevice() == RE::INPUT_DEVICE::kGamepad) {
                    // 1.1.0: the pad's Journal button (Start) in gameplay and on the map: a tap opens the overlay, a
                    // hold opens the vanilla Journal Menu (the pad's pause menu). The whole press is kept from the
                    // game and decided on its release.
                    const auto button = static_cast<RE::ButtonEvent*>(event);
                    if (button->IsDown() && late) {
                        // 1.3.3: the down is taken late (MenuOpenProcessButton); only its release is decided here.
                    } else if (button->IsDown()) {
                        const bool inGame = InGameplay();
                        const bool onMap = !inGame && InMap();
                        if ((inGame || onMap) && IsPadJournal(button, onMap)) {
                            g_startCode = button->GetIDCode();
                            g_startDownAt = std::chrono::steady_clock::now();
                            g_startPending = true;
                            drop = true;
                        }
                    } else if (g_startPending && button->GetIDCode() == g_startCode) {
                        // held or released part of the Start press. Late mode: the down reached other sinks, so the
                        // rest passes too (review fix); the game's journal handler ignores all but a down.
                        drop = !late;
                        if (!button->IsPressed()) {
                            g_startPending = false;
                            const bool inGame = InGameplay();
                            const bool onMap = !inGame && InMap();
                            if (inGame || onMap) {
                                if (StartWasHeld()) {
                                    SKSE::GetTaskInterface()->AddTask(
                                        [] { OpenJournal(-1, "gamepad: Start held"); });
                                } else {
                                    g_lastOnMap = onMap;
                                    g_openByPad = true;
                                    intercepted = true;
                                }
                            }
                        }
                    }
                } else if (overlayOpen) {
                    // While the overlay is open, no keyboard event reaches the game, SKSE's Papyrus
                    // key events or any mod hooked inside us. The page still gets typing via its host's window hook.
                    // Mouse events pass: the host drives its cursor from them.
                    if (type == RE::INPUT_EVENT_TYPE::kChar ||
                        (type == RE::INPUT_EVENT_TYPE::kButton && event->GetDevice() == RE::INPUT_DEVICE::kKeyboard)) {
                        drop = true;
                        if (type == RE::INPUT_EVENT_TYPE::kButton && g_passKey != 0xFF &&
                            static_cast<RE::ButtonEvent*>(event)->GetIDCode() == g_passKey &&
                            !static_cast<RE::ButtonEvent*>(event)->IsDown()) {
                            // 1.3.3 review fix: the held / up rest of the late-read press that opened the overlay.
                            drop = false;
                            if (!static_cast<RE::ButtonEvent*>(event)->IsPressed()) {
                                g_passKey = 0xFF;
                            }
                        } else {
                            ++blockedNow;
                            if (type == RE::INPUT_EVENT_TYPE::kButton &&
                                static_cast<RE::ButtonEvent*>(event)->GetIDCode() == g_passKey) {
                                g_passKey = 0xFF;  // a new press of that key inside the overlay is the overlay's
                            }
                        }
                        if (type == RE::INPUT_EVENT_TYPE::kButton) {
                            const auto button = static_cast<RE::ButtonEvent*>(event);
                            if (button->GetIDCode() == 0x01 && button->IsDown()) {  // Esc
                                SKSE::GetTaskInterface()->AddTask([] { Overlay::Escape(); });  // 1.5.0 R2 (B8): one step back
                            } else if (g_bindWait.load() && button->IsDown() && !IsModifierScan(button->GetIDCode())) {
                                BindForward(button->GetIDCode());  // 1.7.0-test4: the page's press-to-bind waits
                            }
                        }
                    }
                } else if (event->GetEventType() == RE::INPUT_EVENT_TYPE::kButton &&
                    event->GetDevice() == RE::INPUT_DEVICE::kKeyboard && g_closeSwallow != 0 &&
                    static_cast<RE::ButtonEvent*>(event)->GetIDCode() == g_closeSwallow &&
                    !static_cast<RE::ButtonEvent*>(event)->IsDown()) {
                    drop = true;  // 1.7.0-test3: the held / up rest of a close press on another key
                    if (!static_cast<RE::ButtonEvent*>(event)->IsPressed()) {
                        g_closeSwallow = 0;
                    }
                } else if (closeKeys && event->GetEventType() == RE::INPUT_EVENT_TYPE::kButton &&
                           event->GetDevice() == RE::INPUT_DEVICE::kKeyboard && static_cast<RE::ButtonEvent*>(event)->IsDown() &&
                           [&] {
                               const auto code = static_cast<RE::ButtonEvent*>(event)->GetIDCode();
                               const bool inGame = InGameplay();
                               const bool onMap = !inGame && InMap();
                               const auto [key, mod] = closeOther(onMap);
                               if (key == 0 || code != key) {
                                   return false;
                               }
                               const int   now = ModsNow();
                               const char* miss = now != mod ? (now < 0 ? "more than one of Shift, Ctrl, Alt held" :
                                                                now == 0 ? "no modifier held" : "another modifier held") :
                                                  !(inGame || onMap)     ? "not in gameplay or on the map" :
                                                  !Boxes::AnyOnScreen()  ? "no box on screen (the game gets the key)" :
                                                                           nullptr;
                               if (miss && now != 0) {  // test4: a bare press is just the game's key; 1.9.0: also for a close key without Shift, Ctrl or Alt
                                   LogCloseMiss(key, mod, miss);
                               }
                               return miss == nullptr;
                           }()) {
                    // 1.7.0-test3: the close key on another key than the open key, with a box on screen: the whole press
                    // is kept from the game (with no box on screen the game gets it as always)
                    g_closeSwallow = static_cast<RE::ButtonEvent*>(event)->GetIDCode();
                    drop = true;
                    DismissPressed(CloseHow(MapOpen()));
                } else if (event->GetEventType() == RE::INPUT_EVENT_TYPE::kButton &&
                    event->GetDevice() == RE::INPUT_DEVICE::kKeyboard) {
                    const auto button = static_cast<RE::ButtonEvent*>(event);
                    const auto code = button->GetIDCode();
                    if (code != 0xFF && (code == gameKey || code == mapKey)) {
                        if (button->IsDown()) {
                            const bool inGame = code == gameKey && InGameplay();
                            const bool onMap = !inGame && code == mapKey && InMap();
                            if ((inGame || onMap) && IsCloseOnOpenKey(code, onMap)) {
                                g_swallowing = true;  // 1.7.0: the whole press is kept from the game
                                drop = true;
                                DismissPressed(CloseHow(onMap));
                            } else if (inGame || onMap) {
                                g_lastOnMap = onMap;
                                g_openByPad = false;
                                g_swallowing = true;
                                drop = true;
                                intercepted = true;
                            }
                        } else if (g_swallowing) {
                            drop = true;  // held or released part of a swallowed press
                            if (!button->IsPressed()) {
                                g_swallowing = false;
                            }
                        }
                    }
                }

                if (drop) {
                    if (prev) {
                        prev->next = next;
                    } else {
                        *a_events = next;
                    }
                } else {
                    prev = event;
                }
                event = next;
            }
            if (blockedNow != 0) {
                Overlay::CountBlocked(blockedNow);
            }
            return intercepted;
        }

        bool GameHasFocus()
        {
            const auto window = GetForegroundWindow();
            if (!window) {
                return false;  // nothing in front (e.g. during Alt+Tab): not the game
            }
            DWORD process = 0;
            GetWindowThreadProcessId(window, &process);
            return process == GetCurrentProcessId();
        }

        struct DispatchInputEvent
        {
            static void thunk(RE::BSTEventSource<RE::InputEvent*>* a_dispatcher, RE::InputEvent** a_events)
            {
                if (!g_firstDispatchLogged.exchange(true)) {
                    logger::info("Input dispatch hook is live (first call seen{}).",
                        g_gate.IsOpen() ? "" : "; every key passes through until QSNO is ready");
                }
                if (!g_gate.IsOpen()) {
                    func(a_dispatcher, a_events);  // 1.6.1 R2: untouched until kDataLoaded set-up is done
                    return;
                }
                {
                    // 1.7.0-test4 (N5): the game window has the focus again (or the game did not poll input for over a
                    // second, e.g. it paused in the background): modifiers held before may have been released elsewhere.
                    static bool wasFront = true;
                    static auto lastCall = std::chrono::steady_clock::now();
                    const auto  now = std::chrono::steady_clock::now();
                    const bool  front = GameHasFocus();
                    if (front && (!wasFront || now - lastCall > std::chrono::seconds(1))) {
                        ForgetMods(!wasFront ? "the game window has the focus again" : "no input for over a second");
                    }
                    wasFront = front;
                    lastCall = now;
                }
                if (a_events && *a_events) {
                    TrackShift(*a_events);  // 1.7.0: Shift / Ctrl / Alt for the close key, the pad's close combo
                }
                if (a_events && *a_events && FilterEvents(a_events)) {
                    // Runs on the main thread already, but defer UI work until after dispatch.
                    SKSE::GetTaskInterface()->AddTask(OnJournalKeyIntercepted);
                }
                // 1.3.3: ANY input left after our own filter counts (jkey4; jkey3 counted only mouse / stick / typed
                // characters and missed a window opened by a key with the mouse kept still, H2). A mod that eats one
                // hotkey looks like a hold too, but only until the next input reaches the game: a box waits a moment,
                // it is never dropped.
                const bool steady = g_sinkAdded && a_events && *a_events && !Overlay::IsOpen();
                g_lateSaw = false;
                func(a_dispatcher, a_events);
                if (steady || (g_inputHeld && g_lateSaw)) {
                    const bool heldNow = !g_lateSaw;
                    if (heldNow != g_inputHeld) {
                        g_inputHeld = heldNow;
                        // 1.7.0-test12: as a task, like every other call that changes the box stack (it was called here
                        // directly, on the input thread, while a task could be changing the same lists)
                        SKSE::GetTaskInterface()->AddTask([heldNow] { Boxes::SetInputHeldElsewhere(heldNow); });
                    }
                }
            }
            static inline REL::Relocation<decltype(thunk)> func;
        };

        // Logs Journal Menu opening/closing, so the test log shows whether Esc still opens it
        // and J no longer does.
        class MenuWatcher : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
        {
        public:
            static MenuWatcher* GetSingleton()
            {
                static MenuWatcher singleton;
                return &singleton;
            }

            RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event,
                RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
            {
                // 1.7.0-test4 (N5): a menu closed: held modifiers are forgotten (their release may have gone to the menu or
                // another window). Not for menus that open and close on their own during play.
                if (a_event && !a_event->opening && a_event->menuName != RE::HUDMenu::MENU_NAME &&
                    a_event->menuName != RE::FaderMenu::MENU_NAME && a_event->menuName != RE::CursorMenu::MENU_NAME) {
                    ForgetMods(std::format("{} closed", a_event->menuName.c_str()));
                }
                if (a_event && a_event->opening && a_event->menuName == RE::MainMenu::MENU_NAME) {
                    Notices::OnMainMenu();  // 1.7.0-test10: no game is loaded: QSNO_ShowNotice says no
                }
                if (a_event && a_event->menuName == RE::JournalMenu::MENU_NAME) {
                    logger::info("Journal Menu {}.", a_event->opening ? "opened" : "closed");
                } else if (a_event && a_event->menuName == RE::MapMenu::MENU_NAME) {
                    logger::info("Map Menu {}{}.", a_event->opening ? "opened" : "closed",
                        Overlay::IsOpen() ? " (the overlay is open)" : "");
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };
    }

    bool Install()
    {
        REL::Relocation<std::uintptr_t> target{ RELOCATION_ID(67315, 68617), REL::Relocate(0x7B, 0x7B) };
        const auto opcode = *reinterpret_cast<const std::uint8_t*>(target.address());
        if (opcode != 0xE8) {
            logger::critical("Input dispatch site {:X} holds opcode {:02X}, not a CALL (E8). "
                             "Hook NOT installed; J behaves as vanilla.",
                target.address() - REL::Module::get().base(), opcode);
            return false;
        }

        // 1.6.1 (R1, R5): written at kInputLoaded, before the main menu, while nothing runs this call yet; and with the
        // shared atomic write (previous target stored first, then one atomic store), as a second safety net.
        const char* how = "";
        if (!SolCitrinInput::WriteCall5(target.address(), reinterpret_cast<const void*>(&DispatchInputEvent::thunk),
                SKSE::GetTrampoline().allocate(14), [](std::uintptr_t a_prev) { DispatchInputEvent::func = a_prev; }, &how)) {
            logger::critical("Input dispatch hook NOT installed at SkyrimSE+{:X} ({}); J behaves as vanilla.",
                target.address() - REL::Module::get().base(), how);
            return false;
        }
        logger::info("Input dispatch hook installed at SkyrimSE+{:X} at kInputLoaded ({}); previous target SkyrimSE+{:X} "
                     "(a different value from the vanilla one means another mod hooked first and we chain to it).",
            target.address() - REL::Module::get().base(), how,
            DispatchInputEvent::func.address() - REL::Module::get().base());
        InstallLateHook();  // 1.3.3: needs the early hook (it decides the pad Start release)
        return true;
    }

    void RegisterMenuWatcher()
    {
        ResolveGameMenu();  // rc9: the game-menu addresses, checked once
        if (const auto ui = RE::UI::GetSingleton()) {
            ui->AddEventSink<RE::MenuOpenCloseEvent>(MenuWatcher::GetSingleton());
        }
        // 1.1.0: other mods (TweenMenu Overhaul's Quests entry and anyone else) open the overlay with a mod event.
        if (const auto modEvents = SKSE::GetModCallbackEventSource()) {
            modEvents->AddEventSink(ModEventSink::GetSingleton());
            logger::info("Listening for the mod event {} (opens the overlay).", kOpenEvent);
        }
        // 1.3.3: the custom key (iHotkey) is read by an input sink, after every mod's input hook.
        if (const auto input = RE::BSInputDeviceManager::GetSingleton()) {
            input->AddEventSink(HotkeySink::GetSingleton());
            g_sinkAdded = true;  // also tells when another mod's window holds the input (boxes wait)
            if (!Settings::Get().interceptJournalKey) {
                logger::info("Custom overlay key 0x{:02X} (iHotkey): read after every mod's input hook; the game sees it too.",
                    Settings::Get().hotkey);
            }
        }
    }

    std::uint32_t CurrentJournalKey() { return TriggerKey(Settings::Get().openOnMap && MapOpen()); }

    std::uint32_t OverlayKey() { return TriggerKey(false); }

    std::uint32_t GameJournalKey() { return JournalKey(false); }

    std::pair<std::uint32_t, int> CloseCombo() { return CloseComboAt(false); }

    std::string CloseKeyText(bool a_onMap)
    {
        if (a_onMap && !Settings::Get().openOnMap) {
            return {};  // no key of ours works on the map then (InMap)
        }
        if (g_lastInputPad.load()) {
            const auto [hold, press] = PadCombo();
            return hold == 0 ? std::string() : std::format("{} + {}", kPadButtonNames[hold], kPadButtonNames[press]);
        }
        const auto [key, mod] = CloseComboAt(a_onMap);
        return key == 0 ? std::string() : ComboName(key, mod);
    }

    void SetBindWait(bool a_on)
    {
        if (g_bindWait.exchange(a_on) != a_on) {
            logger::info("Press-to-bind {}: {}.", a_on ? "waits for a key" : "ended",
                a_on ? "every key down goes to the page until it is done" : "keys go to the page as usual");
        }
    }

    const char* ListKeyBlocked() { return ListKeyStop(); }

    std::uint32_t ListKeyIcon(bool a_pad)
    {
        const auto key = ListKey(a_pad);
        if (!a_pad || key == 0) {
            return key < 0x100 ? key : 0;
        }
        const auto code = SKSE::InputMap::GamepadMaskToKeycode(key);
        return code < SKSE::InputMap::kMaxMacros ? code : 0;
    }

    void OnItemListClosing()
    {
        const auto now = GetTickCount64();
        g_listGraceSeen = now - g_listLastDownAt.load() < 1500 ? g_listLastDown.load() : 0;
        g_listGraceUntil = now + 300;
    }

    void OnOverlayClosed()
    {
        SetBindWait(false);
        ForgetMods("the overlay closed");
    }

    std::string HeldModsText() { return ModBitsText(g_modBits.load()); }

    int CloseComboCode()
    {
        const auto [key, mod] = CloseComboAt(false);
        return key == 0 ? 0 : mod * 0x100 + static_cast<int>(key);
    }

    std::string BindRefusal(bool a_open, std::uint32_t a_key, int a_mod)
    {
        const auto& s = Settings::Get();
        if (a_key == 0x01) {
            return "esc";  // Esc cancels the binding
        }
        if (a_key == 0x2A || a_key == 0x36 || a_key == 0x1D || a_key == 0x9D || a_key == 0x38 || a_key == 0xB8) {
            return "modifier";  // Shift / Ctrl / Alt alone: the page waits for the key
        }
        if (a_open) {
            // the overlay's own keys (Enter, Tab, Backspace, the arrows, PgUp / PgDn / Home / End) would close it
            constexpr std::uint32_t menuKeys[] = { 0x1C, 0x9C, 0x0F, 0x0E, 0xC8, 0xD0, 0xCB, 0xCD, 0xC9, 0xD1, 0xC7, 0xCF };
            if (std::ranges::find(menuKeys, a_key) != std::end(menuKeys)) {
                return "menu-key";
            }
            if (a_key == JournalKey(false)) {
                return "game-journal";  // the game would open its journal too: "Match vanilla keybind" On does this right
            }
            if (s.keyDismiss && s.dismissKey == a_key && s.dismissMod == 0) {
                return "close-key";
            }
            return {};
        }
        const auto open = TriggerKey(false);
        if (a_mod == 0 && a_key == open) {
            return "open-alone";
        }
        return {};
    }

    std::string ComboName(std::uint32_t a_key, int a_mod)
    {
        if (a_key == 0) {
            return "Off";
        }
        const auto key = KeyScan::KeyName(a_key);
        return a_mod >= 1 && a_mod <= 3 ? std::string(kModNames[a_mod]) + " + " + key : key;
    }

    void OpenGameMenu(int a_tab, const char* a_reason) { OpenJournal(a_tab, a_reason); }

    bool GameMenuAvailable() { return g_gameMenuOk.load(); }

    void SetReady()
    {
        g_gate.Open();
        logger::info("Input: QSNO is set up; keys are read from now on.");
    }
}

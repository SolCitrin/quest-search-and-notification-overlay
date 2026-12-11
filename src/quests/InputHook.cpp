#include "InputHook.h"
#include "Boxes.h"
#include "Overlay.h"
#include "QuestReader.h"
#include "Settings.h"
#include "View.h"
#include "SolCitrinInput.h"  // 1.6.1: shared input-hook helper (INPUT-HOOK-RULES.md R5), copied unchanged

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
                    if (StartWasHeld()) {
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
        bool                    g_inputHeld = false;
        bool                    g_sinkAdded = false;  // the late sink is registered (without it, nothing is judged)

        bool MenuControlsOn()
        {
            const auto controlMap = RE::ControlMap::GetSingleton();
            return controlMap && controlMap->IsMenuControlsEnabled();
        }

        void OnJournalKeyIntercepted();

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
            if (!overlayOpen && gameKey == 0xFF && mapKey == 0xFF && !padOpens && !g_padSwallowing && !g_startPending) {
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
                    g_lastInputPad = event->GetDevice() == RE::INPUT_DEVICE::kGamepad;
                }

                if (overlayOpen && type == RE::INPUT_EVENT_TYPE::kButton && event->GetDevice() == RE::INPUT_DEVICE::kGamepad) {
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
                    // key events or any mod hooked inside us. The page still gets typing via PrismaUI's window hook.
                    // Mouse events pass: PrismaUI drives its cursor from them.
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
                            }
                        }
                    }
                } else if (event->GetEventType() == RE::INPUT_EVENT_TYPE::kButton &&
                    event->GetDevice() == RE::INPUT_DEVICE::kKeyboard) {
                    const auto button = static_cast<RE::ButtonEvent*>(event);
                    const auto code = button->GetIDCode();
                    if (code != 0xFF && (code == gameKey || code == mapKey)) {
                        if (button->IsDown()) {
                            const bool inGame = code == gameKey && InGameplay();
                            const bool onMap = !inGame && code == mapKey && InMap();
                            if (inGame || onMap) {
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
                        Boxes::SetOtherModHoldsInput(heldNow);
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

    void OpenGameMenu(int a_tab, const char* a_reason) { OpenJournal(a_tab, a_reason); }

    bool GameMenuAvailable() { return g_gameMenuOk.load(); }

    void SetReady()
    {
        g_gate.Open();
        logger::info("Input: QSNO is set up; keys are read from now on.");
    }
}

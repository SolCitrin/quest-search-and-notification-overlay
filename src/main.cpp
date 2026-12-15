// Quest Search and Notification Overlay (QSNO), 0.16.0: Quest Search Overlay + the merged HUD Notification Replacer.
// Three parts (CMake QSO_PARTS): core (view, box stack, hold rules, settings, log) + quests (the J overlay, nearby and
// town messages, notes, pins) + capture (the game's white notification lines as boxes). QSO_PARTS=all builds all three
// into QuestSearchOverlay.dll; QSO_PARTS=notify builds core + capture into HUDNotificationReplacer.dll (not shipped).
#include "Boxes.h"
#include "Look.h"
#include "Settings.h"
#include "View.h"

#if QSO_PART_QUESTS
#    include "Bounty.h"
#    include "BugReport.h"
#    include "ClashCheck.h"
#    include "InputHook.h"
#    include "ItemHighlight.h"
#    include "Ready.h"
#    include "Nearby.h"
#    include "Notices.h"
#    include "Overlay.h"
#    include "Pins.h"
#    include "QuestReader.h"
#endif
#include "B612.h"
#include "Capture.h"

namespace
{
    // 1.6.0: keep the previous launch's log (the bug report copies both). rc3 (VTL test C4): it must run before
    // anything opens the log: CommonLibSSE's SKSE::Init opened (and so emptied) it with its own logger, so the copy held
    // only that logger's first line. Now this runs first and SKSE::Init gets log = false (SetupLog owns the file).
    void KeepPreviousLog()
    {
        const auto dir = logger::log_directory();
        if (!dir) {
            return;
        }
        const auto      path = *dir / QSO_FILE_STEM ".log";
        std::error_code ec;
        if (std::filesystem::exists(path, ec)) {
            std::filesystem::copy_file(path, *dir / QSO_FILE_STEM "-previous.log", std::filesystem::copy_options::overwrite_existing, ec);
        }
    }

    void SetupLog()
    {
        auto dir = logger::log_directory();
        if (!dir) {
            return;
        }
        auto path = *dir / QSO_FILE_STEM ".log";
        auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path.string(), true);
        auto log = std::make_shared<spdlog::logger>("global", std::move(sink));
        log->set_level(spdlog::level::info);
        log->flush_on(spdlog::level::info);
        log->set_pattern("[%H:%M:%S.%e] [%l] %v");
        spdlog::set_default_logger(std::move(log));
    }

    void InstallCapture()
    {
        if (!QSO::Settings::Get().captureEnabled) {
            logger::info("Capture: game notifications are OFF ([Capture] bEnabled=0 at startup): no hook; the game shows its own "
                         "lines. Switching it on takes effect after a restart.");
            return;
        }
        // 1.6.1 rc2: written at kInputLoaded; the view is checked at kDataLoaded (OpenCapture), before any line is taken.
        QSO::Capture::Install();
    }

    // 1.6.1 rc2: last capture step of kDataLoaded. Without the page, the hook stays shut and the game shows its own lines.
    void OpenCapture()
    {
        if (!QSO::Settings::Get().captureEnabled) {
            return;
        }
        if (!QSO::View::Exists()) {
            logger::warn("Capture: no view, so the hook stays shut; the game shows its own lines.");
            return;
        }
        QSO::Capture::SetReady();
    }

    void OnMessage(SKSE::MessagingInterface::Message* a_msg)
    {
        if (!a_msg) {
            return;
        }
        switch (a_msg->type) {
#if QSO_PART_QUESTS
        case SKSE::MessagingInterface::kPostLoad:
            QSO::ItemHighlight::PostLoad();  // 1.7.0: QuickLoot IE's API (an API callback, no code patch)
            break;
        case SKSE::MessagingInterface::kPreLoadGame:
            QSO::Bounty::Pause("a save is loading");  // 1.3.1: also a load from the pause menu, in game
            break;
#endif
        case SKSE::MessagingInterface::kPostLoadGame:
        case SKSE::MessagingInterface::kNewGame:
#if QSO_PART_QUESTS
            QSO::Notices::OnInGame();  // at once: another mod may call QSNO_ShowNotice in this same message
            // 1.7.0-test12: as one task. This message comes on the game's own thread, and everything below changes lists
            // that the tasks use (areas, waiting boxes, bounties, the quest reader's caches).
            SKSE::GetTaskInterface()->AddTask([] {
                QSO::Overlay::OnGameLoaded();
                QSO::Bounty::OnGameLoaded();  // 1.3.0: before Nearby, whose arrival check asks it
                QSO::Nearby::OnGameLoaded();
                QSO::Notices::OnGameLoaded();  // 1.7.0-test2: one-time update notices (after the game's own boxes are set up)
                QSO::ItemHighlight::OnGameLoaded();  // 1.7.0: the wanted-item list, for the first QuickLoot popup
            });
#endif
            if (QSO::Boxes::CaptureHooked()) {
                QSO::Capture::OnGameLoaded();
            }
            break;
        case SKSE::MessagingInterface::kInputLoaded:
            // 1.6.1 rc2: the capture hook too (the HUD's own threads run its call once lines show; R1). Shut until
            // OpenCapture() at the end of kDataLoaded.
            InstallCapture();
#if QSO_PART_QUESTS
            // 1.6.1 (launch crash at SkyrimSE+CD8FBB; INPUT-HOOK-RULES.md R1): written here, before the main menu, while
            // the game does not run this input call yet. Until 1.6.0 it was written at kDataLoaded, when the game can
            // already be passing input through it: a key event caught half way through the rewrite crashed the launch.
            // Hooking at kDataLoaded was meant to wrap SKSE Menu Framework and Wheeler, but they hook at plugin load, so a
            // hook written here still wraps them: we see keys first and keep them from those mods while the overlay is open.
            if (!QSO::InputHook::Install()) {
                logger::warn("Running without the input hook.");
            }
#endif
            break;
        case SKSE::MessagingInterface::kDataLoaded:
            QSO::View::Initialize(QSO_VIEW_PAGE);  // the page loads while the game finishes starting
            QSO::Boxes::Initialize();
#if QSO_PART_QUESTS
            // 1.6.1: the input hook is written at kInputLoaded (above) and passes keys through until SetReady() below.
            QSO::InputHook::RegisterMenuWatcher();
            QSO::Overlay::Initialize();
            QSO::Quests::Initialize();  // 1.7.0-test7: the game functions the quest reader needs, looked up once
            QSO::Nearby::Install();
            QSO::Bounty::Install();  // 1.3.0: before the capture hook, which asks it about the game's bounty lines
            QSO::BugReport::DataLoaded();  // 1.6.0: the newest crash file, checked once for the crash notice
            QSO::ClashCheck::Start();      // 1.7.0: is the close key used by something else? (worker thread)
            QSO::Ready::LoadGatherFile();  // 1.7.0-test11: QuestSearchOverlay_GatherQuests.txt
            QSO::ItemHighlight::DataLoaded();  // 1.7.0: marks on wanted items (a menu watcher; no code patch)
            QSO::Settings::SetOnChanged([] {  // test3: after a Settings change
                QSO::ClashCheck::OnSettingsChanged();
                QSO::ItemHighlight::OnSettingsChanged();  // test8: Off works at once
                QSO::Boxes::CloseKeyChanged();            // 1.9.0: the key card
            });
            QSO::Boxes::SetCloseKeySource(QSO::InputHook::CloseKeyText);
#endif
            QSO::Boxes::SetB612Present(QSO::B612::Detect());
            OpenCapture();  // 1.6.1 rc2: hooked at kInputLoaded; lines are taken from here (after Bounty, B612 and the view)
            logger::info("Data loaded; view, box stack{} and capture ({}) set up.",
                QSO_PART_QUESTS ? ", input hook, Journal Menu watcher, overlay" : "",
                QSO::Boxes::CaptureHooked() ? "hooked" : "not hooked");
#if QSO_PART_QUESTS
            QSO::InputHook::SetReady();  // 1.6.1 R2: LAST in kDataLoaded; from here the input hook reads keys
#endif
            break;
        default:
            break;
        }
    }
}

SKSEPluginInfo(
    .Version = REL::Version{ 1, 9, 0, 0 },
    .Name = QSO_PLUGIN_NAME ""sv,
    .Author = "SolCitrin"sv,
    .StructCompatibility = SKSE::StructCompatibility::Independent,
    .RuntimeCompatibility = SKSE::VersionIndependence::AddressLibrary)

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
    KeepPreviousLog();  // rc3: before any logger opens QuestSearchOverlay.log
    // Only Skyrim 1.6 and later (Anniversary Edition builds, including 1.7) are supported. Older runtimes (SE 1.5.x)
    // and Skyrim VR are refused here, before anything reads game memory or the Address Library. The runtime version
    // comes from SKSE itself; the log folder lookup does not touch the game either.
    if (const auto runtime = a_skse->RuntimeVersion(); runtime < REL::Version{ 1, 6, 0, 0 }) {
        SetupLog();
        logger::error("{} {} needs Skyrim 1.6 or later (Anniversary Edition builds); this game is {}. "
                      "Not loading: SE 1.5.x and Skyrim VR are not supported.",
            QSO_DISPLAY_NAME, QSO_VERSION_STRING, runtime.string());
        return false;
    }

    SKSE::Init(a_skse, { .log = false });  // rc3: SetupLog owns the log file (CommonLibSSE's own logger emptied it first)
    SetupLog();
    logger::info("{} {} loading (game {}; parts: {}).", QSO_DISPLAY_NAME, QSO_VERSION_STRING, REL::Module::get().version().string(),
        QSO_PART_QUESTS ? "core + quests + capture" : "core + capture");

    QSO::Settings::Load();
    QSO::Look::Load();  // 1.8.0
#if QSO_PART_QUESTS
    QSO::BugReport::SetSkseVersion(a_skse->SKSEVersion());  // 1.6.0: for the bug report's summary.txt
    QSO::Pins::Install();  // 0.13.0: pinned quests in the co-save (callbacks must be set during plugin load)
#endif
    if (QSO::Settings::Get().captureEnabled) {
        QSO::Capture::LogEarlyBytes();
    }

    // Reserved now. 14 bytes per hook: input dispatch and capture (both written at kInputLoaded); 1.6.1 writes both
    // with SolCitrinInput::WriteCall5, which takes the same 14 bytes write_call took.
    SKSE::AllocTrampoline(64);

    if (const auto messaging = SKSE::GetMessagingInterface()) {
        messaging->RegisterListener(OnMessage);
    }
    return true;
}

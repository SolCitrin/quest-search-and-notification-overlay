#include "Bounty.h"
#include "Boxes.h"
#include "Nearby.h"
#include "QuestReader.h"
#include "Settings.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <mutex>
#include <thread>

// 1.3.0 bounty boxes. See Bounty.h and DESIGN-BOUNTY.md.
//
// Reading: PlayerCharacter::GetCrimeGoldValue / GetViolentCrimeGoldValue (virtuals; CommonLib picks the vtable slot per
// runtime), so there is no data layout or Address Library ID here and 1.6.1170 / 1.7.104 behave the same.
// Which factions: every TESFaction with Track crime set (about 80 in LoreRim). A faction's place comes from its jail
// marker: the marker's location (or its cell's) -> Quests::AreaOf -> hold and town. A faction without a jail has no
// place: its changes still get boxes, it never gets an arrival box. Unnamed factions are read but never boxed.
// The poll: a thread posts one task a second; the task reads every faction and compares. The time each poll takes is
// summed and written to the log every iBountyCostLogMinutes minutes (average and worst).
namespace QSO::Bounty
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        constexpr auto kSettle = std::chrono::seconds(2);       // a change must be still this long before its box
        constexpr auto kHintWindow = std::chrono::seconds(8);   // a stat hint this close to a change words its cause
        constexpr std::size_t kSummaryAbove = 3;                // more factions than this at once -> one summary box

        struct Track
        {
            RE::TESFaction*   faction = nullptr;
            std::string       name;          // FULL; empty = never boxed
            std::uint32_t     hold = 0;      // from the jail marker; 0 = none
            std::uint32_t     area = 0;      // the jail's town (Raven Rock: no hold, so the town matches)
            std::string       placeName;     // for the log
            std::uint32_t     last = 0;      // total gold as last read
            std::uint32_t     from = 0;      // the value before the current burst of changes
            bool              settling = false;
            Clock::time_point changedAt{};
            Clock::time_point startedAt{};
        };

        // Main thread only.
        std::vector<Track> g_tracks;
        bool               g_built = false;
        bool               g_baseline = true;   // next poll: take the values silently
        bool               g_loading = false;
        std::atomic<bool>  g_gameReady{ false };

        // Cause hints from TESTrackedStatsEvent (main thread).
        struct Hint
        {
            const char*       words = nullptr;
            Clock::time_point at{};
        };
        Hint g_hint;

        // Poll timing (main thread).
        std::uint64_t     g_polls = 0;
        double            g_sumUs = 0;
        double            g_maxUs = 0;
        Clock::time_point g_windowStart = Clock::now();

        std::atomic<bool> g_queued{ false };
        std::atomic<bool> g_wasOn{ true };

        // The game's own bounty-line pieces, lower case (written once at kDataLoaded before the capture hook goes in).
        std::vector<std::string> g_linePieces;
        std::atomic<bool>        g_piecesReady{ false };

        // 1.3.2: the game's bounty line is taken only when a bounty box will say it instead: the line names a crime
        // faction that has a name (unnamed ones never get a box) and the check is running (not paused at the main menu
        // or a load). Otherwise the game shows its own line. Read on the capture hook's thread, hence the lock.
        std::mutex               g_lineLock;
        std::vector<std::string> g_lineNames;  // named crime factions, lower case; written at the first Build()
        std::atomic<bool>        g_linesLive{ false };

        std::string Lower(std::string a_s)
        {
            std::ranges::transform(a_s, a_s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return a_s;
        }

        std::string Gold(std::int64_t a_v)
        {
            const bool neg = a_v < 0;
            auto       s = std::to_string(neg ? -a_v : a_v);
            for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) {
                s.insert(static_cast<std::size_t>(i), ",");
            }
            return neg ? "-" + s : s;
        }

        std::uint32_t Total(const RE::TESFaction* a_f)
        {
            const auto player = RE::PlayerCharacter::GetSingleton();
            return player ? player->GetCrimeGoldValue(a_f) : 0;
        }

        std::uint32_t Violent(const RE::TESFaction* a_f)
        {
            const auto player = RE::PlayerCharacter::GetSingleton();
            return player ? player->GetViolentCrimeGoldValue(a_f) : 0;
        }

        // The jail marker's place: its editor location, else its cell's location.
        RE::BGSLocation* JailLocation(RE::TESObjectREFR* a_marker, const char*& a_how)
        {
            if (!a_marker) {
                a_how = "no jail marker";
                return nullptr;
            }
            if (const auto loc = a_marker->GetEditorLocation()) {
                a_how = "jail marker's location";
                return loc;
            }
            const auto cell = a_marker->GetSaveParentCell() ? a_marker->GetSaveParentCell() : a_marker->GetParentCell();
            if (const auto loc = cell ? cell->GetLocation() : nullptr) {
                a_how = "jail marker's cell";
                return loc;
            }
            a_how = "jail marker has no location";
            return nullptr;
        }

        void Build()
        {
            g_tracks.clear();
            const auto data = RE::TESDataHandler::GetSingleton();
            if (!data) {
                logger::error("Bounty: no data handler; bounty boxes are off.");
                return;
            }
            int named = 0, placed = 0;
            for (const auto f : data->GetFormArray<RE::TESFaction>()) {
                if (!f || !f->TracksCrimes()) {
                    continue;
                }
                Track t;
                t.faction = f;
                t.name = f->GetFullName() ? f->GetFullName() : "";
                const char* how = "";
                if (const auto loc = JailLocation(f->crimeData.factionJailMarker, how)) {
                    const auto a = Quests::AreaOf(loc);
                    t.hold = a.hold;
                    t.area = a.area;
                    t.placeName = !a.areaName.empty() ? a.areaName : a.holdName;
                    if (!a.holdName.empty() && !a.areaName.empty()) {
                        t.placeName = a.areaName + ", " + a.holdName;
                    }
                }
                if (!t.name.empty()) {
                    ++named;
                    if (t.hold || t.area) {
                        ++placed;
                    }
                    if (Settings::Get().captureVerbose) {  // 1.3.2: the hold map is verbose-only
                        logger::info("Bounty: faction {:08X} '{}': {} -> hold {:08X}, town {:08X} '{}'.", f->GetFormID(), t.name, how,
                            t.hold, t.area, t.placeName);
                    }
                }
                g_tracks.push_back(std::move(t));
            }
            logger::info("Bounty: {} crime factions read every second ({} named, {} of them with a place; unnamed ones are never boxed).",
                g_tracks.size(), named, placed);
            {
                std::scoped_lock lock(g_lineLock);
                g_lineNames.clear();
                for (const auto& t : g_tracks) {
                    if (!t.name.empty()) {
                        g_lineNames.push_back(Lower(t.name));
                    }
                }
            }
            g_built = true;
        }

        std::string Box(const char* a_kind, const std::string& a_head, const std::string& a_main, const std::string& a_line,
            const std::string& a_where)
        {
            return std::format(R"("kind":"{}","head":{},"quest":{},"line":{},"where":{},"more":0,"key":"")", a_kind,
                Quests::JsonString(a_head), Quests::JsonString(a_main), Quests::JsonString(a_line), Quests::JsonString(a_where));
        }

        std::string Join(const std::vector<std::string>& a_parts)
        {
            std::string out;
            for (const auto& p : a_parts) {
                if (!p.empty()) {
                    out += (out.empty() ? "" : " · ") + p;
                }
            }
            return out;
        }

        std::string ViolentNote(const RE::TESFaction* a_f, std::uint32_t a_total)
        {
            const auto v = a_total ? Violent(a_f) : 0;
            return v ? Gold(v) + " violent" : std::string();
        }

        struct Change
        {
            const Track*  t;
            std::uint32_t from;
            std::uint32_t to;
        };

        void Emit(const std::vector<Change>& a_changes)
        {
            const auto  now = Clock::now();
            const char* cause = g_hint.words && now - g_hint.at <= kHintWindow + kSettle ? g_hint.words : nullptr;
            std::vector<std::string> boxes;
            std::string              vanilla;
            if (a_changes.size() > kSummaryAbove) {
                std::int64_t total = 0;
                bool         allZero = true;
                for (const auto& c : a_changes) {
                    total += c.to;
                    allZero = allZero && c.to == 0;
                    logger::info("Bounty: '{}' {} -> {} (part of {} changes at once).", c.t->name, c.from, c.to, a_changes.size());
                }
                const auto n = std::format("{} holds", a_changes.size());
                boxes.push_back(allZero ? Box("bounty-clear", "Bounties cleared", n, cause ? cause : "", "") :
                                          Box("bounty", "Bounties changed", n + " · total " + Gold(total) + " gold", cause ? cause : "", ""));
                vanilla = allZero ? std::format("Bounties cleared in {}", n) : std::format("Bounties changed in {}: total {} gold", n, Gold(total));
            } else {
                for (const auto& c : a_changes) {
                    const auto delta = static_cast<std::int64_t>(c.to) - static_cast<std::int64_t>(c.from);
                    if (c.to == 0) {
                        boxes.push_back(Box("bounty-clear", "Bounty cleared · " + c.t->name, "was " + Gold(c.from) + " gold", cause ? cause : "", ""));
                        vanilla += (vanilla.empty() ? "" : "; ") + std::format("Bounty in {} cleared (was {} gold)", c.t->name, Gold(c.from));
                    } else {
                        const auto sign = delta > 0 ? "+" + Gold(delta) : "−" + Gold(-delta);
                        const auto rest = Join({ cause ? cause : "", ViolentNote(c.t->faction, c.to) });
                        // 1.5.0 R2: mkey / add / rest let the page count up a box of the same hold still on screen
                        // (bMergeSame): new total, the gold added by all changes, "(x2)".
                        boxes.push_back(Box("bounty", "Bounty · " + c.t->name, Gold(c.to) + " gold", Join({ sign, rest }), "") +
                                        std::format(R"(,"mkey":{},"add":{},"rest":{})", Quests::JsonString("bounty:" + c.t->name), delta,
                                            Quests::JsonString(rest)));
                        vanilla += (vanilla.empty() ? "" : "; ") +
                                   std::format("Bounty in {}: {} gold ({}{})", c.t->name, Gold(c.to), delta > 0 ? "+" : "-", Gold(delta > 0 ? delta : -delta));
                    }
                    logger::info("Bounty: '{}' {} -> {}{}.", c.t->name, c.from, c.to, cause ? std::format(" (hint: {})", cause) : "");
                }
            }
            if (cause) {
                g_hint = {};
            }
            Nearby::Post(std::move(vanilla), std::move(boxes));
        }

        void LogCost(Clock::time_point a_now)
        {
            const auto minutes = Settings::Get().bountyLogMinutes;
            if (minutes <= 0 || a_now - g_windowStart < std::chrono::minutes(minutes)) {
                return;
            }
            logger::info("Bounty poll cost: {} polls in the last {} min, {} factions each: average {:.1f} us, worst {:.1f} us per poll.", g_polls,
                minutes, g_tracks.size(), g_polls ? g_sumUs / static_cast<double>(g_polls) : 0.0, g_maxUs);
            g_polls = 0;
            g_sumUs = 0;
            g_maxUs = 0;
            g_windowStart = a_now;
        }

        void Poll()
        {
            g_queued = false;
            if (!g_gameReady || g_loading || !g_built || !RE::PlayerCharacter::GetSingleton()) {
                return;
            }
            // 1.3.1: never read while the main menu is up (the world is gone and every bounty reads 0). Pause() also
            // stops the poll when the menu opens; this check covers an open/close event that came late.
            if (const auto ui = RE::UI::GetSingleton(); ui && ui->IsMenuOpen(RE::MainMenu::MENU_NAME)) {
                return;
            }
            const auto start = Clock::now();
            std::vector<Change> ready;
            for (auto& t : g_tracks) {
                const auto v = Total(t.faction);
                if (g_baseline) {
                    t.last = v;
                    t.settling = false;
                    continue;
                }
                if (v != t.last) {
                    if (!t.settling) {
                        t.settling = true;
                        t.from = t.last;
                        t.startedAt = start;
                    }
                    t.last = v;
                    t.changedAt = start;
                } else if (t.settling && start - t.changedAt >= kSettle) {
                    t.settling = false;
                    if (t.last != t.from) {
                        if (t.name.empty()) {
                            logger::info("Bounty: unnamed crime faction {:08X} {} -> {} (no box).", t.faction->GetFormID(), t.from, t.last);
                        } else {
                            ready.push_back({ &t, t.from, t.last });
                        }
                    }
                }
            }
            if (g_baseline) {
                g_baseline = false;
                int wanted = 0;
                for (const auto& t : g_tracks) {
                    if (t.last && !t.name.empty()) {
                        ++wanted;
                        if (Settings::Get().captureVerbose) {
                            logger::info("Bounty: baseline '{}' {} gold ({} violent).", t.name, t.last, Violent(t.faction));
                        }
                    }
                }
                logger::info("Bounty: baseline taken ({} with a bounty); changes from now on get boxes.", wanted);
            }
            const auto end = Clock::now();
            const double us = std::chrono::duration<double, std::micro>(end - start).count();
            ++g_polls;
            g_sumUs += us;
            g_maxUs = std::max(g_maxUs, us);
            if (!ready.empty() && Settings::Get().bountyChange) {
                Emit(ready);
            }
            LogCost(end);
        }

        void Ticker()
        {
            for (;;) {
                std::this_thread::sleep_for(std::chrono::seconds(1));
                const bool on = Settings::BountyChangeOn();
                if (!on) {
                    g_wasOn = false;
                    continue;  // off: nothing is read at all
                }
                if (!g_wasOn.exchange(true)) {
                    SKSE::GetTaskInterface()->AddTask([] { g_baseline = true; });  // switched back on: no box for the gap
                }
                if (!g_queued.exchange(true)) {
                    SKSE::GetTaskInterface()->AddTask(Poll);
                }
            }
        }

        // A tracked stat the game sends (Fines Paid, Times Jailed, Jail Escapes ...): words for the next change's cause.
        class StatsSink : public RE::BSTEventSink<RE::TESTrackedStatsEvent>
        {
        public:
            RE::BSEventNotifyControl ProcessEvent(const RE::TESTrackedStatsEvent* a_event, RE::BSTEventSource<RE::TESTrackedStatsEvent>*) override
            {
                if (!a_event || !a_event->stat.c_str()) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                const std::string name = a_event->stat.c_str();
                const auto        low = Lower(name);
                const char*       words = nullptr;
                if (low.find("escape") != std::string::npos) {
                    words = "Escaped jail";
                } else if (low.find("jail") != std::string::npos) {
                    words = "Served in jail";
                } else if (low.find("fine") != std::string::npos) {
                    words = "Fine paid";
                }
                const bool crimeish = words || low.find("bount") != std::string::npos || low.find("crime") != std::string::npos;
                const int  value = a_event->value;
                SKSE::GetTaskInterface()->AddTask([name, value, words, crimeish] {
                    if (crimeish && Settings::Get().captureVerbose) {
                        logger::info("Bounty: tracked stat '{}' = {}{}.", name, value, words ? std::format(" (hint: {})", words) : "");
                    }
                    if (words) {
                        g_hint = { words, Clock::now() };
                    }
                });
                return RE::BSEventNotifyControl::kContinue;
            }
        };
        StatsSink g_statsSink;

        class LoadingSink : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
        {
        public:
            RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
            {
                if (a_event && a_event->menuName == RE::LoadingMenu::MENU_NAME) {
                    const bool opening = a_event->opening;
                    SKSE::GetTaskInterface()->AddTask([opening] { g_loading = opening; });
                } else if (a_event && a_event->opening && a_event->menuName == RE::MainMenu::MENU_NAME) {
                    // 1.3.1: quitting to the main menu unloads the world; no reading until the next save is loaded.
                    SKSE::GetTaskInterface()->AddTask([] { Pause("the main menu opened"); });
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };
        LoadingSink g_loadingSink;

        void ReadLinePieces()
        {
            const auto gmst = RE::GameSettingCollection::GetSingleton();
            for (const auto* key : { "sAddCrimeGold", "sRemoveCrimeGold" }) {
                const auto s = gmst ? gmst->GetSetting(key) : nullptr;
                const auto text = s ? s->GetString() : nullptr;
                std::string piece = text ? Lower(text) : std::string();
                // Keep only the literal words: printf parts (%s, %d) split them; the longest literal is the match.
                std::string best, cur;
                for (std::size_t i = 0; i <= piece.size(); ++i) {
                    if (i == piece.size() || piece[i] == '%') {
                        if (cur.size() > best.size()) {
                            best = cur;
                        }
                        cur.clear();
                        if (i < piece.size() && i + 1 < piece.size()) {
                            ++i;  // skip the conversion letter
                        }
                    } else {
                        cur += piece[i];
                    }
                }
                const auto first = best.find_first_not_of(' ');
                const auto last = best.find_last_not_of(' ');
                best = first == std::string::npos ? std::string() : best.substr(first, last - first + 1);
                if (best.size() >= 6) {
                    g_linePieces.push_back(best);
                }
                logger::info("Bounty: game string {} = \"{}\" -> replaced lines contain \"{}\"{}.", key, text ? text : "<none>", best,
                    best.size() >= 6 ? "" : " (too short: not used)");
            }
            g_piecesReady = true;
        }
    }

    void Install()
    {
        ReadLinePieces();
        if (const auto holder = RE::ScriptEventSourceHolder::GetSingleton()) {
            holder->AddEventSink<RE::TESTrackedStatsEvent>(&g_statsSink);
        }
        if (const auto ui = RE::UI::GetSingleton()) {
            ui->AddEventSink<RE::MenuOpenCloseEvent>(&g_loadingSink);
        }
        std::thread(Ticker).detach();
        const auto& v = Settings::Get();
        logger::info("Bounty: installed (arrival {}, changes {}; poll once a second while changes are on; cost line every {} min).",
            v.bountyArrive, v.bountyChange, v.bountyLogMinutes);
    }

    void Pause(const char* a_why)
    {
        // The reading stops at once; the lists belong to the tasks (1.7.0-test12: SKSE's "a save is loading" message comes
        // on the game's own thread, where a task could be using them at that moment).
        const bool was = g_gameReady.exchange(false);
        g_linesLive = false;
        SKSE::GetTaskInterface()->AddTask([was, a_why] {
            for (auto& t : g_tracks) {
                t.settling = false;  // a change seen while the world was unloading is not a real change
            }
            g_hint = {};
            // 1.3.2: also the ones still waiting behind a loading screen in Nearby (not yet handed to Boxes).
            const auto dropped = Boxes::DropHeldQuests(R"("kind":"bounty)") + Nearby::DropPending(R"("kind":"bounty)");
            if (was || dropped) {
                logger::info("Bounty: paused ({}): no reading until a save is loaded; {} waiting bounty box(es) dropped.", a_why, dropped);
            }
        });
    }

    void OnGameLoaded()
    {
        if (!g_built) {
            Build();
        }
        for (auto& t : g_tracks) {
            t.settling = false;
        }
        g_baseline = true;
        g_gameReady = true;
        g_linesLive = true;
        g_hint = {};
    }

    std::vector<std::string> ArrivalBoxes(std::uint32_t a_area, const std::string& a_areaName, std::uint32_t a_hold, std::string& a_vanilla)
    {
        std::vector<std::string> out;
        if (!Settings::Get().bountyArrive || !a_area || !g_built || !Quests::IsSettlementArea(a_area)) {
            return out;
        }
        for (const auto& t : g_tracks) {
            if (t.name.empty() || !(a_hold ? t.hold == a_hold : t.area == a_area)) {
                continue;
            }
            const auto gold = Total(t.faction);
            if (!gold) {
                continue;
            }
            out.push_back(Box("bounty", "Wanted · " + t.name, "Bounty: " + Gold(gold) + " gold", ViolentNote(t.faction, gold), a_areaName));
            a_vanilla += (a_vanilla.empty() ? "" : "; ") + std::format("Wanted in {}: bounty {} gold", t.name, Gold(gold));
            logger::info("Bounty: arrived in '{}' ({:08X}) with a bounty in '{}': {} gold.", a_areaName, a_area, t.name, gold);
        }
        return out;
    }

    bool IsGameBountyLine(const char* a_text) noexcept
    {
        if (!a_text || !g_piecesReady.load()) {
            return false;
        }
        try {
            const auto low = Lower(a_text);
            if (!std::ranges::any_of(g_linePieces, [&](const std::string& p) { return low.find(p) != std::string::npos; })) {
                return false;
            }
            if (!g_linesLive.load()) {
                return false;  // paused or not built yet: no box would follow
            }
            std::scoped_lock lock(g_lineLock);
            return std::ranges::any_of(g_lineNames, [&](const std::string& n) { return low.find(n) != std::string::npos; });
        } catch (...) {
            return false;
        }
    }

    std::vector<std::string> TestBoxes()
    {
        return { Box("bounty", "Bounty · Test: The Rift", "1,040 gold", "+1,000 · 40 violent", ""),
            Box("bounty-clear", "Bounty cleared · Test: The Rift", "was 1,040 gold", "Fine paid", "") };
    }
}

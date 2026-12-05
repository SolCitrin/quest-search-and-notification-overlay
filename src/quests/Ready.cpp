#include "Ready.h"
#include "Settings.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <unordered_map>

// 1.4.0: see Ready.h. The dialogue part reuses the 1.3.4-spike1 method (MEASURED 2026-12-04: Heal the Sick's turn-in
// line went false -> TRUE -> false as the potion was added and removed, outside a conversation, no faults).
// Raw reads (topic info arrays, condition lists) and every evaluation run under SEH: a fault means "not ready", never a
// crash. The candidate lines per quest are found once per game session (forms do not change) and cached.
namespace QSO::Ready
{
    namespace
    {
        constexpr std::uint32_t kMaxInfos = 2048;  // per topic
        constexpr std::uint32_t kMaxItems = 64;    // conditions per INFO
        constexpr std::uint16_t kGetItemCount = 47;

        std::string Lower(std::string a_s)
        {
            std::ranges::transform(a_s, a_s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return a_s;
        }

        bool StartsWith(const std::string& a_s, std::string_view a_p) { return a_s.rfind(a_p, 0) == 0; }

        // ---- SEH helpers: no objects with destructors in these functions ----

        int CopyTopicInfos(RE::TESTopic* a_topic, RE::TESTopicInfo** a_out, std::uint32_t a_max)
        {
            __try {
                const auto n = a_topic->numTopicInfos;
                if (n > a_max) {
                    return -1;
                }
                if (n && !a_topic->topicInfos) {
                    return 0;
                }
                for (std::uint32_t i = 0; i < n; ++i) {
                    a_out[i] = a_topic->topicInfos[i];
                }
                return static_cast<int>(n);
            } __except (1) {
                return -2;
            }
        }

        struct RawItem
        {
            std::uint16_t function;
            void*         param1;
            std::uint8_t  opCode;
            bool          global;
            bool          usesAliases;
            float         value;
        };

        int CopyConditions(RE::TESTopicInfo* a_info, RawItem* a_out, std::uint32_t a_max)
        {
            __try {
                std::uint32_t n = 0;
                for (auto c = a_info->objConditions.head; c; c = c->next) {
                    if (n >= a_max) {
                        return -1;
                    }
                    auto& o = a_out[n++];
                    o.function = static_cast<std::uint16_t>(c->data.functionData.function.underlying());
                    o.param1 = c->data.functionData.params[0];
                    o.opCode = static_cast<std::uint8_t>(c->data.flags.opCode);
                    o.global = c->data.flags.global;
                    o.usesAliases = c->data.flags.usesAliases;
                    o.value = o.global ? 0.0f : c->data.comparisonValue.f;
                }
                return static_cast<int>(n);
            } __except (1) {
                return -2;
            }
        }

        // 1 = passes, 0 = does not, -2 = faulted.
        int EvalAll(RE::TESTopicInfo* a_info, RE::TESObjectREFR* a_subject, RE::TESObjectREFR* a_target)
        {
            __try {
                return a_info->objConditions.IsTrue(a_subject, a_target) ? 1 : 0;
            } __except (1) {
                return -2;
            }
        }

        // A GetItemCount condition that asks for the item (count >= 1), not one that checks it is missing (== 0, < 1).
        bool AsksForItem(const RawItem& a_c)
        {
            if (a_c.function != kGetItemCount) {
                return false;
            }
            if (a_c.global) {
                return a_c.opCode == 2 || a_c.opCode == 3;  // > or >= a global: a count to reach
            }
            switch (a_c.opCode) {
            case 0: return a_c.value >= 1.0f;  // ==
            case 1: return a_c.value == 0.0f;  // != 0
            case 2: return a_c.value >= 0.0f;  // >
            case 3: return a_c.value >= 1.0f;  // >=
            default: return false;             // < and <=: checks for too few
            }
        }

        // Gold (0x0000000F): a turn-in line that asks for gold is a payment, and payments never count as READY.
        bool AsksForGold(const RawItem& a_c)
        {
            static const auto gold = RE::TESForm::LookupByID(0x0000000F);
            return !a_c.usesAliases && gold && a_c.param1 == gold;
        }

        struct Line
        {
            RE::TESTopicInfo* info = nullptr;
            void*             item = nullptr;   // the GetItemCount item: a form, or an alias ID when usesAliases
            bool              itemIsAlias = false;
        };

        std::unordered_map<RE::TESQuest*, std::vector<RE::TESTopic*>> g_topics;      // quest -> its own topics
        std::unordered_map<RE::TESQuest*, std::vector<Line>>          g_lines;       // quest -> turn-in lines (lazy)
        bool                                                          g_topicsBuilt = false;
        int                                                           g_faults = 0;  // read faults this session

        void BuildTopics()
        {
            g_topicsBuilt = true;
            const auto data = RE::TESDataHandler::GetSingleton();
            if (!data) {
                return;
            }
            for (const auto t : data->GetFormArray<RE::TESTopic>()) {
                if (t && t->ownerQuest) {
                    g_topics[t->ownerQuest].push_back(t);
                }
            }
        }

        const std::vector<Line>& LinesOf(RE::TESQuest* a_quest, std::size_t& a_scanned)
        {
            if (const auto it = g_lines.find(a_quest); it != g_lines.end()) {
                return it->second;
            }
            ++a_scanned;
            auto& out = g_lines[a_quest];
            const auto topics = g_topics.find(a_quest);
            if (topics == g_topics.end()) {
                return out;
            }
            static std::vector<RE::TESTopicInfo*> infos(kMaxInfos);
            static std::vector<RawItem>           items(kMaxItems);
            for (const auto topic : topics->second) {
                const int n = CopyTopicInfos(topic, infos.data(), kMaxInfos);
                g_faults += n == -2 ? 1 : 0;
                for (int i = 0; i < n; ++i) {
                    const auto info = infos[static_cast<std::size_t>(i)];
                    if (!info) {
                        continue;
                    }
                    const int m = CopyConditions(info, items.data(), kMaxItems);
                    g_faults += m == -2 ? 1 : 0;
                    for (int k = 0; k < m; ++k) {
                        const auto& c = items[static_cast<std::size_t>(k)];
                        if (AsksForItem(c) && !AsksForGold(c)) {
                            out.push_back({ info, c.param1, c.usesAliases });
                            break;
                        }
                    }
                }
            }
            return out;
        }

        RE::TESObjectREFR* Player() { return RE::PlayerCharacter::GetSingleton(); }

        // The quest giver: a ref alias whose name contains "giver", else the first filled ref alias holding an actor that
        // is not the player (as measured in the spike).
        RE::TESObjectREFR* QuestGiver(RE::TESQuest* a_quest)
        {
            RE::TESObjectREFR* fallback = nullptr;
            for (const auto alias : a_quest->aliases) {
                if (!alias || alias->GetVMTypeID() != RE::BGSRefAlias::VMTYPEID) {
                    continue;
                }
                const auto ref = static_cast<RE::BGSRefAlias*>(alias)->GetReference();
                if (!ref || ref == Player()) {
                    continue;
                }
                const char* name = alias->aliasName.c_str();
                if (name && Lower(name).find("giver") != std::string::npos) {
                    return ref;
                }
                if (!fallback && ref->As<RE::Actor>()) {
                    fallback = ref;
                }
            }
            return fallback;
        }

        std::string ItemName(RE::TESQuest* a_quest, const Line& a_line)
        {
            const RE::TESForm* form = nullptr;
            if (a_line.itemIsAlias) {
                const auto ref = a_quest->GetAliasedRef(static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(a_line.item))).get();
                form = ref ? ref->GetBaseObject() : nullptr;
            } else {
                form = static_cast<const RE::TESForm*>(a_line.item);
            }
            const char* name = form ? form->GetName() : nullptr;
            return name && *name ? name : "";
        }

        // Rule (b): the shown, open objective hands a thing over, and an earlier objective is completed.
        // Returns the objective's text, or empty.
        std::string ByObjective(const Quests::Entry& a_e)
        {
            for (const auto& o : a_e.objectives) {  // newest first
                if (o.state != 1) {
                    continue;
                }
                const auto t = Lower(o.text);
                if (StartsWith(t, "pay") || t.find(" gold") != std::string::npos) {
                    continue;  // gold payments never count
                }
                bool handIn = false;
                for (const auto verb : { "bring ", "deliver ", "give " }) {
                    handIn = handIn || StartsWith(t, verb);
                }
                for (const auto verb : { "return ", "take " }) {
                    // "Return <thing> to" / "Take <thing> to"; never a bare "Return to X" (a story step).
                    if (StartsWith(t, verb)) {
                        const auto rest = t.substr(std::string_view(verb).size());
                        handIn = handIn || (!StartsWith(rest, "to ") && rest.find(" to ") != std::string::npos);
                    }
                }
                if (!handIn) {
                    continue;
                }
                const bool earlierDone = std::ranges::any_of(a_e.objectives, [&](const Quests::Objective& p) {
                    return (p.state == 2 || p.state == 3) && p.index < o.index;
                });
                if (earlierDone) {
                    return o.text;
                }
            }
            return {};
        }

        bool IsBounty(const Quests::Entry& a_e)
        {
            return std::ranges::any_of(a_e.objectives, [](const Quests::Objective& o) {
                return o.state == 1 && Lower(o.text).find("bounty") != std::string::npos;
            });
        }
    }

    void Mark(Quests::Snapshot& a_snap)
    {
        if (!Settings::Get().showReady || !a_snap.playerListValid || !Player()) {
            return;
        }
        const auto start = std::chrono::steady_clock::now();
        if (!g_topicsBuilt) {
            BuildTopics();
        }
        std::size_t scanned = 0, byLine = 0, byText = 0, checked = 0, evalFaults = 0;
        for (auto& e : a_snap.entries) {
            if (e.completed || e.failed || e.oldRun || IsBounty(e)) {
                continue;
            }
            const auto quest = RE::TESForm::LookupByID<RE::TESQuest>(e.formID);
            if (!quest || !quest->IsRunning()) {
                continue;
            }
            ++checked;
            const auto& lines = LinesOf(quest, scanned);
            if (!lines.empty()) {
                const auto giver = QuestGiver(quest);
                for (const auto& line : lines) {
                    const int r = EvalAll(line.info, giver, Player());
                    evalFaults += r == -2 ? 1 : 0;
                    if (r == 1) {
                        const auto item = ItemName(quest, line);
                        e.ready = true;
                        e.readyWhy = item.empty() ? "You have what the turn-in needs." : "You have the " + item + " to hand in.";
                        ++byLine;
                        break;
                    }
                }
            }
            if (!e.ready) {
                if (const auto step = ByObjective(e); !step.empty()) {
                    e.ready = true;
                    e.readyWhy = "Next step: " + step;
                    ++byText;
                }
            }
        }
        const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        logger::info("Ready: {} of {} running quests ready ({} by the turn-in line, {} by the objective); {} quest(s) scanned for "
                     "turn-in lines this time; {} fault(s) ({} read, this session); {:.1f} ms.",
            byLine + byText, checked, byLine, byText, scanned, evalFaults, g_faults, ms);
    }
}

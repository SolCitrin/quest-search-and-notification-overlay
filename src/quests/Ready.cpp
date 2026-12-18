#include "Ready.h"
#include "Settings.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <fstream>
#include <functional>
#include <mutex>
#include <optional>
#include <regex>
#include <set>
#include <unordered_map>
#include <unordered_set>

// 1.4.0: see Ready.h. The dialogue part reuses the 1.3.4-spike1 method (MEASURED 2026-12-04: Heal the Sick's turn-in
// line went false -> TRUE -> false as the potion was added and removed, outside a conversation, no faults).
// Raw reads (topic info arrays, condition lists) and every evaluation run under SEH: a fault means "not ready", never a
// crash. The candidate lines per quest are found once per game session (forms do not change) and cached.
// 1.7.0-test11: every item of a line is kept, each is counted on its own in the player's bags, and lines that cannot apply
// any more are left out. The decisions are in GatherRules.h (tested without the game: tools/test_gather_rules.cpp).
namespace QSO::Ready
{
    namespace
    {
        constexpr std::uint32_t kMaxInfos = 2048;  // per topic
        constexpr std::uint32_t kMaxItems = 64;    // conditions per INFO
        constexpr std::uint16_t kGetItemCount = 47;
        constexpr std::uint16_t kGetStage = 58;
        constexpr std::uint16_t kGetStageDone = 59;
        constexpr std::uint16_t kGetGlobalValue = 74;
        // About the speaker (QuestGiver is a guess), or chance: GetIsRace, GetInFaction, GetIsID, GetRandomPercent,
        // GetIsReference, GetIsVoiceType, HasKeyword, GetIsAliasRef.
        constexpr std::uint16_t kIgnored[] = { 69, 71, 72, 77, 136, 426, 560, 566 };
        constexpr std::size_t   kMaxListMarks = 12;  // a form list longer than this is a whole family: no marks

        using Gather::Lower;
        using Gather::Need;
        using Gather::Step;

        std::mutex g_lock;  // everything below: tasks may run on more than one thread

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
            const RE::TESConditionItem* item;
            std::uint16_t               function;
            void*                       param1;
            std::uint8_t                opCode;
            bool                        orNext;
            bool                        global;
            bool                        usesAliases;
            bool                        onPlayer;  // it looks at the player: run on Target, or on a reference that is the player
            float                       value;
            RE::TESGlobal*              glob;  // 1.7.0-test6: the count's global, when the condition compares with one
        };

        int CopyConditions(RE::TESTopicInfo* a_info, RawItem* a_out, std::uint32_t a_max, std::uint32_t a_playerHandle)
        {
            __try {
                std::uint32_t n = 0;
                for (auto c = a_info->objConditions.head; c; c = c->next) {
                    if (n >= a_max) {
                        return -1;
                    }
                    auto& o = a_out[n++];
                    o.item = c;
                    o.function = static_cast<std::uint16_t>(c->data.functionData.function.underlying());
                    o.param1 = c->data.functionData.params[0];
                    o.opCode = static_cast<std::uint8_t>(c->data.flags.opCode);
                    o.orNext = c->data.flags.isOR;
                    o.global = c->data.flags.global;
                    o.usesAliases = c->data.flags.usesAliases;
                    const auto    object = static_cast<std::uint8_t>(c->data.object.underlying());
                    std::uint32_t onRef = 0;
                    std::memcpy(&onRef, &c->data.runOnRef, sizeof(onRef));
                    o.onPlayer = !c->data.flags.swapTarget && (object == 1 || (object == 2 && onRef != 0 && onRef == a_playerHandle));
                    o.value = o.global ? 0.0f : c->data.comparisonValue.f;
                    o.glob = o.global ? c->data.comparisonValue.g : nullptr;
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

        // One condition of a list on its own: a copy without its neighbours. 1 = passes, 0 = does not, -2 = faulted.
        int EvalOne(const RE::TESConditionItem* a_item, RE::TESObjectREFR* a_subject, RE::TESObjectREFR* a_target)
        {
            static_assert(sizeof(RE::TESCondition) == sizeof(const RE::TESConditionItem*));
            alignas(RE::TESConditionItem) std::byte copy[sizeof(RE::TESConditionItem)];
            __try {
                std::memcpy(copy, a_item, sizeof(copy));
                auto* const one = reinterpret_cast<RE::TESConditionItem*>(copy);
                one->next = nullptr;
                one->data.flags.isOR = false;
                const RE::TESConditionItem* head = one;  // a TESCondition is just this pointer (its destructor must not run on our copy)
                return reinterpret_cast<const RE::TESCondition*>(&head)->IsTrue(a_subject, a_target) ? 1 : 0;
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

        // One item a turn-in line asks for.
        struct Ask
        {
            void*          item = nullptr;  // the GetItemCount item: a form (or a form list), or an alias ID
            bool           isAlias = false;
            Gather::Op     op = Gather::Op::kAtLeast;
            float          count = 0.0f;  // 1.7.0-test6: the number asked for (from the value or its global)
            RE::TESGlobal* countGlobal = nullptr;
            bool           sure = false;  // it looks at the player's bags and is no part of an OR
        };

        struct Line
        {
            RE::TESTopicInfo*    info = nullptr;
            std::vector<Ask>     asks;
            std::vector<RawItem> conditions;
        };

        // quest -> a global -> the values its lines want it to have
        std::unordered_map<RE::TESQuest*, std::unordered_map<const void*, std::set<float>>> g_selectors;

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
            std::uint32_t                         playerHandle = 0;
            if (const auto player = RE::PlayerCharacter::GetSingleton()) {
                playerHandle = player->GetHandle().native_handle();
            }
            for (const auto topic : topics->second) {
                const int n = CopyTopicInfos(topic, infos.data(), kMaxInfos);
                g_faults += n == -2 ? 1 : 0;
                for (int i = 0; i < n; ++i) {
                    const auto info = infos[static_cast<std::size_t>(i)];
                    if (!info) {
                        continue;
                    }
                    const int m = CopyConditions(info, items.data(), kMaxItems, playerHandle);
                    g_faults += m == -2 ? 1 : 0;
                    Line line;
                    for (int k = 0; k < m; ++k) {  // 1.7.0-test11: every item, not only the first
                        const auto& c = items[static_cast<std::size_t>(k)];
                        if (AsksForItem(c) && !AsksForGold(c)) {
                            const bool inOr = c.orNext || (k > 0 && items[static_cast<std::size_t>(k) - 1].orNext);
                            line.asks.push_back({ c.param1, c.usesAliases, static_cast<Gather::Op>(c.opCode), c.value, c.glob, c.onPlayer && !inOr });
                        }
                    }
                    if (line.asks.empty()) {
                        continue;
                    }
                    line.info = info;
                    line.conditions.assign(items.begin(), items.begin() + m);
                    for (const auto& c : line.conditions) {
                        if (c.function == kGetGlobalValue && c.opCode == 0 && !c.global && c.param1) {
                            g_selectors[a_quest][c.param1].insert(c.value);
                        }
                    }
                    out.push_back(std::move(line));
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

        // Where a line stands now.
        Step StepOfLine(RE::TESQuest* a_quest, const Line& a_line, RE::TESObjectREFR* a_giver)
        {
            std::vector<Gather::Condition> list;
            list.reserve(a_line.conditions.size());
            for (const auto& c : a_line.conditions) {
                Gather::Condition o;
                o.orNext = c.orNext;
                o.op = static_cast<Gather::Op>(c.opCode);
                o.value = c.glob ? c.glob->value : c.value;
                const auto form = c.usesAliases ? nullptr : static_cast<RE::TESForm*>(c.param1);
                if (c.function == kGetItemCount) {
                    o.kind = Gather::Kind::kItem;
                } else if (std::ranges::find(kIgnored, c.function) != std::end(kIgnored)) {
                    o.kind = Gather::Kind::kIgnored;
                } else if (c.function == kGetStage && form) {
                    if (const auto quest = form->As<RE::TESQuest>()) {
                        o.kind = Gather::Kind::kStage;
                        o.current = quest->GetCurrentStageID();
                    }
                } else if (c.function == kGetStageDone) {
                    if (const int r = EvalOne(c.item, a_giver, Player()); r >= 0) {
                        o.kind = Gather::Kind::kStageDone;
                        o.current = (r == 1) == Gather::Compare(1.0, o.op, o.value) ? 1.0 : 0.0;
                    }
                } else if (c.function == kGetGlobalValue && form && o.op == Gather::Op::kEqual && g_selectors[a_quest][form].size() >= 2) {
                    if (const auto global = form->As<RE::TESGlobal>()) {
                        o.kind = Gather::Kind::kSelector;
                        o.current = global->value;
                    }
                }
                o.passes = true;  // kOther: asked below, only when the rest fits
                list.push_back(o);
            }
            if (const auto step = Gather::StepOf(list); step != Step::kNow) {
                return step;
            }
            bool asked = false;
            for (std::size_t i = 0; i < list.size(); ++i) {
                if (list[i].kind == Gather::Kind::kOther) {
                    list[i].passes = EvalOne(a_line.conditions[i].item, a_giver, Player()) == 1;
                    asked = true;
                }
            }
            return asked ? Gather::StepOf(list) : Step::kNow;
        }

        std::string NameOf(const RE::TESForm* a_form)
        {
            const char* name = a_form ? a_form->GetName() : nullptr;
            return name && *name ? name : "";
        }

        // The base forms one GetItemCount item stands for: the form itself, every form of a list, or what the alias holds
        // (read through its current reference). Empty when the alias is empty.
        std::vector<const RE::TESForm*> FormsOf(RE::TESQuest* a_quest, const Ask& a_ask)
        {
            std::vector<const RE::TESForm*> out;
            const RE::TESForm*              form = nullptr;
            if (a_ask.isAlias) {
                const auto ref = a_quest->GetAliasedRef(static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(a_ask.item))).get();
                form = ref ? ref->GetBaseObject() : nullptr;
            } else {
                form = static_cast<const RE::TESForm*>(a_ask.item);
            }
            if (const auto list = form ? form->As<RE::BGSListForm>() : nullptr) {
                list->ForEachForm([&](RE::TESForm* a_f) {
                    if (a_f && a_f->IsInventoryObject()) {
                        out.push_back(a_f);
                    }
                    return RE::BSContainer::ForEachResult::kContinue;
                });
            } else if (form) {
                out.push_back(form);
            }
            return out;
        }

        // Every item the quest's turn-in lines ask for and may still take.
        std::vector<Need> NeedsByLines(RE::TESQuest* a_quest, const std::vector<Line>& a_lines, RE::TESObjectREFR* a_giver)
        {
            struct Asked
            {
                Need need;
                int  now = 0;     // the highest number of the lines that apply now
                int  unsure = 0;  // ... of those the rules are not sure about
                int  any = 0;
            };
            std::vector<Asked> all;
            for (std::size_t l = 0; l < a_lines.size(); ++l) {
                const auto step = StepOfLine(a_quest, a_lines[l], a_giver);
                if (step == Step::kOver) {
                    continue;  // an item handed in already, or another variant of the quest: no mark, no count
                }
                for (const auto& ask : a_lines[l].asks) {
                    const auto                 forms = FormsOf(a_quest, ask);
                    std::vector<std::uint32_t> ids;
                    for (const auto f : forms) {
                        ids.push_back(f->GetFormID());
                    }
                    if (ids.empty()) {
                        continue;
                    }
                    auto it = std::ranges::find_if(all, [&](const Asked& a) { return a.need.forms == ids; });
                    if (it == all.end()) {
                        it = all.insert(all.end(), Asked{});
                        it->need.forms = std::move(ids);
                        it->need.name = NameOf(forms.front());
                        it->need.byGlobal = ask.countGlobal != nullptr;
                        it->need.viaAlias = ask.isAlias;
                    }
                    const int count = Gather::AskedCount(ask.op, ask.countGlobal ? ask.countGlobal->value : ask.count);
                    it->any = std::max(it->any, count);
                    if (step == Step::kNow && ask.sure && count > 0) {
                        it->now = std::max(it->now, count);
                        if (it->need.together < 0) {
                            it->need.together = static_cast<int>(l);
                        }
                    } else if (step != Step::kLater) {
                        it->unsure = std::max(it->unsure, count);
                    }
                }
            }
            std::vector<Need> out;
            for (auto& a : all) {
                a.need.known = a.now > 0 && a.unsure <= a.now;
                a.need.need = a.need.known ? a.now : a.any;
                out.push_back(std::move(a.need));
            }
            return out;
        }

        // Rule (b): the shown, open objective hands a thing over, and an earlier objective is completed.
        // Returns the objective's text, or empty. a_delivers: the objective hands over the one thing the quest wants (test13).
        std::string ByObjective(const Quests::Entry& a_e, const std::function<bool(const Quests::Objective&)>& a_delivers)
        {
            for (const auto& o : a_e.objectives) {  // newest first
                if (o.state != 1) {
                    continue;
                }
                if (!Gather::HandsOver(Lower(o.text)) && !a_delivers(o)) {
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

    namespace
    {
        // ---- 1.7.0-test7: the objective rule of Wanted (Missives counts its gather items in a script, not in dialogue) ----

        // The objective's text as written in the plugin, tags not filled. Null when the quest has no such objective.
        const char* RawText(RE::TESQuest* a_quest, std::uint16_t a_index)
        {
            for (const auto o : a_quest->objectives) {
                if (o && o->index == a_index) {
                    return o->displayText.c_str();
                }
            }
            return nullptr;
        }

        // The quest's own text globals first (the game fills the tag from those), then every global.
        RE::TESGlobal* GlobalNamed(const RE::TESQuest* a_quest, const std::string& a_name)
        {
            const auto is = [&](const RE::TESGlobal* g) { return g && _stricmp(g->formEditorID.c_str(), a_name.c_str()) == 0; };
            if (a_quest->textGlobals) {
                for (const auto g : *a_quest->textGlobals) {
                    if (is(g)) {
                        return g;
                    }
                }
            }
            if (const auto data = RE::TESDataHandler::GetSingleton()) {
                for (const auto g : data->GetFormArray<RE::TESGlobal>()) {
                    if (is(g)) {
                        return g;
                    }
                }
            }
            return nullptr;
        }

        // Something the player can carry; never gold, never a leveled list.
        bool Carryable(const RE::TESForm* a_form)
        {
            if (!a_form->IsInventoryObject() || a_form->IsGold()) {
                return false;
            }
            if (const auto light = a_form->As<RE::TESObjectLIGH>()) {
                return light->CanBeCarried();
            }
            return !a_form->Is(RE::FormType::LeveledItem) && !a_form->Is(RE::FormType::ConstructibleObject);
        }

        // What the quest's reference alias of that name points at, if the player can carry it. Null = see a_problem.
        const RE::TESForm* AliasItem(RE::TESQuest* a_quest, const std::string& a_name, bool a_noQuestObject, std::string& a_problem)
        {
            const RE::BGSBaseAlias* alias = nullptr;
            for (const auto a : a_quest->aliases) {
                if (a && a->GetVMTypeID() == RE::BGSRefAlias::VMTYPEID && _stricmp(a->aliasName.c_str(), a_name.c_str()) == 0) {
                    alias = a;
                    break;
                }
            }
            if (!alias) {
                a_problem = "the quest has no reference alias '" + a_name + "'";
                return nullptr;
            }
            if (a_noQuestObject && alias->IsQuestObject()) {
                a_problem = "alias '" + a_name + "' is one special object";
                return nullptr;
            }
            const auto ref = a_quest->GetAliasedRef(alias->aliasID).get();
            const auto base = ref ? ref->GetBaseObject() : nullptr;
            if (!base) {
                a_problem = "alias '" + a_name + "' is empty";
                return nullptr;
            }
            if (!Carryable(base)) {
                a_problem = std::format("alias '{}' holds {:08X}, not an item to carry", a_name, base->GetFormID());
                return nullptr;
            }
            return base;
        }

        // 1.7.0-test13: the objective hands over the one thing the quest had you find ("Deliver <Alias=Book> to"). The item
        // itself comes from Gather::WantsOne + AliasItem. A special object (quest object alias) is left out there: other
        // copies of its form would not do.
        bool DeliversIt(RE::TESQuest* a_quest, std::uint16_t a_index)
        {
            const auto name = Gather::DeliversOne(RawText(a_quest, a_index));
            return !name.empty() && std::ranges::any_of(a_quest->objectives, [&](const RE::BGSQuestObjective* o) {
                return o && Gather::FindsOne(o->displayText.c_str()) == name;
            });
        }

        struct Counted
        {
            const RE::TESForm* form = nullptr;
            float              count = 0.0f;
            std::string        problem;  // the count pattern is there but gives no item; empty = item found, or no pattern
        };

        // "Gather <Alias=Item> (<Global=A>/<Global=B>)" / "Collect <Alias=Item>s (<Global=A>/<Global=B>)". Only a plural
        // ending may stand between the alias and the count: "Gather <Alias=Effect> potions (...)" (Expanded Missives) takes a
        // whole family of potions by script and has no single item.
        Counted CountedItem(RE::TESQuest* a_quest, const char* a_raw)
        {
            static const std::regex count(R"rx(\(\s*<Global=[^<>]+>\s*/\s*<Global=[^<>]+>\s*\))rx", std::regex::icase);
            static const std::regex item(
                R"rx(<Alias=([^<>]+)>(?:e?s)?\s*\(\s*<Global=[^<>]+>\s*/\s*<Global=([^<>]+)>\s*\))rx", std::regex::icase);
            Counted     out;
            std::cmatch m;
            if (!a_raw || !std::strchr(a_raw, '<') || !std::regex_search(a_raw, count)) {
                return out;
            }
            if (!std::regex_search(a_raw, m, item)) {
                out.problem = "the text names no single item";
                return out;
            }
            const auto total = m[2].str();
            const auto base = AliasItem(a_quest, m[1].str(), false, out.problem);
            if (!base) {
                return out;
            }
            const auto global = GlobalNamed(a_quest, total);
            if (!global) {
                out.problem = "global '" + total + "' not found";
                return out;
            }
            out.form = base;
            out.count = global->value;
            return out;
        }
    }

    namespace
    {
        // ---- 1.7.0-test11: quests the rules above cannot see (QuestSearchOverlay_GatherQuests.txt) ----

        constexpr const char* kFileName = "Data/SKSE/Plugins/QuestSearchOverlay_GatherQuests.txt";

        struct FileSection
        {
            std::string                  title;
            RE::TESQuest*                quest = nullptr;
            std::vector<std::uint16_t>   objectives;  // it counts while one of these is open
            int                          need = 0;
            RE::TESGlobal*               needGlobal = nullptr;
            std::vector<std::uint32_t>   items;
            std::string                  label;
            std::string                  alias;  // only while this alias holds one of the items
            std::optional<std::uint16_t> ready;  // the objective that means "hand it in now"
        };
        std::vector<FileSection> g_file;

        std::string Trim(std::string_view a_s)
        {
            const auto first = a_s.find_first_not_of(" \t\r\n");
            return first == std::string_view::npos ? std::string() : std::string(a_s.substr(first, a_s.find_last_not_of(" \t\r\n") - first + 1));
        }

        std::vector<std::string> Split(std::string_view a_s, char a_by)
        {
            std::vector<std::string> out;
            for (std::size_t at = 0; at <= a_s.size();) {
                const auto end = std::min(a_s.find(a_by, at), a_s.size());
                if (auto part = Trim(a_s.substr(at, end - at)); !part.empty()) {
                    out.push_back(std::move(part));
                }
                at = end + 1;
            }
            return out;
        }

        bool ToNumber(std::string_view a_s, std::uint32_t& a_out, int a_base = 10)
        {
            if (a_base == 16 && (a_s.starts_with("0x") || a_s.starts_with("0X"))) {
                a_s.remove_prefix(2);
            }
            const auto r = std::from_chars(a_s.data(), a_s.data() + a_s.size(), a_out, a_base);
            return r.ec == std::errc() && r.ptr == a_s.data() + a_s.size();
        }

        // "Plugin.esm|03AD52": the ID without its load order part.
        RE::TESForm* FormOf(const std::string& a_text)
        {
            const auto    bar = a_text.find('|');
            std::uint32_t id = 0;
            const auto    data = RE::TESDataHandler::GetSingleton();
            if (!data || bar == std::string::npos || !ToNumber(Trim(std::string_view(a_text).substr(bar + 1)), id, 16)) {
                return nullptr;
            }
            return data->LookupForm(id & 0x00FFFFFF, Trim(std::string_view(a_text).substr(0, bar)));
        }

        // One key and value of the file. Returns the section's problem, or empty.
        std::string TakeKey(FileSection& a_s, const std::string& a_key, const std::string& a_value)
        {
            std::uint32_t n = 0;
            if (a_key == "quest") {
                const auto f = FormOf(a_value);
                a_s.quest = f ? f->As<RE::TESQuest>() : nullptr;
                return a_s.quest ? "" : "quest " + a_value + " is not in this game";
            }
            if (a_key == "items") {
                for (const auto& one : Split(a_value, '+')) {
                    if (const auto f = FormOf(one); f && f->IsInventoryObject()) {
                        a_s.items.push_back(f->GetFormID());
                    }
                }
                return a_s.items.empty() ? "none of its items is in this game" : "";
            }
            if (a_key == "need") {
                if (a_value.find('|') != std::string::npos) {
                    const auto f = FormOf(a_value);
                    a_s.needGlobal = f ? f->As<RE::TESGlobal>() : nullptr;
                    return a_s.needGlobal ? "" : "global " + a_value + " is not in this game";
                }
                a_s.need = ToNumber(a_value, n) && n <= 100000 ? static_cast<int>(n) : 0;
                return a_s.need > 0 ? "" : "Need is not a number";
            }
            if (a_key == "objectives") {
                for (const auto& one : Split(a_value, ',')) {
                    if (!ToNumber(one, n) || n > 0xFFFF) {
                        return "Objectives is not a list of numbers";
                    }
                    a_s.objectives.push_back(static_cast<std::uint16_t>(n));
                }
                return "";
            }
            if (a_key == "ready") {
                if (!ToNumber(a_value, n) || n > 0xFFFF) {
                    return "Ready is not a number";
                }
                a_s.ready = static_cast<std::uint16_t>(n);
                return "";
            }
            if (a_key == "label") {
                a_s.label = a_value;
                return "";
            }
            if (a_key == "alias") {
                a_s.alias = a_value;
                return "";
            }
            return "unknown word '" + a_key + "'";
        }

        bool IsOpen(const Quests::Entry& a_e, std::uint16_t a_index)
        {
            return std::ranges::any_of(a_e.objectives, [&](const Quests::Objective& o) { return o.index == a_index && o.state == 1; });
        }

        // The sections that speak for this quest right now (one per item it wants).
        std::vector<const FileSection*> SectionsFor(const Quests::Entry& a_e, RE::TESQuest* a_quest)
        {
            std::vector<const FileSection*> out;
            for (const auto& s : g_file) {
                if (s.quest != a_quest || std::ranges::none_of(s.objectives, [&](std::uint16_t o) { return IsOpen(a_e, o); })) {
                    continue;
                }
                if (s.alias.empty()) {
                    out.push_back(&s);
                    continue;
                }
                for (const auto a : a_quest->aliases) {
                    if (a && a->GetVMTypeID() == RE::BGSRefAlias::VMTYPEID && _stricmp(a->aliasName.c_str(), s.alias.c_str()) == 0) {
                        const auto ref = static_cast<RE::BGSRefAlias*>(a)->GetReference();
                        const auto base = ref ? ref->GetBaseObject() : nullptr;
                        if (base && std::ranges::find(s.items, base->GetFormID()) != s.items.end()) {
                            out.push_back(&s);
                            break;
                        }
                    }
                }
            }
            return out;
        }

        // ---- one quest ----

        struct Work
        {
            Quests::Entry*                entry = nullptr;
            RE::TESQuest*                 quest = nullptr;
            bool                          fileReady = false;  // the data file says which step means "hand it in"
            bool                          byLine = false;
            std::string                   lineItem;
            std::string                   step;  // the text rule's objective
            bool                          handIn = false;
            std::vector<std::string>      open;  // the open objectives, as the game shows them
            std::vector<int>              totals;  // the counted totals of every shown objective
        };

        // The total of "(<Global=A>/<Global=T>)" or "(<Global=A>/20)", 0 = the text counts nothing.
        int RawTotal(RE::TESQuest* a_quest, const char* a_raw)
        {
            static const std::regex total(R"rx(\(\s*<Global=[^<>]+>\s*/\s*(?:<Global=([^<>]+)>|(\d+))\s*\))rx", std::regex::icase);
            std::cmatch             m;
            if (!a_raw || !std::strchr(a_raw, '/') || !std::regex_search(a_raw, m, total)) {
                return 0;
            }
            if (m[2].matched) {
                return std::atoi(m[2].str().c_str());
            }
            const auto g = GlobalNamed(a_quest, m[1].str());
            return g ? static_cast<int>(g->value) : 0;
        }

        void SayOnce(const Quests::Entry& a_e, const Quests::Objective& a_o, const char* a_raw, const std::string& a_problem)
        {
            static std::unordered_set<std::string> said;  // this runs at every menu opening
            if (said.insert(std::format("{:08X}/{}/{}/{}", a_e.formID, a_e.instanceID, a_o.index, a_problem)).second) {
                logger::info("Item highlight: objective \"{}\" of '{}' ({:08X}) counts something but gives no item: {}.", a_raw, a_e.name,
                    a_e.formID, a_problem);
            }
        }

        // Everything the quest asks for, without the player's numbers yet.
        void Collect(Work& a_w, const std::vector<Line>& a_lines, RE::TESObjectREFR* a_giver)
        {
            auto& e = *a_w.entry;
            for (const auto& o : e.objectives) {
                if (o.state < 1 || o.state > 3) {
                    continue;
                }
                if (const int total = RawTotal(a_w.quest, RawText(a_w.quest, o.index)); total > 0) {
                    a_w.totals.push_back(total);
                }
                if (o.state == 1) {
                    const auto text = Lower(o.text);
                    a_w.open.push_back(o.text);
                    a_w.handIn = a_w.handIn || Gather::HandsOver(text) || Gather::FindsAndHandsOver(text) || Gather::ReturnsWith(text) || DeliversIt(a_w.quest, o.index);
                }
            }
            if (const auto sections = SectionsFor(e, a_w.quest); !sections.empty()) {
                bool handIn = false;
                for (const auto* s : sections) {
                    Need n;
                    n.forms = s->items;
                    n.name = !s->label.empty() ? s->label : NameOf(RE::TESForm::LookupByID(s->items.front()));
                    n.source = Gather::Source::kFile;
                    n.need = s->needGlobal ? static_cast<int>(std::ceil(s->needGlobal->value)) : s->need;
                    n.known = n.need > 0;
                    n.linked = true;
                    n.byGlobal = s->needGlobal != nullptr;
                    e.needs.push_back(std::move(n));
                    a_w.fileReady = a_w.fileReady || s->ready.has_value();
                    handIn = handIn || (s->ready && IsOpen(e, *s->ready));
                }
                if (a_w.fileReady) {
                    a_w.handIn = handIn;
                }
                return;
            }
            const bool nameless = Gather::Nameless(e.name);
            if (nameless && a_w.open.empty()) {
                return;  // 1.7.0-test12: it tells the player nothing
            }
            e.needs = NeedsByLines(a_w.quest, a_lines, a_giver);
            // Missives counts in a script: shown, or completed while the quest is still open (the items are not handed in
            // yet). Never a failed one.
            for (const auto& o : e.objectives) {
                if (o.state < 1 || o.state > 3) {
                    continue;
                }
                const auto raw = RawText(a_w.quest, o.index);
                const auto found = CountedItem(a_w.quest, raw);
                if (!found.form) {
                    if (!found.problem.empty()) {
                        SayOnce(e, o, raw, found.problem);
                    }
                    continue;
                }
                const auto id = found.form->GetFormID();
                if (std::ranges::any_of(e.needs, [&](const Need& n) { return std::ranges::find(n.forms, id) != n.forms.end(); })) {
                    continue;  // a turn-in line asks for the same item
                }
                Need n;
                n.forms = { id };
                n.name = NameOf(found.form);
                n.source = Gather::Source::kObjective;
                n.need = static_cast<int>(std::ceil(found.count));
                n.known = n.need > 0 && (o.state == 1 || a_w.handIn);  // (done, and nothing to hand over: it may be gone already)
                n.linked = true;
                n.byGlobal = true;
                n.viaAlias = true;
                e.needs.push_back(std::move(n));
            }
            // 1.7.0-test13: jobs for one thing, from the first step to the hand-in.
            std::vector<Gather::RawObjective> raws;
            for (const auto o : a_w.quest->objectives) {
                if (o) {
                    raws.push_back({ o->displayText.c_str(), IsOpen(e, o->index) });
                }
            }
            for (const auto& name : Gather::WantsOne(raws)) {
                std::string why;  // (not worth a log line: the alias may name a person)
                const auto  form = AliasItem(a_w.quest, name, true, why);
                const auto  id = form ? form->GetFormID() : 0;
                if (!form || std::ranges::any_of(e.needs, [&](const Need& n) { return std::ranges::find(n.forms, id) != n.forms.end(); })) {
                    continue;
                }
                Need n;
                n.forms = { id };
                n.name = NameOf(form);
                n.source = Gather::Source::kObjective;
                n.need = 1;
                n.known = n.linked = n.viaAlias = n.single = true;
                e.needs.push_back(std::move(n));
            }
            if (nameless) {
                Gather::OnlyNamed(e.needs, a_w.open);  // 1.9.0
            }
        }
    }

    void LoadGatherFile()
    {
        std::scoped_lock l{ g_lock };
        g_file.clear();
        std::ifstream in(kFileName);
        if (!in) {
            logger::info("Gather quests: no QuestSearchOverlay_GatherQuests.txt; only QSNO's own rules count.");
            return;
        }
        std::size_t                skipped = 0;
        std::optional<FileSection> now;
        std::string                problem;
        const auto                 finish = [&] {
            if (!now) {
                return;
            }
            if (problem.empty()) {
                problem = !now->quest ? "no Quest" : now->items.empty() ? "no Items" : now->objectives.empty() ? "no Objectives" :
                          now->need <= 0 && !now->needGlobal ? "no Need" : "";
            }
            if (problem.empty()) {
                g_file.push_back(std::move(*now));
            } else {
                ++skipped;
                logger::info("Gather quests: [{}] skipped: {}.", now->title, problem);
            }
            now.reset();
            problem.clear();
        };
        for (std::string raw; std::getline(in, raw);) {
            if (raw.starts_with("\xEF\xBB\xBF")) {
                raw.erase(0, 3);
            }
            const auto line = Trim(raw);
            if (line.empty() || line.front() == ';' || line.front() == '#') {
                continue;
            }
            if (line.front() == '[') {
                finish();
                now.emplace();
                now->title = Trim(std::string_view(line).substr(1, std::min(line.find(']'), line.size()) - 1));
                continue;
            }
            if (!now || !problem.empty()) {
                continue;
            }
            const auto eq = line.find('=');
            if (eq == std::string::npos) {
                problem = "'" + line + "' has no =";
            } else {
                problem = TakeKey(*now, Lower(Trim(std::string_view(line).substr(0, eq))), Trim(std::string_view(line).substr(eq + 1)));
            }
        }
        finish();
        logger::info("Gather quests: {} section(s) read, {} skipped.", g_file.size(), skipped);
    }

    void Mark(Quests::Snapshot& a_snap, bool a_log)
    {
        if (!a_snap.playerListValid || !Player()) {
            return;
        }
        std::scoped_lock l{ g_lock };
        const bool       showReady = Settings::Get().showReady;
        const auto       start = std::chrono::steady_clock::now();
        if (!g_topicsBuilt) {
            BuildTopics();
        }
        std::size_t       scanned = 0, byLine = 0, byText = 0, byCount = 0, tooFew = 0, evalFaults = 0, counted = 0;
        std::vector<Work> work;
        for (auto& e : a_snap.entries) {
            e.needs.clear();
            if (e.completed || e.failed || e.oldRun || IsBounty(e)) {
                continue;
            }
            const auto quest = RE::TESForm::LookupByID<RE::TESQuest>(e.formID);
            if (!quest || !quest->IsRunning()) {
                continue;
            }
            auto& w = work.emplace_back();
            w.entry = &e;
            w.quest = quest;
            static const std::vector<Line> none;
            const bool  nameless = Gather::Nameless(e.name);
            const bool  silent = nameless && std::ranges::none_of(e.objectives, [](const Quests::Objective& o) { return o.state == 1; });
            const auto& lines = silent ? none : LinesOf(quest, scanned);
            const auto  giver = lines.empty() ? nullptr : QuestGiver(quest);
            if (showReady) {
                for (const auto& line : nameless ? none : lines) {  // test12: READY by its objectives only
                    const int r = EvalAll(line.info, giver, Player());
                    evalFaults += r == -2 ? 1 : 0;
                    if (r == 1) {
                        const auto forms = FormsOf(quest, line.asks.front());
                        w.byLine = true;
                        w.lineItem = forms.empty() ? "" : NameOf(forms.front());
                        break;
                    }
                }
                w.step = ByObjective(e, [&](const Quests::Objective& o) { return DeliversIt(quest, o.index); });
            }
            Collect(w, lines, giver);
        }
        // One look into the player's bags for all of them.
        std::unordered_map<std::uint32_t, int> bags;
        for (const auto& w : work) {
            for (const auto& n : w.entry->needs) {
                for (const auto f : n.forms) {
                    bags.emplace(f, 0);
                }
            }
        }
        const auto look = std::chrono::steady_clock::now();
        if (!bags.empty()) {
            for (const auto& [object, count] : Player()->GetInventoryCounts([&](RE::TESBoundObject& a_o) { return bags.contains(a_o.GetFormID()); })) {
                bags[object->GetFormID()] = std::max(0, static_cast<int>(count));
            }
        }
        const auto bagsMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - look).count();
        for (auto& w : work) {
            auto& e = *w.entry;
            for (auto& n : e.needs) {
                n.have = 0;
                for (const auto f : n.forms) {
                    n.have += bags[f];
                }
                counted += n.known ? 1 : 0;
            }
            Gather::Link(e.needs, w.open, w.totals);
            const auto verdict = Gather::Judge(e.needs, w.open, w.handIn);
            if (!showReady) {
                continue;
            }
            const bool ownReady = w.fileReady;
            const bool asBefore = w.byLine || !w.step.empty();
            if (ownReady ? verdict.enough : (asBefore || verdict.enough) && !verdict.tooFew) {
                e.ready = true;
                if (w.byLine && !ownReady) {
                    e.readyWhy = w.lineItem.empty() ? "You have what the turn-in needs." : "You have the " + w.lineItem + " to hand in.";
                    ++byLine;
                } else if (!w.step.empty()) {
                    e.readyWhy = "Next step: " + w.step;
                    ++byText;
                } else {
                    e.readyWhy = "You have what the turn-in needs.";
                    ++byCount;
                }
            } else if (asBefore) {
                ++tooFew;
            }
        }
        if (!a_log) {
            return;
        }
        const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        logger::info("Ready: {} of {} running quests ready ({} by the turn-in line, {} by the objective, {} by the count), {} held back (too few "
                     "items); {} item count(s); {} quest(s) scanned for turn-in lines this time; {} fault(s) ({} read, this session); {:.1f} ms "
                     "(bags {:.1f} ms).",
            byLine + byText + byCount, work.size(), byLine, byText, byCount, tooFew, counted, scanned, evalFaults, g_faults, ms, bagsMs);
    }

    std::vector<WantedItem> Wanted(const Quests::Snapshot& a_snap)
    {
        std::vector<WantedItem> out;
        const bool              showReady = Settings::Get().showReady;
        for (const auto& e : a_snap.entries) {
            for (const auto& n : e.needs) {
                if (n.forms.size() > kMaxListMarks) {
                    continue;
                }
                for (const auto form : n.forms) {
                    if (std::ranges::any_of(out, [&](const WantedItem& w) { return w.form == form && w.quest == e.formID; })) {
                        continue;
                    }
                    auto& w = out.emplace_back();
                    w.form = form;
                    w.quest = e.formID;
                    w.itemName = n.forms.size() == 1 && n.source != Gather::Source::kFile ? n.name : NameOf(RE::TESForm::LookupByID(form));
                    w.questName = e.name;
                    w.need = n.need;
                    w.have = n.have;
                    w.known = n.known;
                    w.source = n.source;
                    w.byGlobal = n.byGlobal;
                    w.viaAlias = n.viaAlias;
                    w.tracked = e.active;
                    // 1.7.0-test11: per item where the number is sure; Missives stays with the quest's READY, as before.
                    // test13: but a job for one thing has no count of its own, so there the player's bags decide.
                    w.ready = showReady && (n.known && (n.single || n.source != Gather::Source::kObjective) ? n.Enough() : e.ready);
                }
            }
        }
        return out;
    }
}

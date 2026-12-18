#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <regex>
#include <string>
#include <string_view>
#include <vector>

// 1.7.0-test11: the decisions behind "you need 20, you carry 12", with no game types in them, so
// tools/test_gather_rules.cpp can run them without Skyrim. Ready.cpp reads the game and asks these functions.
namespace QSO::Gather
{
    // ---- one turn-in line's conditions ----

    enum class Op : std::uint8_t
    {
        kEqual,
        kNotEqual,
        kGreater,
        kAtLeast,
        kLess,
        kAtMost
    };

    inline bool Compare(double a_left, Op a_op, double a_right)
    {
        switch (a_op) {
        case Op::kEqual: return a_left == a_right;
        case Op::kNotEqual: return a_left != a_right;
        case Op::kGreater: return a_left > a_right;
        case Op::kAtLeast: return a_left >= a_right;
        case Op::kLess: return a_left < a_right;
        case Op::kAtMost: return a_left <= a_right;
        }
        return false;
    }

    // The number an "is the item there" condition asks for; 0 = it does not ask for the item (it checks for too few).
    inline int AskedCount(Op a_op, double a_value)
    {
        switch (a_op) {
        case Op::kEqual: return a_value >= 1.0 ? static_cast<int>(std::ceil(a_value)) : 0;
        case Op::kNotEqual: return a_value == 0.0 ? 1 : 0;
        case Op::kGreater: return a_value >= 0.0 ? static_cast<int>(std::floor(a_value)) + 1 : 0;
        case Op::kAtLeast: return a_value >= 1.0 ? static_cast<int>(std::ceil(a_value)) : 0;
        default: return 0;
        }
    }

    enum class Kind : std::uint8_t
    {
        kStage,      // GetStage: current = the quest's stage now
        kStageDone,  // GetStageDone: current = 1 done, 0 not
        kSelector,   // a global that picks one of several lines (another line of the quest wants another value of it)
        kIgnored,    // about the speaker, or chance: says nothing about the item
        kItem,       // an item count of its own (judged apart)
        kOther
    };

    struct Condition
    {
        Kind   kind = Kind::kOther;
        bool   orNext = false;  // joined with the next condition by OR
        Op     op = Op::kEqual;
        double value = 0.0;
        double current = 0.0;   // kStage, kStageDone, kSelector
        bool   passes = false;  // kOther
    };

    enum class Step : std::uint8_t
    {
        kNow,      // everything but the items and the speaker fits
        kLater,    // waits for a stage the quest has not reached
        kOver,     // cannot apply any more
        kUnclear   // something else does not fit, and the rules can't say what that means
    };

    inline Step StepOf(const Condition& a_c)
    {
        const bool ok = a_c.kind == Kind::kOther ? a_c.passes : Compare(a_c.current, a_c.op, a_c.value);
        switch (a_c.kind) {
        case Kind::kIgnored:
        case Kind::kItem:
            return Step::kNow;
        case Kind::kStage:  // stages only go up
            if (ok) {
                return Step::kNow;
            }
            return a_c.op == Op::kLess || a_c.op == Op::kAtMost || (a_c.op == Op::kEqual && a_c.current > a_c.value) ? Step::kOver : Step::kLater;
        case Kind::kStageDone:
            return ok ? Step::kNow : a_c.current != 0.0 ? Step::kOver : Step::kLater;  // done when it must not be = over
        case Kind::kSelector:
            return ok ? Step::kNow : Step::kOver;
        case Kind::kOther:
            return ok ? Step::kNow : Step::kUnclear;
        }
        return Step::kUnclear;
    }

    // Skyrim's lists: conditions joined by OR form a group, groups are joined by AND.
    inline Step StepOf(const std::vector<Condition>& a_list)
    {
        bool later = false, unclear = false;
        for (std::size_t i = 0; i < a_list.size();) {
            bool now = false, wait = false, odd = false;
            for (;; ++i) {
                const auto s = StepOf(a_list[i]);
                now = now || s == Step::kNow;
                wait = wait || s == Step::kLater;
                odd = odd || s == Step::kUnclear;
                if (!a_list[i].orNext || i + 1 == a_list.size()) {
                    ++i;
                    break;
                }
            }
            if (now) {
                continue;
            }
            if (!wait && !odd) {
                return Step::kOver;
            }
            later = later || wait;
            unclear = unclear || odd;
        }
        return later ? Step::kLater : unclear ? Step::kUnclear : Step::kNow;
    }

    // ---- words ----

    inline std::string Lower(std::string_view a_s)
    {
        std::string out(a_s);
        std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return out;
    }

    inline bool IsWordChar(char a_c)
    {
        const auto c = static_cast<unsigned char>(a_c);
        return std::isalnum(c) != 0 || c >= 0x80;
    }

    // 1.7.0-test12: a quest without a name is mostly a helper of the game or of a mod ("Buy lumber for building your house"
    // holds every line of a steward and a lumber seller). Its turn-in lines say nothing the player could follow, so it gives
    // no READY by them. The data file may still name such a quest. 1.9.0: a few are real fetch quests (Gray Fox Cowl), so an
    // item counts when an open objective names it (OnlyNamed).
    inline bool Nameless(std::string_view a_name) { return std::ranges::none_of(a_name, IsWordChar); }

    // a_word stands in a_text as whole words; a plural ending may follow. Both lower case.
    inline bool HasWords(std::string_view a_text, std::string_view a_word)
    {
        if (a_word.size() < 3) {
            return false;
        }
        for (auto at = a_text.find(a_word); at != std::string_view::npos; at = a_text.find(a_word, at + 1)) {
            if (at > 0 && IsWordChar(a_text[at - 1])) {
                continue;
            }
            auto end = at + a_word.size();
            for (const std::string_view plural : { std::string_view("es"), std::string_view("s") }) {
                if (a_text.substr(end).starts_with(plural) && (end + plural.size() == a_text.size() || !IsWordChar(a_text[end + plural.size()]))) {
                    return true;
                }
            }
            if (end == a_text.size() || !IsWordChar(a_text[end])) {
                return true;
            }
        }
        return false;
    }

    // "20", or "twenty", as a word of its own.
    inline bool HasNumber(std::string_view a_text, int a_number)
    {
        static constexpr const char* kWords[] = { "zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten",
            "eleven", "twelve" };
        const auto whole = [&](std::string_view a_w) {
            for (auto at = a_text.find(a_w); at != std::string_view::npos; at = a_text.find(a_w, at + 1)) {
                const auto end = at + a_w.size();
                if ((at == 0 || !IsWordChar(a_text[at - 1])) && (end == a_text.size() || !IsWordChar(a_text[end]))) {
                    return true;
                }
            }
            return false;
        };
        if (whole(std::to_string(a_number))) {
            return true;
        }
        if (a_number >= 0 && a_number < static_cast<int>(std::size(kWords))) {
            return whole(kWords[a_number]);
        }
        return (a_number == 20 && whole("twenty")) || (a_number == 30 && whole("thirty"));
    }

    // One longer word of the item's name stands in the text ("grapes" of "Jazbay Grapes"). Both lower case.
    inline bool SharesWord(std::string_view a_text, std::string_view a_name)
    {
        for (std::size_t i = 0; i < a_name.size();) {
            while (i < a_name.size() && !IsWordChar(a_name[i])) {
                ++i;
            }
            auto end = i;
            while (end < a_name.size() && IsWordChar(a_name[end])) {
                ++end;
            }
            auto word = a_name.substr(i, end - i);
            if (word.size() > 4 && word.ends_with('s')) {
                word.remove_suffix(1);
            }
            if (word.size() >= 4 && HasWords(a_text, word)) {
                return true;
            }
            i = end;
        }
        return false;
    }

    // The last "(12/20)" of a text. False = none.
    inline bool CountIn(std::string_view a_text, int& a_have, int& a_need)
    {
        bool found = false;
        for (std::size_t slash = a_text.find('/'); slash != std::string_view::npos; slash = a_text.find('/', slash + 1)) {
            auto b = slash, e = slash + 1;
            while (b > 0 && a_text[b - 1] == ' ') {
                --b;
            }
            auto first = b;
            while (first > 0 && std::isdigit(static_cast<unsigned char>(a_text[first - 1]))) {
                --first;
            }
            while (e < a_text.size() && a_text[e] == ' ') {
                ++e;
            }
            auto last = e;
            while (last < a_text.size() && std::isdigit(static_cast<unsigned char>(a_text[last]))) {
                ++last;
            }
            if (first == b || last == e || b - first > 6 || last - e > 6) {
                continue;
            }
            a_have = std::atoi(std::string(a_text.substr(first, b - first)).c_str());
            a_need = std::atoi(std::string(a_text.substr(e, last - e)).c_str());
            found = true;
        }
        return found;
    }

    inline bool IsPayment(std::string_view a_lower) { return a_lower.starts_with("pay") || a_lower.find(" gold") != std::string_view::npos; }

    // 1.9.1: "Give Madras a few days to get the project started", "Give Megara some time": what is given is time, so the quest
    // only waits. The words before the time name a person, so "Give the letter to Sam in two days" and "Give Sam the Book of
    // Time" are no match. Lower case.
    inline bool GivesTime(std::string_view a_lower)
    {
        static const std::regex rx(
            R"rx(give\s+(?:(?!to\b|in\b|within\b|after\b|before\b|for\b|every\b|of\b)\S+\s+){0,4}?)rx"
            R"rx((?:(?:an?|one|two|three|four|five|six|seven|several|some|\d+|a\s+few|a\s+couple(?:\s+of)?)\s+(?:more\s+)?)rx"
            R"rx((?:minute|hour|day|night|week|month|moment)s?|(?:some\s+|more\s+|enough\s+|a\s+little\s+|a\s+bit\s+of\s+)*time))rx"
            R"rx((?=\s*(?:$|[.,;:!(]|to\b)).*)rx");
        return a_lower.starts_with("give ") && std::regex_match(a_lower.begin(), a_lower.end(), rx);
    }

    // The objective hands something over: "Bring / Deliver / Give <thing>", "Return / Take <thing> to". Never a bare
    // "Return to X" (a story step). Lower case.
    inline bool HandsOver(std::string_view a_lower)
    {
        if (IsPayment(a_lower)) {
            // "Give the Gold Ore to X" hands an ore over, not money
            if (a_lower.starts_with("pay") || a_lower.find(" gold ore") == std::string_view::npos) {
                return false;
            }
        }
        if (GivesTime(a_lower)) {
            return false;
        }
        for (const std::string_view verb : { "bring ", "deliver ", "give " }) {
            if (a_lower.starts_with(verb)) {
                return true;
            }
        }
        for (const std::string_view verb : { "return ", "take " }) {
            if (a_lower.starts_with(verb)) {
                const auto rest = a_lower.substr(verb.size());
                // 1.9.1: "Return in a few days to check up on it" only waits
                if (!rest.starts_with("to ") && !rest.starts_with("in ") && !rest.starts_with("after ") &&
                    rest.find(" to ") != std::string_view::npos) {
                    return true;
                }
            }
        }
        return false;
    }

    // 1.9.1: one step finds it and hands it over: "Gather and return any ruined books to Latoria", "Find the amulet and give it
    // to Serana". Only beside an item count: the step is open from the start, so its text alone says nothing about READY.
    // Lower case.
    inline bool FindsAndHandsOver(std::string_view a_lower)
    {
        if (IsPayment(a_lower)) {
            return false;
        }
        for (const std::string_view verb : { " and return ", " and bring ", " and give ", " and deliver " }) {
            if (const auto at = a_lower.find(verb); at != std::string_view::npos) {
                const auto rest = a_lower.substr(at + verb.size());
                if (!rest.starts_with("to ") && rest.find(" to ") != std::string_view::npos && !GivesTime(a_lower.substr(at + 5))) {
                    return true;
                }
            }
        }
        return false;
    }

    // 1.7.0-test13: jobs for one thing (Missives Expansion: books, jewellery, toys). Both read the objective's text as
    // written in the plugin and return the name of the alias that holds the item, or empty. The item must be the whole goal:
    // "Find a copy of the <Alias=Book>", "Find or craft a <Alias=Book>", "Catch a <Alias=Book>", never "... in <Alias=Hold>".
    inline std::string FindsOne(const char* a_raw)
    {
        static const std::regex rx(R"rx(\s*(?:find or craft|find|catch)\s+(?:a copy of\s+)?(?:(?:an?|the)\s+)?<Alias=([^<>]+)>\s*\.?\s*)rx", std::regex::icase);
        std::cmatch             m;
        return a_raw && std::strchr(a_raw, '<') && std::regex_match(a_raw, m, rx) ? Lower(m[1].str()) : std::string();
    }

    // "Deliver the <Alias=Book> to <Alias=QuestGiver>". By the tag, not by the words: "Deliver the Gold Ring to" is no payment.
    inline std::string DeliversOne(const char* a_raw)
    {
        static const std::regex rx(R"rx(\s*(?:deliver|bring|give|return|take)\s+(?:(?:an?|the)\s+)?<Alias=([^<>]+)>\s+(?:back\s+)?to\s.*)rx", std::regex::icase);
        std::cmatch             m;
        return a_raw && std::strchr(a_raw, '<') && std::regex_match(a_raw, m, rx) ? Lower(m[1].str()) : std::string();
    }

    struct RawObjective
    {
        const char* raw = nullptr;
        bool        open = false;  // shown and not done
    };

    // The aliases whose one item the quest wants right now: an open objective finds it or delivers it. Only where the quest
    // has both steps for the same alias, so "Find the <Alias=X>" alone (a person, a placed thing of another mod) gives
    // nothing. Missives Expansion completes the find step and shows the Deliver step once you carry the item (or shows only
    // Deliver when you had it already), and goes back when you lose it.
    inline std::vector<std::string> WantsOne(const std::vector<RawObjective>& a_all)
    {
        std::vector<std::string> out;
        for (const auto& o : a_all) {
            if (!o.open) {
                continue;
            }
            auto name = FindsOne(o.raw);
            if (name.empty()) {
                name = DeliversOne(o.raw);
            }
            if (!name.empty() && std::ranges::find(out, name) == out.end() &&
                std::ranges::any_of(a_all, [&](const RawObjective& p) { return FindsOne(p.raw) == name; }) &&
                std::ranges::any_of(a_all, [&](const RawObjective& p) { return DeliversOne(p.raw) == name; })) {
                out.push_back(std::move(name));
            }
        }
        return out;
    }

    // "Return to Sinderion with 30 Crimson Nirnroot". Lower case. Only used next to a sure count.
    inline bool ReturnsWith(std::string_view a_lower)
    {
        return a_lower.starts_with("return to ") && a_lower.find(" with ") != std::string_view::npos && !IsPayment(a_lower);
    }

    // ---- items against the player's bags ----

    enum class Source : std::uint8_t
    {
        kDialogue,   // a turn-in line
        kObjective,  // the objective counts it (Missives)
        kFile        // QuestSearchOverlay_GatherQuests.txt
    };

    struct Need
    {
        std::vector<std::uint32_t> forms;  // base forms that count together
        std::string                name;
        Source                     source = Source::kDialogue;
        int                        need = 0;       // the highest number asked
        int                        have = 0;
        bool                       known = false;  // the number is sure, the line applies now and it looks at the player's bags
        bool                       linked = false; // the quest's own open text names it (or the data file does)
        bool                       byGlobal = false;
        bool                       viaAlias = false;
        bool                       single = false;  // 1.7.0-test13: a job for one thing ("Find a <Alias=Book>"), no count in its text
        int                        together = -1;  // items asked for by one and the same line share this number
        // Judge() fills these:
        bool show = false;   // the overlay may show "12/20"
        bool still = false;  // and may add "you still need 8 more"

        [[nodiscard]] bool Enough() const { return have >= need; }
    };

    // Marks the needs that the quest's open objectives (as the game shows them) talk about. a_totals: the totals of every
    // shown objective, done ones too ("Find Jazbay Grapes (20/20)", then "Bring them to ...").
    inline void Link(std::vector<Need>& a_needs, const std::vector<std::string>& a_open, const std::vector<int>& a_totals)
    {
        const auto sure = std::ranges::count_if(a_needs, [](const Need& n) { return n.known && !n.single; });  // 1.9.1: !single
        for (auto& n : a_needs) {
            if (n.linked || !n.known) {
                continue;
            }
            const auto name = Lower(n.name);
            for (const auto& o : a_open) {
                const auto text = Lower(o);
                n.linked = n.linked || HasWords(text, name) || (n.need >= 2 && SharesWord(text, name) && (sure == 1 || HasNumber(text, n.need)));
            }
            n.linked = n.linked || (sure == 1 && n.need >= 2 && std::ranges::find(a_totals, n.need) != a_totals.end());
        }
    }

    // 1.9.0, for a quest without a name: only the items that one of its open objectives names stay. a_open: as the game shows
    // them.
    inline void OnlyNamed(std::vector<Need>& a_needs, const std::vector<std::string>& a_open)
    {
        std::erase_if(a_needs, [&](const Need& n) {
            const auto name = Lower(n.name);
            return std::ranges::none_of(a_open, [&](const std::string& o) { return HasWords(Lower(o), name); });
        });
    }

    struct Verdict
    {
        bool tooFew = false;   // a known, linked item is short: READY must not stand
        bool enough = false;   // every known item is there, at least one is linked, and an open objective hands over
    };

    // Same-named items (four books all called the same): sure only when one line wants them all. Otherwise they may be
    // versions of one thing, and one of them is enough.
    inline bool MaybeAlternatives(const std::vector<Need>& a_needs, const Need& a_n)
    {
        return std::ranges::any_of(a_needs, [&](const Need& o) {
            return &o != &a_n && o.known && !o.name.empty() && o.name == a_n.name && (o.together < 0 || o.together != a_n.together);
        });
    }

    inline Verdict Judge(std::vector<Need>& a_needs, const std::vector<std::string>& a_open, bool a_handIn)
    {
        Verdict v;
        bool    linked = false, allThere = true, choiceMet = false, choiceShort = false;
        // "Bring nightshade or deathbell": one of the two is enough
        const bool choice = std::ranges::any_of(a_open, [&](const std::string& o) {
            const auto text = Lower(o);
            return text.find(" or ") != std::string::npos && std::ranges::count_if(a_needs, [&](const Need& n) {
                return n.known && HasWords(text, Lower(n.name));
            }) >= 2;
        });
        const bool oneThing = std::ranges::any_of(a_needs, [](const Need& n) { return n.known && n.single; });
        const auto sureNeeds = std::ranges::count_if(a_needs, [](const Need& n) { return n.known && n.source != Source::kObjective; });
        for (auto& n : a_needs) {
            if (!n.known) {
                continue;
            }
            const bool versions = MaybeAlternatives(a_needs, n);
            if (n.source == Source::kObjective) {  // Missives: its own script and text decide READY, as before
                n.still = a_handIn && !n.Enough() && !n.single;
                n.show = !n.single;  // "Find a copy of X" needs no "0/1"
                if (n.single || oneThing) {  // 1.9.1: a counted job beside a job for one thing counts too
                    linked = true;
                    allThere = allThere && n.Enough();
                    v.tooFew = v.tooFew || (a_handIn && !n.Enough());
                }
            } else {
                n.show = !versions && (n.need >= 2 || (n.linked && sureNeeds >= 2));
                n.still = n.linked && !versions && !choice && a_handIn && !n.Enough();
                if (n.linked) {
                    linked = true;
                    const bool met = n.Enough() || (versions && std::ranges::any_of(a_needs, [&](const Need& o) {
                        return o.known && o.name == n.name && o.have > 0;
                    }));
                    choiceMet = choiceMet || (choice && met);
                    (choice ? choiceShort : v.tooFew) |= !met;
                    allThere = allThere && (met || choice);
                } else {
                    allThere = allThere && n.Enough();
                }
            }
            // The game's own text shows the same count already.
            for (const auto& o : a_open) {
                int have = 0, need = 0;
                if (CountIn(o, have, need) && need == n.need && have == std::min(n.have, n.need)) {
                    n.show = false;
                }
            }
        }
        if (choice) {
            v.tooFew = v.tooFew || (choiceShort && !choiceMet);
            allThere = allThere && choiceMet;
        }
        v.enough = linked && allThere && !v.tooFew && a_handIn;
        return v;
    }
}

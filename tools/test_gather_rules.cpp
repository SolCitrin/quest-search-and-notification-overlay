// 1.7.0-test11: runs src/quests/GatherRules.h without Skyrim, on real quests' conditions and texts (form IDs shortened).
// tools/Test-GatherRules.ps1 compiles and runs it.
#include "../src/quests/GatherRules.h"

#include <cstdio>

using namespace QSO::Gather;

static int failed = 0, passed = 0;

static void Check(bool a_ok, const char* a_what)
{
    (a_ok ? passed : failed)++;
    if (!a_ok) {
        std::printf("FAIL  %s\n", a_what);
    }
}

static Condition Stage(double a_now, Op a_op, double a_value) { return { Kind::kStage, false, a_op, a_value, a_now, false }; }
static Condition Done(bool a_done, double a_want) { return { Kind::kStageDone, false, Op::kEqual, a_want, a_done ? 1.0 : 0.0, false }; }
static Condition Or(Condition a_c)
{
    a_c.orNext = true;
    return a_c;
}

static Need Item(std::uint32_t a_form, const char* a_name, int a_need, int a_have, int a_together = 1)
{
    Need n;
    n.forms = { a_form };
    n.name = a_name;
    n.need = a_need;
    n.have = a_have;
    n.known = true;
    n.together = a_together;
    return n;
}

struct Case
{
    std::vector<Need>        needs;
    std::vector<std::string> open;
    std::vector<int>         totals;
    Verdict                  v;

    Case(std::vector<Need> a_needs, std::vector<std::string> a_open, std::vector<int> a_totals = {}) :
        needs(std::move(a_needs)), open(std::move(a_open)), totals(std::move(a_totals))
    {
        bool handIn = false;
        for (const auto& o : open) {
            handIn = handIn || HandsOver(Lower(o)) || FindsAndHandsOver(Lower(o)) || ReturnsWith(Lower(o));
        }
        Link(needs, open, totals);
        v = Judge(needs, open, handIn);
    }
};

int main()
{
    // ---- counts asked ----
    Check(AskedCount(Op::kAtLeast, 20) == 20, ">= 20");
    Check(AskedCount(Op::kGreater, 19) == 20, "> 19");
    Check(AskedCount(Op::kEqual, 1) == 1, "== 1");
    Check(AskedCount(Op::kNotEqual, 0) == 1, "!= 0");
    Check(AskedCount(Op::kEqual, 0) == 0, "== 0 asks for nothing");
    Check(AskedCount(Op::kLess, 20) == 0, "< 20 asks for nothing");

    // ---- lines ----
    Check(StepOf({ Stage(20, Op::kAtLeast, 20), Done(false, 0) }) == Step::kNow, "Few and Far: item still wanted");
    Check(StepOf({ Stage(20, Op::kAtLeast, 20), Done(true, 0) }) == Step::kOver, "Few and Far: item handed in");
    Check(StepOf({ Stage(10, Op::kAtLeast, 20), Done(false, 0) }) == Step::kLater, "stage not reached");
    Check(StepOf({ Stage(30, Op::kEqual, 20) }) == Step::kOver, "== a stage that is past");
    Check(StepOf({ Stage(10, Op::kEqual, 20) }) == Step::kLater, "== a stage to come");
    Check(StepOf({ Stage(30, Op::kLess, 20) }) == Step::kOver, "< a stage that is past");
    Check(StepOf({ Done(false, 1) }) == Step::kLater, "needs a stage that is not done yet");
    Check(StepOf({ Or(Stage(30, Op::kEqual, 20)), Stage(30, Op::kEqual, 30) }) == Step::kNow, "OR: one fits");
    Check(StepOf({ Or(Stage(40, Op::kEqual, 20)), Stage(40, Op::kEqual, 30) }) == Step::kOver, "OR: both past");
    Check(StepOf({ Or(Stage(25, Op::kEqual, 20)), Stage(25, Op::kEqual, 30) }) == Step::kLater, "OR: one to come");
    Check(StepOf({ Condition{ Kind::kSelector, false, Op::kEqual, 2, 1, false } }) == Step::kOver, "another variant of the quest");
    Check(StepOf({ Condition{ Kind::kOther, false, Op::kEqual, 1, 0, false } }) == Step::kUnclear, "something else fails");
    Check(StepOf({ Condition{ Kind::kIgnored }, Condition{ Kind::kItem } }) == Step::kNow, "the speaker and items say nothing");

    // ---- texts ----
    Check(HasWords("bring 20 jazbay grapes to avrusa", "jazbay grapes"), "words");
    Check(HasWords("bring two flawless sapphires, ", "flawless sapphire"), "plural");
    Check(!HasWords("gather ironbark", "iron"), "half a word");
    Check(HasNumber("bring 20 deathbell", 20) && !HasNumber("bring 120 deathbell", 20), "numbers are whole");
    Check(HasNumber("bring two sapphires", 2), "number words");
    int a = 0, b = 0;
    Check(CountIn("Find Jazbay Grapes (12/20)", a, b) && a == 12 && b == 20, "count in a text");
    Check(CountIn("Collect pelts ( 3 / 10 )", a, b) && a == 3 && b == 10, "count with spaces");
    Check(!CountIn("Talk to the man/woman", a, b), "no count");
    Check(HandsOver("bring the jazbay grapes to avrusa sarethi") && !HandsOver("return to avrusa sarethi"), "hand-in texts");
    Check(!HandsOver("bring 500 gold to the jarl") && !HandsOver("pay the bounty"), "payments");
    Check(HandsOver("bring flawless sapphires, gold ore and a mammoth tusk to madesi"), "gold ore is no payment");
    Check(ReturnsWith("return to sinderion with 30 crimson nirnroots"), "return with");
    // 1.9.1 (item 106): real texts of Legacy of the Dragonborn and LoreRim that only wait
    for (const char* t : { "give madras a few days to get the project started", "give latoria a day to decipher the pages",
             "give auryen a couple days to prepare", "give auryen a couple of days", "give ikard time", "give ikard time to work.",
             "give megara some time", "give him some more time to think", "give captain aldis two more days", "return in a few days to check up on madras",
             "give it time" }) {
        Check(!HandsOver(t), t);
    }
    for (const char* t : { "give the letter to sam in two days", "give sam the book of time", "give the note to ikard", "give the amulet of time to talos",
             "give one day old bread to brenuin", "return the index to urag", "give serana the elder scroll", "give the time crystal to neloth",
             "bring the ore to him within three days", "take the in between book to urag" }) {
        Check(HandsOver(t), t);
    }
    for (const char* t : { "gather and return any ruined books to latoria", "find the amulet and give it to serana", "collect the pelts and bring them to temba" }) {
        Check(FindsAndHandsOver(t) && !HandsOver(t), t);  // never by the text alone: the step is open before anything is found
    }
    for (const char* t : { "find the caravan and return to ahkari", "collect 500 gold and bring it to maven", "talk to ikard and give him time to think" }) {
        Check(!FindsAndHandsOver(t), t);
    }
    {
        Case c({ Item(1, "Ruined Book", 20, 12) }, { "Gather and return any ruined books to Latoria" });
        Check(c.v.tooFew && !c.v.enough, "One Man's Junk 12/20: not READY");
        Case d({ Item(1, "Ruined Book", 20, 20) }, { "Gather and return any ruined books to Latoria" });
        Check(d.v.enough && !d.v.tooFew, "One Man's Junk 20/20: READY");
    }

    // ---- quests ----
    {
        Case c({ Item(1, "Jazbay Grapes", 20, 12) }, { "Bring the Jazbay Grapes to Avrusa Sarethi" }, { 20 });
        Check(c.v.tooFew && !c.v.enough && c.needs[0].show && c.needs[0].still, "Smooth Jazbay 12/20");
    }
    {
        Case c({ Item(1, "Jazbay Grapes", 20, 12) }, { "Bring the Jazbay to Avrusa Sarethi" });
        Check(c.v.tooFew && c.needs[0].still, "Smooth Jazbay: the game's real text, half the name, no total");
    }
    {
        Case c({ Item(1, "Jazbay Grapes", 20, 20) }, { "Bring the grapes to Avrusa Sarethi" }, { 20 });
        Check(!c.v.tooFew && c.v.enough && c.needs[0].show && !c.needs[0].still, "Smooth Jazbay 20/20, linked by the total");
    }
    {
        Case c({ Item(1, "Jazbay Grapes", 20, 12) }, { "Find Jazbay Grapes (12/20)" }, { 20 });
        Check(!c.needs[0].show && c.v.tooFew && !c.needs[0].still, "the game's text shows the same count: not twice");
    }
    {
        Case c({ Item(1, "Jazbay Grapes", 20, 12) }, { "Find Jazbay Grapes (20/20)" }, { 20 });
        Check(c.needs[0].show, "the game's text is out of date: shown");
    }
    {
        Case c({ Item(1, "Crimson Nirnroot", 30, 1) }, { "Return to Sinderion's field with 30 Crimson Nirnroots" });
        Check(c.v.tooFew && c.needs[0].still, "A Return to Your Roots 1/30");
    }
    {
        Case c({ Item(1, "Flawless Sapphire", 2, 2, 1), Item(2, "Mammoth Tusk", 1, 0, 2), Item(3, "Gold Ore", 1, 1, 3) },
            { "Bring two flawless sapphires, a mammoth tusk and gold ore to Madesi" });
        Check(c.v.tooFew && c.needs[0].Enough() && !c.needs[1].Enough() && c.needs[1].show && c.needs[2].show, "Ringmaker: the tusk is missing");
    }
    {
        Case c({ Item(2, "Mammoth Tusk", 1, 1, 2) }, { "Bring two flawless sapphires, a mammoth tusk and gold ore to Madesi" });
        Check(!c.v.tooFew && c.v.enough, "Ringmaker: the rest is handed in");
    }
    {
        Case c({ Item(1, "Nirnroot", 20, 20, 1), Item(2, "Nightshade", 20, 3, 2), Item(3, "Deathbell", 20, 0, 3) },
            { "Bring 20 nirnroot to Ingun", "Bring 20 nightshade to Ingun", "Bring 20 deathbell to Ingun" });
        Check(c.v.tooFew && c.needs[0].Enough() && c.needs[1].show && c.needs[1].still && !c.needs[0].still, "Few and Far Between, part way");
    }
    {
        Case c({ Item(1, "Nightshade", 1, 1, 1), Item(2, "Deathbell", 1, 0, 2) }, { "Bring nightshade or deathbell to Elgrim" });
        Check(!c.v.tooFew && c.v.enough && !c.needs[1].still, "one of two is enough");
    }
    {
        Case c({ Item(1, "Strange Amulet", 1, 1, 1), Item(2, "Strange Amulet", 1, 0, 2) }, { "Bring the Strange Amulet to Calixto" });
        Check(!c.v.tooFew && !c.needs[0].show && !c.needs[1].show, "two versions of one thing: one is enough, no count");
    }
    {
        Case c({ Item(1, "Sword", 1, 0) }, { "Return to Whiterun" });
        Check(!c.v.tooFew && !c.v.enough && !c.needs[0].show, "item not named: today's rule stays");
    }
    {
        Case c({ Item(1, "Amren's Family Sword", 1, 1) }, { "Return the sword to Amren" });
        Check(!c.needs[0].show && !c.v.tooFew, "a single item needs no count");
    }
    {
        auto n = Item(1, "Scathecraw", 10, 0);
        n.known = false;
        Case c({ n }, { "Bring 10 Scathecraw to Elmus" });
        Check(!c.v.tooFew && !c.v.enough && !c.needs[0].show, "number not sure: READY is left alone");
    }
    {
        auto n = Item(1, "Iron Ore", 10, 4);
        n.source = Source::kObjective;
        n.linked = true;
        Case c({ n }, { "Gather Iron Ore (4/10)" });
        Check(!c.v.tooFew && !c.v.enough && !c.needs[0].show, "Missives: its own text counts, READY untouched");
        Case d({ n }, { "Return the Iron Ore to Solitude" });
        Check(!d.v.tooFew && !d.v.enough && d.needs[0].show, "Missives: dropped some after finishing");
    }
    {
        auto n = Item(1, "Bear Pelt", 10, 10);
        n.source = Source::kFile;
        n.linked = true;
        std::vector<Need> needs{ n };
        auto              v = Judge(needs, { "Return to Temba Wide-Arm" }, true);
        Check(v.enough && !v.tooFew && needs[0].show, "Grin and Bear It: the data file says which step hands in");
        needs[0].have = 7;
        v = Judge(needs, { "Return to Temba Wide-Arm" }, true);
        Check(!v.enough && v.tooFew && needs[0].still, "Grin and Bear It 7/10");
    }
    {
        std::vector<Need> needs{ Item(1, "Unmelting Snow", 1, 1), Item(2, "Mammoth Tusk Powder", 1, 1), Item(3, "Briar Heart", 1, 1) };
        for (auto& n : needs) {
            n.source = Source::kFile;
            n.linked = true;
        }
        auto v = Judge(needs, { "Return to Quintus" }, true);
        Check(v.enough && needs[2].show, "Repairing the Phial: all three there");
        needs[2].have = 0;
        v = Judge(needs, { "Return to Quintus" }, true);
        Check(!v.enough && v.tooFew && needs[2].still && !needs[0].still, "Repairing the Phial: the heart was dropped");
    }
    // ---- 1.7.0-test12: quests without a name ----
    Check(Nameless("") && Nameless("  ") && Nameless("..."), "House building (0300305D) has no name: no marks, no counts");
    Check(!Nameless("Ringmaker") && !Nameless("Smooth Jazbay") && !Nameless("A") && !Nameless("\xC3\x89lan"), "named quests count as before");
    {
        // 1.9.0 (ROADMAP item 41): a quest without a name counts an item only while one of its open objectives names it.
        const auto left = [](std::vector<Need> a_needs, const std::vector<std::string>& a_open) {
            OnlyNamed(a_needs, a_open);
            return a_needs.size();
        };
        const std::vector<Need> jetty{ Item(1, "Jetty", 1, 0, 1), Item(2, "Jetty", 1, 0, 2) };
        Check(left(jetty, { "Buy lumber for building your house" }) == 0, "House building: its two Jetty items stay unmarked");
        Check(left(jetty, {}) == 0, "no name, no open objective: nothing");
        const std::vector<Need> cowl{ Item(1, "Gray Cowl Fragment", 1, 0, 1), Item(2, "Lockpick", 1, 0, 2) };
        Check(left(cowl, { "Find the Gray Cowl Fragment" }) == 1 && left(cowl, { "FIND 3 GRAY COWL FRAGMENTS" }) == 1, "no name: only the item the objective names");
        Check(left(cowl, { "Talk to the stranger" }) == 0, "no name: an objective without an item marks nothing");
    }
    {
        // Raven's Flight, stage 30: "I have a healing potion to spare..." takes any one of six strengths (joined by OR).
        std::vector<Condition> any(6, Or({ Kind::kItem, false, Op::kAtLeast, 1.0, 0.0, false }));
        any.back().orNext = false;
        any.insert(any.begin(), Stage(30, Op::kEqual, 30));
        Check(StepOf(any) == Step::kNow, "Raven's Flight: the line is open at stage 30");
        any.front() = Stage(40, Op::kEqual, 30);
        Check(StepOf(any) == Step::kOver, "Raven's Flight: the potions lose their marks after it");
    }
    {
        // Ringmaker: the sapphires are handed in (their stage is done), the other two lines still apply.
        const auto line = [](bool a_handedIn) { return std::vector<Condition>{ Stage(20, Op::kAtLeast, 20), Done(a_handedIn, 0.0) }; };
        Check(StepOf(line(true)) == Step::kOver && StepOf(line(false)) == Step::kNow, "Ringmaker: only the handed-in line is over");
        // The game's own texts carry the numbers, so no count of ours; the quest is not READY while both are missing.
        Case c({ Item(2, "Mammoth Tusk", 1, 0, 2), Item(3, "Gold Ore", 1, 0, 3) },
            { "Find a mammoth tusk for Madesi (0/1)", "Find gold ore for Madesi (0/1)" });
        Check(c.needs.size() == 2 && !c.needs[0].show && !c.needs[1].show && !c.v.enough, "Ringmaker, sapphires handed in: not READY");
        Case d({ Item(2, "Mammoth Tusk", 1, 1, 2), Item(3, "Gold Ore", 1, 0, 3) },
            { "Bring the mammoth tusk to Madesi", "Find gold ore for Madesi (0/1)" });
        Check(!d.v.enough, "Ringmaker, sapphires handed in, tusk carried, no ore: not READY");
    }
    // ---- 1.7.0-test13: jobs for one thing (the raw texts of MissivesExpansion.esp, Missives.esp and others) ----
    Check(FindsOne("Find a copy of <Alias=Book>") == "book" && FindsOne("Find a copy of the <Alias=Book>") == "book" &&
              FindsOne("Find or craft a <Alias=Book>") == "book" && FindsOne("Find a <Alias=Book>") == "book" &&
              FindsOne("Catch a <Alias=Book>") == "book",
        "Missives Expansion: all five texts name their item");
    Check(FindsOne("Gather <Alias=Item> (<Global=A>/<Global=B>)").empty() && FindsOne("Find <Alias=Item> (<Global=A>/<Global=B>)").empty() &&
              FindsOne("Look for <Alias=Target> in old ruins in <Alias=Hold>").empty() && FindsOne("Find <Alias=X> in <Alias=Hold>").empty() &&
              FindsOne("Retrieve <Alias=Item>").empty() && FindsOne("Find the thief").empty() && FindsOne("").empty() && FindsOne(nullptr).empty(),
        "counted jobs, places, retrieve jobs and plain texts are not jobs for one thing");
    Check(DeliversOne("Deliver <Alias=Book> to <Alias=QuestGiver>") == "book" && DeliversOne("Deliver the <Alias=Book> to <Alias=QuestGiver>") == "book" &&
              DeliversOne("Return the dog to <Alias=QuestGiver>").empty() && DeliversOne("Return to <Alias=QuestGiver>").empty() && DeliversOne(nullptr).empty(),
        "the Deliver step names the item");
    {
        const auto job = [](int a_have) {
            auto n = Item(1, "Gold Diamond Ring", 1, a_have);
            n.source = Source::kObjective;
            n.linked = n.single = true;
            return std::vector<Need>{ n };
        };
        const auto wants = [](bool a_find, bool a_deliver) {
            return WantsOne({ { "Find or craft a <Alias=Book>", a_find }, { "Deliver the <Alias=Book> to <Alias=QuestGiver>", a_deliver } });
        };
        const std::vector<std::string> book{ "book" };
        Check(wants(true, false) == book, "ring job, find step open: wanted");
        Check(wants(false, true) == book, "ring job, only Deliver open (found, or carried from the start): still wanted");
        Check(wants(true, true) == book, "ring job, both open: wanted once");
        Check(wants(false, false).empty(), "ring job handed in: no longer wanted");
        Check(WantsOne({ { "Find the <Alias=Courier>", true }, { "Return to <Alias=QuestGiver>", false } }).empty(), "find without a Deliver step: nothing");
        Check(WantsOne({ { "Gather <Alias=Item> (<Global=A>/<Global=B>)", false }, { "Bring the <Alias=Item> to <Alias=QuestGiver>", true } }).empty(),
            "a counted job stays with the count rule");
        Check(WantsOne({ { "Find a <Alias=Book>", false }, { "Deliver <Alias=Book> to <Alias=QuestGiver>", false }, { "Bring <Alias=Other> to <Alias=X>", true } }).empty(),
            "another hand-in does not bring a finished find back");
        auto needs = job(0);
        auto v = Judge(needs, { "Find or craft a Gold Diamond Ring" }, false);
        Check(!v.tooFew && !v.enough && !needs[0].show && !needs[0].still, "ring job, none yet: no READY, no 0/1 in the overlay");
        needs = job(1);
        v = Judge(needs, { "Deliver Gold Diamond Ring to Arcadia" }, true);
        Check(v.enough && !v.tooFew && needs[0].Enough() && !needs[0].show && !needs[0].still, "ring job, ring carried: READY");
        needs = job(0);
        v = Judge(needs, { "Deliver Gold Diamond Ring to Arcadia" }, true);
        Check(v.tooFew && !v.enough, "ring job, ring gone: not READY");
        // 1.9.1: a job for one thing and a counted job in one quest (no known quest has both)
        needs = job(1);
        needs.push_back(Item(2, "Iron Ore", 10, 4));
        needs.back().source = Source::kObjective;
        needs.back().linked = true;
        v = Judge(needs, { "Deliver Gold Diamond Ring to Arcadia" }, true);
        Check(v.tooFew && !v.enough, "ring carried, 4 of 10 ore: not READY");
        needs.back().have = 10;
        v = Judge(needs, { "Deliver Gold Diamond Ring to Arcadia" }, true);
        Check(v.enough && !v.tooFew, "ring and all ore carried: READY");
        std::vector<Need> two = job(1);
        two.push_back(Item(3, "Jazbay Grapes", 20, 3));
        Link(two, { "Bring the grapes to Avrusa" }, {});
        Check(two[1].linked, "the one-thing job does not make the other item unsure");
    }
    std::printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}

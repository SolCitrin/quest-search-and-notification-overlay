#pragma once

#include "QuestReader.h"

// 1.4.0 "Ready to turn in" (ROADMAP: idea, wider survey, spike 1.3.4-spike1 result and the user's item-in-hand decision).
// A quest's current run is READY when either
//  (a) a dialogue line (INFO) under the quest's own topics has a GetItemCount condition that asks for the item, and that
//      line's whole condition list passes now (subject = the quest giver, target = the player), or
//  (b) its shown, open objective hands something over ("Bring / Deliver / Give <thing> ...", "Return / Take <thing> to"),
//      and an earlier objective of the quest is completed.
// 1.7.0-test11: ... or
//  (c) QSNO counted every item a turn-in asks for, all are there, and the open objective hands them over.
// READY goes away again while an item is short: only when the item AND the number are sure (GatherRules.h), else (a) and
// (b) stand as they are. Quests whose script does the counting can be listed in QuestSearchOverlay_GatherQuests.txt.
// Never for completed, failed or earlier runs, gold payments or bounties.
namespace QSO::Ready
{
    // kDataLoaded, main thread. Reads SKSE/Plugins/QuestSearchOverlay_GatherQuests.txt; a section whose plugin or record is
    // missing is left out with one log line.
    void LoadGatherFile();

    // Sets Entry::needs (what it asks for and what you carry) and, with bShowReady on, Entry::ready / readyWhy.
    // a_log = its summary log line.
    void Mark(Quests::Snapshot& a_snap, bool a_log = true);

    // 1.7.0 (item highlight): an item an open quest asks for. Three rules:
    //  - dialogue: a turn-in line's GetItemCount conditions (on an item, a list or an alias);
    //  - objective (test7, Missives): a shown or completed objective whose raw text is "... <Alias=NAME> (<Global=A>/<Global=B>)":
    //    the item is what the quest's alias NAME points at, the count is B;
    //    test13: or whose whole raw text is "Find / Find or craft / Catch a (copy of the) <Alias=NAME>",
    //    in a quest that also has a "Deliver <Alias=NAME> to" step: one of that item, from the find step to the hand-in;
    //  - the data file.
    struct WantedItem
    {
        std::uint32_t  form = 0;   // base form
        std::uint32_t  quest = 0;  // quest form
        std::string    itemName;
        std::string    questName;
        int            need = 0;       // the number asked for
        int            have = 0;       // in the player's bags (all kinds the quest adds up)
        bool           known = false;  // the number is sure
        Gather::Source source = Gather::Source::kDialogue;
        bool           byGlobal = false;
        bool           viaAlias = false;
        bool           tracked = false;
        bool           ready = false;  // you carry enough of it, or (number not sure) the quest is READY. Only with bShowReady on.
    };

    // The items of every open, running quest of the snapshot (not completed, failed, an old run or a bounty). After Mark().
    // Works whatever bShowReady says.
    std::vector<WantedItem> Wanted(const Quests::Snapshot& a_snap);
}

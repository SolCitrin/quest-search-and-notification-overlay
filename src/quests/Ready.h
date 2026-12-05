#pragma once

#include "QuestReader.h"

// 1.4.0 "Ready to turn in" (ROADMAP: idea, wider survey, spike 1.3.4-spike1 result and the user's item-in-hand decision).
// A quest's current run is READY when either
//  (a) a dialogue line (INFO) under the quest's own topics has a GetItemCount condition that asks for the item, and that
//      line's whole condition list passes now (subject = the quest giver, target = the player), or
//  (b) its shown, open objective hands something over ("Bring / Deliver / Give <thing> ...", "Return / Take <thing> to"),
//      and an earlier objective of the quest is completed.
// Never for completed, failed or earlier runs, gold payments or bounties.
namespace QSO::Ready
{
    // Main thread. Sets Entry::ready / readyWhy. Does nothing while bShowReady is off.
    void Mark(Quests::Snapshot& a_snap);
}

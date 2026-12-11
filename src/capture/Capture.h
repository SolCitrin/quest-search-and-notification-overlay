#pragma once

// The ShowMessage hook: every plain HUD notification line is logged, then taken for our boxes or left to vanilla.
namespace QSO::Capture
{
    // Plugin load: logs the call-site bytes as the exe has them before other plugins' kDataLoaded work.
    void LogEarlyBytes();
    // kInputLoaded (1.6.1 rc2; was kDataLoaded): checks the ShowMessage call site and hooks it, or falls back to HUDMenu
    // vtable slot 0x4. The hook passes every line to the game until SetReady().
    void Install();
    // Last in kDataLoaded, only when the page exists: re-checks the site bytes, marks capture hooked, opens the gate.
    void SetReady();
    // kPostLoadGame / kNewGame: the next captured line dumps B612's patterns again (they register per load).
    void OnGameLoaded();
}

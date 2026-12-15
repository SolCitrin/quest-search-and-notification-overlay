#pragma once

#include <string>

// 1.7.0 close key clash check (test2: Shift+J only; test3: whatever close key the player set). The keyboard close key
// (bKeyDismiss, iDismissKey, iDismissMod; default Shift + the overlay's open key) closes the oldest box. If something
// else already uses that combo, box closing from the keyboard goes OFF (bKeyDismiss) and a one-time update notice says
// why and where to turn it on.
//
// When: at kDataLoaded and after every Settings-page change, but only if the close combo differs from the one checked
// last time (the player's settings file, [Clash check] iCheckedKey = modifier * 0x100 + scan code, or 0x1000 + scan code without one). So it runs on the
// first start after updating to 1.7.0, after the player sets another close key or open key on the Settings page, and
// after a rebind of the Journal key in the game's Controls menu (with the close key following the open key). A player's
// own "off" is not checked.
//
// What it reads (everything is logged; nothing is written but the settings file's [Clash check] section):
// 1. The game's own control map (gameplay context, keyboard): another action bound to that key.
// 2. The key settings of other mods' text config files, read the way Mod Key Menu's scanner reads them (KeyScan.cpp):
//    Data/SKSE/Plugins/**.ini|toml|json|yaml|yml and MCM Helper's Data/MCM (config.json keymaps, the player's
//    MCM/Settings values, keybinds.json). A row counts when its key and modifiers are exactly the close combo's (no
//    modifier for a bare key). Rows the scanner rates "low" (more like an on/off flag) are logged, not counted.
//
// What it CANNOT see (said in the log, the README and the report): a mod whose key lives in its own code (a DLL or a
// Papyrus script with a fixed key, RegisterForKey kept in the save) or in a binary / packed file (BSA, .pex, the
// co-save), a key setting named in a way the scanner does not recognise, and a key + modifier a mod keeps in two
// separate settings (read as two rows). Those mods still clash: the player can set another close key or Off on the
// Settings page (Boxes > Closing boxes early > Keyboard).
namespace QSO::ClashCheck
{
    // kDataLoaded (after the input hook is in) and Settings::SetOnChanged. Reads the control map now and the config files
    // on a worker thread; the result is applied on the main thread. Does nothing when the combo was checked already.
    void Start();
    // Settings::SetOnChanged: the same, without the "checked before" log line.
    void OnSettingsChanged();

}

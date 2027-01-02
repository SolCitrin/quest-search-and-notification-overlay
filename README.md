Quest Search and Notification Overlay 1.20.1
===========================================

Description
-----------
A fast, searchable quest overlay in place of the journal for Skyrim. Press J (or Start on a controller) and every open
quest is in one list you can search as you type. It also shows quest boxes near your objectives and turns the game's
top-left notifications into boxes that stay long enough to read (on by default; one switch on the Settings page).

Main features
-------------
- Searchable quest list with objectives, places and journal text. Track, pin, hide, or show a quest on the map.
  Esc (or B on a controller) clears the search first; the next Esc closes the overlay. New in 1.7.0 (Settings >
  Quest list > Search): "Esc clears text" (on by default; off = Esc closes at once) and "Text stays in Search when
  window closes" (off by default: the search box is empty every time you open the window).
- Your own notes (new in 1.19.0): press N on a quest, or click the box under "My note", and type up to 500 characters.
  Enter starts a new line. Esc or Tab saves and leaves the box, and clicking elsewhere saves too. Empty the box to delete
  the note. The quest gets a NOTE tag in the list, and the search finds the words in your notes. Notes are saved with your
  game, like pins. When a quest is done, you can still read its note until you load a save or quit the game; then it is
  gone. Writing needs a keyboard; with a controller you can read your notes. If you made N your open key, it closes the
  window: click the box instead. The window is wider now, so the note fits beside the quest's text.
- Tabs: Pinned, Nearby, Ready, Main, Side, Misc, Completed, Hidden, Notifications, plus System and General Stats, which open
  the game's own journal on that tab.
- Keyboard, mouse or controller. A ring moves with the arrow keys or the D-pad: left to the tabs, right into the
  details, up to the buttons and the search box. From a quest's buttons or your note, Up goes to the search box (new in
  1.20.0). Enter (or A) presses. Hover a quest with the mouse to preview it.
- W, A, S and D move the ring too (new in 1.7.0), like the arrow keys. In the search box they type letters. Can be
  switched off (Settings > Quest list > "W, A, S, D move too").
- Changed in 1.7.0: Enter in the search box now takes you to the quest list. Press Enter there to track a quest. Before,
  Enter in the search box tracked the top result at once. If nothing matches your search, Enter moves the ring to
  the tabs, so you can carry on with W, A, S, D or the arrow keys.
- Marked quest items (new in 1.7.0): items your open quests ask for get a coloured bar at the left of their row in the
  inventory, container, barter and gift menus. While you still need more of the item, the bar glows and slowly pulses,
  strongest when the quest is tracked or pinned. Once you carry enough of that item, its bar is dim and still, and an
  item you already handed in loses its mark. Items a quest wants you to hand out, like the pamphlets in Spread the Love,
  keep pulsing while you carry any (new in 1.15.0). In QuickLoot IE the item's name is coloured (version 4.1 or newer, or the
  older 3.4; with another version only the menus are marked). It covers the same kind of jobs as Ready to turn in:
  missives, favours and fetch quests that want an item. Quests you hid in this mod don't count, and items the game
  itself protects as quest items are not marked.
  Settings > Quest list > "Mark quest items": Off, Menus, or Menus + QuickLoot (the default).
- Item counts (new in 1.7.0): a quest that wants a number of items shows how many you carry, for example "Jazbay Grapes
  12/20", and "You still need 8 more" when the quest's own text tells you to bring them. Only where the mod is sure of
  the item and the number. It changes nothing in your quests or in the game's journal. A few quests that count your items
  in a script are listed in SKSE/Plugins/QuestSearchOverlay_GatherQuests.txt; the file explains how to add your own.
- Which quest wants this? (new in 1.7.0): with the cursor on a marked item in the inventory, container or barter menu,
  press the Journal key (or your own open key, or Start on a controller). A list opens with only the quests that want
  that item, and you can track, pin or hide them there. Esc, B or the same key goes back to your items. On an item
  without a mark, the key does what it always did. While a marked item is selected, the bar at the bottom of the menu
  shows the key as "Open Quests". If you picked your own open key, only that key opens the list, not Start.
- The line at the bottom of the overlay (changed in 1.7.0) always says what the keys do where you are. In the search
  box, for example, Enter takes you to the quest list. It changes to the button names while you use a controller.
- Group headings fold with the keyboard and controller too (new in 1.7.0): the ring stops on a heading, and
  Enter (or A) folds or unfolds it.
- Shift+J closes the oldest notification box on screen, one per press (new in 1.7.0). It never opens the overlay, also
  while you sprint. Pick another key in Settings > Boxes > Closing boxes early > Keyboard: click the key, then press
  the new one (Shift+ / Alt+ / Ctrl+ key accepted), or choose Off. On a controller, pick two buttons there: hold one,
  then press the other (off by default).
- Hold to close them all (new in 1.15.0): keep holding the key (or the two controller buttons). After a second the other
  boxes close too, one after another, until you let go. A short press still closes only one.
- Key card (new in 1.9.0): a small card on the topmost box shows the key that closes it, or the two buttons while you use a
  controller. No card shows when closing by key is off.
- Untrack all asks first (new in 1.9.0): the button turns into a glowing "Are you sure?". Press it again to untrack every
  quest. Move away, press Esc (or B) or wait five seconds, and nothing is untracked.
- Close button (new in 1.15.0): beside Settings, for the mouse, the keyboard and the controller.
- Help on every button (new in 1.15.0): rest the mouse on a button or tab to read what it does. "More below" shows when a
  list or a text goes on further down, and right-click on Sort goes back one order.
- Search in the Settings (new in 1.19.0): the box above the tabs finds settings from every tab, by their name or by the
  text behind the "?". You change them right in the results.
- Settings explanations (changed in 1.9.0): point at a row with a "?", or move the ring to it, and its explanation
  shows beside it.
- Open key (new in 1.7.0): Settings > Quest list > Journal key. With "Match vanilla keybind for journal" on (the
  default) the game's Journal key opens the overlay. Turn it off to pick another key: click Open key, then press it. The row
  tells you what else uses that key, and the console key can't be picked (new in 1.15.0).
- Close key check (new in 1.7.0): at the first start, and whenever the close key changes, QSNO looks for anything else
  that already uses it: the game's own controls and the key settings in other mods' config files (SKSE plugin
  INI / JSON / TOML / YAML files and MCM Helper menus). If it finds one, a one-time purple "Notice" box names it; the
  close key stays on. A mod that keeps its key inside its own code (a DLL or a script) cannot be seen by this check; if
  the key does two things for you, pick another one in Settings > Boxes.
  I feel like these menu options (the open key and the close key) might be a little confusing, so please let me know if
  there's an issue.
- Controller: tap Start to open and close it, hold Start for the game's pause menu. The layout uses Xbox button names;
  PlayStation pads should work through Steam Input (or DS4Windows).
- Looks (new in 1.10.0): Settings > Display > Look. Vanilla (new in 1.15.0) fits the game's own menus and is what a new
  install starts with. Plain is the overlay as it was before. Five more looks draw the window, the Settings page and the
  notification boxes: Aetherium (Dwemer brass with a blue
  light running through it), Welkynd (Ayleid stone and a breathing crystal light), Firmament (the night sky and its
  stars), Skyforge (carved iron with fire behind the runes) and Temple Glass (coloured sunlight through a temple
  window). Each starts in its own colours; pick any colour preset and it takes those instead. "The look's own colours"
  in the Colours list brings them back. With Moving light off, nothing in a look moves. To remove a look, delete its
  folder in PrismaUI/views/QuestSearchOverlay/looks.
- 29 colour presets (Settings > Display > Colours): Thalmor gold, the factions, the holds, Dwemer,
  Daedric and more, plus High contrast and Colour-blind safe. The notification boxes take the same colours.
- Bounty boxes: arriving in a town where you are wanted shows your bounty in that hold, and every change (a crime,
  a fine, jail, a quest) shows a box with the new amount. Both can be switched off (Settings > Messages > Crime).
- Ready to turn in: a READY tag and a Ready tab for quests you can hand in now (you carry what the turn-in asks
  for, or the next step hands something over after an earlier one was done). The tag goes away again while you carry too
  few of the items (new in 1.7.0). It only covers jobs like missives, favours and fetch quests where you hand over an
  item; not story steps that only send you to talk to someone, gold payments or bounties. Part of it reads the quest's
  own text, and that part only understands English: in another language fewer quests get the tag. Can be switched off on
  the Settings page.
- Big text and full screen (Settings page, Display): text size from 70% to 200% for big screens and playing from a
  distance, and an option to fill the whole screen.
- Over menu style (Settings page, Boxes): #1 boxes wait for menus (the default), #2 boxes show while you talk,
  craft, loot or trade, #3 boxes show over everything except the loading screen.
- Repeats merge: the same notification again shows as one box with a count, like "(x3)", and a new bounty in a hold
  whose box is still up counts up that box. Can be switched off.
- Group timers (Settings page, Boxes; on by default): one time for every box, or separate times for quest boxes,
  bounty boxes and game notifications. "+Time for long notes" (on by default) gives long boxes a little extra time;
  off, every box stays exactly its timer.
- Bug report (Settings > Help): "Create bug report" puts this mod's logs, the newest crash logs and a
  summary of your versions and settings into one .zip and shows it in Windows Explorer. Your Windows user name, your
  PC's name, your Documents folder and your characters' names are taken out (see Known issues for what can stay). For
  that, the mod keeps a small list of your characters' names in QuestSearchOverlay_Characters.txt beside its log. The
  list is never put into a report, and you can delete it. The Help tab also lists where the mod keeps its files.
- Crash notice: if a crash log since the last check names this mod, the overlay shows a yellow notice with Go to
  Settings and Dismiss. It stays until you dismiss it, once per crash. Crash Logger is recommended: without it there is
  no notice, and the Help tab says so.
- Thank You tab (new in 1.7.0, Settings > Thank You): the players who reported bugs and suggested features.
- Quest boxes, game-notification boxes (can be switched off), a Notifications history and a Settings page.

Requirements
------------
- Skyrim 1.5.97 (new in 1.17.0), 1.6.1170 or 1.7.104, the newest Steam version. 1.5.97 is tested only by script, in a
  small setup (see Known issues). Not for Skyrim VR.
- SKSE64 for your game version (tested with 2.0.20 on 1.5.97, 2.2.6 on 1.6.1170 and 2.3.1 on 1.7.104).
- Address Library for SKSE Plugins (All in One; tested with version 13).
- One of these two mods, which draw the overlay and the boxes (new in 1.9.0: it can be either one):
  - Prisma UI: 1.4.1 or newer on 1.6.1170; 1.5.0 or newer on 1.7.104 (tested with 1.4.1 and 1.5.1);
    on 1.5.97 only 1.5.1 is tested, or
  - Magelight UI: 1.10.0 or newer (tested with 1.11.0).
  With Prisma UI you also need Media Keys Fix SKSE: without it the arrow keys and typing don't work in the overlay. On
  1.7.104 you need 1.0.2 or newer (tested with 1.0.1 on 1.6.1170, and 1.0.2 on 1.5.97 and 1.7.104).
  With both installed, you choose: in the installer, or in game under Settings > Display > UI mod (then restart the
  game). That row is only there when you have both. If you never choose, Prisma UI is used.
- Optional: SkyUI, for the marks in the item menus (see Compatibility).
- Optional: TweenMenu Overhaul 1.2.1 or newer, to open the overlay from its menu.

Compatibility
-------------
- Esc and the Journal key close the overlay with either of the two UI mods.
- If Magelight UI cannot show the overlay and you also have Prisma UI, a message tells you, and the overlay uses Prisma UI
  from the next game start.
- It takes over the Journal key (J, and Start on a controller) from gameplay. The vanilla journal stays one step away:
  the System / General Stats entries, holding Start, or Esc.
- J is read where the game itself opens the journal, so while another mod's window has the keyboard (IED, Outfit
  Distributor, SKSE Menu Framework...), J types there and doesn't open the overlay.
- A custom key (Settings > Quest list > Open key, or iHotkey in the INI with bInterceptJournalKey=0) is seen by the
  game too: pick one that isn't bound to
  anything in the game's Controls menu.
- Boxes wait while a menu, another mod's UI page (Prisma UI or Magelight UI) or another mod's window that has the
  keyboard and mouse (IED, Outfit Distributor, SKSE Menu Framework...) is open. Over menu style #2 lets them show over
  conversations, crafting, inventory, containers, barter, gifts, training, lockpicking, favourites, magic and the map;
  #3 over everything except the loading screen and the main menu.
- A game line that is only an icon (Oblivion Interaction Icons' save icon, for example) is left to the game, which
  draws the icon.
- Tracking a misc quest also turns on the vanilla journal's "Miscellaneous" entry, which the game needs to show
  misc markers on the compass. If it gets unticked there, QSNO ticks it again the next time it opens while a misc
  quest is tracked.
- Bounty boxes read every crime faction the game loads, including ones added by other mods. A crime faction without
  a name gets no box (the game shows its own line instead), and one without a jail gets no arrival box.
- Other mods can open the overlay with the SKSE mod event QSNO_OpenQuests, and can show a message in this mod's purple
  notice box (new in 1.7.0; see "For mod authors" below).
- Missives (and Missives - Voice and Quest Expansion) - With it, a missive job you take again lists its earlier,
  finished run under Completed (tagged EARLIER RUN) instead of as still open, and a gather missive gets the READY tag
  once you carry the items. Jobs for a single book, ring, necklace, toy or fish work the same. Courier and retrieve
  jobs, where only one special item counts, get no marks.
  Tested with LoreRim's Missives 2.03 and Voice and Quest Expansion 1.6.0.
- SkyUI - With it, quest items are marked in the item menus, and the Journal key on a marked item lists the quests that
  want it. The key is shown in SkyUI's own button bar at the bottom. Without it, those menus stay as they are.
- QuickLoot IE - With it, the names of quest items are coloured in its loot window. Works with version 4.1 or newer, and
  with the older 3.4 (LoreRim has 3.4.1). With another version the names stay as they are, and the Settings page says so.
  With Magelight UI, its window stays open while a notification box is on screen (fixed in 1.20.0; one exception under
  Known issues).
- dMenu - Its own key still works while the overlay is open, so dMenu opens on top of it. LoreRim has that key on Page
  Down, which also pages through the quest list. If it gets in your way, pick another key for dMenu in its settings
  file.
- LoreRim - Built and tested on LoreRim 5.0.4.
- Quest Journal Limit Bug Fixer - Recommended. Skyrim's journal can drop quests from its list once too many objectives
  pile up (the quest-limit bug). This mod does not fix that bug itself: a quest the game dropped is missing here too.
  The Quest Journal Limit Bug Fixer brings those quests back. Tested alongside it in LoreRim (0.2.1).
- Crash Logger - With it, the crash notice can show and the bug report includes the newest crash logs. Without it,
  there is no crash notice and the report holds the logs only.
- No plugin (.esp). Safe to add or remove mid-playthrough. Pins, hidden quests and notes are kept in the SKSE co-save (the
  .skse file next to each save); after removal they are simply ignored.

Known issues
------------
- Bug reports: look through a report before you share it. A character you last played before 1.17.0 in another Mod
  Organizer profile can still be named in it, and a crash log can show a name that is part of some other folder's path.
- Notes: if you go back to an older version of this mod and save, that save loses its notes. A few repeatable quests can
  keep an old note when they start again without having been finished.
- Skyrim 1.5.97 is tested only by script, in a small setup. QuickLoot IE, TweenMenu
  Overhaul, Missives, Crash Logger and a controller are not tested there.
- Windows user names with unusual letters: on some PCs, versions up to 1.10.0 switched themselves off, because the
  Windows user name, or the path to the Documents folder, has letters the PC's language setting doesn't cover (a Russian,
  Polish or Chinese name on an English Windows, for example). It should work since 1.15.0, but I can't test it on such a
  PC. If J still opens the game's own journal and no notification boxes show, please report it. Until then this Windows
  setting gets around it: press Win+R, type intl.cpl, open the Administrative tab, click "Change system locale...", tick
  "Beta: Use Unicode UTF-8 for worldwide language support" and restart. It is for the whole PC, and some older programs
  can show wrong letters with it.
- Magelight UI: for a few seconds after a save has loaded, notifications can show as the game's own text.
  In some setups the mouse cursor gets faster each time a window opens, and it can freeze with a Japanese keyboard
  (IME). Both come from Magelight UI itself.
- Magelight UI together with QuickLoot IE and something that makes extra frames (NVIDIA Smooth Motion, Skyrim Upscaler, or
  another mod that uses NVIDIA Streamline): QuickLoot IE's window can still go away while a notification box is on
  screen. To get around it, add "MagelightOverlay" to "menuWhitelist" in SKSE/Plugins/QuickLootIE.json (QuickLoot IE
  3.1.0 or newer).
- Part of the READY tag reads the quest's own text and understands only English.

Installation
------------
With a mod manager (recommended): install this archive. The installer asks one or two questions:
- TweenMenu Overhaul: if you don't use that mod, keep "I don't use TweenMenu Overhaul".
- UI mod: which one draws the overlay, Prisma UI or Magelight UI. This page is left out when your mod manager can see that
  you have only one of them. If it shows and you have only one, keep the first choice: the overlay uses the one you have.
Tested with Mod Organizer 2. Not tested with Vortex.

Installing by hand:
1. Copy everything inside the "Core" folder into your Skyrim "Data" folder.
2. Only if you use TweenMenu Overhaul, also copy the inside of ONE of these two folders into "Data":
   - "TweenMenu Overhaul - Add" (recommended when installing by hand): a separate QUEST SEARCH entry;
     TweenMenu Overhaul's QUESTS entry stays. It adds one new file and changes nothing of TweenMenu Overhaul's.
   - "TweenMenu Overhaul - Replace": TweenMenu Overhaul's QUESTS entry opens this overlay. By hand this OVERWRITES
     TweenMenu Overhaul's own interface/tweenoptions/quests.json in Data; to undo it later you must reinstall
     TweenMenu Overhaul. (A mod manager keeps both files and lets you undo it by disabling this mod.)
The "fomod" folder is only for mod managers. Leave out the two "UI mod - ..." folders too: if you have both Prisma UI and
Magelight UI, pick one in game under Settings > Display > UI mod.

Updating: install over the older version. What you set on the Settings page and your pins are kept. If you edited
QuestSearchOverlay.ini by hand, keep a copy: the new file takes its place.

Settings: open the overlay, then the Settings button, or edit SKSE/Plugins/QuestSearchOverlay.ini.

Reporting a bug
---------------
Open the overlay, then Settings > Help, and click "Create bug report". Send the .zip it makes through "Report on
GitHub" (the bug report form), or post it on the site you downloaded the mod from. The log is
Documents/My Games/Skyrim Special Edition/SKSE/QuestSearchOverlay.log; the launch before is kept next to it as
QuestSearchOverlay-previous.log.

For mod authors
---------------
Your SKSE plugin can show a message to the player in this mod's purple notice box, with your mod's name above it.
QuestSearchOverlay.dll exports one plain C function:

```cpp
extern "C" bool QSNO_ShowNotice(const char* sender, const char* text, const char* where);
```

  sender = your mod's name, text = the message, where = where the player can change it (may be empty or null).

Look it up at kDataLoaded or later, and keep the pointer:

```cpp
using ShowNotice_t = bool (*)(const char*, const char*, const char*);
ShowNotice_t show = nullptr;
if (const auto dll = GetModuleHandleA("QuestSearchOverlay.dll")) {
    show = reinterpret_cast<ShowNotice_t>(GetProcAddress(dll, "QSNO_ShowNotice"));
}
if (!show || !show("My Mod", "Something you should know.", "My Mod's menu > General")) {
    // not installed, an older version, or it cannot show now: tell the player your own way
}
```

- It returns true when the box is up or waiting its turn, and false when it cannot show: no game is loaded (the main
  menu), the page is not ready yet, the text is empty, or 20 notices are already up or waiting. Right after a save has
  loaded it can still be false; try again a second later.
- The box waits while a menu or the loading screen is open. It is kept when the player loads another save, and lost when
  the game is closed.
- The same text from the same sender is not shown twice while its box is up or waiting; the call still returns true. It
  shows again if you call again later, so decide yourself how often the player should see it.
- Texts are UTF-8 and are copied. Longer ones are shortened: 40 characters for sender, 300 for text, 150 for where. Line
  breaks become spaces.
- You can call it from any thread. It never throws.

Licence
-------
From 1.10.0 QSNO has its own licence (SKSE/Plugins/QuestSearchOverlay-LICENSE.txt): credit SolCitrin, no re-uploads
without asking first, no selling. Patches, translations and add-ons are welcome. Third-party notices:
SKSE/Plugins/QuestSearchOverlay-THIRD-PARTY.txt. Versions up to 1.9.1 stay under the GPL version 3.

Shout outs
----------
The Prisma UI team; Severause for Magelight UI; Zzyxz, alandtse and the CommonLibSSE-NG contributors; the SKSE team and meh321
(Address Library); JPSteel2 for TweenMenu Overhaul; MissCorruption for QuickLoot IE and its API; Completionist NG, whose
way of marking SkyUI rows showed how to do it (no code was used). Owen Earl for the Jost font, Ana Sanfelippo for the
Almendra font and Omnibus-Type for the Archivo Narrow font (SIL Open Font License;
the licences are next to the fonts in each look's folder).

User appreciation
-----------------
Thanks to the players whose bug reports and ideas made this mod better:
- Sasspiria: misc quests tracked from the overlay missing from the compass (fixed in 1.3.2), and J opening the
  overlay while typing in another mod's window (fixed in 1.3.3).
- EliasMrDarkness: asked for bigger text (text size setting, added in 1.5.0) and for Magelight UI support (added in 1.9.0).
- Ma7ice: asked for notification boxes over menus (Over menu style, added in 1.5.0).
- Thegiri: asked for Magelight UI support (added in 1.9.0).
- nazarethblood: asked for Magelight UI support (added in 1.9.0).
- pepekochan and issam1979: asked for Skyrim 1.5.97 support (added in 1.17.0).
- tom669: QuickLoot IE's window going away while a notification box was on screen, with Magelight UI (fixed in 1.20.0).
- kmichailg: the journal text of IntelEngine's quests was missing (fixed in 1.20.1).

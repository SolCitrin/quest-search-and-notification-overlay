Quest Search and Notification Overlay 1.3.3
===========================================

Description
-----------
A fast, searchable quest overlay in place of the journal for Skyrim. Press J (or Start on a controller) and every open
quest is in one list you can search as you type. It also shows quest boxes near your objectives and turns the game's
top-left notifications into boxes that stay long enough to read (on by default; one switch on the Settings page).

Main features
-------------
- Searchable quest list with objectives, places and journal text. Track, pin, hide, or show a quest on the map.
- Tabs: Pinned, Nearby, Main, Side, Misc, Completed, Hidden, Notifications, plus System and General Stats, which open
  the game's own journal on that tab.
- Keyboard, mouse or controller. A gold ring moves with the arrow keys or the D-pad: left to the tabs, right into the
  details, up to the buttons and the search box. Enter (or A) presses. Hover a quest with the mouse to preview it.
- Controller: tap Start to open and close it, hold Start for the game's pause menu. The layout uses Xbox button names;
  PlayStation pads should work through Steam Input (or DS4Windows).
- 29 colour presets (Settings page, Look > Colours): Thalmor gold (the default), the factions, the holds, Dwemer,
  Daedric and more, plus High contrast and Colour-blind safe. The notification boxes take the same colours.
- Bounty boxes: arriving in a town where you are wanted shows your bounty in that hold, and every change (a crime,
  a fine, jail, a quest) shows a box with the new amount. Both can be switched off (Settings page, Crime).
- Quest boxes, game-notification boxes (can be switched off), a Notifications history and a Settings page.

Requirements
------------
- Skyrim 1.6.1170 or 1.7.104 (not Skyrim SE 1.5.97, not Skyrim VR).
- SKSE64 for your game version.
- Address Library for SKSE Plugins (All in One).
- Prisma UI: 1.4.1 or newer on 1.6.1170; 1.5.0 or newer on 1.7.104 (tested with 1.4.1 and 1.5.1).
- Optional: TweenMenu Overhaul 1.2.1 or newer, to open the overlay from its menu.

Compatibility
-------------
- It takes over the Journal key (J, and Start on a controller) from gameplay. The vanilla journal stays one step away:
  the System / General Stats entries, holding Start, or Esc.
- J is read where the game itself opens the journal, so while another mod's window has the keyboard (IED, Outfit
  Distributor, SKSE Menu Framework...), J types there and doesn't open the overlay.
- A custom key (iHotkey in the INI, with bInterceptJournalKey=0) is seen by the game too: pick one that isn't bound to
  anything in the game's Controls menu.
- Boxes wait while a menu, another mod's UI page (Prisma UI or Magelight UI) or another mod's window that has the
  keyboard and mouse (IED, Outfit Distributor, SKSE Menu Framework...) is open.
- A game line that is only an icon (Oblivion Interaction Icons' save icon, for example) is left to the game, which
  draws the icon.
- Tracking a misc quest also turns on the vanilla journal's "Miscellaneous" entry, which the game needs to show
  misc markers on the compass. If it gets unticked there, QSNO ticks it again the next time it opens while a misc
  quest is tracked.
- No plugin (.esp). Safe to add or remove mid-playthrough. Pins and hidden quests are kept in the SKSE co-save (the
  .skse file next to each save); after removal they are simply ignored.

Installation
------------
With a mod manager (recommended): install this archive. The installer asks one question, about TweenMenu Overhaul; if
you don't use that mod, keep "I don't use TweenMenu Overhaul". Tested with Mod Organizer 2. Not tested with Vortex.

Installing by hand:
1. Copy everything inside the "Core" folder into your Skyrim "Data" folder.
2. Only if you use TweenMenu Overhaul, also copy the inside of ONE of these two folders into "Data":
   - "TweenMenu Overhaul - Add" (recommended when installing by hand): a separate QUEST SEARCH entry;
     TweenMenu Overhaul's QUESTS entry stays. It adds one new file and changes nothing of TweenMenu Overhaul's.
   - "TweenMenu Overhaul - Replace": TweenMenu Overhaul's QUESTS entry opens this overlay. By hand this OVERWRITES
     TweenMenu Overhaul's own interface/tweenoptions/quests.json in Data; to undo it later you must reinstall
     TweenMenu Overhaul. (A mod manager keeps both files and lets you undo it by disabling this mod.)
The "fomod" folder is only for mod managers.

Settings: open the overlay, then the Settings button, or edit SKSE/Plugins/QuestSearchOverlay.ini.

Source and licence
------------------
GPL-3.0-or-later (SKSE/Plugins/QuestSearchOverlay-LICENSE.txt). Third-party notices:
SKSE/Plugins/QuestSearchOverlay-THIRD-PARTY.txt.
Source: https://github.com/SolCitrin/quest-search-and-notification-overlay

Shout outs
----------
The Prisma UI team; alandtse and the CommonLibSSE-NG contributors; the SKSE team and meh321 (Address Library);
JPSteel2 for TweenMenu Overhaul.

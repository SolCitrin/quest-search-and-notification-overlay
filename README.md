# Quest Search and Notification Overlay

An SKSE plugin with a web page drawn by Prisma UI or Magelight UI, for Skyrim (versions 1.6.1170 and 1.7.104). It replaces the J journal with a
searchable quest overlay, and shows the game's top-left notifications as readable boxes that stay on screen.

**Download:** the zip on this repository's Releases page.

## Features
- **Prisma UI or Magelight UI (1.9.0, `iPageHost`):** either one can draw the page. With both installed Prisma UI is used until you pick the
  other in the installer or under Settings > Display > UI mod (takes a game restart). With neither, the Journal key opens the
  game's own journal. The two hosts are `src/core/HostPrisma.cpp` and `src/core/HostMagelight.cpp`.
- **Quest overlay (J, or Start on a controller):** every open quest with its objectives, place and journal text, grouped by type.
  - Search as you type. Enter goes to the list (1.7.0; before, it tracked the top result). Esc (or B on a controller)
    clears the search first; the next Esc closes the overlay (`bEscClears`, `bRememberSearch`).
  - Track (Enter), pin (P) and hide (H) quests, and show a quest on the world map (M).
  - Tabs: Pinned, Nearby, Ready, Main, Side, Misc, Completed, Hidden and Notifications, plus System and General Stats,
    which open the game's own journal on that tab. Completed on its own lists every quest you have finished.
  - Untrack all asks first (1.9.0): the button turns into "Are you sure?"; the second press untracks.
  - Pins and hidden quests are saved in the SKSE co-save.
- **Marked quest items (1.7.0, `iItemHighlight`):** items your open quests ask for get a coloured bar in SkyUI's inventory,
  container, barter and gift menus; it pulses while you still need more and goes dim once you carry enough. In QuickLoot IE
  (4.1 or newer through its API, or 3.4) the item's name is coloured. Hidden quests, quests without a name and items the
  game protects as quest items are left out.
- **Which quest wants this? (1.7.0):** the open key on a marked item (inventory, container, barter) opens a list of only
  the quests that want it.
- **Item counts (1.7.0):** "Jazbay Grapes 12/20" and "You still need 8 more", read from the quest's turn-in dialogue
  conditions or from a Missives objective. Quests that count in a script of their own are listed in
  `SKSE/Plugins/QuestSearchOverlay_GatherQuests.txt`; the file explains how to add one.
- **Ready to turn in (1.5.0):** a READY tag and a Ready tab for quests you can hand in now: you carry what the
  turn-in conversation asks for, or the next step hands something over after an earlier one was done. Covers jobs
  where you hand over an item (missives, favours, fetch quests); never gold payments or bounties. The tag goes away
  again while you carry too few (1.7.0). The part that reads the quest's own text only understands English.
  `bShowReady`.
- **Repeated jobs (1.5.0):** a quest you take again (a Missives job, for example) lists its finished earlier run under
  Completed, tagged EARLIER RUN, instead of as still open.
- **Big text and full screen (1.5.0):** text size 70% to 200% (`iTextScale`; 70% since 1.6.0) and a full-screen option
  (`bFullscreen`).
- **Bug report (1.6.0):** Settings > Help. "Create bug report" zips this mod's log, the log of the launch before
  (`QuestSearchOverlay-previous.log`), the newest Crash Logger crash logs and a `summary.txt` (game, SKSE, Prisma UI and
  mod versions, settings) into `Documents/My Games/Skyrim Special Edition/SKSE/QSNO Reports/`, with the Windows user
  name replaced by `<user>`, and shows it in Windows Explorer. "Report on GitHub" opens this repository's bug report
  form. The tab also lists where the mod keeps its files.
- **Crash notice (1.6.0):** when a crash log since the last check names `QuestSearchOverlay.dll` in its call stack, the overlay
  shows a yellow notice (Go to Settings / Dismiss) on every opening until dismissed; once per crash (`[Bug report]
  sLastCrashSeen` in the settings file).
- **Controller support:** tap Start to open and close the overlay; hold Start for the game's pause menu. D-pad or
  left stick: move a gold ring anywhere (list, tabs, Sort / Untrack all, search box, details) · A: press · B: back to
  the list / close · X: pin · Y: show on map · R3: hide · LB / RB: walk the tabs · LT / RT: page up / down · right
  stick: scroll the details · Back: settings. There is no on-screen keyboard: typing a search needs a keyboard.
  The arrow keys, and W A S D (1.7.0, `bWasdMoves`), move the same ring with a keyboard; Enter or A on a group heading
  folds it (1.7.0); pointing at a quest with the mouse previews it in the details pane.
- **Quest boxes:** a box when a quest updates, and when you arrive at or leave a town with open objectives, or come
  near one.
- **Game notifications as boxes (on by default; one switch on the Settings page turns them off):** the game's own
  top-left lines ("Gold added", "Autosaving...") become boxes in the same stack. The boxes wait while a menu, a loading screen or another mod's UI page (Prisma UI or Magelight UI) is open, and while another mod's window has the keyboard and mouse (IED, Outfit Distributor, SKSE Menu Framework...). Lines that the B612 notification
  manager handles are passed through to it.
- **Your own keys (1.7.0):** the open key (Settings > Quest list > Journal key: follow the game's Journal key, or press
  another one) and a key that closes the oldest box (Shift+J; Settings > Boxes > Closing boxes early; on a controller a
  pair of buttons you pick). A check looks for the close key in the game's controls and in other mods' config files and
  shows a one-time notice if it is taken. It cannot see keys a mod keeps in its own code. A small card on the topmost box shows
  the key or the button pair (1.9.0).
- **Over menu style (1.5.0, `iOverMenuStyle`):** #1 boxes wait until you close a menu (the default), #2 boxes show
  while you talk, craft, loot, trade or look at the inventory or the map, #3 boxes show over everything except the
  loading screen.
- **Repeats merge (1.5.0, `bMergeSame`):** the same notification again shows as one box with a count on its top line,
  like "(x3)", and its time starts over.
- **Timers (1.5.0):** one time for every box (`bGroupTimers`, on by default; it overrides "Each game line stays"), or
  separate times for quest boxes, bounty boxes and game lines. "+Time for long notes" (`bLongNoteTime`) gives long
  boxes a little extra time.
- **Notifications tab:** a history of everything that popped up in this game session, newest first, with times.
- **Colour presets:** 29 looks in 7 groups (Classic, Factions, Ruins and realms, Peoples, Holds, Other worlds,
  Accessibility), on the Settings page under Display > Colours; the wheel, the arrow keys or the D-pad flick through
  them live. Every preset keeps text readable (High contrast and Colour-blind safe included). The notification boxes
  follow the preset. Saved as `iTheme` (`[Look]` in the INI; the ids never change).
- **Looks (1.8.0, `iLook`):** a whole style for the window and the notification boxes, picked under Settings > Display > Look.
  Plain (the default) is the overlay as it has always looked. A look is a folder in
  `PrismaUI/views/QuestSearchOverlay/looks/` with a `look.txt` (name, number, colours) and a `look.css`; without such a
  folder the setting is not shown. `looks/hold` in this repository is The Hold: dark glass, silver and gold. A look can use
  its own colours or any preset (`bLookColours`), and its movement can be switched off (`bMovingLight`).
- **Bounty boxes:** arriving in a town of a hold where you are wanted shows your bounty in that hold, and every
  change (a crime, a fine, jail, a quest) gets a box with the new amount. A new bounty in a hold whose box is still
  up counts up that box: the new total, the gold added ("+40") and a count. Works for mod holds with their own jail
  too. Both are on the Settings page under Messages > Crime (`[Crime]` in the INI).
- **Settings page** inside the overlay, with tabs along the top (Display, Quest list, Boxes, Messages, Help, Thank You): colours,
  text size, position, style, scale, box times, max boxes, crime (bounty boxes), and more. Rows with a "?" show their explanation
  when you point at them or move the ring there (1.9.0). Saved to
  `Documents/My Games/Skyrim Special Edition/SKSE/QuestSearchOverlay_Settings.ini`. Once you change anything there,
  that file overrides `QuestSearchOverlay.ini`; the page's Reset button goes back to the INI (it asks first).
- **TweenMenu Overhaul:** the installer can make its QUESTS entry open the overlay, or add a separate QUEST SEARCH
  entry.
- **For other mods:** the SKSE mod event `QSNO_OpenQuests` opens the overlay. The DLL export `QSNO_ShowNotice` shows a
  message in this mod's notice box (1.7.0; README.txt in the zip).

## Requirements
- Skyrim **1.6.1170** or **1.7.104** (one DLL for both). These are the only supported versions.
  - **Not for Skyrim SE 1.5.97 or Skyrim VR:** on those it declines to load and writes a line to its log.
  - Other 1.6.x / 1.7.x versions are untested.
- [SKSE64](https://skse.silverlock.org/) for your game version. Tested with 2.2.6 on 1.6.1170 and 2.3.1 on 1.7.104.
- Address Library for SKSE Plugins (All in One). Tested with version 13.
- **Prisma UI or Magelight UI (one of them is required).** Without either, the J key opens the game's own journal.
  - Prisma UI: 1.4.1 or newer on 1.6.1170; 1.5.0 or newer on 1.7.104 (Prisma UI's first build for 1.7). Tested with 1.4.1 and
    1.5.1.
  - [Magelight UI](https://github.com/Severause/MagelightUI) (1.9.0): 1.10.0 or newer. Tested with 1.11.0.
- Optional: SkyUI (marks in the item menus), QuickLoot IE 4.1 or newer, or 3.4 (coloured names), TweenMenu Overhaul
  1.2.1 or newer.

**Keyboard or controller.** On a controller, Start (your Journal button) opens the overlay and holding it opens the
game's pause menu; typing a search needs a keyboard. The controller layout is fixed and uses Xbox button names.
PlayStation controllers should work through Steam Input (or DS4Windows). I don't have a PlayStation 5 controller to
test with right now, but I can borrow one: if a PlayStation pad gives you trouble, please report it.

## Reporting a bug
In the game: open the overlay, Settings > Help, **Create bug report**. Then **Report on GitHub** opens the bug report
form here; drag the new .zip from the Explorer window into the form. No GitHub account? Post it on the site you
downloaded the mod from.

## Installing
Install the release zip with Mod Organizer 2 or Vortex; its installer asks about TweenMenu Overhaul, and which UI
mod to use when it can't see that you have only one.
Tested with Mod Organizer 2. Not tested with Vortex.
By hand: copy `Core/` into `Data`, plus at most one of the two `TweenMenu Overhaul - …` folders (README.txt in the
zip).

## Technical notes
- It takes over the Journal key (J, and Start on a controller) from gameplay. The vanilla journal stays one step away: the System / General Stats entries, holding Start, or Esc and the pause menu's tabs. If you rebind Journal in the Controls menu, the overlay moves with it.
- J is read where the game itself opens the journal, so while another mod's window has the keyboard (IED, Outfit Distributor, SKSE Menu Framework...), J types there and doesn't open the overlay.
- dMenu's own key still works while the overlay is open, so dMenu opens on top of it (Page Down in LoreRim). Pick another key in dMenu's settings file if it gets in your way.
- A custom key (Settings > Quest list > Open key, or iHotkey in the INI) is seen by the game too: pick one that isn't bound to anything in the Controls menu.
- Boxes wait while a Prisma UI or Magelight UI page has the focus (SkyrimNet's chat, SeverActions), and while another mod's window has the keyboard and mouse (IED, Outfit Distributor, SKSE Menu Framework...), unless you pick Over menu style #3.
- Bounty boxes read every crime faction the game loads, including ones added by other mods (in LoreRim it finds Wyrmstooth, the Alik'r Desert, Cormar Valley and House Redoran). A crime faction without a name gets no box (the game shows its own line instead), and one without a jail gets no arrival box.
- A game line that is only an icon (Oblivion Interaction Icons' save icon, for example) is left to the game, which draws the icon.
- Misc quests: Skyrim shows misc markers on the compass only while the vanilla journal's "Miscellaneous" entry is ticked. Tracking a misc quest here ticks it for you, and opening the overlay ticks it again if it was unticked while a misc quest is tracked.
- Other mods can open the overlay with the SKSE mod event QSNO_OpenQuests.

## Building
Windows, Visual Studio 2022 (C++ desktop workload). Put the dependencies in `deps\`:

| Folder | What |
|---|---|
| `deps\CommonLibSSE-NG-v16.12.0\` | [alandtse/CommonLibSSE-NG](https://github.com/alandtse/CommonLibSSE-NG), tag v16.12.0 |
| `deps\directxtk-install\` | [DirectXTK](https://github.com/microsoft/DirectXTK), built and installed (CommonLibSSE-NG needs it) |
| `deps\spdlog-install\` | [spdlog](https://github.com/gabime/spdlog) 1.14.1, built and installed |
| `deps\headers\rapidcsv-8.84\` | [rapidcsv](https://github.com/d99kris/rapidcsv) 8.84 |
| `deps\prisma\PrismaUI_API.h` | the API header from the Prisma UI SDK |

Then run `powershell -File tools\Build.ps1`. The DLL and an MO2-ready folder land in `dist\`.
`python -I tools/package_release.py` then builds the release zip with its FOMOD installer from that folder,
`packaging/<version>/` (installer XML, README.txt) and `addons/tweenmenu-overhaul/` (the two TweenMenu option files).

## Licence
Copyright (C) 2026 SolCitrin.

This program is free software: you can redistribute it and/or modify it under the terms of the GNU General Public
License as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later
version. It is distributed WITHOUT ANY WARRANTY; see [LICENSE](LICENSE).

It is built with CommonLibSSE-NG, which is GPL-3.0-or-later with a Modding Exception and a Linking Exception (see
that project's `EXCEPTIONS.md`). Other parts it uses keep their own licences: spdlog (MIT), rapidcsv (BSD-3-Clause),
DirectXTK (MIT), the QuickLoot IE API header by MissCorruption (MIT), the Magelight UI API header by Severause (MIT) and
Prisma UI (its own licence). The fonts in
`looks/hold`, Cinzel by Natanael Gama and Jost by Owen Earl, are under the SIL Open Font License 1.1.

## User appreciation
Thanks to the players whose bug reports and ideas made this mod better:
- **Sasspiria** - misc quests tracked from the overlay missing from the compass (fixed in 1.3.2), and J opening the overlay while typing in another mod's window (fixed in 1.3.3).
- **EliasMrDarkness** - asked for bigger text (text size setting, added in 1.5.0) and for Magelight UI support (added in 1.9.0).
- **Ma7ice** - asked for notification boxes over menus (Over menu style, added in 1.5.0).
- **SethSaidThat** - ideas for the overlay's style (The Hold look, added in 1.8.0).
- **Thegiri** - asked for Magelight UI support (added in 1.9.0).
- **nazarethblood** - asked for Magelight UI support (added in 1.9.0).

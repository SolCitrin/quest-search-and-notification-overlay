# Quest Search and Notification Overlay

An SKSE plugin with a Prisma UI page for Skyrim (versions 1.6.1170 and 1.7.104). It replaces the J journal with a
searchable quest overlay, and shows the game's top-left notifications as readable boxes that stay on screen.

**Download:** [ModHold](https://modholdmods.com/g/skyrim-se/mods/2145/qsno-quest-search-and-notification-overlay)
or [Nexus Mods, mod 200828](https://www.nexusmods.com/skyrimspecialedition/mods/200828)

## Features
- **Quest overlay (J, or Start on a controller):** every open quest with its objectives, place and journal text, grouped by type.
  - Search as you type.
  - Track (Enter), pin (P) and hide (H) quests, and show a quest on the world map (M).
  - Tabs: Pinned, Nearby, Main, Side, Misc, Completed, Hidden and Notifications, plus System and General Stats, which
    open the game's own journal on that tab.
  - Pins and hidden quests are saved in the SKSE co-save.
- **Controller support:** tap Start to open and close the overlay; hold Start for the game's pause menu. D-pad or
  left stick: move a gold ring anywhere (list, tabs, Sort / Untrack all, search box, details) · A: press · B: back to
  the list / close · X: pin · Y: show on map · R3: hide · LB / RB: walk the tabs · LT / RT: page up / down · right
  stick: scroll the details · Back: settings. There is no on-screen keyboard: typing a search needs a keyboard.
  The arrow keys move the same ring with a keyboard; pointing at a quest with the mouse previews it in the details pane.
- **Quest boxes:** a box when a quest updates, and when you arrive at or leave a town with open objectives, or come
  near one.
- **Game notifications as boxes (on by default; one switch on the Settings page turns them off):** the game's own
  top-left lines ("Gold added", "Autosaving...") become boxes in the same stack. The boxes wait while a menu, a loading screen or another mod's UI page (Prisma UI or Magelight UI) is open, and while another mod's window has the keyboard and mouse (IED, Outfit Distributor, SKSE Menu Framework...). Lines that the B612 notification
  manager handles are passed through to it.
- **Notifications tab:** a history of everything that popped up in this game session, newest first, with times.
- **Colour presets:** 29 looks in 7 groups (Classic, Factions, Ruins and realms, Peoples, Holds, Other worlds,
  Accessibility), on the Settings page under Look > Colours; the wheel, the arrow keys or the D-pad flick through
  them live. Every preset keeps text readable (High contrast and Colour-blind safe included). The notification boxes
  follow the preset. Saved as `iTheme` (`[Look]` in the INI; the ids never change).
- **Bounty boxes:** arriving in a town of a hold where you are wanted shows your bounty in that hold, and every
  change (a crime, a fine, jail, a quest) gets a box with the new amount. Works for mod holds with their own jail
  too. Both are on the Settings page under Crime (`[Crime]` in the INI).
- **Settings page** inside the overlay: colours, position, style, scale, box time, max boxes, crime (bounty
  boxes), and more. Saved to
  `Documents/My Games/Skyrim Special Edition/SKSE/QuestSearchOverlay_Settings.ini`. Once you change anything there,
  that file overrides `QuestSearchOverlay.ini`; the page's Reset button goes back to the INI.
- **TweenMenu Overhaul:** the installer can make its QUESTS entry open the overlay, or add a separate QUEST SEARCH
  entry.
- **For other mods:** the SKSE mod event `QSNO_OpenQuests` opens the overlay.

## Requirements
- Skyrim **1.6.1170** or **1.7.104** (one DLL for both). These are the only supported versions.
  - **Not for Skyrim SE 1.5.97 or Skyrim VR:** on those it declines to load and writes a line to its log.
  - Other 1.6.x / 1.7.x versions are untested.
- [SKSE64](https://skse.silverlock.org/) for your game version.
- [Address Library for SKSE Plugins](https://www.nexusmods.com/skyrimspecialedition/mods/32444) (All in One).
- **[Prisma UI](https://www.nexusmods.com/skyrimspecialedition/mods/148718) (required):** 1.4.1 or newer on 1.6.1170;
  1.5.0 or newer on 1.7.104 (Prisma UI's first build for 1.7). Tested with 1.4.1 and 1.5.1. Without it the J key
  opens nothing (the pause menu's Quests tab still works).
- Optional: [TweenMenu Overhaul](https://www.nexusmods.com/skyrimspecialedition/mods/143275) 1.2.1 or newer.

**Keyboard or controller.** On a controller, Start (your Journal button) opens the overlay and holding it opens the
game's pause menu; typing a search needs a keyboard. The controller layout is fixed and uses Xbox button names.
PlayStation controllers should work through Steam Input (or DS4Windows). I don't have a PlayStation 5 controller to
test with right now, but I can borrow one: if a PlayStation pad gives you trouble, please report it.

## Installing
Install the release zip with Mod Organizer 2 or Vortex; its installer asks one question, about TweenMenu Overhaul.
Tested with Mod Organizer 2. Not tested with Vortex.
By hand: copy `Core/` into `Data`, plus at most one of the two `TweenMenu Overhaul - …` folders (README.txt in the
zip).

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
DirectXTK (MIT) and Prisma UI (its own licence).

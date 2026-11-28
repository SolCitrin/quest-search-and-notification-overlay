Quest Search and Notification Overlay 1.1.0
===========================================

A fast, searchable quest overlay in place of the journal for Skyrim, plus quest boxes near your objectives and
(optional) boxes for the game's top-left notifications. Press J in game, or Start on a controller. Hold Start for the
game's own pause menu.

Requirements
------------
- Skyrim 1.6.1170 or 1.7.104 (not Skyrim SE 1.5.97, not Skyrim VR).
- SKSE64 for your game version.
- Address Library for SKSE Plugins (All in One).
- Prisma UI: 1.4.1 or newer on 1.6.1170; 1.5.0 or newer on 1.7.104.
- Optional: TweenMenu Overhaul 1.2.1 or newer, to open the overlay from its menu.

Installing with a mod manager (recommended)
-------------------------------------------
Install this archive with Mod Organizer 2 or Vortex. The installer asks one question, about TweenMenu Overhaul; if you
don't use that mod, keep "I don't use TweenMenu Overhaul".

Installing by hand
------------------
1. Copy everything inside the "Core" folder into your Skyrim "Data" folder.
2. Only if you use TweenMenu Overhaul, also copy the inside of ONE of these two folders into "Data":
   - "TweenMenu Overhaul - Add" (recommended when installing by hand): a separate QUEST SEARCH entry;
     TweenMenu Overhaul's QUESTS entry stays. It adds one new file and changes nothing of TweenMenu Overhaul's.
   - "TweenMenu Overhaul - Replace": TweenMenu Overhaul's QUESTS entry opens this overlay. By hand this OVERWRITES
     TweenMenu Overhaul's own interface/tweenoptions/quests.json in Data; to undo it later you must reinstall
     TweenMenu Overhaul. (A mod manager keeps both files and lets you undo it by disabling this mod.)
The "fomod" folder is only for mod managers.

Settings: open the overlay, then the Settings button, or edit SKSE/Plugins/QuestSearchOverlay.ini.

Licence: GPL-3.0-or-later (SKSE/Plugins/QuestSearchOverlay-LICENSE.txt). Third-party notices:
SKSE/Plugins/QuestSearchOverlay-THIRD-PARTY.txt.
Source: https://github.com/SolCitrin/quest-search-and-notification-overlay

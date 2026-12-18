#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace QSO::Settings
{
    struct Values
    {
        // true: the overlay opens on whatever key the player binds to Journal in the Controls menu (that key no longer
        // opens the vanilla journal from gameplay). false: the vanilla Journal key is left alone and the overlay
        // opens on `hotkey` instead.
        bool          interceptJournalKey = true;
        bool          openOnMap = true;  // 0.12.0: the same key opens the overlay on the world map too
        std::uint32_t hotkey = 0;  // DirectInput scan code, used only when interceptJournalKey is false; 0 = none
        // 1.9.0 iPageHost, read at game start: 1 = Prisma UI first, 2 = Magelight UI first, 0 = not said. pageHost is what
        // the INI says, or (INI 0) the installer's little file; pageHostChoice what the player picked on the Settings page.
        // WantedHost() has the order.
        int           pageHost = 0;
        int           pageHostChoice = 0;
        bool          showCompleted = false;  // the Completed filter starts switched on
        bool          rememberSearch = false;  // keep the search text and filters between opens (1.7.0: a Settings page row)
        bool          escClears = true;        // 1.7.0 bEscClears: Esc / B in the search box clears the text first
        // 1.7.0-test2: the controller's "close oldest box" combo, set by the player: hold iDismissPadHold, press
        // iDismissPadPress (ids in InputHook's kPadButtons: 0 None, 1 LS click, 2 RS click, 3 LB, 4 RB, 5 LT, 6 RT, 7 Back,
        // 8 A, 9 B, 10 X, 11 Y, 12-15 D-pad Up / Down / Left / Right). Off unless both are set and differ. test1's
        // iDismissPadButton=1 (LS + RS click) is read as hold LS click + press RS click; its single buttons are gone.
        int           padHold = 0;
        int           padPress = 0;
        // 1.7.0-test3: the keyboard's "close oldest box" key, set by the player with a press-to-bind button (test2 had a
        // fixed Shift + the overlay key with bShiftDismiss, read as bKeyDismiss). bKeyDismiss on/off; iDismissKey = a
        // DirectInput scan code, 0 = the overlay's open key (follows it when it changes); iDismissMod 0 none, 1 Shift,
        // 2 Ctrl, 3 Alt. Default Shift + the open key. The open key alone is never a close key (InputHook::CloseCombo).
        bool          keyDismiss = true;
        std::uint32_t dismissKey = 0;
        int           dismissMod = 1;
        // 1.7.0-test2 clash check (section [Clash check] of the player's file only; ClashCheck.cpp): the close combo the
        // check last ran for (test3: modifier * 0x100 + scan code, InputHook::CloseComboCode; -1 = never; test2's bare
        // key reads as never), whether the check turned bKeyDismiss off (the player has not changed it on the
        // page since), and what it found ("" = nothing).
        int           clashCheckedCombo = -1;
        bool          keyOffByCheck = false;
        std::string   clashWith;
        // 1.7.0-test2 update notices (section [Update notices] of the player's file only): ids already shown, comma list.
        std::string   noticesShown;
        int           maxObjectives = 3;  // current objectives shown under each quest (1..10)
        bool          groupHeadings = true;  // 0.13.0: the list is grouped under quest-type headings (Main, Daedric, ...)
        bool          showReady = true;      // 1.4.0 bShowReady: READY tag + Ready tab ("Ready to turn in")
        int           textScale = 100;       // 1.5.0 iTextScale: the J overlay's text size in percent, 70..200 (1.6.0: was 100..200; boxes: iBoxScale)
        bool          fullscreen = false;    // 1.5.0 bFullscreen: the J overlay fills the whole screen
        bool          wasdMoves = true;      // 1.7.0 bWasdMoves: W A S D move like the arrow keys outside the search box
        // 1.7.0 iItemHighlight: items an open quest asks for get a coloured bar in the inventory, container, barter and
        // gift menus (SkyUI) and a coloured name in QuickLoot IE. 0 = off, 1 = the menus, 2 = the menus and QuickLoot IE
        int           itemHighlight = 2;
        // Nearby quests (0.10.0)
        bool          notifyArrive = true;   // "2 quests here in Riften" when you enter a town / dungeon with work there
        bool          notifyLeave = true;    // "Leaving Riften: 2 objectives still here (...)" when you leave it
        bool          notifyNear = true;     // 0.10.4: "Nearby: <objective> (150 m)" when you come within nearbyRadius
        int           nearbyRadius = 300;    // metres
        bool          nearbyMisc = true;     // count Misc quests (radiant favours etc.) in those messages
        int           nearbyCooldown = 90;   // seconds before the same message for the same place can show again
        // Notifications (0.11.0)
        bool          notifyUpdates = true;  // a quest update whose new objective is here / within the radius
        int           boxStyle = 1;          // 1 = QSO boxes, 0 = the game's own top-left text (as before 0.11.0)
        int           boxPosition = 1;       // 0 top-left, 1 top-right, 2 middle-left, 3 middle-right, 4 bottom-left, 5 bottom-right
        int           boxSeconds = 8;        // 1..60
        int           boxScale = 100;        // percent, 50..200
        int           maxBoxes = 5;          // 1..10 on screen at once (quest boxes and game lines: one stack)
        int           minBoxSeconds = 3;     // 0.17.0: 1..30, least time on screen before a waiting box may push one off
        // 1.5.0 R2 iOverMenuStyle (replaces the 1.5.0 bBoxesOverMenus: 0 -> 1, 1 -> 2): 1 = boxes wait for menus; 2 = boxes show
        // over the gameplay menus (Boxes.cpp PassesOver list); 3 = over everything except the loading screen (and the main menu)
        int           overMenuStyle = 1;
        bool          groupTimers = true;      // 1.5.0 R2 bGroupTimers: iBoxSeconds sets every kind (quest boxes, bounty boxes, game lines)
        bool          longNoteTime = true;     // 1.5.0 R3 bLongNoteTime: long boxes get extra time by themselves (+0.3 s per word past 8)
                                               // and a game line the 3 s merge hold; off = every box stays exactly its timer
        int           bountySeconds = 8;       // 1.5.0 R2 iBountySeconds, 1..60: bounty boxes (used when bGroupTimers is off)
        bool          mergeSame = true;        // 1.5.0 bMergeSame: identical boxes merge into one with a count "(x3)"
        // Game notifications (0.16.0, the merged HUD Notification Replacer; INI section [Capture])
        bool          captureEnabled = true;   // 1.3.1: on by default. [Capture] bEnabled: the game's white lines become boxes. The hook is put in
                                               // at startup only if this is on then; switching it off works at once.
        bool          captureVerbose = false;  // [Capture] bCaptureVerbose (INI only): extra log lines (holds, view)
        int           theme = 0;               // 1.2.0 [Look] iTheme: the colour preset id (0..28; 0 = Thalmor)
        int           look = 0;                // 1.8.0 [Look] iLook: 0 = Plain, else the number of a look folder (Look.h)
        bool          lookColours = true;      // 1.8.0 bLookColours: a look with colours of its own uses those, not iTheme
        bool          movingLight = true;      // 1.8.0 bMovingLight: a look may have a moving light and fade in (page only)
        int           lineSeconds = 6;         // [Capture] iLineSeconds, 1..60: each game line's box
        // Crime (1.3.0, INI section [Crime])
        bool          bountyArrive = true;     // bNotifyBountyArrive: "Wanted - The Rift: Bounty 50 gold" in a town of that hold
        bool          bountyChange = true;     // bNotifyBountyChange: a box when a bounty changes (2 s after the last change)
        int           bountyLogMinutes = 0;    // iBountyCostLogMinutes (INI only, 0 = off): poll timing line every N minutes
        // Bug report (1.6.0, section [Bug report] of the player's file only): the newest Crash Logger file already checked
        // for the crash notice, so the notice shows once per crash.
        std::string   lastCrashSeen;
    };

    // Reads Data/SKSE/Plugins/QuestSearchOverlay.ini (QSO_FILE_STEM.ini) (missing file or keys = defaults), then the player's own choices
    // from the in-game Settings page (QuestSearchOverlay_Settings.ini next to the log, in My Games). Call once at
    // plugin load.
    void Load();
    const Values& Get();
    constexpr int kMaxLook = 999;  // 1.8.0: the highest look number
    // Any thread (the capture hook runs on the HUD's thread): bCaptureEnabled right now.
    bool CaptureOn() noexcept;
    // Any thread (QuickLoot IE's callbacks): iItemHighlight right now.
    int ItemHighlightMode() noexcept;
    // Any thread (the capture hook): bNotifyBountyChange right now (the game's own bounty line is replaced then).
    bool BountyChangeOn() noexcept;

    // The Settings page (0.11.0). "key=value;key=value" with the INI key names; unknown keys are ignored. Applies at
    // once and writes the player's file. Returns how many keys were taken.
    int ApplyFromPage(const std::string& a_text);
    // 1.9.0: the UI mod to use at the next game start: the Settings page's choice, else the INI, else the installer's file.
    // 0 = none of them said anything (Prisma UI first).
    int WantedHost() noexcept;
    // 1.9.0, main thread: both UI mods are installed and Magelight UI cannot show the page: Prisma UI from the next game start.
    // Saved as the Settings page's choice, since that one beats the INI and the installer. Picking Magelight UI there later works.
    void UsePrismaNext();
    // 1.9.1, main thread: the page loaded after all: takes UsePrismaNext() back, unless the player picked a UI mod since.
    void UndoPrismaNext();
    // Forget the player's file: back to what QuestSearchOverlay.ini says.
    void ResetToIni();
    // The keys the Settings page can change, as a JSON object for the page.
    std::string PageJson();

    // 1.6.0 bug report: remembers the newest crash file already checked (sLastCrashSeen in [Bug report] of the player's
    // file). Writes only that section when the player never changed a setting on the page (the INI keeps ruling then).
    // Main thread.
    void SetLastCrashSeen(const std::string& a_file);
    // 1.7.0 clash check (ClashCheck.cpp), main thread. a_combo = the close combo that was checked (CloseComboCode).
    // a_clash: something else uses that combo (a_with names it): bKeyDismiss goes off (remembered as "off by the check"
    // until the player changes it on the Settings page). No clash: a previous "off by the check" is undone. Writes the
    // [Clash check] section of the player's file.
    void SetClashResult(int a_combo, bool a_clash, const std::string& a_with);
    void SetOnChanged(void (*a_fn)());
    // 1.7.0-test11, any thread: how item names are coloured in QuickLoot IE ("none", "api", "window", "unsupported"), for the
    // Settings page's help text. Not a setting. a_path must live forever (a literal).
    void SetQuickLoot(const char* a_path) noexcept;
    // 1.7.0-test2 update notices: shown once per id (the [Update notices] section of the player's file). Main thread.
    bool NoticeShown(const std::string& a_id);
    void MarkNoticeShown(const std::string& a_id);
    // The path of the player's settings file (QuestSearchOverlay_Settings.ini in My Games/.../SKSE), empty if unknown.
    std::filesystem::path UserFilePath();

}

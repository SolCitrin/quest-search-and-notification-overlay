#include "Settings.h"
#include "Look.h"
#include "View.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <set>

namespace QSO::Settings
{
    namespace
    {
        Values g_values;
        Values g_fromIni;  // what QuestSearchOverlay.ini alone says (for "Reset")
        void (*g_onChanged)() = nullptr;  // 1.7.0-test3: SetOnChanged (ClashCheck::Start)
        // 1.6.0: the player's file holds Settings-page choices (read from it, or made on the page since). False = the
        // file, if any, holds only the [Bug report] section, and writing it must not pin the INI's values as choices.
        bool g_userPageKeys = false;
        std::atomic<bool> g_captureOn{ false };  // mirror of g_values.captureEnabled for the hook's thread
        std::atomic<bool> g_bountyChangeOn{ true };  // 1.3.0: mirror of g_values.bountyChange for the hook's thread
        std::atomic<int>  g_itemHighlight{ 2 };      // 1.7.0: mirror of g_values.itemHighlight for QuickLoot IE's callbacks
        std::atomic<const char*> g_quickLoot{ "none" };  // 1.7.0-test11: ItemHighlight.cpp
        int               g_hostBefore = -1;         // 1.9.1: pageHostChoice before UsePrismaNext() changed it; -1 = it did not


        void Mirror()
        {
            g_captureOn.store(g_values.captureEnabled);
            g_bountyChangeOn.store(g_values.bountyChange);
            g_itemHighlight.store(g_values.itemHighlight);
        }

        // The keys the in-game Settings page may change (0.11.0), in the order they are written.
        constexpr const char* kPageKeys[] = { "bGroupHeadings", "bShowReady", "iTextScale", "bFullscreen", "bOpenOnMap", "bNotifyArrive", "bNotifyLeave", "bNotifyNearby", "bNotifyUpdates",
            "bNearbyIncludeMisc", "iNearbyRadius", "iNearbyCooldown", "iBoxStyle", "iBoxPosition", "iBoxSeconds", "iBoxScale",
            "iMaxBoxes", "iMinBoxSeconds", "bCaptureEnabled", "iLineSeconds", "iTheme",
            "bNotifyBountyArrive", "bNotifyBountyChange", "iOverMenuStyle", "bMergeSame", "bGroupTimers", "iBountySeconds", "bLongNoteTime",
            "bRememberSearch", "bEscClears", "bKeyDismiss", "iDismissKey", "iDismissMod", "iDismissPadHold", "iDismissPadPress",
            "bWasdMoves", "iItemHighlight",  // 1.7.0-test8
            "iLook", "bLookColours", "bMovingLight",  // 1.8.0 (Look.h)
            "bInterceptJournalKey", "iHotkey" };  // 1.7.0-test3: the open key rows ("Match vanilla keybind for journal", "Open key")
        // 1.5.0 R2: still read from a player's file written by the 1.5.0 test build (bBoxesOverMenus 0 -> style 1, 1 -> 2);
        // never written again. 1.7.0-test2: iDismissPadButton from 1.7.0-test1 (1 = LS + RS click -> hold LS, press RS).
        // 1.7.0-test3: bShiftDismiss from test2 is bKeyDismiss.
        constexpr const char* kLegacyPageKeys[] = { "bBoxesOverMenus", "iDismissPadButton", "bShiftDismiss" };
        constexpr long        kPadButtonIds = 16;  // InputHook kPadButtons: ids 0..15, fixed for good

        // 1.2.0: the colour preset ids (boxes.js PRESETS; ids are fixed for good). Anything else falls back to 0, Thalmor.
        constexpr long kThemeIds = 29;
        constexpr int  kBareChecked = 0x1000;  // 1.9.0: iCheckedKey of a close key without a modifier

        std::string Trim(std::string a_s)
        {
            const auto first = a_s.find_first_not_of(" \t\r\n");
            if (first == std::string::npos) {
                return {};
            }
            const auto last = a_s.find_last_not_of(" \t\r\n");
            return a_s.substr(first, last - first + 1);
        }

        std::string Lower(std::string a_s)
        {
            std::ranges::transform(a_s, a_s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return a_s;
        }

        // Accepts decimal or 0x-prefixed hex (scan codes are usually written in hex). 1.7.0-test7: never octal ("08" = 8,
        // "010" = 10; stol's base 0 refused the first and read the second as 8).
        bool ParseInt(const std::string& a_text, long& a_out)
        {
            try {
                std::size_t used = 0;
                const auto  digits = a_text.find_first_not_of("+-");
                const bool  hex = digits != std::string::npos && digits + 1 < a_text.size() && a_text[digits] == '0' &&
                                 (a_text[digits + 1] == 'x' || a_text[digits + 1] == 'X');
                a_out = std::stol(a_text, &used, hex ? 16 : 10);
                return used == a_text.size();
            } catch (...) {
                return false;
            }
        }

        int Clamp(long a_v, long a_lo, long a_hi) { return static_cast<int>(std::clamp(a_v, a_lo, a_hi)); }

        // a_key lower case. False = unknown key.
        bool ApplyKey(Values& a_v, const std::string& a_key, long a_value)
        {
            if (a_key == "binterceptjournalkey") {
                a_v.interceptJournalKey = a_value != 0;
            } else if (a_key == "bgroupheadings") {
                a_v.groupHeadings = a_value != 0;
            } else if (a_key == "bshowready") {
                a_v.showReady = a_value != 0;
            } else if (a_key == "itextscale") {
                a_v.textScale = Clamp(a_value, 70, 200);  // 1.6.0: 70 (MENU-STYLE-GUIDE 8.1); was 100
            } else if (a_key == "bfullscreen") {
                a_v.fullscreen = a_value != 0;
            } else if (a_key == "bboxesovermenus") {
                a_v.overMenuStyle = a_value != 0 ? 2 : 1;  // 1.5.0 test build's on/off
            } else if (a_key == "iovermenustyle") {
                a_v.overMenuStyle = Clamp(a_value, 1, 3);
            } else if (a_key == "bgrouptimers") {
                a_v.groupTimers = a_value != 0;
            } else if (a_key == "blongnotetime") {
                a_v.longNoteTime = a_value != 0;
            } else if (a_key == "ibountyseconds") {
                a_v.bountySeconds = Clamp(a_value, 1, 60);
            } else if (a_key == "bmergesame") {
                a_v.mergeSame = a_value != 0;
            } else if (a_key == "bopenonmap") {
                a_v.openOnMap = a_value != 0;
            } else if (a_key == "ihotkey") {
                a_v.hotkey = a_value > 0 && a_value < 0x100 ? static_cast<std::uint32_t>(a_value) : 0;
            } else if (a_key == "ipagehost") {
                a_v.pageHost = Clamp(a_value, 0, 2);
            } else if (a_key == "bshowcompleted") {
                a_v.showCompleted = a_value != 0;
            } else if (a_key == "bremembersearch") {
                a_v.rememberSearch = a_value != 0;
            } else if (a_key == "bescclears") {
                a_v.escClears = a_value != 0;
            } else if (a_key == "bwasdmoves") {
                a_v.wasdMoves = a_value != 0;
            } else if (a_key == "iitemhighlight") {
                a_v.itemHighlight = Clamp(a_value, 0, 2);
            } else if (a_key == "idismisspadbutton") {
                // 1.7.0-test1 (and its INI): 1 = LS + RS click; 2-4 were single buttons, removed in test2 (they took a
                // game function away, user 2026-12-10): read as None.
                a_v.padHold = a_value == 1 ? 1 : 0;
                a_v.padPress = a_value == 1 ? 2 : 0;
                if (a_value > 1) {
                    logger::info("Settings: iDismissPadButton={} was a single-button choice of 1.7.0-test1; single buttons are gone, "
                                 "so the controller combo starts at None (pick a hold and a press button on the Settings page).", a_value);
                }
            } else if (a_key == "idismisspadhold") {
                a_v.padHold = a_value >= 0 && a_value < kPadButtonIds ? static_cast<int>(a_value) : 0;
            } else if (a_key == "idismisspadpress") {
                a_v.padPress = a_value >= 0 && a_value < kPadButtonIds ? static_cast<int>(a_value) : 0;
            } else if (a_key == "bshiftdismiss" || a_key == "bkeydismiss") {
                a_v.keyDismiss = a_value != 0;
            } else if (a_key == "idismisskey") {
                // 0 = the open key; Esc (0x01) is never a close key
                a_v.dismissKey = a_value > 1 && a_value < 0x100 ? static_cast<std::uint32_t>(a_value) : 0;
            } else if (a_key == "idismissmod") {
                a_v.dismissMod = a_value >= 0 && a_value <= 3 ? static_cast<int>(a_value) : 1;
            } else if (a_key == "imaxobjectives") {
                a_v.maxObjectives = Clamp(a_value, 1, 10);
            } else if (a_key == "bnotifyarrive") {
                a_v.notifyArrive = a_value != 0;
            } else if (a_key == "bnotifyleave") {
                a_v.notifyLeave = a_value != 0;
            } else if (a_key == "bnotifynearby") {
                a_v.notifyNear = a_value != 0;
            } else if (a_key == "inearbyradius") {
                a_v.nearbyRadius = Clamp(a_value, 50, 5000);
            } else if (a_key == "bnotifyhold") {
                logger::info("Settings: bNotifyHold is gone since 0.10.4 (hold messages were replaced by distance); ignored.");
            } else if (a_key == "bnearbyincludemisc") {
                a_v.nearbyMisc = a_value != 0;
            } else if (a_key == "inearbycooldown") {
                a_v.nearbyCooldown = Clamp(a_value, 0, 3600);
            } else if (a_key == "bnotifyupdates") {
                a_v.notifyUpdates = a_value != 0;
            } else if (a_key == "iboxstyle") {
                a_v.boxStyle = a_value != 0 ? 1 : 0;
            } else if (a_key == "iboxposition") {
                a_v.boxPosition = Clamp(a_value, 0, 5);
            } else if (a_key == "iboxseconds") {
                a_v.boxSeconds = Clamp(a_value, 1, 60);
            } else if (a_key == "iboxscale") {
                a_v.boxScale = Clamp(a_value, 50, 200);
            } else if (a_key == "imaxboxes") {
                a_v.maxBoxes = Clamp(a_value, 1, 10);
            } else if (a_key == "iminboxseconds") {
                a_v.minBoxSeconds = Clamp(a_value, 1, 30);
            } else if (a_key == "bcaptureenabled") {
                a_v.captureEnabled = a_value != 0;
            } else if (a_key == "bcaptureverbose") {
                a_v.captureVerbose = a_value != 0;
            } else if (a_key == "ilineseconds") {
                a_v.lineSeconds = Clamp(a_value, 1, 60);
            } else if (a_key == "itheme") {
                if (a_value < 0 || a_value >= kThemeIds) {
                    logger::warn("Settings: iTheme={} is not a known colour preset; using 0 (Thalmor).", a_value);
                    a_v.theme = 0;
                } else {
                    a_v.theme = static_cast<int>(a_value);
                }
            } else if (a_key == "ilook") {
                a_v.look = Clamp(a_value, 0, kMaxLook);  // a missing folder is drawn as Plain; the choice is kept
            } else if (a_key == "blookcolours") {
                a_v.lookColours = a_value != 0;
            } else if (a_key == "bmovinglight") {
                a_v.movingLight = a_value != 0;
            } else if (a_key == "bnotifybountyarrive") {
                a_v.bountyArrive = a_value != 0;
            } else if (a_key == "bnotifybountychange") {
                a_v.bountyChange = a_value != 0;
            } else if (a_key == "ibountycostlogminutes") {
                a_v.bountyLogMinutes = Clamp(a_value, 0, 240);
            } else {
                return false;
            }
            return true;
        }

        // Returns how many Settings-page keys were taken.
        int ReadFile(const std::filesystem::path& a_path, Values& a_v, bool a_pageKeysOnly)
        {
            int taken = 0;
            std::ifstream in(a_path);
            if (!in) {
                logger::info("Settings: {} not found{}.", a_path.string(), a_pageKeysOnly ? "" : ", using defaults");
                return 0;
            }
            std::string line;
            std::string section;
            int         lineNo = 0;
            while (std::getline(in, line)) {
                ++lineNo;
                if (const auto comment = line.find_first_of(";#"); comment != std::string::npos) {
                    line.erase(comment);
                }
                line = Trim(line);
                if (!line.empty() && line.front() == '[') {
                    section = Lower(Trim(line.substr(1, line.find(']') == std::string::npos ? std::string::npos : line.find(']') - 1)));
                    continue;
                }
                if (line.empty()) {
                    continue;
                }
                const auto eq = line.find('=');
                long       value = 0;
                // 1.6.0: the bug report's one text value (a crash file name), only in the player's file.
                if (a_pageKeysOnly && eq != std::string::npos && section == "bug report" &&
                    Lower(Trim(line.substr(0, eq))) == "slastcrashseen") {
                    a_v.lastCrashSeen = Trim(line.substr(eq + 1));
                    continue;
                }
                // 1.9.0: the UI mod picked on the Settings page. A section of its own, written only for a choice made there:
                // with the page keys it would be pinned by any other setting, and the installer's choice never counted.
                if (a_pageKeysOnly && eq != std::string::npos && section == "ui mod") {
                    if (long n = 0; Lower(Trim(line.substr(0, eq))) == "ipagehost" && ParseInt(Trim(line.substr(eq + 1)), n) && (n == 1 || n == 2)) {
                        a_v.pageHostChoice = static_cast<int>(n);
                    } else {
                        logger::warn("Settings: {} line {} ignored ('{}').", a_path.filename().string(), lineNo, line);
                    }
                    continue;
                }
                // 1.7.0-test2: the clash check's and the update notices' state (player's file only; not choices).
                if (a_pageKeysOnly && eq != std::string::npos && (section == "clash check" || section == "update notices")) {
                    const auto k = Lower(Trim(line.substr(0, eq)));
                    const auto v = Trim(line.substr(eq + 1));
                    long       n = 0;
                    if (k == "sshown") {
                        a_v.noticesShown = v;
                    } else if (k == "sclashwith") {
                        a_v.clashWith = v;
                    } else if (k == "icheckedkey" && ParseInt(v, n)) {
                        // test3: modifier * 0x100 + key. test2 wrote the bare key: read as never checked, so the check runs
                        // once more (test2 cut 2 letters off the mod's name in sClashWith; this writes it again)
                        // 1.9.0: a close key without Shift, Ctrl or Alt is saved as 0x1000 + key, or it would read as test2's
                        // bare key and the check would run again at every game start
                        a_v.clashCheckedCombo = n >= 0x100 && n < 0x400 ? static_cast<int>(n) :
                                                n > kBareChecked && n < kBareChecked + 0x100 ? static_cast<int>(n) - kBareChecked : -1;
                    } else if ((k == "bshiftoffbycheck" || k == "bkeyoffbycheck") && ParseInt(v, n)) {
                        a_v.keyOffByCheck = n != 0;
                    } else {
                        logger::warn("Settings: {} line {} ignored ('{}').", a_path.filename().string(), lineNo, line);
                    }
                    continue;
                }
                if (eq == std::string::npos || !ParseInt(Trim(line.substr(eq + 1)), value)) {
                    logger::warn("Settings: {} line {} ignored ('{}').", a_path.filename().string(), lineNo, line);
                    continue;
                }
                auto key = Lower(Trim(line.substr(0, eq)));
                if (section == "capture" && key == "benabled") {
                    key = "bcaptureenabled";  // 0.16.0: [Capture] bEnabled is the page's bCaptureEnabled
                }
                if (a_pageKeysOnly && std::ranges::none_of(kPageKeys, [&](const char* k) { return Lower(k) == key; }) &&
                    std::ranges::none_of(kLegacyPageKeys, [&](const char* k) { return Lower(k) == key; })) {
                    logger::warn("Settings: '{}' in {} is not a Settings-page key; ignored.", key, a_path.filename().string());
                    continue;
                }
                if (!ApplyKey(a_v, key, value)) {
                    logger::warn("Settings: unknown key '{}' on line {} of {}.", key, lineNo, a_path.filename().string());
                } else {
                    ++taken;
                }
            }
            logger::info("Settings: read {}.", a_path.string());
            return taken;
        }

        std::filesystem::path UserFile()
        {
            const auto dir = logger::log_directory();
            return dir ? *dir / QSO_FILE_STEM "_Settings.ini" : std::filesystem::path();
        }

        long ValueOf(const Values& a_v, std::string_view a_key)
        {
            if (a_key == "bGroupHeadings") return a_v.groupHeadings;
            if (a_key == "bShowReady") return a_v.showReady;
            if (a_key == "iTextScale") return a_v.textScale;
            if (a_key == "bFullscreen") return a_v.fullscreen;
            if (a_key == "iOverMenuStyle") return a_v.overMenuStyle;
            if (a_key == "bGroupTimers") return a_v.groupTimers;
            if (a_key == "iBountySeconds") return a_v.bountySeconds;
            if (a_key == "bLongNoteTime") return a_v.longNoteTime;
            if (a_key == "bMergeSame") return a_v.mergeSame;
            if (a_key == "bOpenOnMap") return a_v.openOnMap;
            if (a_key == "bNotifyArrive") return a_v.notifyArrive;
            if (a_key == "bNotifyLeave") return a_v.notifyLeave;
            if (a_key == "bNotifyNearby") return a_v.notifyNear;
            if (a_key == "bNotifyUpdates") return a_v.notifyUpdates;
            if (a_key == "bNearbyIncludeMisc") return a_v.nearbyMisc;
            if (a_key == "iNearbyRadius") return a_v.nearbyRadius;
            if (a_key == "iNearbyCooldown") return a_v.nearbyCooldown;
            if (a_key == "iBoxStyle") return a_v.boxStyle;
            if (a_key == "iBoxPosition") return a_v.boxPosition;
            if (a_key == "iBoxSeconds") return a_v.boxSeconds;
            if (a_key == "iBoxScale") return a_v.boxScale;
            if (a_key == "iMaxBoxes") return a_v.maxBoxes;
            if (a_key == "iMinBoxSeconds") return a_v.minBoxSeconds;
            if (a_key == "bCaptureEnabled") return a_v.captureEnabled;
            if (a_key == "iLineSeconds") return a_v.lineSeconds;
            if (a_key == "iTheme") return a_v.theme;
            if (a_key == "iLook") return a_v.look;
            if (a_key == "bLookColours") return a_v.lookColours;
            if (a_key == "bMovingLight") return a_v.movingLight;
            if (a_key == "bNotifyBountyArrive") return a_v.bountyArrive;
            if (a_key == "bNotifyBountyChange") return a_v.bountyChange;
            if (a_key == "bRememberSearch") return a_v.rememberSearch;
            if (a_key == "bEscClears") return a_v.escClears;
            if (a_key == "bWasdMoves") return a_v.wasdMoves;
            if (a_key == "iItemHighlight") return a_v.itemHighlight;
            if (a_key == "bKeyDismiss") return a_v.keyDismiss;
            if (a_key == "iDismissKey") return static_cast<int>(a_v.dismissKey);
            if (a_key == "iDismissMod") return a_v.dismissMod;
            if (a_key == "bInterceptJournalKey") return a_v.interceptJournalKey;
            if (a_key == "iHotkey") return static_cast<int>(a_v.hotkey);
            if (a_key == "iDismissPadHold") return a_v.padHold;
            if (a_key == "iDismissPadPress") return a_v.padPress;
            return 0;
        }

        void WriteUserFile()
        {
            const auto path = UserFile();
            if (path.empty()) {
                logger::warn("Settings: no My Games folder; the Settings page choices last until the game closes.");
                return;
            }
            std::error_code ec;
            const bool clashState = g_values.clashCheckedCombo >= 0 || g_values.keyOffByCheck || !g_values.clashWith.empty();
            if (!g_userPageKeys && g_values.lastCrashSeen.empty() && !clashState && g_values.noticesShown.empty() &&
                g_values.pageHostChoice == 0) {  // 1.6.0: nothing to keep
                std::filesystem::remove(path, ec);
                return;
            }
            const auto    temp = std::filesystem::path(path).concat(".tmp");
            std::ofstream out(temp, std::ios::trunc);
            if (!out) {
                logger::error("Settings: cannot write {}.", temp.string());
                return;
            }
            out << "; " QSO_DISPLAY_NAME ": your choices from the in-game Settings page (J, Settings button).\n"
                   "; They override Data/SKSE/Plugins/" QSO_FILE_STEM ".ini. Delete this file to go back to the INI.\n";
            if (g_userPageKeys) {
                out << "[Settings page]\n";
                for (const auto* k : kPageKeys) {
                    out << k << '=' << ValueOf(g_values, k) << '\n';
                }
            }
            if (g_values.pageHostChoice != 0) {
                out << "[UI mod]\niPageHost=" << g_values.pageHostChoice << '\n';  // 1.9.0: 1 Prisma UI, 2 Magelight UI
            }
            // 1.6.0: the crash notice shows once per crash (Settings > Help > Bug report).
            if (!g_values.lastCrashSeen.empty()) {
                out << "[Bug report]\nsLastCrashSeen=" << g_values.lastCrashSeen << '\n';
            }
            // 1.7.0: the close key clash check (runs again when the close combo changes; iCheckedKey = modifier * 0x100 +
            // scan code, without a modifier kBareChecked + scan code) and the update notices already shown (each shows once).
            if (clashState) {
                const int combo = std::max(0, g_values.clashCheckedCombo);
                out << "[Clash check]\n"
                    << std::format("iCheckedKey=0x{:03X}\n", combo > 0 && combo < 0x100 ? kBareChecked + combo : combo)
                    << "bKeyOffByCheck=" << (g_values.keyOffByCheck ? 1 : 0) << '\n';
                if (!g_values.clashWith.empty()) {
                    out << "sClashWith=" << g_values.clashWith << '\n';
                }
            }
            if (!g_values.noticesShown.empty()) {
                out << "[Update notices]\nsShown=" << g_values.noticesShown << '\n';
            }
            out.close();
            std::filesystem::rename(temp, path, ec);
            if (ec) {
                logger::error("Settings: cannot replace {} ({}).", path.string(), ec.message());
            }
        }

        void LogValues(const char* a_when)
        {
            const auto& v = g_values;
            logger::info("Settings ({}): bInterceptJournalKey={} bOpenOnMap={} bGroupHeadings={} bShowReady={} iTextScale={} bFullscreen={} iHotkey=0x{:02X} bShowCompleted={} bRememberSearch={} bEscClears={} bWasdMoves={} iItemHighlight={} bKeyDismiss={} iDismissKey=0x{:02X} iDismissMod={} iDismissPadHold={} iDismissPadPress={} "
                         "iMaxObjectives={} bNotifyArrive={} bNotifyLeave={} bNotifyNearby={} iNearbyRadius={} "
                         "bNearbyIncludeMisc={} iNearbyCooldown={} bNotifyUpdates={} iBoxStyle={} iBoxPosition={} "
                         "iBoxSeconds={} iBoxScale={} iMaxBoxes={} iMinBoxSeconds={} iOverMenuStyle={} bMergeSame={} bGroupTimers={} iBountySeconds={} bLongNoteTime={} [Capture] bEnabled={} bCaptureVerbose={} iLineSeconds={} [Look] iTheme={} iLook={} bLookColours={} bMovingLight={} "
                         "[Crime] bNotifyBountyArrive={} bNotifyBountyChange={} iBountyCostLogMinutes={}",
                a_when, v.interceptJournalKey, v.openOnMap, v.groupHeadings, v.showReady, v.textScale, v.fullscreen, v.hotkey, v.showCompleted, v.rememberSearch, v.escClears, v.wasdMoves, v.itemHighlight, v.keyDismiss, v.dismissKey, v.dismissMod, v.padHold, v.padPress, v.maxObjectives, v.notifyArrive,
                v.notifyLeave, v.notifyNear, v.nearbyRadius, v.nearbyMisc, v.nearbyCooldown, v.notifyUpdates, v.boxStyle,
                v.boxPosition, v.boxSeconds, v.boxScale, v.maxBoxes, v.minBoxSeconds, v.overMenuStyle, v.mergeSame, v.groupTimers, v.bountySeconds, v.longNoteTime, v.captureEnabled, v.captureVerbose, v.lineSeconds, v.theme, v.look, v.lookColours, v.movingLight,
                v.bountyArrive, v.bountyChange, v.bountyLogMinutes);
        }
    }

    void Load()
    {
        ReadFile("Data/SKSE/Plugins/" QSO_FILE_STEM ".ini", g_values, false);
        // 1.9.0: what the installer's "UI mod" page left (one key). The INI counts more if it names one itself.
        if (const std::filesystem::path chosen = "Data/SKSE/Plugins/" QSO_FILE_STEM "_UIMod.ini"; g_values.pageHost == 0 && std::filesystem::exists(chosen)) {
            Values v;
            ReadFile(chosen, v, false);
            g_values.pageHost = v.pageHost;
        }
        g_fromIni = g_values;
        if (const auto user = UserFile(); !user.empty() && std::filesystem::exists(user)) {
            g_userPageKeys = ReadFile(user, g_values, true) > 0;
        }
        // 1.7.0-test6 (user 2026-12-10, Q10): the clash check only warns now. A close key an earlier test build switched
        // off by itself is on again (bKeyOffByCheck is dropped from the file at the next write).
        if (g_values.keyOffByCheck) {
            g_values.keyOffByCheck = false;
            g_values.keyDismiss = true;
            logger::info("Settings: the keyboard close key is on again: an earlier test build's clash check had switched it "
                         "off ({}); the check only warns now.", g_values.clashWith.empty() ? "?" : g_values.clashWith);
        }
        Mirror();
        LogValues("loaded");
        if (!g_values.interceptJournalKey && g_values.hotkey == 0) {
            logger::warn("Settings: bInterceptJournalKey=0 and no iHotkey set: nothing opens the overlay.");
        }
    }

    const Values& Get() { return g_values; }
    int           WantedHost() noexcept { return g_values.pageHostChoice ? g_values.pageHostChoice : g_values.pageHost; }
    void          UsePrismaNext()
    {
        if (WantedHost() != 2) {
            return;  // Prisma UI is first already (it could not be started this time)
        }
        g_hostBefore = g_values.pageHostChoice;
        g_values.pageHostChoice = 1;
        logger::warn("Settings: Magelight UI cannot show the page, so Prisma UI is saved as the UI mod for the next game start "
                     "(Settings > Display > UI mod switches back).");
        WriteUserFile();
    }
    void          UndoPrismaNext()
    {
        if (g_hostBefore < 0) {
            return;  // not switched by us, or the player has picked one since
        }
        g_values.pageHostChoice = std::exchange(g_hostBefore, -1);
        logger::info("Settings: Magelight UI works after all, so it stays the UI mod for the next game start.");
        WriteUserFile();
    }
    bool          CaptureOn() noexcept { return g_captureOn.load(); }
    bool          BountyChangeOn() noexcept { return g_bountyChangeOn.load(); }
    int           ItemHighlightMode() noexcept { return g_itemHighlight.load(); }
    void          SetQuickLoot(const char* a_path) noexcept { g_quickLoot = a_path; }

    int ApplyFromPage(const std::string& a_text)
    {
        int         taken = 0;
        bool        hostPicked = false;
        std::size_t at = 0;
        while (at <= a_text.size()) {
            const auto end = std::min(a_text.find(';', at), a_text.size());
            const auto pair = a_text.substr(at, end - at);
            at = end + 1;
            const auto eq = pair.find('=');
            long       value = 0;
            if (eq == std::string::npos || !ParseInt(Trim(pair.substr(eq + 1)), value)) {
                continue;
            }
            const auto key = Lower(Trim(pair.substr(0, eq)));
            if (key == "ipagehost") {  // 1.9.0: for the next game start; kept apart from the other choices
                if (value == 1 || value == 2) {
                    g_values.pageHostChoice = static_cast<int>(value);
                    g_hostBefore = -1;
                    hostPicked = true;
                    logger::info("Settings: {} picked as the UI mod on the Settings page; used from the next game start (now: {}).",
                        value == 2 ? "Magelight UI" : "Prisma UI", View::HostName());
                }
                continue;
            }
            if (std::ranges::none_of(kPageKeys, [&](const char* k) { return Lower(k) == key; })) {
                logger::warn("Settings page sent '{}', not a page key; ignored.", key);
                continue;
            }
            if (ApplyKey(g_values, key, value)) {
                ++taken;
                if (key == "bkeydismiss" && g_values.keyOffByCheck) {
                    g_values.keyOffByCheck = false;  // 1.7.0-test2: the player's own choice now
                    logger::info("Settings: the keyboard close key switched {} on the Settings page (was off by the clash check).",
                        g_values.keyDismiss ? "ON" : "off");
                }
            }
        }
        if (hostPicked && !taken) {
            WriteUserFile();
        }
        if (taken) {
            // 1.7.0-test3: never leave nothing to open the overlay with (the page sets iHotkey when it turns matching
            // off; this only guards a page or hook that did not)
            if (!g_values.interceptJournalKey && g_values.hotkey == 0) {
                g_values.interceptJournalKey = true;
                logger::warn("Settings: bInterceptJournalKey=0 with no iHotkey would leave nothing to open the overlay; "
                             "it stays on the game's Journal key.");
            }
            g_userPageKeys = true;
            const bool wasOn = g_captureOn.load();
            Mirror();
            if (wasOn != g_values.captureEnabled) {
                logger::info("Capture: switched {} on the Settings page{}.", g_values.captureEnabled ? "ON" : "OFF",
                    g_values.captureEnabled ? " (works at once if the hook is in, else after a restart)" : ": lines go to the game's own text at once");
            }
            WriteUserFile();
            LogValues("Settings page");
            if (g_onChanged) {
                g_onChanged();
            }
        }
        return taken + (hostPicked ? 1 : 0);
    }

    void ResetToIni()
    {
        const auto keep = g_values;
        g_values = g_fromIni;
        g_hostBefore = -1;
        g_values.lastCrashSeen = keep.lastCrashSeen;  // 1.6.0: not a choice; the crash notice still shows once per crash
        // 1.7.0-test2: not choices either: the clash check's result and the notices already shown.
        g_values.clashCheckedCombo = keep.clashCheckedCombo;
        g_values.keyOffByCheck = false;  // 1.7.0-test6: the clash check never switches the key off
        g_values.clashWith = keep.clashWith;
        g_values.noticesShown = keep.noticesShown;
        g_userPageKeys = false;
        Mirror();
        WriteUserFile();  // removes the file, or keeps only its [Bug report] section
        LogValues("reset to the INI");
        if (g_onChanged) {
            g_onChanged();  // 1.7.0-test3: the INI's keys may differ: check them
        }
    }

    void SetLastCrashSeen(const std::string& a_file)
    {
        if (a_file.empty() || a_file == g_values.lastCrashSeen || a_file.find_first_of(";#\r\n") != std::string::npos) {
            return;
        }
        g_values.lastCrashSeen = a_file;
        WriteUserFile();
    }

    void SetOnChanged(void (*a_fn)()) { g_onChanged = a_fn; }

    void SetClashResult(int a_combo, bool a_clash, const std::string& a_with)
    {
        std::string with = a_with;
        std::ranges::replace_if(with, [](char c) { return c == ';' || c == '#' || c == '\r' || c == '\n'; }, ' ');
        g_values.clashCheckedCombo = a_combo;
        g_values.clashWith = a_clash ? with : std::string();
        // 1.7.0-test6 (user 2026-12-10, Q10: "let's just give a warning"): a clash is only reported (notice + page note);
        // the close key stays as the player set it.
        if (g_values.keyOffByCheck) {
            g_values.keyOffByCheck = false;
            g_values.keyDismiss = true;
        }
        WriteUserFile();
        LogValues("clash check");
    }

    bool NoticeShown(const std::string& a_id)
    {
        const auto& list = g_values.noticesShown;
        std::size_t at = 0;
        while (at <= list.size()) {
            const auto end = std::min(list.find(',', at), list.size());
            if (Trim(list.substr(at, end - at)) == a_id) {
                return true;
            }
            at = end + 1;
        }
        return false;
    }

    void MarkNoticeShown(const std::string& a_id)
    {
        if (a_id.empty() || a_id.find_first_of(",;#\r\n") != std::string::npos || NoticeShown(a_id)) {
            return;
        }
        g_values.noticesShown += (g_values.noticesShown.empty() ? "" : ",") + a_id;
        WriteUserFile();
    }


    std::filesystem::path UserFilePath() { return UserFile(); }


    std::string PageJson()
    {
        std::string out = "{";
        bool        first = true;
        for (const auto* k : kPageKeys) {
            out += std::format(R"({}"{}":{})", first ? "" : ",", k, ValueOf(g_values, k));
            first = false;
        }
        // 1.7.0-test2: what the close key clash check found ("" = nothing), for the Boxes tab's hint. Not a setting.
        std::string with;
        for (const char c : g_values.clashWith) {
            if (c == '"' || c == '\\') {
                with += '\\';
            }
            with += static_cast<unsigned char>(c) < 0x20 ? ' ' : c;
        }
        out += std::format(R"(,"sClashWith":"{}","bKeyOffByCheck":{},"iClashCombo":{})", with, g_values.keyOffByCheck ? 1 : 0,
            g_values.clashCheckedCombo);
        out += std::format(R"(,"sQuickLoot":"{}")", g_quickLoot.load());  // 1.7.0-test11: for "Mark quest items"
        // 1.9.0: the UI mod for the next start, the one drawing this page, and whether there is a choice (both installed)
        out += std::format(R"(,"iPageHost":{},"iPageHostNow":{},"bBothHosts":{})", WantedHost() == 2 ? 2 : 1, View::HostNumber(), View::BothHosts() ? 1 : 0);
        out += std::format(R"(,"looks":{})", Look::Json());  // 1.8.0
        return out + "}";
    }
}

#include "Settings.h"

#include <algorithm>
#include <cctype>
#include <fstream>

namespace QSO::Settings
{
    namespace
    {
        Values g_values;
        Values g_fromIni;  // what QuestSearchOverlay.ini alone says (for "Reset")
        // 1.6.0: the player's file holds Settings-page choices (read from it, or made on the page since). False = the
        // file, if any, holds only the [Bug report] section, and writing it must not pin the INI's values as choices.
        bool g_userPageKeys = false;
        std::atomic<bool> g_captureOn{ false };  // mirror of g_values.captureEnabled for the hook's thread
        std::atomic<bool> g_bountyChangeOn{ true };  // 1.3.0: mirror of g_values.bountyChange for the hook's thread

        void Mirror()
        {
            g_captureOn.store(g_values.captureEnabled);
            g_bountyChangeOn.store(g_values.bountyChange);
        }

        // The keys the in-game Settings page may change (0.11.0), in the order they are written.
        constexpr const char* kPageKeys[] = { "bGroupHeadings", "bShowReady", "iTextScale", "bFullscreen", "bOpenOnMap", "bNotifyArrive", "bNotifyLeave", "bNotifyNearby", "bNotifyUpdates",
            "bNearbyIncludeMisc", "iNearbyRadius", "iNearbyCooldown", "iBoxStyle", "iBoxPosition", "iBoxSeconds", "iBoxScale",
            "iMaxBoxes", "iMinBoxSeconds", "bCaptureEnabled", "iLineSeconds", "iTheme",
            "bNotifyBountyArrive", "bNotifyBountyChange", "iOverMenuStyle", "bMergeSame", "bGroupTimers", "iBountySeconds", "bLongNoteTime" };
        // 1.5.0 R2: still read from a player's file written by the 1.5.0 test build (bBoxesOverMenus 0 -> style 1, 1 -> 2);
        // never written again.
        constexpr const char* kLegacyPageKeys[] = { "bBoxesOverMenus" };

        // 1.2.0: the colour preset ids (boxes.js PRESETS; ids are fixed for good). Anything else falls back to 0, Thalmor.
        constexpr long kThemeIds = 29;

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

        // Accepts decimal or 0x-prefixed hex (scan codes are usually written in hex).
        bool ParseInt(const std::string& a_text, long& a_out)
        {
            try {
                std::size_t used = 0;
                a_out = std::stol(a_text, &used, 0);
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
            } else if (a_key == "bshowcompleted") {
                a_v.showCompleted = a_value != 0;
            } else if (a_key == "bremembersearch") {
                a_v.rememberSearch = a_value != 0;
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
            if (a_key == "bNotifyBountyArrive") return a_v.bountyArrive;
            if (a_key == "bNotifyBountyChange") return a_v.bountyChange;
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
            if (!g_userPageKeys && g_values.lastCrashSeen.empty()) {  // 1.6.0: nothing to keep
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
            // 1.6.0: the crash notice shows once per crash (Settings > Help > Bug report).
            if (!g_values.lastCrashSeen.empty()) {
                out << "[Bug report]\nsLastCrashSeen=" << g_values.lastCrashSeen << '\n';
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
            logger::info("Settings ({}): bInterceptJournalKey={} bOpenOnMap={} bGroupHeadings={} bShowReady={} iTextScale={} bFullscreen={} iHotkey=0x{:02X} bShowCompleted={} bRememberSearch={} "
                         "iMaxObjectives={} bNotifyArrive={} bNotifyLeave={} bNotifyNearby={} iNearbyRadius={} "
                         "bNearbyIncludeMisc={} iNearbyCooldown={} bNotifyUpdates={} iBoxStyle={} iBoxPosition={} "
                         "iBoxSeconds={} iBoxScale={} iMaxBoxes={} iMinBoxSeconds={} iOverMenuStyle={} bMergeSame={} bGroupTimers={} iBountySeconds={} bLongNoteTime={} [Capture] bEnabled={} bCaptureVerbose={} iLineSeconds={} [Look] iTheme={} "
                         "[Crime] bNotifyBountyArrive={} bNotifyBountyChange={} iBountyCostLogMinutes={}",
                a_when, v.interceptJournalKey, v.openOnMap, v.groupHeadings, v.showReady, v.textScale, v.fullscreen, v.hotkey, v.showCompleted, v.rememberSearch, v.maxObjectives, v.notifyArrive,
                v.notifyLeave, v.notifyNear, v.nearbyRadius, v.nearbyMisc, v.nearbyCooldown, v.notifyUpdates, v.boxStyle,
                v.boxPosition, v.boxSeconds, v.boxScale, v.maxBoxes, v.minBoxSeconds, v.overMenuStyle, v.mergeSame, v.groupTimers, v.bountySeconds, v.longNoteTime, v.captureEnabled, v.captureVerbose, v.lineSeconds, v.theme,
                v.bountyArrive, v.bountyChange, v.bountyLogMinutes);
        }
    }

    void Load()
    {
        ReadFile("Data/SKSE/Plugins/" QSO_FILE_STEM ".ini", g_values, false);
        g_fromIni = g_values;
        if (const auto user = UserFile(); !user.empty() && std::filesystem::exists(user)) {
            g_userPageKeys = ReadFile(user, g_values, true) > 0;
        }
        Mirror();
        LogValues("loaded");
        if (!g_values.interceptJournalKey && g_values.hotkey == 0) {
            logger::warn("Settings: bInterceptJournalKey=0 and no iHotkey set: nothing opens the overlay.");
        }
    }

    const Values& Get() { return g_values; }
    bool          CaptureOn() noexcept { return g_captureOn.load(); }
    bool          BountyChangeOn() noexcept { return g_bountyChangeOn.load(); }

    int ApplyFromPage(const std::string& a_text)
    {
        int         taken = 0;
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
            if (std::ranges::none_of(kPageKeys, [&](const char* k) { return Lower(k) == key; })) {
                logger::warn("Settings page sent '{}', not a page key; ignored.", key);
                continue;
            }
            if (ApplyKey(g_values, key, value)) {
                ++taken;
            }
        }
        if (taken) {
            g_userPageKeys = true;
            const bool wasOn = g_captureOn.load();
            Mirror();
            if (wasOn != g_values.captureEnabled) {
                logger::info("Capture: switched {} on the Settings page{}.", g_values.captureEnabled ? "ON" : "OFF",
                    g_values.captureEnabled ? " (works at once if the hook is in, else after a restart)" : ": lines go to the game's own text at once");
            }
            WriteUserFile();
            LogValues("Settings page");
        }
        return taken;
    }

    void ResetToIni()
    {
        const auto crash = g_values.lastCrashSeen;
        g_values = g_fromIni;
        g_values.lastCrashSeen = crash;  // 1.6.0: not a choice; the crash notice still shows once per crash
        g_userPageKeys = false;
        Mirror();
        WriteUserFile();  // removes the file, or keeps only its [Bug report] section
        LogValues("reset to the INI");
    }

    void SetLastCrashSeen(const std::string& a_file)
    {
        if (a_file.empty() || a_file == g_values.lastCrashSeen || a_file.find_first_of(";#\r\n") != std::string::npos) {
            return;
        }
        g_values.lastCrashSeen = a_file;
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
        return out + "}";
    }
}

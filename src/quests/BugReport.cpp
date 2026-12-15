#include "BugReport.h"
#include "BugReportText.h"
#include "Boxes.h"
#include "InputHook.h"
#include "Look.h"
#include "QuestReader.h"
#include "ReportZip.h"
#include "Settings.h"
#include "View.h"

#include <ShlObj.h>
#include <Windows.h>
#include <shellapi.h>

#include <atomic>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iterator>
#include <mutex>
#include <thread>
#include <vector>

// 1.6.0 bug report, game side. Modelled on NPC Builder 0.7.122 BugReport.cpp (Create, OpenFolder, the crash check); the
// text rules are in BugReportText.h, the zip in ReportZip.h. Every file and shell call runs on a worker thread, so the
// menu and the game keep going; the answer reaches the page through a task on the main thread.
namespace QSO::BugReport
{
    namespace
    {
        namespace fs = std::filesystem;
        using namespace BugReportText;

        std::mutex   mutex;  // creating, notice, noticeCrash
        bool         creating = false;
        std::string  notice, noticeCrash;
        bool         noticeLogged = false;
        unsigned int skseVersion = 0;
        std::size_t  crashCount = 0;  // 1.7.0: Crash Logger files found at kDataLoaded (0 = the Help tab's Crash Logger hint)

        // rc3 click-back fix (VTL test B8/B11): a click that brings the game back to the front also reaches the page, so
        // it pressed the button under the cursor again (another report, another window). This thread watches whether a
        // window of the game's process is in front and tells the page: qsoFocus("away") when another program comes to
        // the front, "back" when the game does, and "stay" when one of the four buttons was pressed and nothing came to
        // the front within 3 s. The page ignores the first click after a button press or "away" (overlay.js).
        // 1.7.0 (review S1) + test7 (outside review R8): the watch runs only while the overlay is open (so a plain Alt+Tab
        // is covered too) or after such a button press (and again when the finished .zip is shown), until the game is back in
        // front or nothing came to the front within kWatchMs. Overlay closed and no button pressed = no watch.
        std::atomic<bool>    watching{ false };
        std::atomic<bool>    overlayOpen{ false };
        std::atomic<int64_t> pressedAt{ 0 };  // steady_clock ms of the last shell button press; 0 = none waiting
        constexpr int64_t    kStayMs = 3000;
        constexpr int64_t    kWatchMs = 10000;  // a slow Explorer or browser start still arms the click guard

        int64_t NowMs()
        {
            return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        }

        bool GameInFront()
        {
            const auto window = GetForegroundWindow();
            if (!window) {
                return false;  // nothing in front (e.g. during Alt+Tab): not the game
            }
            DWORD process = 0;
            GetWindowThreadProcessId(window, &process);
            return process == GetCurrentProcessId();
        }

        void TellFocus(const char* a_state)
        {
            SKSE::GetTaskInterface()->AddTask([a_state] { View::Call("qsoFocus", a_state); });
        }

        bool WatchWanted() { return overlayOpen.load() || pressedAt.load() != 0; }

        void StartFocusWatch()
        {
            if (watching.exchange(true)) {
                return;  // the running watch sees the opening or the press
            }
            std::thread([] {
                int64_t press = 0;
                bool    away = false;
                bool    stay = false;
                while (true) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(away ? 200 : 50));
                    const bool front = GameInFront();
                    auto       at = pressedAt.load();
                    if (at != press) {
                        press = at;
                        stay = false;
                    }
                    if (away && front) {
                        away = false;
                        TellFocus("back");
                        pressedAt.compare_exchange_strong(at, 0);  // the press led somewhere: settled
                    } else if (!away && !front) {
                        away = true;
                        TellFocus("away");
                    } else if (!away && at) {
                        const auto since = NowMs() - at;
                        if (since > kWatchMs) {
                            pressedAt.compare_exchange_strong(at, 0);
                        } else if (!stay && since > kStayMs) {
                            stay = true;
                            TellFocus("stay");
                        }
                    }
                    if (!WatchWanted()) {
                        if (away) {  // closed while another program is in front: do not leave the page's click guard armed
                            away = false;
                            TellFocus("back");
                        }
                        watching = false;
                        // An opening or press that came in just now found watching still true: this thread goes on for it.
                        if (!WatchWanted() || watching.exchange(true)) {
                            return;
                        }
                    }
                }
            }).detach();
        }

        void WatchFocus()
        {
            pressedAt = NowMs();
            StartFocusWatch();
        }

        fs::path FromUtf8(const std::string& text)
        {
            return fs::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
        }

        std::string Utf8(const fs::path& path)
        {
            const auto text = path.u8string();
            return std::string(reinterpret_cast<const char*>(text.data()), text.size());
        }

        fs::path Known(REFKNOWNFOLDERID id)
        {
            PWSTR    raw = nullptr;
            fs::path result;
            if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &raw))) {
                result = raw;
            }
            CoTaskMemFree(raw);
            return result;
        }

        // QSNO's log, settings file and Crash Logger's files all live in My Games/Skyrim Special Edition/SKSE (the
        // folder CommonLib's log_directory() gives, the same one Crash Logger writes to by default).
        fs::path SkseFolder()
        {
            if (const auto dir = logger::log_directory()) {
                return *dir;
            }
            const auto d = Known(FOLDERID_Documents);
            return d.empty() ? d : d / L"My Games" / L"Skyrim Special Edition" / L"SKSE";
        }
        fs::path    ReportsFolder() { const auto d = SkseFolder(); return d.empty() ? d : d / L"QSNO Reports"; }
        std::string UserName() { return Utf8(Known(FOLDERID_Profile).filename()); }

        // At most `limit` bytes from the end of the file (logs can be large); "" when unreadable.
        std::string ReadTail(const fs::path& file, std::size_t limit, bool& ok)
        {
            ok = false;
            std::ifstream in(file, std::ios::binary);
            if (!in) {
                return {};
            }
            in.seekg(0, std::ios::end);
            const auto size = static_cast<std::size_t>(std::max<std::streamoff>(0, in.tellg()));
            const auto start = size > limit ? size - limit : 0;
            in.seekg(static_cast<std::streamoff>(start));
            std::string text(size - start, '\0');
            in.read(text.data(), static_cast<std::streamsize>(text.size()));
            text.resize(static_cast<std::size_t>(in.gcount()));
            ok = true;
            if (start) {
                const auto line = text.find('\n');
                text = "[... first " + std::to_string(start) + " bytes left out ...]\r\n" +
                       (line == std::string::npos ? text : text.substr(line + 1));
            }
            return text;
        }

        bool Write(const fs::path& file, const std::string& text)
        {
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out << text;
            return static_cast<bool>(out);
        }

        // Newest first.
        std::vector<fs::path> CrashFiles(std::size_t count)
        {
            std::vector<fs::path> files;
            std::error_code       error;
            const auto            folder = SkseFolder();
            if (folder.empty() || !fs::is_directory(folder, error)) {
                return files;
            }
            for (const auto& entry : fs::directory_iterator(folder, error)) {
                if (entry.is_regular_file(error) && CrashFileName(Utf8(entry.path().filename()))) {
                    files.push_back(entry.path());
                }
            }
            std::sort(files.begin(), files.end(), [](const fs::path& a, const fs::path& b) { return a.filename() > b.filename(); });
            if (files.size() > count) {
                files.resize(count);
            }
            return files;
        }

        std::string Clock(const char* format)
        {
            const auto raw = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
            std::tm    local{};
            localtime_s(&local, &raw);
            char buffer[40]{};
            std::strftime(buffer, sizeof buffer, format, &local);
            return buffer;
        }

        // The page's answer: {"busy":bool,"text":"..."}; sent on the main thread (the view is not thread-safe).
        void Answer(std::string text, bool busy)
        {
            SKSE::GetTaskInterface()->AddTask([text = std::move(text), busy] {
                View::Call("qsoReport", std::format(R"({{"busy":{},"text":{}}})", busy, Quests::JsonString(text)));
            });
        }

        const char* OnOff(bool a_on) { return a_on ? "on" : "off"; }

        // summary.txt's settings in words (the keys in brackets, for anyone who edits the INI).
        std::string SettingsInWords(const Settings::Values& v)
        {
            static constexpr const char* positions[] = { "top left", "top right", "middle left", "middle right", "bottom left", "bottom right" };
            static constexpr const char* overStyles[] = { "", "#1 wait for every menu", "#2 show over the gameplay menus", "#3 show over everything except loading screens" };
            std::string s;
            const auto  line = [&](const std::string& text) { s += "  " + text + "\r\n"; };
            line(v.interceptJournalKey ? "Opens on: the game's Journal key (bInterceptJournalKey=1)" :
                                         std::format("Opens on: its own key, scan code 0x{:02X} (bInterceptJournalKey=0, iHotkey)", v.hotkey));
            line(std::format("Opens on the world map too: {} (bOpenOnMap)", OnOff(v.openOnMap)));
            line(std::format("Text size: {}%, full screen: {} (iTextScale, bFullscreen)", v.textScale, OnOff(v.fullscreen)));
            line(std::format("Group by quest type: {}, Ready to turn in: {} (bGroupHeadings, bShowReady)", OnOff(v.groupHeadings), OnOff(v.showReady)));
            line(std::format("Completed filter at open: {}, keep the search between opens: {}, objectives per quest: {}", OnOff(v.showCompleted),
                OnOff(v.rememberSearch), v.maxObjectives));
            line(std::format("Messages: arriving {}, leaving {}, nearby {} (within {} m), quest updates {}, Misc quests count {}, same town again after {} s",
                OnOff(v.notifyArrive), OnOff(v.notifyLeave), OnOff(v.notifyNear), v.nearbyRadius, OnOff(v.notifyUpdates), OnOff(v.nearbyMisc), v.nearbyCooldown));
            line(std::format("Boxes: {}, {}, size {}%, at most {} at once, min time on screen {} s (iBoxStyle, iBoxPosition, iBoxScale, iMaxBoxes, iMinBoxSeconds)",
                v.boxStyle ? "quest boxes" : "the game's own text", positions[std::clamp(v.boxPosition, 0, 5)], v.boxScale, v.maxBoxes, v.minBoxSeconds));
            line(std::format("Timers: group timers {}, quest boxes {} s, game lines {} s, bounty boxes {} s, +time for long notes {}",
                OnOff(v.groupTimers), v.boxSeconds, v.lineSeconds, v.bountySeconds, OnOff(v.longNoteTime)));
            line(std::format("Over menu style: {} (iOverMenuStyle), merge identical boxes: {}", overStyles[std::clamp(v.overMenuStyle, 1, 3)], OnOff(v.mergeSame)));
            line(std::format("Game notifications as boxes: {} ([Capture] bEnabled), extra capture log lines: {}", OnOff(v.captureEnabled), OnOff(v.captureVerbose)));
            line(std::format("Crime: arriving with a bounty {}, bounty changes {}", OnOff(v.bountyArrive), OnOff(v.bountyChange)));
            line(std::format("Colour preset id: {}, look: {}, its own colours: {}, moving light: {} ([Look] iTheme, iLook, bLookColours, bMovingLight)",
                v.theme, Look::Name(), OnOff(Look::OwnColours()), OnOff(v.movingLight)));
            return s;
        }

        struct GameInfo
        {
            std::string game, skse, state, settings;
            bool        magelight = false;  // 1.9.0: Magelight UI is installed
        };

        // rc2 (NPCB review finding 2): the page hears "Opened ..." only after ShellExecute said it worked.
        void OpenInShell(const fs::path& a_target, const wchar_t* a_verb, std::string a_opened, std::string a_failed)
        {
            // Explorer or the browser can take a moment to start: never on the game's thread.
            std::thread([a_target, a_verb, opened = std::move(a_opened), failed = std::move(a_failed)] {
                const auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
                const auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, a_verb, a_target.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
                if (SUCCEEDED(com)) {
                    CoUninitialize();
                }
                if (result <= 32) {
                    logger::warn("Bug report: opening {} failed (ShellExecute {}).", ScrubUser(Utf8(a_target), UserName()), result);
                    Answer(failed + std::format(" (Windows error {}).", result), false);
                } else {
                    Answer(opened, false);
                }
            }).detach();
        }

        void OpenFolder(const std::string& a_which)
        {
            WatchFocus();
            if (a_which == "github") {
                const std::string url = ReportZip::issueUrl;
                logger::info("Bug report: opening {} in the web browser.", url);
                OpenInShell(fs::path(std::wstring(url.begin(), url.end())), L"open",
                    "Opened QSNO's GitHub page (a new issue) in your web browser (click the game or press Alt+Tab to get back). Drag the "
                    "bug report's .zip into the new issue.",
                    "Your web browser could not be opened. The page is " + url);
                return;
            }
            const auto folder = a_which == "reports" ? ReportsFolder() : a_which == "logs" ? SkseFolder() : fs::path();
            if (folder.empty()) {
                Answer("Unknown folder. Nothing opened.", false);
                return;
            }
            std::error_code error;
            fs::create_directories(folder, error);
            logger::info("Bug report: opening the {} folder in Windows Explorer.", a_which);
            OpenInShell(folder, L"explore", "Opened " + Utf8(folder) + " in Windows Explorer (click the game or press Alt+Tab to get back).",
                "Windows Explorer could not open " + Utf8(folder));
        }

        void Create()
        {
            {
                std::scoped_lock lock(mutex);
                if (creating) {
                    Answer("A bug report is already being written. Wait a moment.", true);
                    return;
                }
                creating = true;
            }
            WatchFocus();
            Answer("Writing the bug report...", true);
            // Game side, main thread.
            GameInfo info;
            info.game = REL::Module::get().version().string(".");
            info.magelight = GetModuleHandleW(L"Magelight.dll") != nullptr;
            {
                std::scoped_lock lock(mutex);
                info.skse = SkseVersionText(skseVersion);
            }
            info.settings = SettingsInWords(Settings::Get());
            const bool tween = fs::exists("Data/SKSE/Plugins/TweenMenuOverhaul.dll");
            info.state = std::format(
                "  Page loaded: {}\r\n  Page drawn by: {}\r\n  Game notifications hook: {}\r\n  B612 NotificationManager found: {}\r\n  Game menu entries (System, General Stats): {}\r\n"
                "  Journal key (scan code): 0x{:02X}\r\n  TweenMenu Overhaul (TweenMenuOverhaul.dll) found: {}\r\n",
                View::Ready() ? "yes" : "NO", View::HostName(), Boxes::CaptureHooked() ? "in" : "not in", Boxes::B612Present() ? "yes" : "no",
                InputHook::GameMenuAvailable() ? "available" : "NOT available on this game version", InputHook::CurrentJournalKey(), tween ? "yes" : "no");

            std::thread([info = std::move(info)] {
                std::string result;
                try {
                    const auto root = ReportsFolder();
                    if (root.empty()) {
                        throw std::runtime_error("Documents folder not found");
                    }
                    auto            folder = root / FromUtf8(Clock("%Y-%m-%d %H.%M.%S"));
                    std::error_code error;
                    for (int n = 2; fs::exists(folder, error) && n < 100; ++n) {
                        folder = root / FromUtf8(Clock("%Y-%m-%d %H.%M.%S") + std::format(" ({})", n));
                    }
                    fs::create_directories(folder, error);
                    if (error) {
                        throw std::runtime_error("folder could not be created: " + error.message());
                    }
                    const auto               user = UserName();
                    std::vector<std::string> written;
                    std::string              missing;
                    const auto               copy = [&](const fs::path& from, const std::string& to, std::size_t limit) {
                        bool ok = false;
                        auto text = ReadTail(from, limit, ok);
                        if (!ok) {
                            missing += "  " + to + ": not found or not readable\r\n";
                            return std::string{};
                        }
                        if (Write(folder / FromUtf8(to), ScrubUser(text, user))) {
                            written.push_back(to);
                        }
                        return text;
                    };
                    const auto skse = SkseFolder();
                    copy(skse / L"QuestSearchOverlay.log", "QuestSearchOverlay.log", 16u << 20);
                    copy(skse / L"QuestSearchOverlay-previous.log", "QuestSearchOverlay-previous.log", 16u << 20);
                    std::string crashes;
                    for (const auto& file : CrashFiles(3)) {
                        const auto name = Utf8(file.filename());
                        const auto text = copy(file, name, 8u << 20);
                        const auto c = Check(text);
                        crashes += "  " + name + "\r\n";
                        if (!c.hasCallStack) {
                            crashes += "    No call stack in this file (Crash Logger stopped early, or another crash logger wrote it): the yes/no below cannot be trusted.\r\n";
                        }
                        crashes += std::string("    QSNO (QuestSearchOverlay.dll) in the crash call stack: ") + (c.inStack.empty() ? "no" : "YES") + "\r\n";
                        for (const auto& l : c.inStack) {
                            crashes += "      " + ScrubUser(l, user) + "\r\n";
                        }
                        crashes += std::string("    Prisma UI (PrismaUI.dll, which draws QSNO's page) in the call stack: ") + (c.prismaInStack.empty() ? "no" : "yes") + "\r\n";
                        for (const auto& l : c.prismaInStack) {
                            crashes += "      " + ScrubUser(l, user) + "\r\n";
                        }
                        if (info.magelight) {  // 1.9.0: only where Magelight UI is installed
                            crashes += std::string("    Magelight UI in the call stack: ") + (c.magelightInStack.empty() ? "no" : "yes") + "\r\n";
                            for (const auto& l : c.magelightInStack) {
                                crashes += "      " + ScrubUser(l, user) + "\r\n";
                            }
                        }
                    }
                    if (crashes.empty()) {
                        crashes = "  No Crash Logger files (crash-*.log) found in the SKSE log folder.\r\n";
                    }
                    bool       ok = false;
                    const auto prismaLine = FirstLineWith(ReadTail(skse / L"PrismaUI.log", 64u << 10, ok), "PrismaUI ");
                    const auto skseLine = FirstLineWith(ReadTail(skse / L"skse64.log", 64u << 10, ok), "SKSE64 runtime");
                    std::string summary = "Quest Search and Notification Overlay (QSNO) bug report\r\n========================================================\r\n";
                    summary += "Created: " + Clock("%Y-%m-%d %H:%M:%S") + "\r\n";
                    summary += std::string(ReportZip::whereToSend) + "\r\n\r\n";
                    summary += "Versions\r\n";
                    summary += "  QSNO (QuestSearchOverlay.dll): " QSO_VERSION_STRING "\r\n";
                    summary += "  Skyrim: " + info.game + "\r\n";
                    summary += "  SKSE: " + (!info.skse.empty() ? info.skse : skseLine.empty() ? std::string("unknown") : ScrubUser(skseLine, user)) + "\r\n";
                    summary += "  Prisma UI: " + (prismaLine.empty() ? std::string("unknown (PrismaUI.log not found)") : PrismaVersion(prismaLine)) + "\r\n";
                    if (info.magelight) {
                        const auto line = FirstLineWith(ReadTail(skse / L"Magelight.log", 4u << 20, ok), "Magelight v");
                        const auto at = line.find("Magelight v");
                        summary += "  Magelight UI: " + (at == std::string::npos ? std::string("installed, version unknown") : line.substr(at + 11, line.find(' ', at + 11) - at - 11)) + "\r\n";
                    }
                    summary += "  QSNO has no plugin file (.esp) and no Papyrus scripts, so there is no load slot or Papyrus log to report.\r\n\r\n";
                    summary += "QSNO state now\r\n" + info.state + "\r\n";
                    summary += "QSNO settings (the Settings page and QuestSearchOverlay.ini together)\r\n" + info.settings + "\r\n";
                    summary += "Crash logs (newest first, up to 3; copied into this folder)\r\n" + crashes + "\r\n";
                    summary += "Files in this report\r\n";
                    for (const auto& f : written) {
                        summary += "  " + f + "\r\n";
                    }
                    summary += missing + "\r\n";
                    summary += "Privacy\r\n"
                               "  These files hold Windows paths; your Windows user name in them is replaced by <user>.\r\n"
                               "  Crash logs also list every loaded mod and DLL and your PC's CPU, GPU and memory.\r\n"
                               "  Nothing else is collected: no save files, no other mods' logs.\r\n"
                               "  Read the files before you share them if you want to check.\r\n";
                    if (!Write(folder / L"summary.txt", summary)) {
                        throw std::runtime_error("summary.txt could not be written");
                    }
                    logger::info("Bug report written: {} ({} files + summary.txt).", ScrubUser(Utf8(folder), user), written.size());
                    // The same files in ONE .zip next to the folder, then Explorer shows it selected. rc2 (NPCB review finding 1):
                    // its own try, so a zip failure still reports the folder that was written, and it is written one file at a
                    // time (one file in memory at a time, not every file plus the whole archive).
                    const auto files = written.size();  // without summary.txt (finding 2: the count says so)
                    written.push_back("summary.txt");
                    auto zip = folder;
                    zip += L".zip";
                    std::size_t   zipped = 0;
                    std::uint64_t bytes = 0;
                    bool          zipOk = false;
                    try {
                        const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
                        std::tm    local{};
                        localtime_s(&local, &now);
                        const auto [dosTime, dosDate] = ReportZip::DosTime(local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, local.tm_hour, local.tm_min, local.tm_sec);
                        std::ofstream out(zip, std::ios::binary | std::ios::trunc);
                        if (out) {
                            ReportZip::Writer<std::ofstream> writer(out, dosTime, dosDate);
                            const auto prefix = Utf8(folder.filename()) + "/";
                            zipOk = true;
                            for (const auto& name : written) {
                                std::ifstream in(folder / FromUtf8(name), std::ios::binary);
                                if (!in) {
                                    continue;
                                }
                                const std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                                if (!writer.Add(prefix + name, data)) {
                                    zipOk = false;
                                    break;
                                }
                            }
                            zipOk = zipOk && writer.Finish();
                            zipped = writer.Count();
                            bytes = writer.Bytes();
                        }
                        if (!zipOk) {
                            out.close();
                            std::error_code gone;
                            fs::remove(zip, gone);  // a half-written .zip would only confuse; the folder has everything
                        }
                    } catch (const std::exception& e) {
                        logger::warn("Bug report .zip failed: {}", e.what());
                        zipOk = false;
                        std::error_code gone;
                        fs::remove(zip, gone);
                    }
                    if (!zipOk) {
                        logger::warn("Bug report .zip could not be written: {}", ScrubUser(Utf8(zip), user));
                        result = "Bug report created in the folder " + Utf8(folder.filename()) + " (" + std::to_string(files) +
                                 " files + summary.txt) in the QSNO Reports folder, but the .zip could not be made. Open reports folder "
                                 "shows it; send the folder's files instead.";
                    } else {
                        logger::info("Bug report zip written: {} ({} files, {} bytes).", ScrubUser(Utf8(zip), user), zipped, bytes);
                        WatchFocus();  // test7: Explorer comes to the front now, maybe long after the button press
                        std::thread([zip] {
                            const auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
                            const auto args = L"/select,\"" + zip.wstring() + L"\"";
                            const auto shown = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL));
                            if (shown <= 32) {
                                logger::warn("Bug report: showing the zip in Explorer failed (ShellExecute {}).", shown);
                            }
                            if (SUCCEEDED(com)) {
                                CoUninitialize();
                            }
                        }).detach();
                        result = "Bug report created: " + Utf8(zip.filename()) + " (" + std::to_string(zipped) +
                                 " files) in the QSNO Reports folder. Windows Explorer shows it selected (click the game or press Alt+Tab "
                                 "to get back). Send that one file: Report on GitHub opens the page.";
                    }
                } catch (const std::exception& e) {
                    logger::error("Bug report failed: {}", e.what());
                    result = std::string("The bug report could not be written (") + e.what() + ").";
                }
                {
                    std::scoped_lock lock(mutex);
                    creating = false;
                }
                Answer(result, false);
            }).detach();
        }
    }

    void SetSkseVersion(unsigned int a_packed) noexcept { skseVersion = a_packed; }

    void DataLoaded()
    {
        // 1.7.0 (review S2): every crash file newer than the one last seen is checked (newest first, at most
        // kMaxCrashChecks), not only the newest: a QSNO crash followed by another crash still gets its notice. The
        // newest file becomes "seen" when the notice goes; the notice names the newest file with QSNO in its stack.
        // File names are crash-YYYY-MM-DD-HH-MM-SS.log, so name order is date order.
        constexpr std::size_t kMaxCrashChecks = 10;
        const auto            files = CrashFiles(SIZE_MAX);
        crashCount = files.size();
        if (files.empty()) {
            logger::info("Bug report: no Crash Logger files in the SKSE log folder.");
            return;
        }
        const auto  newestName = Utf8(files.front().filename());
        const auto& seen = Settings::Get().lastCrashSeen;
        if (newestName == seen) {
            logger::info("Bug report: newest crash log {} was checked before.", newestName);
            return;
        }
        std::string involved;
        std::size_t checked = 0;
        for (const auto& file : files) {
            const auto name = Utf8(file.filename());
            if (!seen.empty() && name <= seen) {
                break;
            }
            if (checked++ == kMaxCrashChecks) {
                logger::info("Bug report: stopped after {} crash logs (older ones are not checked).", kMaxCrashChecks);
                break;
            }
            bool       ok = false;
            const auto crash = ReadTail(file, 8u << 20, ok);
            const auto check = Check(crash);
            logger::info("Bug report: crash log {}: QSNO in the call stack: {}{}.", name, check.inStack.empty() ? "no" : "YES",
                check.hasCallStack ? "" : " (no call stack in the file)");
            if (check.Involved()) {
                involved = name;
                break;
            }
        }
        std::scoped_lock lock(mutex);
        noticeCrash = newestName;
        notice = involved.empty() ? "" : Notice(involved);
    }

    // rc3 (VTL test B20, user: "The banner shouldn't disappear until the player dismisses it."): the notice is sent at
    // every opening until the player presses Dismiss or Go to Settings (the page then sends "crashseen"). A crash
    // without QSNO in its stack is marked seen at once, so it is not read again next launch.
    std::string CrashNotice()
    {
        std::string file, text;
        bool        firstTime = false;
        {
            std::scoped_lock lock(mutex);
            if (noticeCrash.empty()) {
                return {};
            }
            if (notice.empty()) {
                file = std::exchange(noticeCrash, {});
            } else {
                text = notice;
                file = noticeCrash;
                firstTime = !std::exchange(noticeLogged, true);
            }
        }
        if (text.empty()) {
            Settings::SetLastCrashSeen(file);
        } else if (firstTime) {
            logger::info("Bug report: crash notice shown for {} (until Dismiss or Go to Settings).", file);
        }
        return text;
    }

    void CrashNoticeSeen()
    {
        std::string file;
        {
            std::scoped_lock lock(mutex);
            file = std::exchange(noticeCrash, {});
            notice.clear();
        }
        if (!file.empty()) {
            Settings::SetLastCrashSeen(file);
            logger::info("Bug report: crash notice for {} dismissed by the player.", file);
        }
    }

    std::string PathsJson()
    {
        const auto skse = SkseFolder();
        bool       busy = false;
        {
            std::scoped_lock lock(mutex);
            busy = creating;
        }
        return std::format(R"({{"log":{},"previousLog":{},"crashes":{},"reports":{},"settings":{},"busy":{},"issue":{},"crashCount":{}}})",
            Quests::JsonString(Utf8(skse / L"QuestSearchOverlay.log")), Quests::JsonString(Utf8(skse / L"QuestSearchOverlay-previous.log")),
            Quests::JsonString(Utf8(skse)), Quests::JsonString(Utf8(ReportsFolder())), Quests::JsonString(Utf8(Settings::UserFilePath())), busy,
            Quests::JsonString(ReportZip::issueUrl), crashCount);
    }

    void OverlayShown(bool a_open)
    {
        overlayOpen = a_open;
        if (a_open) {
            StartFocusWatch();
        }
    }

    bool OnCommand(const std::string& a_text)
    {
        if (a_text == "bugreport") {
            Create();
        } else if (a_text.starts_with("openfolder:")) {
            OpenFolder(a_text.substr(11));
        } else if (a_text == "crashseen") {
            CrashNoticeSeen();
        } else {
            return false;
        }
        return true;
    }
}

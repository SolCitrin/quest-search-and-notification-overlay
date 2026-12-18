// 1.9.0: who decides between Prisma UI and Magelight UI? Runs the real src/core/Settings.cpp without Skyrim, in an empty
// folder (argument 1), and checks: Settings page > iPageHost in the INI > the installer's QuestSearchOverlay_UIMod.ini.
// Run by tools/Test-GatherRules.ps1.
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

#define QSO_FILE_STEM "QuestSearchOverlay"
#define QSO_DISPLAY_NAME "test"
#define QSO_PART_QUESTS 1

namespace logger
{
    template <class... A>
    void info(std::format_string<A...>, A&&...) {}
    template <class... A>
    void warn(std::format_string<A...> a_f, A&&... a_a) { std::printf("  (warn) %s\n", std::format(a_f, std::forward<A>(a_a)...).c_str()); }
    template <class... A>
    void error(std::format_string<A...> a_f, A&&... a_a) { std::printf("  (error) %s\n", std::format(a_f, std::forward<A>(a_a)...).c_str()); }
    inline std::optional<std::filesystem::path> log_directory() { return "docs"; }
}

#include "../src/core/Settings.cpp"

namespace QSO::View
{
    const char* HostName() noexcept { return "Prisma UI"; }
    int         HostNumber() noexcept { return 1; }
    bool        BothHosts() noexcept { return true; }
}
namespace QSO::Look
{
    const std::string& Json()
    {
        static const std::string none = "[]";
        return none;
    }
}

namespace
{
    using namespace QSO;
    int failed = 0, passed = 0;

    void Check(const char* a_what, bool a_ok)
    {
        std::printf("%s %s\n", a_ok ? "PASS" : "FAIL", a_what);
        ++(a_ok ? passed : failed);
    }

    const std::filesystem::path kIni = "Data/SKSE/Plugins/QuestSearchOverlay.ini";
    const std::filesystem::path kChosen = "Data/SKSE/Plugins/QuestSearchOverlay_UIMod.ini";
    const std::filesystem::path kUser = "docs/QuestSearchOverlay_Settings.ini";

    void Write(const std::filesystem::path& a_file, const std::string& a_text) { std::ofstream(a_file, std::ios::trunc) << a_text; }
    std::string Read(const std::filesystem::path& a_file)
    {
        std::ifstream in(a_file);
        return { std::istreambuf_iterator<char>(in), {} };
    }
    // A new game start: nothing is kept but the files.
    int Start()
    {
        Settings::g_values = {};
        Settings::g_fromIni = {};
        Settings::g_userPageKeys = false;
        Settings::g_hostBefore = -1;
        Settings::Load();
        return Settings::WantedHost();
    }
    bool PageSays(int a_next) { return Settings::PageJson().find(std::format(R"("iPageHost":{},"iPageHostNow":1,"bBothHosts":1)", a_next)) != std::string::npos; }
}

int main(int a_argc, char** a_argv)
{
    if (a_argc < 4) {
        return 2;
    }
    const auto shipped = Read(a_argv[2]);  // the QuestSearchOverlay.ini that ships (before the folder changes)
    const auto chosenMagelight = Read(a_argv[3]);  // the installer's file for Magelight UI
    std::filesystem::current_path(a_argv[1]);
    std::filesystem::create_directories(kIni.parent_path());
    std::filesystem::create_directories("docs");
    std::filesystem::remove(kChosen);
    std::filesystem::remove(kUser);
    Write(kIni, shipped);

    Check("nothing chosen anywhere: 0 = Prisma UI first", !shipped.empty() && Start() == 0 && PageSays(1));
    Write(kChosen, chosenMagelight);
    Check("installer said Magelight UI: 2", !chosenMagelight.empty() && Start() == 2 && PageSays(2));
    Check("another setting changed on the page", Settings::ApplyFromPage("iTheme=3") == 1);
    Check("... does not pin the UI mod", Read(kUser).find("iPageHost") == std::string::npos);
    Write(kChosen, "[General]\niPageHost=1\n");
    Check("... so a new choice in the installer still counts: 1", Start() == 1 && Settings::Get().theme == 3);
    Check("page picks Magelight UI", Settings::ApplyFromPage("iPageHost=2") == 1 && Settings::WantedHost() == 2 && PageSays(2));
    Check("next start: the page's choice beats the installer, other settings kept", Start() == 2 && Settings::Get().theme == 3);
    Write(kIni, shipped);  // an update: fresh INI, the installer asked again
    Write(kChosen, "[General]\niPageHost=1\n");
    Check("after an update: the page's choice stays", Start() == 2);
    Check("a later change of another setting keeps it", Settings::ApplyFromPage("bFullscreen=1") == 1 && Start() == 2 && Settings::Get().fullscreen);
    Settings::ResetToIni();
    Check("Reset to the INI: back to the installer's choice, file gone", Settings::WantedHost() == 1 && PageSays(1) && !std::filesystem::exists(kUser));
    Check("page picks it as the only choice", Settings::ApplyFromPage("iPageHost=2") == 1 && Read(kUser).find("[Settings page]") == std::string::npos);
    Check("... other INI values stay free", Start() == 2 && !Settings::g_userPageKeys);
    Check("nonsense from the page is ignored", Settings::ApplyFromPage("iPageHost=7") == 0 && Settings::WantedHost() == 2);
    // Magelight UI cannot show the page (View.cpp, HostEvents::Failed, calls this with both installed).
    std::filesystem::remove(kUser);
    Write(kChosen, chosenMagelight);
    Check("the installer said Magelight UI", Start() == 2);
    Settings::UsePrismaNext();
    Check("Magelight UI failed: the next start uses Prisma UI, against the installer", Start() == 1 && PageSays(1));
    Check("... and the page can pick Magelight UI again", Settings::ApplyFromPage("iPageHost=2") == 1 && Start() == 2);
    Settings::ApplyFromPage("iTheme=3");
    Settings::UsePrismaNext();
    Check("failed after a pick on the page: Prisma UI, other settings kept", Start() == 1 && Settings::Get().theme == 3);
    std::filesystem::remove(kUser);
    Write(kIni, "[General]\niPageHost=2\n");
    Start();
    Settings::UsePrismaNext();
    Check("failed with the INI naming Magelight UI: Prisma UI", Start() == 1);
    std::filesystem::remove(kUser);
    std::filesystem::remove(kChosen);
    Write(kIni, shipped);
    Start();
    Settings::UsePrismaNext();
    Check("nothing is written when Prisma UI is first anyway", !std::filesystem::exists(kUser));
    // 1.9.1: the page loads late, after QSNO gave up on it (HostEvents::Recovered).
    Write(kIni, shipped);
    Write(kChosen, chosenMagelight);
    Start();
    Settings::UsePrismaNext();
    Settings::UndoPrismaNext();
    Check("loaded late: the installer's Magelight UI again, no file left behind", Start() == 2 && !std::filesystem::exists(kUser));
    Settings::ApplyFromPage("iPageHost=2");
    Settings::UsePrismaNext();
    Settings::UndoPrismaNext();
    Check("loaded late: the page's own pick is back", Read(kUser).find("iPageHost=2") != std::string::npos && Start() == 2);
    Settings::UsePrismaNext();
    Settings::ApplyFromPage("iPageHost=1");
    Settings::UndoPrismaNext();
    Check("loaded late, but the player picked Prisma UI since: his pick stays", Start() == 1);
    Settings::UndoPrismaNext();
    Check("nothing to take back: nothing changes", Start() == 1);
    std::filesystem::remove(kChosen);
    std::filesystem::remove(kUser);
    Write(kIni, "[General]\niPageHost=2\n");
    Check("INI names one itself: beats the installer", Start() == 2);
    Write(kUser, "[UI mod]\niPageHost=9\n");
    Check("nonsense in the player's file is ignored", Start() == 2);
    std::printf("UI mod choice: %d passed, %d failed\n", passed, failed);
    return failed;
}

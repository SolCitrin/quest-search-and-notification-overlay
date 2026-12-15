#pragma once
#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

// 1.6.0 bug report (MENU-STYLE-GUIDE section 16): the text rules, pure standard C++. Taken from NPC Builder (SolCitrin
// Actor Builder) 0.7.122 BugReport.h: Crash Logger section parsing, ScrubUser, FirstLineWith, CrashFileName,
// SkseVersionText. Left out on purpose: the Papyrus line filter and the "relevant objects" check (QSNO has no scripts
// and no plugin file), and NPCB's follower / behaviour / voice-sample texts.
namespace QSO::BugReportText
{
    namespace Detail
    {
        inline bool ContainsNoCase(std::string_view text, std::string_view needle)
        {
            if (needle.empty() || needle.size() > text.size()) {
                return needle.empty();
            }
            return std::search(text.begin(), text.end(), needle.begin(), needle.end(), [](char a, char b) {
                return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
            }) != text.end();
        }

        inline std::vector<std::string_view> Lines(std::string_view text)
        {
            std::vector<std::string_view> lines;
            std::size_t                   start = 0;
            while (start < text.size()) {
                auto end = text.find('\n', start);
                if (end == std::string_view::npos) {
                    end = text.size();
                }
                auto line = text.substr(start, end - start);
                if (!line.empty() && line.back() == '\r') {
                    line.remove_suffix(1);
                }
                lines.push_back(line);
                start = end + 1;
            }
            return lines;
        }

        // Crash Logger section headers start at column 0 in capitals and end with ':' ("REGISTERS:",
        // "CALL STACK ([P]robable / [S]tack scan):", "POSSIBLE RELEVANT OBJECTS:"); the section's lines are indented.
        inline bool Header(std::string_view line)
        {
            return !line.empty() && line.back() == ':' && std::isupper(static_cast<unsigned char>(line.front())) &&
                   line.find('\t') == std::string_view::npos;
        }
    }

    // QSNO's own code. Only the call stack counts: QuestSearchOverlay.dll is in the module list of every crash.
    inline constexpr std::string_view kCodeMark = "QuestSearchOverlay.dll";
    // Prisma UI draws QSNO's page: a crash with it in the stack is worth saying in the summary (not for the notice).
    inline constexpr std::string_view kPrismaMark = "PrismaUI.dll";
    inline constexpr std::string_view kMagelightMark = "Magelight";  // 1.9.0: Magelight.dll, MagelightGPU.dll

    // The lines of the section whose header starts with `name` (e.g. "CALL STACK"), without the header; empty when the
    // file has no such section.
    inline std::vector<std::string> Section(std::string_view crash, std::string_view name)
    {
        std::vector<std::string> lines;
        bool                     inside = false;
        for (const auto line : Detail::Lines(crash)) {
            if (line.empty()) {
                continue;
            }
            const bool indented = line.front() == '\t' || line.front() == ' ';
            if (inside) {
                if (!indented) {
                    break;  // the next section (or any unindented line) ends this one
                }
                lines.emplace_back(line);
            } else if (!indented && line.rfind(name, 0) == 0 && Detail::Header(line)) {
                inside = true;
            }
        }
        return lines;
    }

    // The section lines that name `mark` (at most 12, trimmed to 300 characters each for the summary).
    inline std::vector<std::string> Matches(const std::vector<std::string>& lines, std::string_view mark)
    {
        std::vector<std::string> found;
        for (const auto& line : lines) {
            if (found.size() < 12 && Detail::ContainsNoCase(line, mark)) {
                auto       trimmed = line;
                const auto first = trimmed.find_first_not_of(" \t");
                trimmed = first == std::string::npos ? std::string{} : trimmed.substr(first);
                if (trimmed.size() > 300) {
                    trimmed = trimmed.substr(0, 300) + "...";
                }
                found.push_back(trimmed);
            }
        }
        return found;
    }

    struct CrashCheck
    {
        bool                     hasCallStack = false;  // the file has a call stack section (a Crash Logger file)
        std::vector<std::string> inStack;               // call stack lines naming QuestSearchOverlay.dll
        std::vector<std::string> prismaInStack;         // call stack lines naming PrismaUI.dll
        std::vector<std::string> magelightInStack;      // 1.9.0: the same for Magelight UI
        bool                     Involved() const { return !inStack.empty(); }
    };

    inline CrashCheck Check(std::string_view crash)
    {
        CrashCheck c;
        const auto stack = Section(crash, "CALL STACK");
        c.hasCallStack = !stack.empty();
        c.inStack = Matches(stack, kCodeMark);
        c.prismaInStack = Matches(stack, kPrismaMark);
        c.magelightInStack = Matches(stack, kMagelightMark);
        return c;
    }

    // "C:\Users\<name>\..." and "C:/Users/<name>/..." -> "<user>" (case-insensitive). Nothing when the name is empty.
    inline std::string ScrubUser(std::string text, std::string_view user)
    {
        if (user.empty() || user.size() > 128) {
            return text;
        }
        for (std::string_view users : { std::string_view("\\Users\\"), std::string_view("/Users/") }) {
            std::size_t at = 0;
            while (true) {
                auto it = std::search(text.begin() + static_cast<std::ptrdiff_t>(at), text.end(), users.begin(), users.end(),
                    [](char a, char b) {
                        return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
                    });
                if (it == text.end()) {
                    break;
                }
                const auto name = static_cast<std::size_t>(it - text.begin()) + users.size();
                const auto after = name + user.size();
                const bool same = after <= text.size() &&
                                  Detail::ContainsNoCase(std::string_view(text).substr(name, user.size()), user) &&
                                  (after == text.size() || text[after] == '\\' || text[after] == '/' || text[after] == '"' ||
                                      text[after] == ' ' || text[after] == '\r' || text[after] == '\n');
                if (same) {
                    text.replace(name, user.size(), "<user>");
                    at = name + 6;
                } else {
                    at = name;
                }
            }
        }
        return text;
    }

    // The first line containing `mark` (e.g. "PrismaUI " in PrismaUI.log, "SKSE64 runtime" in skse64.log).
    inline std::string FirstLineWith(std::string_view text, std::string_view mark)
    {
        for (const auto line : Detail::Lines(text.substr(0, std::min<std::size_t>(text.size(), 64 * 1024)))) {
            if (line.find(mark) != std::string_view::npos) {
                return std::string(line.substr(0, 300));
            }
        }
        return {};
    }

    // PrismaUI.log's banner "---- PrismaUI 1-4-1-0 by StarkMP ... ----" -> "1.4.1.0"; the whole line if it looks different.
    inline std::string PrismaVersion(std::string_view line)
    {
        const auto at = line.find("PrismaUI ");
        if (at == std::string_view::npos) {
            return std::string(line);
        }
        std::string version;
        for (const char c : line.substr(at + 9)) {
            if (c >= '0' && c <= '9') {
                version += c;
            } else if (c == '-' || c == '.') {
                version += '.';
            } else {
                break;
            }
        }
        return version.empty() || version.front() == '.' ? std::string(line) : version;
    }

    // Crash Logger names its files "crash-YYYY-MM-DD-HH-MM-SS.log", so the newest sorts last.
    inline bool CrashFileName(std::string_view name)
    {
        return name.size() >= 10 && name.size() <= 64 && name.rfind("crash-", 0) == 0 && name.ends_with(".log");
    }

    // SKSE's packed version (major << 24 | minor << 16 | build << 4) -> "2.2.6".
    inline std::string SkseVersionText(unsigned int packed)
    {
        if (!packed) {
            return {};
        }
        return std::to_string(packed >> 24) + "." + std::to_string((packed >> 16) & 0xFF) + "." +
               std::to_string((packed >> 4) & 0xFFF);
    }

    inline std::string Notice(std::string_view file)
    {
        return "A recent crash involved Quest Search and Notification Overlay (its code is named in " + std::string(file) +
               "). You can create a bug report in Settings (Help tab).";
    }
}

#include "Look.h"
#include "Settings.h"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <utility>
#include <vector>

namespace QSO::Look
{
    namespace
    {
        struct Entry
        {
            int           id = 0;
            std::string   folder;
            std::string   name;
            bool          colours = false;  // it has bg= and accent=
            std::uint32_t mark = 0;
            std::string   json;
        };
        std::vector<Entry> g_looks;  // written once at plugin load, read only afterwards
        std::string        g_json = "[]";

        constexpr std::size_t kMaxFile = 16 * 1024;

        std::string Quoted(std::string_view a_text)
        {
            std::string out = "\"";
            for (const char c : a_text) {
                if (c == '"' || c == '\\') {
                    out += '\\';
                }
                out += static_cast<unsigned char>(c) < 0x20 ? ' ' : c;
            }
            return out + '"';
        }

        // Prisma UI takes valid UTF-8 only: one broken byte would spoil the whole settings text for the page, in every look.
        bool ValidUtf8(std::string_view a_s)
        {
            for (std::size_t i = 0; i < a_s.size();) {
                const auto c = static_cast<unsigned char>(a_s[i]);
                const std::size_t more = c < 0x80 ? 0 : c >= 0xC2 && c <= 0xDF ? 1 : c >= 0xE0 && c <= 0xEF ? 2 : c >= 0xF0 && c <= 0xF4 ? 3 : 9;
                if (i + more >= a_s.size()) {
                    return false;
                }
                char32_t code = more == 0 ? c : c & (0x3Fu >> more);
                for (std::size_t n = 1; n <= more; ++n) {
                    const auto next = static_cast<unsigned char>(a_s[i + n]);
                    if ((next & 0xC0) != 0x80) {
                        return false;
                    }
                    code = (code << 6) | (next & 0x3F);
                }
                // over-long forms, the halves of UTF-16 pairs, beyond the last character
                if ((more == 2 && code < 0x800) || (more == 3 && code < 0x10000) || (code >= 0xD800 && code <= 0xDFFF) || code > 0x10FFFF) {
                    return false;
                }
                i += more + 1;
            }
            return true;
        }

        std::string_view Trim(std::string_view a_s)
        {
            const auto first = a_s.find_first_not_of(" \t\r\n");
            return first == std::string_view::npos ? std::string_view() : a_s.substr(first, a_s.find_last_not_of(" \t\r\n") - first + 1);
        }

        // "#rrggbb"; false = not a colour.
        bool ParseColour(std::string_view a_text, std::uint32_t& a_out)
        {
            if (a_text.size() != 7 || a_text.front() != '#') {
                return false;
            }
            const auto end = a_text.data() + a_text.size();
            const auto [at, ec] = std::from_chars(a_text.data() + 1, end, a_out, 16);
            return ec == std::errc() && at == end;
        }

        // The folder name goes into the page's link: plain small letters, digits and "-" only.
        bool SafeName(const std::string& a_name)
        {
            return !a_name.empty() && a_name.size() <= 40 && std::ranges::all_of(a_name, [](char c) {
                return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
            });
        }

        bool ReadLook(const std::filesystem::path& a_folder, Entry& a_look, std::string& a_why)
        {
            std::error_code ec;
            const auto      file = a_folder / "look.txt";
            if (const auto size = std::filesystem::file_size(file, ec); ec || size > kMaxFile) {
                a_why = ec ? "no look.txt" : "look.txt is too big";
                return false;
            }
            if (!std::filesystem::exists(a_folder / "look.css", ec)) {
                a_why = "no look.css";
                return false;
            }
            std::ifstream in(file);
            std::string   line;
            bool          bg = false, accent = false;
            a_look.json = std::format("{{\"folder\":{}", Quoted(a_look.folder));
            bool first = true;
            while (std::getline(in, line)) {
                if (std::exchange(first, false) && line.starts_with("\xEF\xBB\xBF")) {
                    line.erase(0, 3);  // Notepad's "UTF-8 with BOM"
                }
                if (!ValidUtf8(line)) {
                    a_why = "look.txt is not saved as UTF-8";
                    return false;
                }
                const auto text = Trim(line);
                const auto eq = text.find('=');
                if (text.empty() || text.front() == ';' || eq == std::string_view::npos) {
                    continue;
                }
                const auto    key = Trim(text.substr(0, eq));
                const auto    value = Trim(text.substr(eq + 1));
                std::uint32_t colour = 0;
                if (key == "folder" || value.empty()) {
                    continue;
                }
                if (key == "id") {
                    // The whole value has to be a number; the page gets the number read here, so both sides agree.
                    const auto end = value.data() + value.size();
                    if (const auto [at, error] = std::from_chars(value.data(), end, a_look.id); error != std::errc() || at != end) {
                        a_look.id = 0;
                    }
                    continue;
                }
                if (key == "name") {
                    a_look.name = value;
                } else if (key == "bg" || key == "accent" || key == "mark" || key == "ink" || key == "muted" || key == "warn") {
                    if (!ParseColour(value, colour)) {
                        logger::warn("Looks: {}: '{}' is not a colour like #a1b2c3; left out.", a_look.folder, text);
                        continue;
                    }
                    bg = bg || key == "bg";
                    accent = accent || key == "accent";
                    if (key == "mark" || (key == "accent" && a_look.mark == 0)) {
                        a_look.mark = colour;
                    }
                }
                a_look.json += std::format(",{}:{}", Quoted(key), Quoted(value));
            }
            a_look.json += std::format(",\"id\":{}}}", a_look.id);
            a_look.colours = bg && accent;
            if (a_look.id < 1 || a_look.id > Settings::kMaxLook || a_look.name.empty()) {
                a_why = "look.txt needs id= (a whole number from 1 to 999, nothing behind it) and name=";
                return false;
            }
            return true;
        }

        const Entry* Current()
        {
            const auto id = Settings::Get().look;
            const auto it = std::ranges::find(g_looks, id, &Entry::id);
            return id > 0 && it != g_looks.end() ? &*it : nullptr;
        }
    }

    void Load()
    {
        std::error_code ec;
        // Forward slashes and a relative path, like every other file this plugin reads (the game folder is the working one).
        std::filesystem::directory_iterator it("Data/PrismaUI/views/" QSO_FILE_STEM "/looks", ec);
        for (const std::filesystem::directory_iterator end; !ec && it != end; it.increment(ec)) {
            std::error_code dirError;
            if (!it->is_directory(dirError)) {
                continue;
            }
            Entry       look;
            std::string why;
            const auto  raw = it->path().filename().u8string();
            look.folder.assign(raw.begin(), raw.end());
            if (!SafeName(look.folder)) {
                why = "its name may only have small letters, digits and -";
            } else if (ReadLook(it->path(), look, why) && std::ranges::find(g_looks, look.id, &Entry::id) != g_looks.end()) {
                why = std::format("another look already has number {}", look.id);
            }
            if (!why.empty()) {
                logger::warn("Looks: the folder {} is left out: {}.", look.folder, why);
                continue;
            }
            g_looks.push_back(std::move(look));
        }
        std::ranges::sort(g_looks, {}, &Entry::id);
        std::string names;
        g_json = "[";
        for (const auto& look : g_looks) {
            g_json += (g_json.size() > 1 ? "," : "") + look.json;
            names += std::format(", {} {} ({})", look.id, look.name, look.folder);
        }
        g_json += ']';
        logger::info("Looks: 0 Plain{}; drawn now: {}.", names, Name());
    }

    bool Active() { return Current() != nullptr; }

    bool OwnColours()
    {
        const auto* look = Current();
        return look && look->colours && Settings::Get().lookColours;
    }

    int Theme() { return OwnColours() ? kOwnColours : Settings::Get().theme; }

    std::uint32_t Mark()
    {
        const auto* look = Current();
        return look ? look->mark : 0;
    }

    std::string Name()
    {
        if (const auto* look = Current()) {
            return look->name;
        }
        const auto id = Settings::Get().look;
        return id == 0 ? std::string("Plain") : std::format("Plain (look {} was picked, its folder is not there)", id);
    }

    const std::string& Json() { return g_json; }
}

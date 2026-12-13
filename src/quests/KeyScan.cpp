#include "KeyScan.h"
#include "KeyScanJson.h"

#include <algorithm>
#include <array>
#include <functional>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <regex>
#include <set>
#include <unordered_map>

// QSNO 1.7.0: copied from Mod Key Menu (src/RuntimeScan.cpp, 2026-12-10); see KeyScan.h.
// A rule-for-rule port of tools/scan_bindings.py (2026-12-08): parse_int, parse_key_value, flatten_config,
// Scanner.skse_configs, Scanner.mcm_helper, postprocess step 1, SCOPES and stable_id. When one changes, change both
// (tools/scancheck.cpp + tools/compare_runtime_scan.py show the difference). Comments name the Python function.
namespace QSO::KeyScan
{
    namespace
    {
        // ------------------------------------------------------------------------------------------ key tables
        struct KeyNames
        {
            std::map<std::uint32_t, std::string>        names;   // DX_NAMES
            std::unordered_map<std::string, std::uint32_t> byName;  // NAME_TO_DX (lower case)
            std::unordered_map<std::uint32_t, std::uint32_t> vkToDx;  // VK_TO_DX

            KeyNames()
            {
                const std::pair<std::uint32_t, const char*> dx[] = { { 0x01, "Esc" }, { 0x02, "1" }, { 0x03, "2" }, { 0x04, "3" },
                    { 0x05, "4" }, { 0x06, "5" }, { 0x07, "6" }, { 0x08, "7" }, { 0x09, "8" }, { 0x0A, "9" }, { 0x0B, "0" }, { 0x0C, "-" },
                    { 0x0D, "=" }, { 0x0E, "Backspace" }, { 0x0F, "Tab" }, { 0x10, "Q" }, { 0x11, "W" }, { 0x12, "E" }, { 0x13, "R" },
                    { 0x14, "T" }, { 0x15, "Y" }, { 0x16, "U" }, { 0x17, "I" }, { 0x18, "O" }, { 0x19, "P" }, { 0x1A, "[" }, { 0x1B, "]" },
                    { 0x1C, "Enter" }, { 0x1D, "LCtrl" }, { 0x1E, "A" }, { 0x1F, "S" }, { 0x20, "D" }, { 0x21, "F" }, { 0x22, "G" },
                    { 0x23, "H" }, { 0x24, "J" }, { 0x25, "K" }, { 0x26, "L" }, { 0x27, ";" }, { 0x28, "'" }, { 0x29, "`" },
                    { 0x2A, "LShift" }, { 0x2B, "\\" }, { 0x2C, "Z" }, { 0x2D, "X" }, { 0x2E, "C" }, { 0x2F, "V" }, { 0x30, "B" },
                    { 0x31, "N" }, { 0x32, "M" }, { 0x33, "," }, { 0x34, "." }, { 0x35, "/" }, { 0x36, "RShift" }, { 0x37, "Num*" },
                    { 0x38, "LAlt" }, { 0x39, "Space" }, { 0x3A, "CapsLock" }, { 0x3B, "F1" }, { 0x3C, "F2" }, { 0x3D, "F3" },
                    { 0x3E, "F4" }, { 0x3F, "F5" }, { 0x40, "F6" }, { 0x41, "F7" }, { 0x42, "F8" }, { 0x43, "F9" }, { 0x44, "F10" },
                    { 0x45, "NumLock" }, { 0x46, "ScrollLock" }, { 0x47, "Num7" }, { 0x48, "Num8" }, { 0x49, "Num9" }, { 0x4A, "Num-" },
                    { 0x4B, "Num4" }, { 0x4C, "Num5" }, { 0x4D, "Num6" }, { 0x4E, "Num+" }, { 0x4F, "Num1" }, { 0x50, "Num2" },
                    { 0x51, "Num3" }, { 0x52, "Num0" }, { 0x53, "Num." }, { 0x56, "OEM102" }, { 0x57, "F11" }, { 0x58, "F12" },
                    { 0x64, "F13" }, { 0x65, "F14" }, { 0x66, "F15" }, { 0x67, "F16" }, { 0x68, "F17" }, { 0x69, "F18" }, { 0x70, "Kana" },
                    { 0x73, "AbntC1" }, { 0x79, "Convert" }, { 0x7B, "NoConvert" }, { 0x7D, "Yen" }, { 0x7E, "AbntC2" }, { 0x8D, "Num=" },
                    { 0x90, "PrevTrack" }, { 0x91, "@" }, { 0x92, ":" }, { 0x93, "_" }, { 0x94, "Kanji" }, { 0x95, "Stop" }, { 0x96, "AX" },
                    { 0x97, "Unlabeled" }, { 0x99, "NextTrack" }, { 0x9C, "NumEnter" }, { 0x9D, "RCtrl" }, { 0xA0, "Mute" },
                    { 0xA1, "Calculator" }, { 0xA2, "PlayPause" }, { 0xA4, "MediaStop" }, { 0xAE, "VolDown" }, { 0xB0, "VolUp" },
                    { 0xB2, "WebHome" }, { 0xB3, "Num," }, { 0xB5, "Num/" }, { 0xB7, "PrintScreen" }, { 0xB8, "RAlt" }, { 0xC5, "Pause" },
                    { 0xC7, "Home" }, { 0xC8, "Up" }, { 0xC9, "PgUp" }, { 0xCB, "Left" }, { 0xCD, "Right" }, { 0xCF, "End" },
                    { 0xD0, "Down" }, { 0xD1, "PgDn" }, { 0xD2, "Insert" }, { 0xD3, "Delete" }, { 0xDB, "LWin" }, { 0xDC, "RWin" },
                    { 0xDD, "Apps" }, { 0xDE, "Power" }, { 0xDF, "Sleep" }, { 0xE3, "Wake" }, { 256, "Mouse1(L)" }, { 257, "Mouse2(R)" },
                    { 258, "Mouse3(M)" }, { 259, "Mouse4" }, { 260, "Mouse5" }, { 261, "Mouse6" }, { 262, "Mouse7" }, { 263, "Mouse8" },
                    { 264, "WheelUp" }, { 265, "WheelDown" }, { 266, "Pad DUp" }, { 267, "Pad DDown" }, { 268, "Pad DLeft" },
                    { 269, "Pad DRight" }, { 270, "Pad Start" }, { 271, "Pad Back" }, { 272, "Pad LThumb" }, { 273, "Pad RThumb" },
                    { 274, "Pad LB" }, { 275, "Pad RB" }, { 276, "Pad A" }, { 277, "Pad B" }, { 278, "Pad X" }, { 279, "Pad Y" },
                    { 280, "Pad LT" }, { 281, "Pad RT" } };
                for (const auto& [c, n] : dx) {
                    names[c] = n;
                    byName.try_emplace(Lower(n), c);  // setdefault: the first (lowest) code wins
                }
                const std::pair<const char*, std::uint32_t> extra[] = { { "escape", 1 }, { "shift", 0x2A }, { "lshift", 0x2A },
                    { "rshift", 0x36 }, { "ctrl", 0x1D }, { "control", 0x1D }, { "lctrl", 0x1D }, { "lcontrol", 0x1D }, { "rctrl", 0x9D },
                    { "rcontrol", 0x9D }, { "alt", 0x38 }, { "lalt", 0x38 }, { "ralt", 0xB8 }, { "space", 0x39 }, { "spacebar", 0x39 },
                    { "tab", 0x0F }, { "enter", 0x1C }, { "return", 0x1C }, { "backspace", 0x0E }, { "capslock", 0x3A }, { "caps", 0x3A },
                    { "ins", 0xD2 }, { "insert", 0xD2 }, { "del", 0xD3 }, { "delete", 0xD3 }, { "home", 0xC7 }, { "end", 0xCF },
                    { "pageup", 0xC9 }, { "pgup", 0xC9 }, { "pagedown", 0xD1 }, { "pgdn", 0xD1 }, { "up", 0xC8 }, { "down", 0xD0 },
                    { "left", 0xCB }, { "right", 0xCD }, { "tilde", 0x29 }, { "grave", 0x29 }, { "minus", 0x0C }, { "equals", 0x0D },
                    { "lmb", 256 }, { "rmb", 257 }, { "mmb", 258 }, { "mouse1", 256 }, { "mouse2", 257 }, { "mouse3", 258 },
                    { "mouse4", 259 }, { "mouse5", 260 } };
                for (const auto& [n, c] : extra) {
                    byName[n] = c;  // dict.update: overwrites
                }
                const std::uint32_t fk[] = { 0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43, 0x44, 0x57, 0x58 };
                for (int i = 1; i <= 12; ++i) {
                    byName["f" + std::to_string(i)] = fk[i - 1];
                }
                const std::uint32_t num[] = { 0x52, 0x4F, 0x50, 0x51, 0x4B, 0x4C, 0x4D, 0x47, 0x48, 0x49 };
                for (int i = 0; i < 10; ++i) {
                    byName["num" + std::to_string(i)] = num[i];
                    byName["numpad" + std::to_string(i)] = num[i];
                }
                const std::pair<std::uint32_t, std::uint32_t> vk[] = { { 0x08, 0x0E }, { 0x09, 0x0F }, { 0x0D, 0x1C }, { 0x10, 0x2A },
                    { 0x11, 0x1D }, { 0x12, 0x38 }, { 0x13, 0xC5 }, { 0x14, 0x3A }, { 0x1B, 0x01 }, { 0x20, 0x39 }, { 0x21, 0xC9 },
                    { 0x22, 0xD1 }, { 0x23, 0xCF }, { 0x24, 0xC7 }, { 0x25, 0xCB }, { 0x26, 0xC8 }, { 0x27, 0xCD }, { 0x28, 0xD0 },
                    { 0x2C, 0xB7 }, { 0x2D, 0xD2 }, { 0x2E, 0xD3 }, { 0x5B, 0xDB }, { 0x5C, 0xDC }, { 0x5D, 0xDD }, { 0x6A, 0x37 },
                    { 0x6B, 0x4E }, { 0x6D, 0x4A }, { 0x6E, 0x53 }, { 0x6F, 0xB5 }, { 0x90, 0x45 }, { 0x91, 0x46 }, { 0xA0, 0x2A },
                    { 0xA1, 0x36 }, { 0xA2, 0x1D }, { 0xA3, 0x9D }, { 0xA4, 0x38 }, { 0xA5, 0xB8 }, { 0xBA, 0x27 }, { 0xBB, 0x0D },
                    { 0xBC, 0x33 }, { 0xBD, 0x0C }, { 0xBE, 0x34 }, { 0xBF, 0x35 }, { 0xC0, 0x29 }, { 0xDB, 0x1A }, { 0xDC, 0x2B },
                    { 0xDD, 0x1B }, { 0xDE, 0x28 }, { 0x01, 256 }, { 0x02, 257 }, { 0x04, 258 }, { 0x05, 259 }, { 0x06, 260 } };
                for (const auto& [v, d] : vk) {
                    vkToDx[v] = d;
                }
                const char* digits = "0123456789";
                for (std::uint32_t i = 0; i < 10; ++i) {
                    vkToDx[0x30 + i] = byName[std::string(1, digits[i])];
                    vkToDx[0x60 + i] = byName["num" + std::to_string(i)];
                }
                for (std::uint32_t i = 0; i < 26; ++i) {
                    vkToDx[0x41 + i] = byName[std::string(1, static_cast<char>('a' + i))];
                }
                for (std::uint32_t i = 0; i < 12; ++i) {
                    vkToDx[0x70 + i] = byName["f" + std::to_string(i + 1)];
                }
                for (std::uint32_t i = 0; i < 6; ++i) {
                    vkToDx[0x7C + i] = 0x64 + i;
                }
            }
        };

        const KeyNames& Keys()
        {
            static const KeyNames k;
            return k;
        }

        std::string ModifierName(std::uint32_t a_code)  // MODIFIER_DX.get(c, key_name(c))
        {
            switch (a_code) {
            case 0x2A:
            case 0x36:
                return "Shift";
            case 0x1D:
            case 0x9D:
                return "Ctrl";
            case 0x38:
            case 0xB8:
                return "Alt";
            default:
                return KeyName(a_code);
            }
        }

        bool IsModifierCode(std::uint32_t a_code) { return a_code == 0x2A || a_code == 0x36 || a_code == 0x1D || a_code == 0x9D || a_code == 0x38 || a_code == 0xB8; }

        // ------------------------------------------------------------------------------------------ text helpers
        std::string Trim(std::string_view a_s, std::string_view a_chars = " \t\r\n\f\v")
        {
            const auto first = a_s.find_first_not_of(a_chars);
            if (first == std::string_view::npos) {
                return {};
            }
            const auto last = a_s.find_last_not_of(a_chars);
            return std::string(a_s.substr(first, last - first + 1));
        }

        bool Contains(std::string_view a_hay, std::string_view a_needle) { return a_hay.find(a_needle) != std::string_view::npos; }

        std::vector<std::string> SplitLines(const std::string& a_text)
        {
            std::vector<std::string> out;
            std::size_t              start = 0;
            for (std::size_t i = 0; i <= a_text.size(); ++i) {
                if (i == a_text.size() || a_text[i] == '\n' || a_text[i] == '\r') {
                    if (i < a_text.size() || start < i) {
                        out.emplace_back(a_text.substr(start, i - start));
                    }
                    if (i + 1 < a_text.size() && a_text[i] == '\r' && a_text[i + 1] == '\n') {
                        ++i;
                    }
                    start = i + 1;
                }
            }
            return out;
        }

        void AppendUtf8(std::string& a_out, std::uint32_t a_cp)
        {
            if (a_cp < 0x80) {
                a_out += static_cast<char>(a_cp);
            } else if (a_cp < 0x800) {
                a_out += static_cast<char>(0xC0 | (a_cp >> 6));
                a_out += static_cast<char>(0x80 | (a_cp & 0x3F));
            } else {
                a_out += static_cast<char>(0xE0 | (a_cp >> 12));
                a_out += static_cast<char>(0x80 | ((a_cp >> 6) & 0x3F));
                a_out += static_cast<char>(0x80 | (a_cp & 0x3F));
            }
        }

        bool ValidUtf8(const std::string& a_s)
        {
            for (std::size_t i = 0; i < a_s.size();) {
                const auto  c = static_cast<unsigned char>(a_s[i]);
                std::size_t n = 0;  // continuation bytes
                if (c < 0x80) {
                    n = 0;
                } else if ((c >> 5) == 0x6) {
                    n = 1;
                } else if ((c >> 4) == 0xE) {
                    n = 2;
                } else if ((c >> 3) == 0x1E) {
                    n = 3;
                } else {
                    return false;
                }
                if (i + n >= a_s.size() && n > 0) {
                    return false;
                }
                for (std::size_t k = 1; k <= n; ++k) {
                    if ((static_cast<unsigned char>(a_s[i + k]) & 0xC0) != 0x80) {
                        return false;
                    }
                }
                i += n + 1;
            }
            return true;
        }

        // read_text(): UTF-16 (BOM or zero bytes), UTF-8 (BOM stripped), else Windows-1252 (as Latin-1)
        std::string Decode(const std::string& a_b)
        {
            auto utf16 = [&](std::size_t a_from, bool a_le) {
                std::string out;
                for (std::size_t i = a_from; i + 1 < a_b.size(); i += 2) {
                    const auto lo = static_cast<unsigned char>(a_b[i]), hi = static_cast<unsigned char>(a_b[i + 1]);
                    AppendUtf8(out, a_le ? (lo | (hi << 8)) : (hi | (lo << 8)));
                }
                return out;
            };
            if (a_b.size() >= 2 && static_cast<unsigned char>(a_b[0]) == 0xFF && static_cast<unsigned char>(a_b[1]) == 0xFE) {
                return utf16(2, true);
            }
            if (a_b.size() >= 2 && static_cast<unsigned char>(a_b[0]) == 0xFE && static_cast<unsigned char>(a_b[1]) == 0xFF) {
                return utf16(2, false);
            }
            if (a_b.size() >= 3 && static_cast<unsigned char>(a_b[0]) == 0xEF && static_cast<unsigned char>(a_b[1]) == 0xBB &&
                static_cast<unsigned char>(a_b[2]) == 0xBF) {
                return a_b.substr(3);
            }
            if (a_b.size() > 4 && a_b[1] == '\0' && a_b[3] == '\0') {
                return utf16(0, true);
            }
            if (ValidUtf8(a_b)) {
                return a_b;
            }
            std::string out;
            for (const char c : a_b) {
                AppendUtf8(out, static_cast<unsigned char>(c));
            }
            return out;
        }

        bool Search(const std::regex& a_re, const std::string& a_s) { return std::regex_search(a_s, a_re); }

        // ------------------------------------------------------------------------------------------ values
        struct Val
        {
            enum class K
            {
                kNull,
                kBool,
                kNum,
                kStr
            };
            K           k{ K::kNull };
            double      n{ 0 };
            std::string s;

            static Val Str(std::string a_s)
            {
                Val v;
                v.k = K::kStr;
                v.s = std::move(a_s);
                return v;
            }
            static Val Num(double a_n)
            {
                Val v;
                v.k = K::kNum;
                v.n = a_n;
                return v;
            }
            std::string Text() const  // str(val)
            {
                switch (k) {
                case K::kStr:
                    return s;
                case K::kBool:
                    return n != 0 ? "True" : "False";
                case K::kNum:
                    {
                        char buf[32];
                        if (n == std::floor(n) && std::fabs(n) < 1e15) {
                            std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(n));
                        } else {
                            std::snprintf(buf, sizeof(buf), "%g", n);
                        }
                        return buf;
                    }
                default:
                    return "None";
                }
            }
        };

        bool ParseInt(const Val& a_v, long long& a_out)  // parse_int()
        {
            if (a_v.k == Val::K::kNum) {
                if (a_v.n != std::floor(a_v.n) || std::fabs(a_v.n) > 9e15) {
                    return false;
                }
                a_out = static_cast<long long>(a_v.n);
                return true;
            }
            if (a_v.k != Val::K::kStr) {
                return false;
            }
            std::string s = Trim(Trim(Trim(a_v.s), "\""), "'");
            if (s.empty()) {
                return false;
            }
            static const std::regex dec("-?\\d+"), hex("0[xX][0-9a-fA-F]+");
            try {
                if (std::regex_match(s, dec)) {
                    a_out = std::stoll(s);
                    return true;
                }
                if (std::regex_match(s, hex)) {
                    a_out = std::stoll(s.substr(2), nullptr, 16);
                    return true;
                }
            } catch (...) {
            }
            return false;
        }

        struct KeyValue
        {
            bool                     has{ false };
            std::uint32_t            code{ 0 };
            std::vector<std::string> mods;
            std::string              how;  // "" (None) | "int" | "name" | "unbound" | "mouse"
        };

        void AddMods(std::vector<std::string>& a_mods, const std::vector<std::string>& a_add)
        {
            for (const auto& m : a_add) {
                if (std::ranges::find(a_mods, m) == a_mods.end()) {
                    a_mods.push_back(m);
                }
            }
            std::ranges::sort(a_mods);
        }

        KeyValue ParseKeyValue(const Val& a_v)  // parse_key_value()
        {
            KeyValue out;
            if (a_v.k == Val::K::kBool || a_v.k == Val::K::kNull) {
                return out;
            }
            long long n = 0;
            if (ParseInt(a_v, n)) {
                if (n == 0 || n == -1 || n == 255 || n == 1000000 || n < 0) {
                    out.how = "unbound";
                    return out;
                }
                if (n >= 1 && n <= 281) {
                    out.has = true;
                    out.code = static_cast<std::uint32_t>(n);
                    out.how = "int";
                }
                return out;
            }
            std::string s = Trim(Trim(a_v.Text()), "\"");
            if (s.empty() || s.size() > 24) {
                return out;
            }
            std::vector<std::uint32_t> codes;
            std::size_t                start = 0;
            for (std::size_t i = 0; i <= s.size(); ++i) {
                if (i == s.size() || s[i] == '+') {
                    const auto part = Trim(std::string_view(s).substr(start, i - start));
                    start = i + 1;
                    if (part.empty()) {
                        continue;
                    }
                    const auto it = Keys().byName.find(Lower(part));
                    if (it == Keys().byName.end()) {
                        return out;
                    }
                    codes.push_back(it->second);
                }
            }
            if (codes.empty()) {
                return out;
            }
            out.has = true;
            out.code = codes.back();
            out.how = "name";
            std::vector<std::string> mods;
            for (std::size_t i = 0; i + 1 < codes.size(); ++i) {
                mods.push_back(ModifierName(codes[i]));
            }
            AddMods(out.mods, mods);
            return out;
        }

        std::string Humanize(const std::string& a_s)  // humanize()
        {
            static const std::regex pre("^[iufsb](?=[A-Z])"), sep("[_\\.]+"), camel("([a-z])(?=[A-Z])");
            std::string             s = std::regex_replace(a_s, pre, "", std::regex_constants::format_first_only);
            s = std::regex_replace(s, sep, " ");
            s = std::regex_replace(s, camel, "$1 ");
            return Trim(s);
        }

        // ------------------------------------------------------------------------------------------ flatten_config
        struct Entry
        {
            std::string path;
            std::string leaf;
            Val         val;
        };

        using Comments = std::unordered_map<std::string, std::string>;  // path -> comment (one file)

        const std::regex& ComboRe()
        {
            static const std::regex re("combination|combo(?!.*key)", std::regex::icase);
            return re;
        }

        bool FlattenJson(const std::string& a_text, std::vector<Entry>& a_out)
        {
            KeyScanJson::Value root;
            if (!KeyScanJson::Parse(a_text, root)) {
                return false;
            }
            std::function<void(const KeyScanJson::Value&, const std::string&)> walk = [&](const KeyScanJson::Value& o, const std::string& path) {
                if (o.IsObject()) {
                    for (const auto& [k, v] : o.obj) {
                        walk(v, path.empty() ? k : path + "." + k);
                    }
                } else if (o.IsArray()) {
                    const bool simple = !o.arr.empty() && o.arr.size() <= 6 && std::ranges::all_of(o.arr, [](const KeyScanJson::Value& x) {
                        return x.IsString() || (x.IsNumber() && x.n == std::floor(x.n));
                    });
                    if (simple) {
                        const auto dot = path.rfind('.');
                        const auto leaf = dot == std::string::npos ? path : path.substr(dot + 1);
                        if (std::regex_search(leaf, ComboRe())) {
                            std::string joined;
                            bool        all = true;
                            for (const auto& x : o.arr) {
                                const auto kv = ParseKeyValue(x.IsString() ? Val::Str(x.s) : Val::Num(x.n));
                                if (kv.how != "int" && kv.how != "name") {
                                    all = false;
                                    break;
                                }
                                joined += (joined.empty() ? "" : "+") + KeyName(kv.code);
                            }
                            if (all) {
                                a_out.push_back({ path, leaf, Val::Str(joined) });
                                return;
                            }
                        }
                    }
                    for (std::size_t i = 0; i < o.arr.size(); ++i) {
                        walk(o.arr[i], path + "[" + std::to_string(i) + "]");
                    }
                } else {
                    static const std::regex idx("\\[\\d+\\]$");
                    const auto              dot = path.rfind('.');
                    const auto              leaf = std::regex_replace(dot == std::string::npos ? path : path.substr(dot + 1), idx, "");
                    Val                     v;
                    switch (o.type) {
                    case KeyScanJson::Value::Type::kString:
                        v = Val::Str(o.s);
                        break;
                    case KeyScanJson::Value::Type::kNumber:
                        v = Val::Num(o.n);
                        break;
                    case KeyScanJson::Value::Type::kBool:
                        v.k = Val::K::kBool;
                        v.n = o.b ? 1 : 0;
                        break;
                    default:
                        break;
                    }
                    a_out.push_back({ path, leaf, v });
                }
            };
            walk(root, "");
            return true;
        }

        void FlattenYaml(const std::string& a_text, std::vector<Entry>& a_out)
        {
            static const std::regex                    line_re("\\s*-?\\s*([A-Za-z_][\\w\\- ]*)\\s*:\\s*(.*)$");
            static const std::regex                    hash_re("\\s+#");
            std::vector<std::pair<std::size_t, std::string>> stack;
            for (const auto& raw : SplitLines(a_text)) {
                const auto t = Trim(raw);
                if (t.empty() || t[0] == '#') {
                    continue;
                }
                const std::size_t ind = raw.find_first_not_of(" \t\r\n\f\v");
                std::smatch       m;
                if (!std::regex_match(raw, m, line_re)) {
                    continue;
                }
                const auto  k = Trim(m[1].str());
                std::string v = Trim(m[2].str());
                std::smatch h;
                if (std::regex_search(v, h, hash_re)) {
                    v = v.substr(0, static_cast<std::size_t>(h.position(0)));
                }
                v = Trim(Trim(Trim(v), "\""), "'");
                while (!stack.empty() && stack.back().first >= ind) {
                    stack.pop_back();
                }
                if (v.empty()) {
                    stack.emplace_back(ind, k);
                    continue;
                }
                std::string path;
                for (const auto& s : stack) {
                    path += s.second + ".";
                }
                a_out.push_back({ path + k, k, Val::Str(v) });
            }
        }

        void FlattenIni(const std::string& a_text, std::vector<Entry>& a_out, Comments& a_comments)
        {
            static const std::regex  inline_re("\\s[;#]\\s*(.*)$"), split_re("\\s[;#]");
            std::string              sec;
            std::vector<std::string> above;
            for (const auto& raw : SplitLines(a_text)) {
                const auto line = Trim(raw);
                if (line.empty()) {
                    above.clear();
                    continue;
                }
                if (line[0] == ';' || line[0] == '#' || line[0] == '/') {
                    const auto lead = line.find_first_not_of(";#/ ");
                    above.push_back(Trim(lead == std::string::npos ? std::string() : line.substr(lead)));
                    continue;
                }
                std::smatch cm;
                std::string comment;
                bool        haveComment = false;
                if (std::regex_search(line, cm, inline_re) && !Trim(cm[1].str()).empty()) {
                    comment = Trim(cm[1].str());
                    haveComment = true;
                } else if (!above.empty()) {
                    const std::size_t from = above.size() >= 2 ? above.size() - 2 : 0;
                    for (std::size_t i = from; i < above.size(); ++i) {
                        comment += (i > from ? " " : "") + above[i];
                    }
                    haveComment = !comment.empty();
                }
                above.clear();
                const auto eq = line.find('=');
                if (eq != std::string::npos && haveComment) {
                    const auto k0 = Trim(Trim(line.substr(0, eq)), "\"");
                    a_comments[sec.empty() ? k0 : sec + "." + k0] = comment.substr(0, std::min<std::size_t>(comment.size(), 200));
                }
                if (line[0] == '[' && line.find(']') != std::string::npos) {
                    sec = Trim(Trim(line, "[]"));
                    continue;
                }
                if (eq == std::string::npos) {
                    continue;
                }
                const auto  k = Trim(Trim(line.substr(0, eq)), "\"");
                std::string v = line.substr(eq + 1);
                std::smatch sm;
                if (std::regex_search(v, sm, split_re)) {
                    v = v.substr(0, static_cast<std::size_t>(sm.position(0)));
                }
                v = Trim(v);
                const auto path = sec.empty() ? k : sec + "." + k;
                if (v.size() >= 2 && v.front() == '[' && v.back() == ']') {
                    std::vector<std::string> items;
                    std::size_t              start = 1;
                    for (std::size_t i = 1; i <= v.size() - 1; ++i) {
                        if (i == v.size() - 1 || v[i] == ',') {
                            const auto x = Trim(v.substr(start, i - start));
                            if (!x.empty()) {
                                items.push_back(Trim(x, "\""));
                            }
                            start = i + 1;
                        }
                    }
                    bool all = !items.empty() && items.size() <= 6;
                    for (const auto& x : items) {
                        const auto kv = ParseKeyValue(Val::Str(x));
                        all = all && (kv.how == "int" || kv.how == "name");
                    }
                    if (all) {
                        if (std::regex_search(k, ComboRe())) {
                            std::string joined;
                            for (const auto& x : items) {
                                joined += (joined.empty() ? "" : "+") + KeyName(ParseKeyValue(Val::Str(x)).code);
                            }
                            a_out.push_back({ path, k, Val::Str(joined) });
                        } else {
                            for (std::size_t i = 0; i < items.size(); ++i) {
                                a_out.push_back({ path + "[" + std::to_string(i) + "]", k, Val::Str(items[i]) });
                            }
                        }
                        continue;
                    }
                }
                a_out.push_back({ path, k, Val::Str(Trim(v, "\"")) });
            }
        }

        bool EndsWith(std::string_view a_s, std::string_view a_tail) { return a_s.size() >= a_tail.size() && a_s.substr(a_s.size() - a_tail.size()) == a_tail; }

        // ------------------------------------------------------------------------------------------ 0.2.2 modifier rules
        const std::vector<std::string> kComboLeaves{ "combokey", "combo_key", "combomodifier" };

        bool IsComboLeaf(const std::string& a_leafLower) { return std::ranges::find(kComboLeaves, a_leafLower) != kComboLeaves.end(); }

        std::string ComboModifier(const Val& a_v)  // combo_modifier()
        {
            long long n = 0;
            if (!ParseInt(a_v, n) || n == 0) {
                return {};
            }
            switch (n) {
            case 1:
            case 2:
                return "Shift";
            case 3:
            case 4:
                return "Ctrl";
            case 5:
            case 6:
                return "Alt";
            case 7:
            case 8:
                return "Win";
            default:
                break;
            }
            return n > 0 && IsModifierCode(static_cast<std::uint32_t>(n)) ? ModifierName(static_cast<std::uint32_t>(n)) : std::string();
        }

        std::vector<std::string> BitmaskMods(long long a_n, const std::string& a_rel)  // bitmask_mods()
        {
            if (Contains(a_rel, "npcb/") || Contains(a_rel, "skyrimnet/")) {
                std::vector<std::string> out;
                if (a_n & 1) {
                    out.push_back("Ctrl");
                }
                if (a_n & 2) {
                    out.push_back("Shift");
                }
                if (a_n & 4) {
                    out.push_back("Alt");
                }
                return out;
            }
            return { "bitmask:" + std::to_string(a_n) };
        }

        void CommentHints(const std::string* a_comment, bool& a_mouse, std::vector<std::string>& a_mods)  // comment_key_hints()
        {
            a_mouse = false;
            a_mods.clear();
            if (!a_comment || a_comment->empty()) {
                return;
            }
            static const std::regex hold("\\b(?:while|when)\\s+hold(?:ing)?\\s+(?:down\\s+)?(?:the\\s+)?(?:left\\s+|right\\s+|l|r)?(ctrl|control|shift|alt)\\b",
                std::regex::icase);
            static const std::regex mouse("\\bmouse\\s+button\\b", std::regex::icase);
            for (std::sregex_iterator it(a_comment->begin(), a_comment->end(), hold), end; it != end; ++it) {
                const auto m = Lower((*it)[1].str());
                AddMods(a_mods, { m == "control" || m == "ctrl" ? "Ctrl" : m == "shift" ? "Shift" : "Alt" });
            }
            a_mouse = std::regex_search(*a_comment, mouse);
        }

        // ------------------------------------------------------------------------------------------ SCOPES
        std::string ScopeOf(const std::string& a_file, const std::string& a_mod, const std::string& a_setting)
        {
            struct Rule
            {
                std::regex  file, setting;
                const char* scope;
            };
            static const std::vector<Rule> rules = [] {
                const auto                     ic = std::regex::icase;
                std::vector<Rule>              r;
                const std::array<const char*, 3> rows[] = {
                    { "quicklootie/", "Keybinding", "in-menu: QuickLoot loot window" },
                    { "followercommandwheel", "^Keys\\.(?!CommandKey)", "in-menu: Follower Command Wheel open" },
                    { "wheeler/controls", "MKB\\.(?!toggleWheel)", "in-menu: Wheeler wheel open" },
                    { "skyrimcharactersheet", "page_|close_", "in-menu: Character Sheet open" },
                    { "npcb/settings", "prevKey|nextKey", "in-menu: NPC Builder menu open" },
                    { "po3_copypasteinmenus|po3_consoleplusplus", ".", "in-menu: text fields / console (Ctrl+V paste)" },
                    { "mcm-unlocked", ".", "in-menu: MCM" },
                    { "skyprompt/", ".", "in-menu: while a SkyPrompt prompt is shown" },
                    { "compareequipmentng", ".", "in-menu: inventory / barter" },
                    { "dkaf/", ".", "condition: DKAF animation trigger (held movement/attack key)" },
                    { "playerrotation", ".", "in-menu: RaceMenu" },
                    { "skyui_se", ".", "in-menu: SkyUI Favorites menu" },
                    { "photomode", "^(?!iOpenPhotoMode)", "in-menu: Photo Mode active" },
                    { "pickupradius", "SkipSweep", "condition: held while picking up" },
                    { "po3_useortake", ".", "condition: held while activating (alternate action)" },
                    { "dynamic ?activation ?key", ".", "condition: held while activating" },
                    { "BetterThirdPersonSelection", "Modifier", "condition: held while selecting" },
                };
                for (const auto& row : rows) {
                    r.push_back({ std::regex(row[0], ic), std::regex(row[1], ic), row[2] });
                }
                return r;
            }();
            const auto hay = a_file + "|" + a_mod + "|" + a_setting;
            for (const auto& rule : rules) {
                if (std::regex_search(hay, rule.file) && std::regex_search(a_setting, rule.setting)) {
                    return rule.scope;
                }
            }
            return "global";
        }

        // A name for the mod at runtime (no MO2 folder names in game): the folder under SKSE/Plugins, else the file name.
        std::string ModFromFile(const std::string& a_original)
        {
            // a_original keeps the file's own capitals ("SKSE/Plugins/SpellBuilderSpike.ini")
            // QSNO 1.7.0-test3: the path is made Data-relative first (DataRelative) and the prefix is found by text, never
            // cut by length: test2 cut "../../mods/Custom - X/..." 13 characters in and named the mod "stom - X".
            const std::string clean = DataRelative(a_original);
            const std::string base = "skse/plugins/";
            std::string       rest = Lower(clean).starts_with(base) ? clean.substr(base.size()) : clean;
            const auto        slash = rest.find('/');
            std::string       name = slash != std::string::npos ? rest.substr(0, slash) : rest;
            if (slash == std::string::npos) {
                if (const auto dot = name.rfind('.'); dot != std::string::npos) {
                    name.resize(dot);
                }
                static const std::regex tail("(_user|_custom|_settings|_input)$", std::regex::icase);
                name = std::regex_replace(name, tail, "");
            }
            return name.empty() ? a_original : name;
        }

        // ------------------------------------------------------------------------------------------ skse_configs
        void SkseConfigs(Source& a_src, Result& a_res)
        {
            static const std::regex skipPath(
                "(/l10n/|/translations?/|/themes?/|/models/|storageutildata/|inventoryinjector/|craftingcategories/|"
                "dynamicarmorvariants/|_dynamicanimationcasting/|containerdistributionframework/|enchantmentartextender/|/ied/|"
                "_translation|strings|\\.sample\\.|defaults_manifest|_template|/presets?/|/logs?/|dmenu/customsettings/|/recordings/)",
                std::regex::icase);
            static const std::regex fileIsBindings("(hotkey|keybind|controls|keys)[^/]*\\.(ini|toml|json|ya?ml)$", std::regex::icase);
            static const std::regex namePos("(hot)?key(code|bind|binding|s)?$|^(hot)?key|bind(ing)?s?$|button$|hotkey", std::regex::icase);
            static const std::regex nameToggle("^(toggle|open)[A-Z_]|^key_|_key$|_hotkey$");
            static const std::regex nameNeg(
                "keyword|api|fade|distance|threshold|duration|speed|mult|force|persist|mode$|text|label|help|info|desc|title|count|"
                "max_|weight|damping|elastic|contact|section|plugin$|espname|formid|token|secret|passw|^b[A-Z]|^f[A-Z]|"
                "^s[A-Z](?!.*[Kk]ey)|enable|disable|fix$|crash|hold duration|translation");
            static const std::regex nameNegI("width|height|visible|prompt|pending|style|opacity", std::regex::icase);
            static const std::regex secretRe("api|secret|token|passw|(^|[_.])auth|bearer|cookie|session", std::regex::icase);
            static const std::regex stemRe("(hot)?key(code)?$|keybind(ing)?$|binding$", std::regex::icase);
            static const std::regex gamepadPath("gamepad|controller|(^|[._])pad|joystick", std::regex::icase);
            static const std::regex keyBindButton("key|bind|button", std::regex::icase);
            static const std::regex keyBindButtonToggle("key|bind|button|toggle", std::regex::icase);
            static const std::regex bindingPath("binding|hotkey|keys|controls|input", std::regex::icase);
            static const std::regex shortCmt("[\\w+\\- ]{1,12}");
            static const std::regex cmtPrefix("^[\\w+]{1,14}\\s+-\\s+");
            static const std::regex generic("https?://|scan ?code|^default|\\bDIK\\b|DXScanCode|^0x|^not set$", std::regex::icase);

            auto files = a_src.List({ "skse/plugins/" });
            std::erase_if(files, [](const std::string& f) {
                return !(EndsWith(f, ".ini") || EndsWith(f, ".toml") || EndsWith(f, ".json") || EndsWith(f, ".yaml") || EndsWith(f, ".yml"));
            });
            std::ranges::sort(files);
            a_res.filesSeen += files.size();

            struct Found
            {
                Row         row;
                std::string labelSource;
            };
            std::vector<Found> found;

            for (const auto& relOrig : files) {
                const auto rel = Lower(relOrig);
                if (std::regex_search(rel, skipPath)) {
                    continue;
                }
                std::string bytes;
                if (!a_src.Read(rel, 300000, bytes)) {
                    continue;
                }
                const auto         text = Decode(bytes);
                std::vector<Entry> entries;
                Comments           comments;
                if (EndsWith(rel, ".json")) {
                    if (!FlattenJson(text, entries)) {
                        a_res.failedFiles.push_back(rel);
                        continue;
                    }
                } else if (EndsWith(rel, ".yaml") || EndsWith(rel, ".yml")) {
                    FlattenYaml(text, entries);
                } else {
                    FlattenIni(text, entries, comments);
                }
                a_res.readFiles.push_back(rel);
                if (entries.empty()) {
                    continue;
                }
                const bool vkConv = Contains(rel, "skse/plugins/skyrimnet/") || Contains(rel, "skse/plugins/communityshaders");
                const bool wholeFile = std::regex_search(rel, fileIsBindings);
                const auto slash = rel.rfind('/');
                const bool preset = Contains(slash == std::string::npos ? rel : rel.substr(slash + 1), "preset");
                std::unordered_map<std::string, const Entry*> names;
                for (const auto& e : entries) {
                    names[Lower(e.path)] = &e;
                }
                auto prefixOf = [](const Entry& e) { return e.path.substr(0, e.path.size() - e.leaf.size()); };
                auto stemOf = [&](const std::string& leaf) { return std::regex_replace(leaf, stemRe, ""); };
                auto get = [&](const std::string& path) -> const Entry* {
                    const auto it = names.find(Lower(path));
                    return it == names.end() ? nullptr : it->second;
                };
                std::set<std::string> consumed;
                for (const auto& e : entries) {
                    const auto stem = stemOf(e.leaf);
                    const auto pre = prefixOf(e);
                    const auto self = Lower(e.path);
                    for (const char* suf : { "modifier", "modifierkey", "mod", "modkey", "shift", "ctrl", "alt", "shiftkey", "ctrlkey", "altkey",
                             "control", "modifiers" }) {
                        const auto full = Lower(pre + stem + suf);
                        if (names.contains(full) && full != self) {
                            consumed.insert(full);
                        }
                    }
                    if (names.contains(self + "modifiers")) {
                        consumed.insert(self + "modifiers");
                    }
                    if (IsComboLeaf(Lower(e.leaf))) {
                        consumed.insert(self);
                    }
                }
                for (const auto& e : entries) {
                    if (consumed.contains(Lower(e.path))) {
                        continue;
                    }
                    const auto ll = Lower(e.leaf);
                    // cheap pre-filter before the regexes (NAME_POS needs key/bind/button, NAME_TOGGLE toggle/open/key)
                    const bool maybePos = Contains(ll, "key") || Contains(ll, "bind") || Contains(ll, "button") || ll.starts_with("toggle") ||
                                          ll.starts_with("open");
                    const bool pos = maybePos && (std::regex_search(e.leaf, namePos) || std::regex_search(e.leaf, nameToggle));
                    if (!(pos || wholeFile)) {
                        continue;
                    }
                    const bool neg = std::regex_search(e.leaf, nameNeg) || std::regex_search(e.leaf, nameNegI);
                    const bool secret = std::regex_search(e.leaf, secretRe);
                    if (secret) {
                        continue;  // never look at a secret-looking value
                    }
                    Val                      val = e.val;
                    std::vector<std::string> fcwMods;
                    long long                n0 = 0;
                    if (Contains(rel, "followercommandwheel") && ParseInt(val, n0) && n0 > 0xFFFF) {
                        if (n0 & 0x10000) {
                            fcwMods.push_back("Shift");
                        }
                        if (n0 & 0x20000) {
                            fcwMods.push_back("Ctrl");
                        }
                        if (n0 & 0x40000) {
                            fcwMods.push_back("Alt");
                        }
                        val = Val::Num(static_cast<double>(n0 & 0xFFFF));
                    }
                    auto kv = ParseKeyValue(val);
                    AddMods(kv.mods, fcwMods);
                    bool                     hintMouse = false;
                    std::vector<std::string> hintMods;
                    const auto               cit = comments.find(e.path);
                    CommentHints(cit == comments.end() ? nullptr : &cit->second, hintMouse, hintMods);
                    if (hintMouse && kv.how == "int" && kv.has && kv.code >= 1 && kv.code <= 7) {
                        kv.code += 256;
                        kv.how = "mouse";
                    }
                    AddMods(kv.mods, hintMods);
                    long long  dummy = 0;
                    const bool isNum = ParseInt(val, dummy);
                    if ((neg && !wholeFile) || kv.how.empty() || preset) {
                        continue;
                    }
                    if (!pos && wholeFile && !isNum) {
                        continue;
                    }
                    const auto stem = stemOf(e.leaf);
                    const auto pre = prefixOf(e);
                    const auto self = Lower(e.path);
                    for (const char* suf : { "modifier", "modifierkey", "mod", "modkey" }) {
                        const auto* s = get(pre + stem + suf);
                        if (s && Lower(pre + stem + suf) != self) {
                            const auto mk = ParseKeyValue(s->val);
                            long long  mn = 0;
                            const bool hasMn = ParseInt(s->val, mn);
                            if (mk.has) {
                                auto mc = mk.code;
                                if (vkConv && Keys().vkToDx.contains(mc)) {
                                    mc = Keys().vkToDx.at(mc);
                                }
                                AddMods(kv.mods, { ModifierName(mc) });
                            } else if (hasMn && mn && Contains(std::string(suf) + ll, "modifiers")) {
                                AddMods(kv.mods, { "bitmask:" + std::to_string(mn) });
                            }
                        }
                    }
                    const std::pair<const char*, const char*> flags[] = { { "shift", "Shift" }, { "ctrl", "Ctrl" }, { "alt", "Alt" },
                        { "shiftkey", "Shift" }, { "ctrlkey", "Ctrl" }, { "altkey", "Alt" }, { "control", "Ctrl" } };
                    for (const auto& [suf, name] : flags) {
                        const auto* s = get(pre + stem + suf);
                        if (s) {
                            const auto t = Lower(Trim(s->val.Text()));
                            if (t == "true" || t == "1") {
                                AddMods(kv.mods, { name });
                            }
                        }
                    }
                    if (const auto* s = get(pre + stem + "modifiers"); s && Lower(pre + stem + "modifiers") != self) {
                        long long mn = 0;
                        if (ParseInt(s->val, mn) && mn) {
                            AddMods(kv.mods, BitmaskMods(mn, rel));
                        }
                    }
                    if (!IsComboLeaf(ll)) {
                        for (const auto& cl : kComboLeaves) {
                            if (const auto* s = get(pre + cl)) {
                                const auto cm = ComboModifier(s->val);
                                if (!cm.empty()) {
                                    AddMods(kv.mods, { cm });
                                }
                            }
                        }
                    }
                    if (const auto* s = get(e.path + "modifiers")) {
                        long long mn = 0;
                        if (ParseInt(s->val, mn) && mn) {
                            if (Contains(rel, "npcb/")) {
                                AddMods(kv.mods, BitmaskMods(mn, rel));
                            } else {
                                AddMods(kv.mods, { "bitmask:" + std::to_string(mn) });
                            }
                        }
                    }
                    bool          vk = false;
                    std::uint32_t vkCode = 0;
                    if (kv.has && kv.how == "int" && vkConv) {
                        vk = true;
                        vkCode = kv.code;
                        const auto it = Keys().vkToDx.find(kv.code);
                        kv.has = it != Keys().vkToDx.end();
                        kv.code = kv.has ? it->second : 0;
                    }
                    std::string conf = std::regex_search(e.leaf, keyBindButton) && !neg ? "high" : "medium";
                    if (wholeFile && !std::regex_search(e.leaf, keyBindButtonToggle)) {
                        conf = "medium";
                    }
                    if (wholeFile && std::regex_search(e.path, bindingPath)) {
                        conf = "high";
                    }
                    if (vk) {
                        conf = "medium";
                    }
                    if (kv.has && (kv.code == 1 || kv.code == 2) && kv.how == "int") {
                        conf = "low";
                    }
                    // label: the author's comment unless it only repeats the key or is generic
                    std::string cmt = cit == comments.end() ? std::string() : cit->second;
                    if (!cmt.empty() && (cmt.size() < 4 || (std::regex_match(cmt, shortCmt) && !ParseKeyValue(Val::Str(cmt)).how.empty()))) {
                        cmt.clear();
                    }
                    if (!cmt.empty() && Contains(cmt.substr(0, std::min<std::size_t>(cmt.size(), 20)), " - ")) {
                        cmt = std::regex_replace(cmt, cmtPrefix, "", std::regex_constants::format_first_only);
                    }
                    const bool isGeneric = !cmt.empty() && std::regex_search(cmt, generic);
                    // device: gamepad paths and gamepad codes are not map rows (the export leaves them out too)
                    if (std::regex_search(e.path, gamepadPath) || !kv.has || kv.code < 1 || kv.code > 265) {
                        continue;
                    }
                    Found f;
                    f.row.id = "skse|" + rel + "|" + Lower(e.path);
                    f.row.src = "skse";
                    f.row.code = kv.code;
                    f.row.mods = kv.mods;
                    f.row.vk = vk ? vkCode : 0;
                    f.row.conf = conf;
                    f.row.file = relOrig;
                    f.row.setting = e.path;
                    f.row.label = (isGeneric || cmt.empty()) ? Humanize(e.leaf) : cmt;
                    f.row.help = isGeneric ? cmt : std::string();
                    f.labelSource = (!cmt.empty() && !isGeneric) ? "comment" : "setting";
                    f.row.mod = ModFromFile(relOrig);
                    f.row.scope = ScopeOf(rel, f.row.mod, e.path);
                    found.push_back(std::move(f));
                }
            }
            // postprocess step 1: a user / generated copy (x_user.ini) overrides the mod's own file (x.ini) for the same
            // setting in the same folder: drop the mod's row.
            std::vector<bool> drop(found.size(), false);
            auto              dirStem = [](const std::string& a_rel, std::string& a_dir, std::string& a_stem) {
                const auto s = a_rel.rfind('/');
                a_dir = s == std::string::npos ? "" : a_rel.substr(0, s);
                a_stem = s == std::string::npos ? a_rel : a_rel.substr(s + 1);
                if (const auto d = a_stem.rfind('.'); d != std::string::npos) {
                    a_stem.resize(d);
                }
            };
            for (std::size_t i = 0; i < found.size(); ++i) {
                std::string di, si;
                dirStem(Lower(found[i].row.file), di, si);
                for (std::size_t j = 0; j < found.size(); ++j) {
                    if (i == j || found[i].row.setting != found[j].row.setting) {
                        continue;
                    }
                    std::string dj, sj;
                    dirStem(Lower(found[j].row.file), dj, sj);
                    if (di == dj && si != sj && si.starts_with(sj)) {
                        drop[j] = true;
                        if (found[i].labelSource != "comment" && found[j].labelSource == "comment") {
                            found[i].row.label = found[j].row.label;
                        }
                    }
                }
            }
            for (std::size_t i = 0; i < found.size(); ++i) {
                if (!drop[i]) {
                    a_res.rows.push_back(std::move(found[i].row));
                }
            }
        }

        // ------------------------------------------------------------------------------------------ mcm_helper
        struct Ini
        {
            std::map<std::string, std::map<std::string, std::string>> sec;  // lower section -> lower key -> value
            const std::string* Get(const std::string& a_section, const std::string& a_key) const
            {
                const auto s = sec.find(Lower(a_section));
                if (s == sec.end()) {
                    return nullptr;
                }
                const auto k = s->second.find(Lower(a_key));
                return k == s->second.end() ? nullptr : &k->second;
            }
        };

        Ini ParseIni(const std::string& a_text)  // parse_ini()
        {
            static const std::regex split_re("\\s[;#]");
            Ini                     out;
            std::string             sec;
            for (const auto& raw : SplitLines(a_text)) {
                const auto line = Trim(raw);
                if (line.empty() || line[0] == ';' || line[0] == '#') {
                    continue;
                }
                if (line[0] == '[' && line.find(']') != std::string::npos) {
                    sec = Lower(Trim(line.substr(1, line.find(']') - 1)));
                    continue;
                }
                const auto eq = line.find('=');
                if (eq == std::string::npos) {
                    continue;
                }
                std::string v = line.substr(eq + 1);
                std::smatch m;
                if (std::regex_search(v, m, split_re)) {
                    v = v.substr(0, static_cast<std::size_t>(m.position(0)));
                }
                out.sec[sec][Lower(Trim(line.substr(0, eq)))] = Trim(Trim(v), "\"");
            }
            return out;
        }

        void McmHelper(Source& a_src, Result& a_res)
        {
            static const std::regex configRe("mcm/config/[^/]+/config\\.json");
            static const std::regex genericText("(hot)?key|modifier( key)?|key ?code", std::regex::icase);
            const auto              all = a_src.List({ "mcm/" });
            std::set<std::string>   present;
            for (const auto& f : all) {
                present.insert(Lower(f));
            }
            auto readText = [&](const std::string& a_rel, std::string& a_out) {
                std::string b;
                if (!present.contains(a_rel) || !a_src.Read(a_rel, 2000000, b)) {
                    return false;
                }
                a_out = Decode(b);
                return true;
            };
            // the hotkey registry: (modName lower, id lower) -> keycode
            std::map<std::pair<std::string, std::string>, Val> userKb;
            if (std::string t; readText("mcm/settings/keybinds.json", t)) {
                KeyScanJson::Value j;
                if (KeyScanJson::Parse(t, j)) {
                    if (const auto* list = j.Find("keybinds"); list && list->IsArray()) {
                        for (const auto& k : list->arr) {
                            const auto* code = k.Find("keycode");
                            Val         v;
                            if (code && code->IsNumber()) {
                                v = Val::Num(code->n);
                            } else if (code && code->IsString()) {
                                v = Val::Str(code->s);
                            }
                            userKb[{ Lower(k.Str("modName")), Lower(k.Str("id")) }] = v;
                        }
                    }
                    a_res.readFiles.push_back("mcm/settings/keybinds.json");
                } else {
                    a_res.failedFiles.push_back("mcm/settings/keybinds.json");
                }
            }
            std::vector<std::string> configs;
            for (const auto& f : present) {
                if (std::regex_match(f, configRe)) {
                    configs.push_back(f);
                }
            }
            a_res.filesSeen += configs.size();
            for (const auto& rel : configs) {
                const auto  folder = rel.substr(11, rel.size() - 11 - 12);  // "mcm/config/" .. "/config.json"
                std::string text;
                if (!readText(rel, text)) {
                    continue;
                }
                KeyScanJson::Value cfg;
                if (!KeyScanJson::Parse(text, cfg)) {
                    a_res.failedFiles.push_back(rel);
                    continue;
                }
                a_res.readFiles.push_back(rel);
                const auto modName = cfg.Str("modName", folder).empty() ? folder : cfg.Str("modName", folder);
                a_res.mcmMods.push_back(Lower(modName));
                std::string display = cfg.Str("displayName");
                if (display.empty() || display[0] == '$') {
                    display = modName;
                }
                const auto dfltRel = "mcm/config/" + folder + "/settings.ini";
                const auto userRel = "mcm/settings/" + folder + ".ini";
                Ini        dflt, user;
                bool       haveUser = false;
                if (std::string t; readText(dfltRel, t)) {
                    dflt = ParseIni(t);
                }
                if (std::string t; readText(userRel, t)) {
                    user = ParseIni(t);
                    haveUser = true;
                    a_res.readFiles.push_back(userRel);
                }
                std::vector<const KeyScanJson::Value*> controls;
                std::function<void(const KeyScanJson::Value&)> walk = [&](const KeyScanJson::Value& o) {
                    if (o.IsObject()) {
                        if (o.Str("type") == "keymap") {
                            controls.push_back(&o);
                        }
                        for (const auto& [k, v] : o.obj) {
                            walk(v);
                        }
                    } else if (o.IsArray()) {
                        for (const auto& v : o.arr) {
                            walk(v);
                        }
                    }
                };
                walk(cfg);
                for (const auto* c : controls) {
                    const auto  cid = c->Str("id");
                    std::string label = c->Str("text");
                    if (!label.empty() && label[0] == '$') {
                        label.clear();  // translation key: the curated / exported label is used instead
                    }
                    if (!label.empty() && std::regex_match(Trim(label), genericText) && cid.find(':') != std::string::npos) {
                        label += " (" + cid.substr(cid.find(':') + 1) + ")";
                    }
                    std::string help = c->Str("help");
                    if (!help.empty() && help[0] == '$') {
                        help.clear();
                    }
                    const auto* vo = c->Find("valueOptions");
                    const auto  st = vo ? vo->Str("sourceType") : std::string();
                    KeyValue    kv;
                    if (st == "ModSettingInt" && cid.find(':') != std::string::npos) {
                        const auto         name = cid.substr(0, cid.find(':'));
                        const auto         sec = cid.substr(cid.find(':') + 1);
                        const std::string* raw = haveUser ? user.Get(sec, name) : nullptr;
                        if (!raw) {
                            raw = dflt.Get(sec, name);
                        }
                        if (!raw) {
                            continue;  // no value on disk: the exported row stays as it was
                        }
                        kv = ParseKeyValue(Val::Str(*raw));
                    } else if (st.empty()) {
                        auto it = userKb.find({ Lower(modName), Lower(cid) });
                        if (it == userKb.end()) {
                            it = userKb.find({ Lower(folder), Lower(cid) });
                        }
                        if (it == userKb.end()) {
                            continue;
                        }
                        kv = ParseKeyValue(it->second);
                    } else {
                        continue;  // the value lives in the save (PropertyValueInt, GlobalValue): offline only
                    }
                    if (!kv.has || kv.code < 1 || kv.code > 265) {
                        continue;
                    }
                    Row r;
                    r.id = "mcm|" + Lower(modName) + "|" + Lower(cid);
                    r.src = "mcmhelper";
                    r.code = kv.code;
                    r.conf = "high";
                    r.file = st.empty() ? "MCM/Settings/keybinds.json" : (haveUser ? userRel : dfltRel);
                    r.setting = cid;
                    r.label = label;
                    r.help = help;
                    r.mod = display;
                    r.scope = "global";
                    a_res.rows.push_back(std::move(r));
                }
            }
        }
    }

    std::string Lower(std::string a_s)
    {
        std::ranges::transform(a_s, a_s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return a_s;
    }

    std::string DataRelative(const std::string& a_path)
    {
        std::string s = a_path;
        std::ranges::replace(s, '\\', '/');
        auto low = Lower(s);
        // a path through MO2's real folders ("../../mods/<mod>/SKSE/...", "F:/x/overwrite/MCM/...") or with "Data/" in
        // front: keep only the part from SKSE/Plugins/ or MCM/ on (the last "data/" folder also counts as the root)
        const bool clean = !low.starts_with("../") && !low.starts_with("/") && low.find(':') == std::string::npos &&
                           !low.starts_with("data/");
        if (clean) {
            return s;
        }
        std::size_t best = std::string::npos;
        for (const char* mark : { "/skse/plugins/", "/mcm/" }) {
            if (const auto at = ("/" + low).find(mark); at != std::string::npos && (best == std::string::npos || at < best)) {
                best = at;
            }
        }
        if (best != std::string::npos) {
            return s.substr(best);  // "/" + low shifts by one: at == the index just after the slash in s
        }
        if (const auto at = low.rfind("data/"); at != std::string::npos && (at == 0 || low[at - 1] == '/')) {
            return s.substr(at + 5);
        }
        return s;
    }

    std::string KeyName(std::uint32_t a_code)
    {
        const auto it = Keys().names.find(a_code);
        if (it != Keys().names.end()) {
            return it->second;
        }
        char buf[16];
        std::snprintf(buf, sizeof(buf), "0x%X", a_code);
        return buf;
    }

    Result Run(Source& a_source)
    {
        Result res;
        try {
            McmHelper(a_source, res);
        } catch (const std::exception& e) {
            res.notes.push_back(std::string("MCM Helper part stopped: ") + e.what());
        }
        try {
            SkseConfigs(a_source, res);
        } catch (const std::exception& e) {
            res.notes.push_back(std::string("SKSE config part stopped: ") + e.what());
        }
        return res;
    }
}

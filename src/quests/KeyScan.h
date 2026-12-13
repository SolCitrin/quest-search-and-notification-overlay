#pragma once

// QSNO 1.7.0: a copy of Mod Key Menu 0.2.2's runtime key scan (same author; its src/RuntimeScan.*, namespace renamed),
// used by ClashCheck.cpp to find other mods' Shift+J. It reads the key settings in the text config files of
// Data/SKSE/Plugins (INI / TOML / JSON / YAML) and MCM Helper's Data/MCM files. Plain C++ (no game types, no logging),
// run on a worker thread. Reads only; never writes. Keep it in step with Mod Key Menu's copy when that one changes.
#include <cstdint>
#include <string>
#include <vector>

namespace QSO::KeyScan
{
    // Where the files come from. Paths are relative to Data/ with forward slashes ("SKSE/Plugins/x.ini"); Read() takes
    // any case.
    class Source
    {
    public:
        virtual ~Source() = default;
        // every file whose path (lower case) starts with one of these prefixes; returned as found (any case)
        virtual std::vector<std::string> List(const std::vector<std::string>& a_prefixes) = 0;
        // false if it cannot be read; files over a_maxBytes are not read (false)
        virtual bool Read(const std::string& a_rel, std::size_t a_maxBytes, std::string& a_out) = 0;
    };

    struct Row
    {
        std::string              id;         // stable_id, same formula as scan_bindings.py stable_id()
        std::string              src;        // "skse" | "mcmhelper"
        std::uint32_t            code{ 0 };  // DX scan code, or 256 + mouse button
        std::vector<std::string> mods;       // "Ctrl" / "Shift" / "Alt" (sorted), or "bitmask:N" when unknown
        std::uint32_t            vk{ 0 };    // the Windows VK code when the mod stores VK codes (SkyrimNet), else 0
        std::string              conf;       // "high" | "medium" | "low"
        std::string              file;       // relative to Data
        std::string              setting;    // the setting path as written ("Input.iResetKey", MCM control id)
        std::string              label;      // the author's text (ini comment / MCM text), "" if none
        std::string              help;       // longer text, "" if none
        std::string              mod;        // a name for the mod, from the file path or the MCM config
        std::string              scope;      // "global" or "in-menu: <page>" style (MCM rows: "global")
    };

    struct Result
    {
        std::vector<Row>         rows;         // keyboard and mouse rows with a key
        std::vector<std::string> readFiles;    // every config file that was read and parsed (for the merge)
        std::vector<std::string> failedFiles;  // read but not parsed (half-written, bad JSON): keep their exported rows
        std::vector<std::string> mcmMods;      // MCM Helper modName (lower case) of every config.json that parsed
        std::size_t              filesSeen{ 0 };
        std::vector<std::string> notes;        // short problems for the log (no values)
    };

    Result Run(Source& a_source);

    // Helpers.
    std::string Lower(std::string a_s);
    std::string KeyName(std::uint32_t a_code);
    // a path relative to Data/ ("SKSE/Plugins/x.ini") from any path shape: MO2 real paths ("../../mods/<mod>/SKSE/...",
    // "F:/.../overwrite/MCM/..."), "Data/..." or already clean; backslashes become slashes. QSNO 1.7.0-test3.
    std::string DataRelative(const std::string& a_path);  // the scanner's DX_NAMES ("F8", "Num+", "Mouse2(R)")
}

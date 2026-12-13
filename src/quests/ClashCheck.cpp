#include "ClashCheck.h"

#include "InputHook.h"
#include "KeyScan.h"
#include "Notices.h"
#include "Settings.h"
#include "View.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <sstream>
#include <thread>
#include <vector>

namespace QSO::ClashCheck
{
    namespace
    {
        std::atomic<bool> g_running{ false };
        std::atomic<bool> g_again{ false };  // Start() was asked while a check ran
        void              Check(bool a_quiet);
        std::string       g_state = "running=0 never=1";  // main thread

        // The game's Data/ (MO2's virtual folder): only SKSE/Plugins and MCM are listed (as Mod Key Menu does).
        class DataSource : public KeyScan::Source
        {
        public:
            std::vector<std::string> List(const std::vector<std::string>& a_prefixes) override
            {
                namespace fs = std::filesystem;
                std::vector<std::string> out;
                for (const auto& prefix : a_prefixes) {
                    const auto      dir = fs::path("Data") / fs::u8path(prefix);
                    std::error_code ec;
                    if (!fs::is_directory(dir, ec)) {
                        continue;
                    }
                    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; it != end;
                         it.increment(ec)) {
                        if (ec) {
                            break;
                        }
                        if (!it->is_regular_file(ec)) {
                            continue;
                        }
                        // lexical, never fs::relative: that one resolves MO2's virtual file to its real folder
                        // ("../../mods/<mod>/SKSE/...") and cut mod names short in test2 (J3)
                        const auto rel = it->path().lexically_relative("Data").generic_u8string();
                        out.push_back(KeyScan::DataRelative(std::string(rel.begin(), rel.end())));
                    }
                }
                return out;
            }

            bool Read(const std::string& a_rel, std::size_t a_maxBytes, std::string& a_out) override
            {
                namespace fs = std::filesystem;
                const auto      path = fs::path("Data") / fs::u8path(a_rel);
                std::error_code ec;
                const auto      size = fs::file_size(path, ec);
                if (ec || size > a_maxBytes) {
                    return false;
                }
                std::ifstream in(path, std::ios::binary);
                if (!in) {
                    return false;
                }
                std::ostringstream ss;
                ss << in.rdbuf();
                a_out = ss.str();
                return true;
            }
        };

        // The close combo the player set, also while the clash check has it off: {key, mod}, {0, 0} = none to check (the
        // player's own "off", no open key, or the open key alone).
        std::pair<std::uint32_t, int> Configured()
        {
            const auto& s = Settings::Get();
            if (!s.keyDismiss && !s.keyOffByCheck) {
                return { 0, 0 };
            }
            const auto open = InputHook::OverlayKey();
            const auto key = s.dismissKey ? s.dismissKey : open;
            const int  mod = std::clamp(s.dismissMod, 0, 3);
            if (key == 0 || key >= 0xFF || key == 0x01 || (mod == 0 && key == open)) {
                return { 0, 0 };
            }
            return { key, mod };
        }

        constexpr const char* kScanMods[] = { "", "Shift", "Ctrl", "Alt" };  // the scanner's modifier names

        // Another gameplay action on the close key in the game's control map (keyboard; the game ignores Shift / Ctrl /
        // Alt there, so Shift + K also does K's action). The Journal binding is the overlay's own key when it is the
        // open key (bInterceptJournalKey=1) and does not count then.
        std::vector<std::string> GameControls(std::uint32_t a_key)
        {
            std::vector<std::string> out;
            const auto               controlMap = RE::ControlMap::GetSingleton();
            const auto               userEvents = RE::UserEvents::GetSingleton();
            const auto               context = controlMap ? controlMap->controlMap[RE::ControlMap::InputContextID::kGameplay] : nullptr;
            if (!context || !userEvents) {
                logger::warn("Clash check: the game's control map is not readable; only the mods' config files are checked.");
                return out;
            }
            const bool ownJournal = Settings::Get().interceptJournalKey && a_key == InputHook::OverlayKey();
            for (const auto& m : context->deviceMappings[RE::INPUT_DEVICE::kKeyboard]) {
                if (m.inputKey != a_key || !m.eventID.c_str()) {
                    continue;
                }
                const std::string event = m.eventID.c_str();
                if (ownJournal && m.eventID == userEvents->journal) {
                    continue;
                }
                logger::info("Clash check: the game's controls bind '{}' to that key too (gameplay, keyboard, modifier field {}).", event,
                    m.modifier);
                out.push_back(event);
            }
            return out;
        }

        // "A", "A and B", "A, B and 3 more"
        std::string Names(const std::vector<std::string>& a_names)
        {
            if (a_names.empty()) {
                return {};
            }
            if (a_names.size() == 1) {
                return a_names[0];
            }
            if (a_names.size() == 2) {
                return a_names[0] + " and " + a_names[1];
            }
            return std::format("{}, {} and {} more", a_names[0], a_names[1], a_names.size() - 2);
        }

        void Apply(std::uint32_t a_key, int a_mod, const std::vector<std::string>& a_game, const KeyScan::Result& a_res, double a_ms)
        {
            const auto               keyName = KeyScan::KeyName(a_key);
            const auto               combo = InputHook::ComboName(a_key, a_mod);  // "Shift + J"
            const int                comboCode = a_mod * 0x100 + static_cast<int>(a_key);
            std::vector<std::string> names;
            std::set<std::string>    seen;
            const auto               add = [&](const std::string& a_name) {
                if (seen.insert(KeyScan::Lower(a_name)).second) {
                    names.push_back(a_name);
                }
            };
            for (const auto& e : a_game) {
                add("the game's own controls (" + e + ")");
            }
            int sameKey = 0, lowSkipped = 0;
            for (const auto& r : a_res.rows) {
                if (r.code != a_key) {
                    continue;
                }
                ++sameKey;
                std::string mods;
                for (const auto& m : r.mods) {
                    mods += (mods.empty() ? "" : "+") + m;
                }
                const bool same = a_mod == 0 ? r.mods.empty() : r.mods.size() == 1 && r.mods[0] == kScanMods[a_mod];
                if (!same) {
                    logger::info("Clash check: {} binds {}{}{} ({}: {}); not {}, so no clash.", r.mod, mods, mods.empty() ? "" : "+",
                        keyName, r.file, r.setting, combo);
                    continue;
                }
                if (r.conf == "low") {
                    ++lowSkipped;
                    logger::info("Clash check: {} may bind {} ({}: {}), but the value looks more like an on/off flag "
                                 "(low confidence): not counted.", r.mod, combo, r.file, r.setting);
                    continue;
                }
                logger::info("Clash check: {} binds {} ({}: {}, {} confidence).", r.mod, combo, r.file, r.setting, r.conf);
                add(r.mod.empty() ? r.file : r.mod);
            }
            for (const auto& n : a_res.notes) {
                logger::info("Clash check: scanner note: {}", n);
            }
            const bool clash = !names.empty();
            const auto with = Names(names);
            logger::info("Clash check for {} (combo 0x{:03X}): the game's control map + {} config files under "
                         "Data/SKSE/Plugins and Data/MCM ({} read, {} could not be parsed, {} key rows, {} on {}) in {:.0f} ms: {}.",
                combo, comboCode, a_res.filesSeen, a_res.readFiles.size(), a_res.failedFiles.size(), a_res.rows.size(), sameKey, keyName,
                a_ms, clash ? "IN USE by " + with : "nothing else found");
            logger::info("Clash check: not seen by this check: keys a mod keeps in its own code (DLL, Papyrus scripts, the save's "
                         "co-save), in packed files (BSA), or under setting names the scanner does not recognise.");
            const auto settingsWas = Settings::PageJson();
            Settings::SetClashResult(comboCode, clash, with);
            if (clash) {
                const auto open = InputHook::OverlayKey();
                // 1.7.0-test6 (user 2026-12-10, Q10): a warning only; the close key stays on. New id prefix, so a
                // player who saw test2-test5's "is off" notice for this combo gets the new text once.
                Notices::Queue(std::format("closekey-clash-{:03X}", comboCode),
                    std::format("{} closes boxes, and {} also uses {}. One press may do both.", combo, with, combo),
                    std::format("To pick another key: {} > Settings > Boxes > Closing boxes early > Keyboard.",
                        open == 0 || open >= 0xFF ? std::string("the overlay") : KeyScan::KeyName(open)));
                logger::info("Clash check: warning only; {} box closing stays {} (Settings > Boxes > Closing boxes early > Keyboard).",
                    combo, Settings::Get().keyDismiss ? "ON" : "off (the player's own choice)");
            }
            if (Settings::PageJson() != settingsWas) {
                View::Call("qsoSettingsUpdate", Settings::PageJson());  // an open Settings page shows the result at once
            }
            g_state = std::format("running=0 combo=0x{:03X} name=\"{}\" clash={} with=\"{}\" files={} read={} rows={} ms={:.0f}", comboCode,
                combo, clash ? 1 : 0, with, a_res.filesSeen, a_res.readFiles.size(), a_res.rows.size(), a_ms);
        }

        bool Run(std::uint32_t a_key, int a_mod, const std::string& a_why)
        {
            if (g_running.exchange(true)) {
                g_again = true;  // a newer combo: checked when this run ends
                return false;
            }
            g_state = std::format("running=1 combo=0x{:03X}", a_mod * 0x100 + static_cast<int>(a_key));
            logger::info("Clash check: looking for other uses of {} (scan code 0x{:02X}; {}).", InputHook::ComboName(a_key, a_mod), a_key,
                a_why);
            auto game = GameControls(a_key);
            std::thread([a_key, a_mod, game = std::move(game)]() mutable {
                const auto start = std::chrono::steady_clock::now();
                auto       res = std::make_shared<KeyScan::Result>();
                try {
                    DataSource src;
                    *res = KeyScan::Run(src);
                } catch (const std::exception& e) {
                    res->notes.push_back(std::string("stopped: ") + e.what());
                } catch (...) {
                    res->notes.push_back("stopped by an unknown error");
                }
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
                if (auto* tasks = SKSE::GetTaskInterface()) {
                    tasks->AddTask([a_key, a_mod, game = std::move(game), res, ms] {
                        Apply(a_key, a_mod, game, *res, ms);
                        g_running = false;
                        if (g_again.exchange(false)) {
                            Check(true);  // the player changed the combo while this one ran
                        }
                    });
                } else {
                    g_running = false;
                }
            }).detach();
            return true;
        }
    }

    namespace
    {
        // a_quiet: after a Settings change (no "checked before" line each time)
        void Check(bool a_quiet)
        {
        const auto [key, mod] = Configured();
        const auto& s = Settings::Get();
        if (key == 0) {
            const bool same = s.clashCheckedCombo == 0;
            if (!same) {
                logger::info("Clash check: no close key to check ({}).",
                    !s.keyDismiss && !s.keyOffByCheck ? "the player turned it off" : "no open key, or the open key alone");
            }
            g_state = "running=0 combo=0x000 none=1";
            return;
        }
        if (s.clashCheckedCombo == mod * 0x100 + static_cast<int>(key) && a_quiet) {
            return;
        }
        const int code = mod * 0x100 + static_cast<int>(key);
        const auto name = InputHook::ComboName(key, mod);
        if (s.clashCheckedCombo == code) {
            logger::info("Clash check: {} was checked before ({}); box closing from the keyboard is {}. It runs again when the close "
                         "key changes.",
                name, s.clashWith.empty() ? "nothing else found" : "in use by " + s.clashWith, s.keyDismiss ? "on" : "off");
            g_state = std::format("running=0 combo=0x{:03X} name=\"{}\" clash={} with=\"{}\" cached=1", code, name, s.clashWith.empty() ? 0 : 1,
                s.clashWith);
            return;
        }
        Run(key, mod, s.clashCheckedCombo < 0 ? std::string("never checked: first start with 1.7.0")
                                              : std::format("the close key changed from combo 0x{:03X}", s.clashCheckedCombo));
        }
    }

    void Start() { Check(false); }

    void OnSettingsChanged() { Check(true); }

}

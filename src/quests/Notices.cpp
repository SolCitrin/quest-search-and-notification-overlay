#include "Notices.h"

#include "Boxes.h"
#include "Overlay.h"
#include "QuestReader.h"
#include "Settings.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <vector>

namespace QSO::Notices
{
    namespace
    {
        struct Pending
        {
            std::string id;
            std::string text;
            std::string where;
        };
        std::vector<Pending> g_pending;
        bool                 g_gameLoaded = false;

        // "This changed" notices for players updating QSNO: { id, text, where }. Shown once each, at the first game
        // load with a version that has the line. Empty in 1.7.0 (the Shift+J clash notice is queued by ClashCheck.cpp).
        // Example: { "changed-1.8.0-boxes", "Boxes now ... (changed in 1.8.0).", "J > Settings > Boxes > ..." },
        struct ChangeNotice
        {
            const char* id;
            const char* text;
            const char* where;
        };
        constexpr ChangeNotice kChangeNotices[] = { { nullptr, nullptr, nullptr } };  // the first real line replaces this

        // The box: head "QSNO · Notice", the text as the main line, where-to-change-it below. Stays at least 20 s (more if
        // the player's box time is longer); +Time for long notes adds to that as for every box.
        std::string Fields(const std::string& a_text, const std::string& a_where, bool a_test)
        {
            const int secs = std::max(20, Settings::Get().boxSeconds);
            (void)a_test;
            const char* head = "QSNO · Notice";
            const char* tag = "";
            return std::format(R"("kind":"notice","head":{},"quest":{},"line":{},"where":"","more":0,"key":"","secs":{}{})",
                Quests::JsonString(head), Quests::JsonString(a_text), Quests::JsonString(a_where), secs, tag);
        }

        bool Show(const Pending& a_n)
        {
            if (!Overlay::Toast(Fields(a_n.text, a_n.where, false))) {
                logger::warn("Update notice '{}': the page cannot show boxes now; tried again when the page has loaded (Magelight UI) or at the next game load.", a_n.id);
                return false;
            }
            Settings::MarkNoticeShown(a_n.id);
            logger::info("Update notice '{}' shown (once; remembered in the [Update notices] section of the settings file): {} | {}",
                a_n.id, a_n.text, a_n.where);
            return true;
        }

        void Flush()
        {
            std::erase_if(g_pending, [](const Pending& n) { return Settings::NoticeShown(n.id) || Show(n); });
        }

        // ---- 1.7.0-test10: notices from other mods (QSNO_ShowNotice) ----
        constexpr std::size_t kMaxSender = 40;   // characters, not bytes
        constexpr std::size_t kMaxText = 300;
        constexpr std::size_t kMaxWhere = 150;
        constexpr std::size_t kMaxRead = 8192;   // bytes read from a caller's string at most
        constexpr std::size_t kMaxActive = 20;   // up or waiting at once; a mod in a loop cannot pile up boxes without end

        struct Active
        {
            std::uint64_t id;
            std::string   sender;
            std::string   text;
            bool          pushed;  // handed to the box stack (main thread did its part)
            std::uint32_t again;   // the same notice asked for again meanwhile
        };
        std::mutex            g_modLock;  // g_active, g_lastRefusal, the counters
        std::vector<Active>   g_active;
        std::uint64_t         g_modSeq = 0;
        std::string           g_lastRefusal;
        std::uint64_t         g_taken = 0, g_same = 0, g_refused = 0;
        std::string           g_lastAnswer = "none";
        std::atomic<bool>     g_inGame{ false };  // a game is loaded (false again at the main menu)

        // One line of clean UTF-8: control characters and runs of spaces become one space, the ends are trimmed, a byte
        // that is not UTF-8 becomes "?", and a text over a_max characters ends in "..." (never in half a character).
        std::string CleanText(const char* a_in, std::size_t a_max)
        {
            if (!a_in) {
                return {};
            }
            const std::string_view in(a_in, strnlen(a_in, kMaxRead));
            std::string            out;
            std::vector<std::size_t> starts;  // where each kept character begins in out
            bool space = false;
            for (std::size_t i = 0; i < in.size() && starts.size() <= a_max;) {
                const auto  c = static_cast<unsigned char>(in[i]);
                std::size_t len = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
                bool        good = len != 0 && i + len <= in.size();
                for (std::size_t k = 1; good && k < len; ++k) {
                    good = (static_cast<unsigned char>(in[i + k]) & 0xC0) == 0x80;
                }
                if (good && len >= 3) {  // too long a form, a surrogate, or above U+10FFFF
                    const auto c2 = static_cast<unsigned char>(in[i + 1]);
                    good = !((c == 0xE0 && c2 < 0xA0) || (c == 0xED && c2 > 0x9F) || (c == 0xF0 && c2 < 0x90) || (c == 0xF4 && c2 > 0x8F));
                }
                if (!good) {
                    len = 1;
                }
                if (good && len == 1 && (c <= 0x20 || c == 0x7F)) {
                    space = !out.empty();
                    ++i;
                    continue;
                }
                if (space) {
                    starts.push_back(out.size());
                    out += ' ';
                    space = false;
                }
                starts.push_back(out.size());
                if (good) {
                    out.append(in.substr(i, len));
                } else {
                    out += '?';
                }
                i += len;
            }
            if (starts.size() > a_max) {
                out.resize(starts[a_max - 3]);
                while (!out.empty() && out.back() == ' ') {
                    out.pop_back();
                }
                out += "...";
            }
            return out;
        }

        // Says no. One log line per reason in a row (a mod may ask every frame). g_modLock is held.
        bool Refuse(const std::string& a_sender, const char* a_why)
        {
            ++g_refused;
            g_lastAnswer = std::string("refused:") + a_why;
            if (auto key = a_sender + "|" + a_why; key != g_lastRefusal) {
                g_lastRefusal = std::move(key);
                logger::info("Notice from '{}' not taken: {}.", a_sender, a_why);
            }
            return false;
        }

        void Drop(std::vector<Active>::iterator a_it)
        {
            if (a_it->again) {
                logger::info("Notice from '{}': asked for {} more time(s) while its box was up or waiting; no second box.", a_it->sender,
                    a_it->again);
            }
            g_active.erase(a_it);
        }

        bool Take(const char* a_sender, const char* a_text, const char* a_where)
        {
            auto       sender = CleanText(a_sender, kMaxSender);
            const auto text = CleanText(a_text, kMaxText);
            const auto where = CleanText(a_where, kMaxWhere);
            if (sender.empty()) {
                sender = "Another mod";
            }
            std::scoped_lock lock(g_modLock);
            if (text.empty()) {
                return Refuse(sender, "the text is empty");
            }
            if (!g_inGame.load()) {
                return Refuse(sender, "no game is loaded");
            }
            const auto* task = SKSE::GetTaskInterface();
            if (!Boxes::Ready() || !task) {
                return Refuse(sender, "the page is not ready");
            }
            if (const auto it = std::ranges::find_if(g_active, [&](const Active& a) { return a.sender == sender && a.text == text; });
                it != g_active.end()) {
                ++it->again;
                ++g_same;
                g_lastAnswer = "same";
                return true;
            }
            if (g_active.size() >= kMaxActive) {
                return Refuse(sender, "too many notices are up or waiting");
            }
            const auto id = ++g_modSeq;
            // "merge":0 (after the stack's own "merge") and "ext": the page never counts it into another box, never folds it
            // away, and says when it has left the screen.
            g_active.push_back({ id, sender, text, false, 0 });
            try {
                task->AddTask([id, sender, text, where] {
                    const auto fields = std::format(
                        R"("kind":"notice","head":{},"quest":{},"line":{},"where":"","more":0,"key":"","secs":{},"merge":0,"ext":{})",
                        Quests::JsonString(sender), Quests::JsonString(text), Quests::JsonString(where), std::max(20, Settings::Get().boxSeconds), id);
                    const bool       ok = Overlay::Toast(fields);
                    std::scoped_lock inner(g_modLock);
                    const auto       at = std::ranges::find(g_active, id, &Active::id);
                    if (ok) {
                        if (at != g_active.end()) {
                            at->pushed = true;
                        }
                        logger::info("Notice from '{}' (#{}): {} | {}", sender, id, text, where);
                    } else {  // the page was ready a moment ago: only Magelight UI failing right then gets here
                        if (at != g_active.end()) {
                            g_active.erase(at);
                        }
                        logger::error("Notice from '{}' (#{}) could NOT be shown, the page is gone: {} | {}", sender, id, text, where);
                    }
                });
            } catch (...) {
                g_active.pop_back();
                return Refuse(sender, "out of memory");
            }
            ++g_taken;
            g_lastAnswer = "taken";
            g_lastRefusal.clear();
            return true;
        }
    }

    void Queue(const std::string& a_id, const std::string& a_text, const std::string& a_where)
    {
        if (a_id.empty() || Settings::NoticeShown(a_id)) {
            logger::info("Update notice '{}': already shown once; not again.", a_id);
            return;
        }
        if (std::ranges::any_of(g_pending, [&](const Pending& n) { return n.id == a_id; })) {
            return;
        }
        g_pending.push_back({ a_id, a_text, a_where });
        if (g_gameLoaded) {
            Flush();
        } else {
            logger::info("Update notice '{}' waits for the game to load.", a_id);
        }
    }

    bool ShowFromMod(const char* a_sender, const char* a_text, const char* a_where) noexcept
    {
        try {
            return Take(a_sender, a_text, a_where);
        } catch (...) {
            return false;
        }
    }

    void OnMainMenu() noexcept { g_inGame = false; }
    void OnInGame() noexcept { g_inGame = true; }

    void OnBoxGone(std::uint64_t a_id)
    {
        std::scoped_lock lock(g_modLock);
        if (const auto it = std::ranges::find(g_active, a_id, &Active::id); it != g_active.end()) {
            Drop(it);
        }
    }

    // Safety net (a "gone" message that never came must not make the same notice count as "still up" for ever): the page
    // has nothing left, so every notice that is not waiting in the plugin has been shown.
    void OnPageIdle()
    {
        std::scoped_lock lock(g_modLock);
        for (auto it = g_active.begin(); it != g_active.end();) {
            if (it->pushed && !Boxes::Holds(std::format(R"("merge":0,"ext":{})", it->id))) {
                it = g_active.erase(it);
            } else {
                ++it;
            }
        }
    }

    void OnGameLoaded()
    {
        g_gameLoaded = true;
        for (const auto& c : kChangeNotices) {
            if (c.id && !Settings::NoticeShown(c.id)) {
                Queue(c.id, c.text, c.where ? c.where : "");
            }
        }
        Flush();
    }

    void OnPageReady()
    {
        if (g_gameLoaded) {
            Flush();
        }
    }

}

// The export for other mods. Its name and signature are a contract: never change them, add a new export instead.
extern "C" __declspec(dllexport) bool QSNO_ShowNotice(const char* a_sender, const char* a_text, const char* a_where) noexcept
{
    return QSO::Notices::ShowFromMod(a_sender, a_text, a_where);
}

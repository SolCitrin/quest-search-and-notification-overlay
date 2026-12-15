#include "ItemHighlight.h"

#include "InputHook.h"
#include "Look.h"
#include "LootColour.h"
#include "Overlay.h"
#include "Pins.h"
#include "QuestReader.h"
#include "QuickLootAPI.h"  // QuickLoot IE API v2.1 (MIT, see its header)
#include "Ready.h"
#include "Settings.h"

#include <array>
#include <chrono>
#include <cmath>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <unordered_set>

// 1.7.0 item highlight: see ItemHighlight.h. The SkyUI pattern (wrap a row function on the menu's own prototype when the
// menu opens, keep and call the original first, redraw or clear our clip on every call because SkyUI reuses rows while
// scrolling) follows Completionist NG's ItemMarks (GPL-3.0+); the code here is QSNO's own.
namespace QSO::ItemHighlight
{
    namespace
    {
        constexpr const char* kOriginal = "_qsoSetEntry";  // the prototype's own setEntry, kept here
        constexpr const char* kMark = "_qsoMark";          // our clip inside a row
        constexpr const char* kPulse = "_qsoPulse";        // the pulsing glow, a clip inside kMark
        constexpr const char* kPulseLook = "_qsoLook";     // what is drawn in it (it is drawn again only when that changes)
        constexpr const char* kMenus[] = { "InventoryMenu", "ContainerMenu", "BarterMenu", "GiftMenu" };
        constexpr const char* kKeyMenus[] = { "InventoryMenu", "ContainerMenu", "BarterMenu" };  // the open key works here
        constexpr const char* kItemList = "_root.Menu_mc.inventoryLists.itemList";

        // 1.7.0-test10: the button hint in SkyUI's bottom bar.
        constexpr const char* kBar = "_root.Menu_mc.navPanel";                                  // skyui.components.ButtonPanel
        constexpr const char* kBarClass = "_global.skyui.components.ButtonPanel.prototype";
        constexpr const char* kBarOriginal = "_qsoUpdateButtons";  // that prototype's own updateButtons, kept here
        constexpr const char* kBarOurs = "_qsoBar";                // set on the menu's own bar (other panels are left alone)
        constexpr const char* kHintWatch = "_qsoHintWatch";        // our empty clip in the menu; its onEnterFrame looks after the hint
        constexpr const char* kHintCode = "_qsoCode";              // on the hint's button: the key code its icon shows
        constexpr const char* kHintText = "Open Quests";
        constexpr int         kBarTries = 120;                     // frames to wait for the bar of a menu that is still loading

        // The bar, in the row's own units (a SkyUI row is about 530 x 24).
        constexpr double kBarWidth = 3.0;
        // READY (you carry enough): still and dim, exactly as in test8 (user 2026-12-11: "I like it the way it is").
        constexpr double kGlowStep = 3.0;                               // the glow: soft strips to the right of the bar
        constexpr double kGlow[] = { 46.0, 32.0, 21.0, 12.0, 6.0 };     // their opacity in percent
        constexpr double kReadyDim = 0.45;                              // READY: everything at this share of its strength

        // 1.7.0-test9: you still need more: a glow that pulses (2.4 s, like the tabs' qso-glow in overlay.css). Width in
        // row units, opacity in percent at the bar (it fades out to the right).
        struct Glow
        {
            double width;
            double alpha;
        };
        constexpr Glow   kPulseWatched{ 130.0, 78.0 };    // tracked or pinned
        constexpr Glow   kPulseOther{ 45.0, 46.0 };       // the rest
        constexpr Glow   kPulseWatchedTop{ 60.0, 55.0 };  // the same two when the mark can only be drawn over the text
        constexpr Glow   kPulseOtherTop{ 24.0, 40.0 };
        constexpr double kPulseStrip = 5.0;
        constexpr double kPulseSeconds = 2.4;
        constexpr double kPulseLow = 30.0, kPulseHigh = 100.0;  // the glow clip's _alpha over one pulse

        // Each colour preset's FRAME colour (view/boxes.js PRESETS: `line`, else the accent), by preset id. The menus can
        // open before the page has sent anything, so the plugin keeps its own copy.
        // tools/check_highlight_colours.js compares this table with boxes.js.
        constexpr std::uint32_t kFrameColours[] = {
            0xC9A961, 0xD9A877, 0xF1EBE3, 0x45FF7D, 0xFF9D2E, 0xBCB07E, 0xD9D9D9, 0xFF4D55, 0x93AB7C, 0xBDB6E2,  // 0-9
            0xD3A27A, 0xC3C7CD, 0xFF4A78, 0xECEBE6, 0xE3956D, 0x8FD8C8, 0xEC6431, 0xA2D4EA, 0xF28C30, 0xFF7B69,  // 10-19
            0x52C2B1, 0xF2AA35, 0xABD1E8, 0xD6B44A, 0xEFE5D2, 0xC22F3D, 0xCFA93D, 0xFFD60A, 0x56B4E9             // 20-28
        };

        struct Want
        {
            std::string                item;
            std::string                quest;   // the names, joined with " + "
            std::vector<std::uint32_t> quests;  // every quest (not hidden in QSNO) that asks for the item
            bool                       glow = false;   // one of them is tracked or pinned
            bool                       ready = true;   // you carry enough for each of them (Ready::WantedItem::ready)
            int                        need = 0;       // the highest number one of them asks for; 0 = not known
            int                        have = 0;
        };
        struct Look
        {
            bool glow = false;
            bool ready = false;
        };

        std::mutex                              g_lock;  // g_wanted: QuickLoot's callbacks may come from its own code paths
        std::unordered_map<std::uint32_t, Want> g_wanted;

        // Per SkyUI menu open (UI tasks and SkyUI's own row calls).
        std::string                       g_menu;
        std::size_t                       g_rowCalls = 0;
        std::size_t                       g_rowMarks = 0;
        std::size_t                       g_rowsNoForm = 0;
        std::size_t                       g_rowsFlagged = 0;
        std::unordered_set<std::uint32_t> g_marked;
        bool                              g_under = false;  // the last mark sits under its row's icons and text

        // 1.7.0-test9: the row under the cursor, from SkyUI's row updates (the menu's thread); read by the input thread.
        std::atomic<std::uint32_t> g_cursorForm{ 0 };    // its base form, 0 = none
        std::atomic<bool>          g_cursorMarked{ false };

        // The button hint (the menu's thread; atomics only because tests read them).
        enum BarState : int
        {
            kBarNone = 0,   // no item menu since the game started, or still looking
            kBarFound = 1,
            kBarUnusable = 2
        };
        std::atomic<int>           g_bar{ kBarNone };
        std::atomic<std::uint32_t> g_hint{ 0 };  // the key code the bar shows now, 0 = no hint
        std::atomic<std::uint32_t> g_hintShows{ 0 };
        int                        g_barTries = 0;
        bool                       g_barWrapped = false;  // this movie tells us when it rebuilds its bar

        // Per QuickLoot popup. Never both ways at once.
        enum LootPath : int
        {
            kLootNone = 0,         // QuickLoot IE is not installed
            kLootApi = 1,          // 4.1 or newer: its API v2.1 colours the names
            kLootWindow = 2,       // older: we colour them in the popup's own movie
            kLootUnsupported = 3   // older, and its popup is not the one we know
        };
        constexpr const char* kLootPathNames[] = { "none", "api", "window", "unsupported" };
        std::atomic<int>         g_lootPath{ kLootNone };
        std::string              g_lootVersion;       // "3.4.0"
        std::atomic<bool>        g_qlReady{ false };  // the API is there
        std::atomic<bool>        g_qlOpen{ false };
        std::atomic<std::size_t> g_qlWanted{ 0 };

        // 1.9.0: a look at a container reads the quests again only when something changed since the last read (about 3 ms on
        // a big list). kSettle: a quest's script shows its objectives a moment after the stage event, so the list counts as
        // changed for that long. kMaxAge: what sends no event (an objective shown without a stage, a count in a global).
        constexpr std::uint64_t    kSettle = 5000, kMaxAge = 30000;  // ms
        std::atomic<std::uint64_t> g_changedAt{ 0 }, g_readAt{ 0 };  // GetTickCount64, 0 = never

        bool ListIsOld()
        {
            const auto now = GetTickCount64(), read = g_readAt.load(), changed = g_changedAt.load();
            const bool old = read == 0 || now - read > kMaxAge || (changed != 0 && changed + kSettle >= read);
            return old;
        }

        bool InMenus() { return Settings::ItemHighlightMode() >= 1; }
        bool InQuickLoot() { return Settings::ItemHighlightMode() >= 2; }

        std::uint32_t FrameColour()
        {
            if (QSO::Look::OwnColours()) {
                return QSO::Look::Mark();  // 1.8.0
            }
            const auto id = static_cast<std::size_t>(std::max(0, Settings::Get().theme));
            return kFrameColours[id < std::size(kFrameColours) ? id : 0];
        }

        // QuickLoot IE only takes a text colour: darker once you carry enough, gold where the preset is nearly white.
        std::uint32_t LootTextColour(bool a_enough) { return LootColour::Of(FrameColour(), a_enough); }

        // ---- copies the game protects as quest items (an alias with "Quest Object") ----
        // ExtraDataList::HasQuestObjectAlias, looked up once without REL::ID (that one ends the game on a missing ID).
        constexpr std::uint64_t kQuestObjectID = 12052;
        using HasQuestObject = bool (*)(RE::ExtraDataList*);
        HasQuestObject g_hasQuestObject = nullptr;

        void ResolveQuestObject()
        {
            const REL::Offset2ID ids;
            for (const auto& m : ids) {
                if (m.id == kQuestObjectID && m.offset != 0) {
                    g_hasQuestObject = reinterpret_cast<HasQuestObject>(REL::Module::get().base() + static_cast<std::uintptr_t>(m.offset));
                    return;
                }
            }
            logger::warn("Item highlight: Address Library ID {} is missing on this game version: items the game protects as quest "
                         "items are marked too.", kQuestObjectID);
        }

        // No objects with destructors in here (SEH).
        bool AskQuestObject(RE::ExtraDataList* a_extra)
        {
            __try {
                return g_hasQuestObject(a_extra);
            } __except (1) {
                return false;
            }
        }

        // True = the game treats this entry as a quest item.
        bool IsProtected(RE::InventoryEntryData* a_entry)
        {
            if (!g_hasQuestObject || !a_entry || !a_entry->extraLists) {
                return false;
            }
            for (auto* extra : *a_entry->extraLists) {
                if (extra && AskQuestObject(extra)) {
                    return true;
                }
            }
            return false;
        }

        // The game's own entry behind row a_index of an item menu's list; null when the row and the list do not agree.
        RE::InventoryEntryData* EntryAt(RE::ItemList* a_list, std::uint32_t a_index, std::uint32_t a_form)
        {
            __try {
                if (!a_list || a_list->updatePending || a_index >= a_list->items.size()) {
                    return nullptr;
                }
                const auto item = a_list->items[a_index];
                const auto entry = item ? item->data.objDesc : nullptr;
                return entry && entry->object && entry->object->formID == a_form ? entry : nullptr;
            } __except (1) {
                return nullptr;
            }
        }

        RE::ItemList* ListOf(const std::string& a_menu)
        {
            const auto ui = RE::UI::GetSingleton();
            if (!ui) {
                return nullptr;
            }
            if (a_menu == RE::InventoryMenu::MENU_NAME) {
                const auto m = ui->GetMenu<RE::InventoryMenu>();
                return m ? m->GetRuntimeData().itemList : nullptr;
            }
            if (a_menu == RE::ContainerMenu::MENU_NAME) {
                const auto m = ui->GetMenu<RE::ContainerMenu>();
                return m ? m->GetRuntimeData().itemList : nullptr;
            }
            if (a_menu == RE::BarterMenu::MENU_NAME) {
                const auto m = ui->GetMenu<RE::BarterMenu>();
                return m ? m->GetRuntimeData().itemList : nullptr;
            }
            if (a_menu == RE::GiftMenu::MENU_NAME) {
                const auto m = ui->GetMenu<RE::GiftMenu>();
                return m ? m->GetRuntimeData().itemList : nullptr;
            }
            return nullptr;
        }

        std::string Hex(std::uint32_t a_id) { return std::format("{:08X}", a_id); }

        // Main thread. Rebuilds g_wanted from the quest list; true if anything a mark shows changed.
        bool RefreshWanted(const char* a_why, bool a_log)
        {
            const auto start = std::chrono::steady_clock::now();
            const auto readAt = GetTickCount64();
            auto       snap = Quests::Read(true);
            if (!snap.playerListValid) {
                logger::warn("Item highlight: quest list not readable ({}); wanted list kept.", snap.problem);
                return false;
            }
            g_readAt = readAt;
            Ready::Mark(snap, false);  // a quiet Read leaves this out
            const auto  list = Ready::Wanted(snap);
            std::size_t hidden = 0;
            std::unordered_map<std::uint32_t, Want> next;
            std::unordered_set<std::uint32_t>       quests;
            for (const auto& w : list) {
                if (Pins::IsHidden(w.quest)) {  // user 2026-12-11: an item only hidden quests want is not marked
                    ++hidden;
                    continue;
                }
                quests.insert(w.quest);
                auto& slot = next[w.form];
                if (slot.item.empty()) {
                    slot.item = w.itemName;
                }
                if (std::ranges::find(slot.quests, w.quest) == slot.quests.end()) {
                    slot.quests.push_back(w.quest);
                    slot.quest += (slot.quest.empty() ? "" : " + ") + w.questName;
                }
                slot.glow = slot.glow || w.tracked || Pins::IsPinned(w.quest);
                slot.ready = slot.ready && w.ready;
                if (w.known && w.need > slot.need) {
                    slot.need = w.need;
                    slot.have = w.have;
                }
            }
            const std::size_t distinct = next.size();
            const auto        glowing = std::ranges::count_if(next, [](const auto& kv) { return kv.second.glow; });
            const auto        ready = std::ranges::count_if(next, [](const auto& kv) { return kv.second.ready; });
            bool              changed = false;
            {
                std::scoped_lock l{ g_lock };
                changed = next.size() != g_wanted.size() || std::ranges::any_of(next, [](const auto& kv) {
                    const auto it = g_wanted.find(kv.first);
                    return it == g_wanted.end() || it->second.glow != kv.second.glow || it->second.ready != kv.second.ready;
                });
                g_wanted = std::move(next);
            }
            if (a_log) {
                const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
                logger::info("Item highlight: wanted list ({}): {} item(s) from {} quest(s), {} glowing, {} ready{}; {:.1f} ms.", a_why,
                    distinct, quests.size(), glowing, ready,
                    hidden ? std::format(", {} left out (quest hidden in QSNO)", hidden) : std::string(), ms);
            }
            return changed;
        }

        bool Find(std::uint32_t a_form, Look& a_look, std::string* a_text = nullptr)
        {
            std::scoped_lock l{ g_lock };
            const auto       it = g_wanted.find(a_form);
            if (it == g_wanted.end()) {
                return false;
            }
            a_look = { it->second.glow, it->second.ready };
            if (a_text) {
                *a_text = std::format("'{}' ({}) for '{}'{}{}", it->second.item, Hex(a_form), it->second.quest, a_look.glow ? ", tracked or pinned" : "",
                    a_look.ready ? ", still and dim (ready)" : ", pulsing");
            }
            return true;
        }

        double Number(const RE::GFxValue& a_obj, const char* a_member, double a_default = 0.0)
        {
            RE::GFxValue v;
            return a_obj.GetMember(a_member, &v) && v.IsNumber() ? v.GetNumber() : a_default;
        }

        void Strip(RE::GFxValue& a_clip, double a_x, double a_y, double a_w, double a_h, std::uint32_t a_rgb, double a_alpha)
        {
            const auto p = [&](const char* a_fn, double a_px, double a_py) {
                a_clip.Invoke(a_fn, std::array<RE::GFxValue, 2>{ RE::GFxValue(a_px), RE::GFxValue(a_py) });
            };
            a_clip.Invoke("beginFill", std::array<RE::GFxValue, 2>{ RE::GFxValue(static_cast<double>(a_rgb)), RE::GFxValue(a_alpha) });
            p("moveTo", a_x, a_y);
            p("lineTo", a_x + a_w, a_y);
            p("lineTo", a_x + a_w, a_y + a_h);
            p("lineTo", a_x, a_y + a_h);
            p("lineTo", a_x, a_y);
            a_clip.Invoke("endFill");
        }

        // ---- 1.7.0-test9: the pulse ----
        // The glow clip's own onEnterFrame: the menu's movie calls it once a frame while the row shows one, and it only
        // sets the clip's opacity from the clock (every glow in step). Gone with the clip: a reused row, the setting Off
        // or the menu closing ends it. No timer, no script looking for work.
        class PulseFrame final : public RE::GFxFunctionHandler
        {
        public:
            void Call(Params& a_params) override
            {
                if (!a_params.thisPtr) {
                    return;
                }
                const double s = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
                const double wave = 0.5 - 0.5 * std::cos(std::fmod(s, kPulseSeconds) / kPulseSeconds * 6.283185307179586);
                a_params.thisPtr->SetMember("_alpha", RE::GFxValue(kPulseLow + (kPulseHigh - kPulseLow) * wave));
            }
        };
        PulseFrame g_pulseFrame;

        void EndPulse(RE::GFxValue& a_mark)
        {
            RE::GFxValue glow;
            if (a_mark.GetMember(kPulse, &glow) && glow.IsDisplayObject()) {
                glow.Invoke("removeMovieClip");
            }
        }

        void ShowPulse(RE::GFxMovie* a_movie, RE::GFxValue& a_mark, bool a_watched, bool a_under, double a_x, double a_y, double a_h, std::uint32_t a_rgb)
        {
            RE::GFxValue glow;
            const double look = static_cast<double>(a_rgb) + (a_watched ? 16777216.0 : 0.0) + (a_under ? 33554432.0 : 0.0);
            if (a_mark.GetMember(kPulse, &glow) && glow.IsDisplayObject()) {
                if (Number(glow, kPulseLook, -1.0) == look) {
                    return;  // SkyUI updates a row often; the same glow simply goes on
                }
                glow.Invoke("clear");
            } else {
                if (!a_movie || !a_mark.Invoke("createEmptyMovieClip", &glow, std::array<RE::GFxValue, 2>{ RE::GFxValue(kPulse), RE::GFxValue(1.0) }) ||
                    !glow.IsDisplayObject()) {
                    return;
                }
                RE::GFxValue frame;
                a_movie->CreateFunction(&frame, &g_pulseFrame);
                glow.SetMember("onEnterFrame", frame);
            }
            const Glow& g = a_under ? (a_watched ? kPulseWatched : kPulseOther) : (a_watched ? kPulseWatchedTop : kPulseOtherTop);
            for (double at = 0.0; at < g.width; at += kPulseStrip) {
                const double left = 1.0 - (at + kPulseStrip / 2.0) / g.width;
                Strip(glow, a_x + at, a_y, kPulseStrip, a_h, a_rgb, g.alpha * left * left);
            }
            glow.SetMember(kPulseLook, RE::GFxValue(look));
        }

        // ---- 1.7.0-test9: marks under the row's icons and text ----
        // In SkyUI's item row (ItemsListEntry; Norden UI's is the same) the selection bar sits at timeline depth 1, the
        // texts and icons from depth 3 (textField0) up: depth 2 is free. Returns that free depth, or nothing when the row is
        // built differently (then the mark goes on top, as in test8).
        std::optional<double> FreeDepthUnderText(RE::GFxValue& a_row, double& a_text)
        {
            RE::GFxValue text, depth, there;
            if (!a_row.GetMember("textField0", &text) || !text.IsDisplayObject() || !text.Invoke("getDepth", &depth) || !depth.IsNumber()) {
                return std::nullopt;
            }
            a_text = depth.GetNumber();
            const double want = a_text - 1.0;
            if (want < -16384.0) {
                return std::nullopt;
            }
            if (a_row.Invoke("getInstanceAtDepth", &there, std::array<RE::GFxValue, 1>{ RE::GFxValue(want) }) && !there.IsUndefined() && !there.IsNull()) {
                return std::nullopt;  // taken
            }
            return want;
        }

        bool MakeMark(RE::GFxValue& a_row, RE::GFxValue& a_mark)
        {
            double     text = 0.0;
            const auto under = FreeDepthUnderText(a_row, text);
            if (under && a_row.Invoke("createEmptyMovieClip", &a_mark, std::array<RE::GFxValue, 2>{ RE::GFxValue(kMark), RE::GFxValue(*under) }) &&
                a_mark.IsDisplayObject()) {
                RE::GFxValue at;
                const bool   ok = a_mark.Invoke("getDepth", &at) && at.IsNumber() && at.GetNumber() < text;
                a_mark.SetMember("_qsoUnder", RE::GFxValue(ok));
                return true;
            }
            RE::GFxValue depth;
            a_row.Invoke("getNextHighestDepth", &depth);
            if (!a_row.Invoke("createEmptyMovieClip", &a_mark, std::array<RE::GFxValue, 2>{ RE::GFxValue(kMark), depth }) || !a_mark.IsDisplayObject()) {
                return false;
            }
            a_mark.SetMember("_qsoUnder", RE::GFxValue(false));
            static bool told = false;
            if (!std::exchange(told, true)) {
                logger::info("Item highlight: this menu's rows have no free place under their text; the marks are drawn over it.");
            }
            return true;
        }

        // The game itself protects this row's item (the row object's itemIndex is its place in the game's own item list).
        bool IsProtectedRow(const RE::GFxValue& a_entry, std::uint32_t a_form)
        {
            const auto index = Number(a_entry, "itemIndex", -1.0);
            return index >= 0.0 && IsProtected(EntryAt(ListOf(g_menu), static_cast<std::uint32_t>(index), a_form));
        }

        // Remembers the row under the cursor of the menu's item list.
        void NoteCursorIn(const RE::GFxValue& a_list)
        {
            std::uint32_t form = 0;
            bool          marked = false;
            RE::GFxValue  entry;
            if (InMenus() && a_list.IsObject() && a_list.GetMember("selectedEntry", &entry) && entry.IsObject()) {
                form = static_cast<std::uint32_t>(Number(entry, "formId"));
                Look look;
                marked = form && Find(form, look) && !IsProtectedRow(entry, form);
            }
            if (g_cursorForm.load() == form && g_cursorMarked.load() == marked) {
                return;  // the input thread reads these: no moment of "nothing" in between
            }
            g_cursorMarked = false;  // never a new form with the old answer
            g_cursorForm = form;
            g_cursorMarked = marked;
        }

        // 1.7.0-test9: every row update carries the list's state.
        void NoteCursor(const RE::GFxValue& a_state)
        {
            RE::GFxValue list;
            if (a_state.IsObject() && a_state.GetMember("list", &list)) {
                NoteCursorIn(list);
            } else {
                NoteCursorIn(RE::GFxValue());
            }
        }

        void ForgetCursor()
        {
            g_cursorMarked = false;
            g_cursorForm = 0;
        }

        // ---- 1.7.0-test10: the button hint in the menu's own bottom bar ----
        // SkyUI's item menus (Norden UI's are the same code) rebuild their bar whenever the selection changes: clearButtons,
        // addButton for each, updateButtons, which lays the buttons out. Ours goes through the same three calls, after the
        // menu's own: added just before the bar lays itself out, so every other button keeps its place and its look. The
        // bar has 6 places and the menus use at most 5 of them on a selected item; a full bar gets no hint.
        // Everything here runs on the menu's thread, inside its movie, and keeps no reference to it.

        // The key code the hint should show now, 0 = no hint: only while the open key really opens the list.
        std::uint32_t WantedHint(RE::GFxMovie* a_movie)
        {
            if (!InMenus() || !g_cursorMarked.load() || InputHook::ListKeyBlocked()) {
                return 0;
            }
            RE::GFxValue list, off, platform;
            if (!a_movie->GetVariable(&list, kItemList) || !list.IsObject()) {
                return 0;
            }
            if (list.GetMember("disableInput", &off) && off.IsBool() && off.GetBool()) {
                return 0;  // SkyUI asks for an amount, or which soul gem: the key waits too (OpenList)
            }
            NoteCursorIn(list);  // an empty list sends no row updates
            if (!g_cursorMarked.load()) {
                return 0;
            }
            const bool pad = a_movie->GetVariable(&platform, "_root.Menu_mc._platform") && platform.IsNumber() && platform.GetNumber() != 0.0;
            return InputHook::ListKeyIcon(pad);
        }

        // Our button in the bar, if it is there: its place and the key code it shows.
        bool FindHint(const RE::GFxValue& a_buttons, int a_count, RE::GFxValue& a_button, int& a_at)
        {
            for (int i = std::min(a_count, static_cast<int>(a_buttons.GetArraySize())) - 1; i >= 0; --i) {
                RE::GFxValue label, visible;
                if (a_buttons.GetElement(static_cast<std::uint32_t>(i), &a_button) && a_button.IsDisplayObject() && a_button.GetMember("_label", &label) &&
                    label.IsString() && std::string_view(label.GetString()) == kHintText && a_button.GetMember("_visible", &visible) &&
                    visible.IsBool() && visible.GetBool()) {
                    a_at = i;
                    return true;
                }
            }
            return false;
        }

        RE::GFxValue HintData(RE::GFxMovie* a_movie, const char* a_text, std::uint32_t a_code)
        {
            RE::GFxValue data, controls;
            a_movie->CreateObject(&data);
            a_movie->CreateObject(&controls);
            controls.SetMember("keyCode", RE::GFxValue(static_cast<double>(a_code)));
            data.SetMember("text", RE::GFxValue(a_text));
            data.SetMember("controls", controls);
            return data;
        }

        // Puts the hint in, changes its key or takes it out. True = the bar must lay itself out again.
        bool SyncHint(RE::GFxMovie* a_movie, RE::GFxValue& a_bar, std::uint32_t a_want)
        {
            RE::GFxValue buttons;
            if (!a_bar.GetMember("buttons", &buttons) || !buttons.IsArray()) {
                return false;
            }
            const int    count = static_cast<int>(Number(a_bar, "_buttonCount"));
            int          at = -1;
            RE::GFxValue button;
            const bool   there = FindHint(buttons, count, button, at);
            if (there && a_want != 0) {
                g_hint = a_want;
                if (static_cast<std::uint32_t>(Number(button, kHintCode)) == a_want) {
                    return false;
                }
                button.Invoke("setButtonData", std::array<RE::GFxValue, 1>{ HintData(a_movie, kHintText, a_want) });
                button.SetMember(kHintCode, RE::GFxValue(static_cast<double>(a_want)));
                return true;
            }
            if (there) {
                button.Invoke("setButtonData", std::array<RE::GFxValue, 1>{ HintData(a_movie, "", 0) });
                button.SetMember("_visible", RE::GFxValue(false));
                if (at == count - 1) {
                    a_bar.SetMember("_buttonCount", RE::GFxValue(static_cast<double>(at)));
                }
                g_hint = 0;
                return true;
            }
            g_hint = 0;
            if (a_want == 0 || count <= 0) {
                return false;  // (an empty bar: the menu is still opening, or hides its buttons)
            }
            if (count >= static_cast<int>(buttons.GetArraySize())) {
                static bool told = false;
                if (!std::exchange(told, true)) {
                    logger::info("Item highlight: the button bar of {} is full ({} buttons); no \"{}\" hint there.", g_menu, count, kHintText);
                }
                return false;
            }
            if (!a_bar.Invoke("addButton", &button, std::array<RE::GFxValue, 1>{ HintData(a_movie, kHintText, a_want) }) || !button.IsDisplayObject()) {
                return false;
            }
            button.SetMember(kHintCode, RE::GFxValue(static_cast<double>(a_want)));
            g_hint = a_want;
            ++g_hintShows;
            return true;
        }

        // The bar lays its buttons out (the menu has just rebuilt it): ours goes in or out first.
        class UpdateButtons final : public RE::GFxFunctionHandler
        {
        public:
            void Call(Params& a_params) override
            {
                if (!a_params.thisPtr) {
                    return;
                }
                RE::GFxValue ours;
                if (a_params.movie && a_params.thisPtr->GetMember(kBarOurs, &ours) && ours.IsBool() && ours.GetBool()) {
                    SyncHint(a_params.movie, *a_params.thisPtr, WantedHint(a_params.movie));
                }
                a_params.thisPtr->Invoke(kBarOriginal, a_params.retVal, a_params.args, a_params.argCount);
            }
        };
        UpdateButtons g_updateButtons;

        // Finds the bar once per movie and wraps its class's updateButtons (the same way as the rows' setEntry). Without the
        // wrap the frame check below still keeps the hint right, one frame later.
        void FindBar(RE::GFxMovie* a_movie)
        {
            RE::GFxValue bar, buttons, proto;
            if (!a_movie->GetVariable(&bar, kBar) || !bar.IsDisplayObject() || !bar.GetMember("buttons", &buttons) || !buttons.IsArray() ||
                buttons.GetArraySize() == 0) {
                if (--g_barTries <= 0) {
                    g_bar = kBarUnusable;
                    static bool told = false;
                    if (!std::exchange(told, true)) {
                        logger::info("Item highlight: {} has no SkyUI button bar; the \"{}\" hint is not shown (the key works all the same).", g_menu,
                            kHintText);
                    }
                }
                return;
            }
            bar.SetMember(kBarOurs, RE::GFxValue(true));
            g_barWrapped = false;
            if (a_movie->GetVariable(&proto, kBarClass) && proto.IsObject()) {
                RE::GFxValue original;
                if (proto.GetMember(kBarOriginal, &original) && !original.IsUndefined()) {
                    g_barWrapped = true;
                } else if (proto.GetMember("updateButtons", &original) && !original.IsUndefined()) {
                    RE::GFxValue fn;
                    a_movie->CreateFunction(&fn, &g_updateButtons);
                    proto.SetMember(kBarOriginal, original);
                    proto.SetMember("updateButtons", fn);
                    g_barWrapped = true;
                }
            }
            g_bar = kBarFound;
        }

        // Once a frame while an item menu is open. Most things that end a hint never touch the bar: the amount box, SkyUI's
        // search, another window on top, a changed key or setting, the controller picked up. Does next to nothing while
        // no marked item is under the cursor and no hint is up.
        class HintFrame final : public RE::GFxFunctionHandler
        {
        public:
            void Call(Params& a_params) override
            {
                auto* const movie = a_params.movie;
                if (!movie || g_bar.load() == kBarUnusable) {
                    return;
                }
                if (g_bar.load() == kBarNone) {
                    FindBar(movie);
                    return;
                }
                const auto want = WantedHint(movie);
                if (want == g_hint.load() && (want == 0 || g_barWrapped)) {
                    return;
                }
                RE::GFxValue bar;
                if (movie->GetVariable(&bar, kBar) && bar.IsDisplayObject() && SyncHint(movie, bar, want)) {
                    bar.Invoke(g_barWrapped ? kBarOriginal : "updateButtons", std::array<RE::GFxValue, 1>{ RE::GFxValue(true) });
                }
            }
        };
        HintFrame g_hintFrame;

        // UI task: our watcher clip in a menu whose rows are wrapped (once per movie).
        void WatchHint(const std::string& a_menu, RE::GFxMovie* a_movie)
        {
            if (std::ranges::find(kKeyMenus, a_menu) == std::end(kKeyMenus)) {
                return;  // the gift menu: no list opens there
            }
            RE::GFxValue menu, watch, depth;
            if (!a_movie->GetVariable(&menu, "_root.Menu_mc") || !menu.IsDisplayObject() || (menu.GetMember(kHintWatch, &watch) && watch.IsDisplayObject())) {
                return;
            }
            g_bar = kBarNone;
            g_hint = 0;
            g_barTries = kBarTries;
            menu.Invoke("getNextHighestDepth", &depth);
            if (!depth.IsNumber() || !menu.Invoke("createEmptyMovieClip", &watch, std::array<RE::GFxValue, 2>{ RE::GFxValue(kHintWatch), depth }) ||
                !watch.IsDisplayObject()) {
                g_bar = kBarUnusable;
                logger::info("Item highlight: {}: no \"{}\" hint (the menu takes no helper clip).", a_menu, kHintText);
                return;
            }
            RE::GFxValue frame;
            a_movie->CreateFunction(&frame, &g_hintFrame);
            watch.SetMember("onEnterFrame", frame);
        }

        // Our clip in a SkyUI row: a bar at the row's left edge when the row's item is wanted, else empty.
        void MarkRow(RE::GFxMovie* a_movie, RE::GFxValue& a_row, const RE::GFxValue& a_entry)
        {
            ++g_rowCalls;
            RE::GFxValue mark;
            const bool   hasMark = a_row.GetMember(kMark, &mark) && mark.IsDisplayObject();
            if (hasMark) {
                mark.Invoke("clear");  // a reused row: no stale bar
            }
            bool pulses = false;
            const SKSE::stl::scope_exit noStaleGlow{ [&]() noexcept {
                if (hasMark && !pulses) {
                    EndPulse(mark);
                }
            } };
            if (!InMenus()) {
                return;  // switched off while the menu is open
            }
            RE::GFxValue formId;
            if (!a_entry.IsObject() || !a_entry.GetMember("formId", &formId) || !formId.IsNumber()) {
                ++g_rowsNoForm;
                return;
            }
            const auto form = static_cast<std::uint32_t>(formId.GetNumber());
            Look       look;
            if (!form || !Find(form, look)) {
                return;
            }
            if (IsProtectedRow(a_entry, form)) {
                ++g_rowsFlagged;
                return;
            }
            if (!hasMark && !MakeMark(a_row, mark)) {
                return;
            }
            RE::GFxValue bg;
            const bool   hasBg = a_row.GetMember("background", &bg) && bg.IsDisplayObject();
            const auto&  area = hasBg ? bg : a_row;
            const double x = hasBg ? Number(area, "_x") : 0.0;
            const double y = hasBg ? Number(area, "_y") : 0.0;
            const double w = Number(area, "_width");
            const double h = Number(area, "_height");
            if (w <= 2.0 || h <= 2.0) {
                return;
            }
            const auto   rgb = FrameColour();
            const double strength = look.ready ? kReadyDim : 1.0;
            Strip(mark, x, y + 1.0, kBarWidth, h - 2.0, rgb, 100.0 * strength);
            RE::GFxValue underFlag;
            g_under = mark.GetMember("_qsoUnder", &underFlag) && underFlag.IsBool() && underFlag.GetBool();
            if (!look.ready) {  // 1.7.0-test9: you still need more of it
                pulses = true;
                ShowPulse(a_movie, mark, look.glow, g_under, x + kBarWidth, y + 1.0, h - 2.0, rgb);
            } else if (look.glow) {
                double at = x + kBarWidth;
                for (const double alpha : kGlow) {
                    Strip(mark, at, y + 1.0, kGlowStep, h - 2.0, rgb, alpha * strength);
                    at += kGlowStep;
                }
            }
            ++g_rowMarks;
            [[maybe_unused]] const bool first = g_marked.insert(form).second;
        }

        class SetEntry final : public RE::GFxFunctionHandler
        {
        public:
            void Call(Params& a_params) override
            {
                if (!a_params.thisPtr) {
                    return;
                }
                a_params.thisPtr->Invoke(kOriginal, a_params.retVal, a_params.args, a_params.argCount);  // SkyUI (and anyone before us) first
                if (a_params.argCount > 0) {
                    MarkRow(a_params.movie, *a_params.thisPtr, a_params.args[0]);
                }
                if (a_params.argCount > 1) {
                    NoteCursor(a_params.args[1]);
                }
            }
        };
        SetEntry g_setEntry;

        // UI task. Wraps setEntry on this menu's movie (once per movie) and asks the item list to redraw its rows. While the
        // highlight is off nothing is wrapped; a movie wrapped before is only redrawn (which clears the bars).
        void WrapMenu(const std::string& a_menu, int a_tries)
        {
            const auto ui = RE::UI::GetSingleton();
            const auto menu = ui ? ui->GetMenu(a_menu) : nullptr;
            if (!menu || !menu->uiMovie) {
                return;  // closed again
            }
            const auto   movie = menu->uiMovie.get();
            RE::GFxValue proto;
            if (!movie->GetVariable(&proto, "_global.InventoryListEntry.prototype") || !proto.IsObject()) {
                if (a_tries > 0 && InMenus()) {
                    SKSE::GetTaskInterface()->AddUITask([a_menu, a_tries] { WrapMenu(a_menu, a_tries - 1); });
                } else if (InMenus()) {
                    static bool told = false;
                    if (!std::exchange(told, true)) {
                        logger::info("Item highlight: {} has no SkyUI item rows; nothing is marked there (needs SkyUI).", a_menu);
                    }
                }
                return;
            }
            RE::GFxValue existing;
            const bool   wrapped = proto.GetMember(kOriginal, &existing) && !existing.IsUndefined();
            if (!wrapped) {
                RE::GFxValue original;
                if (!InMenus() || !proto.GetMember("setEntry", &original) || original.IsUndefined()) {
                    return;
                }
                RE::GFxValue fn;
                movie->CreateFunction(&fn, &g_setEntry);
                proto.SetMember(kOriginal, original);
                proto.SetMember("setEntry", fn);
            }
            WatchHint(a_menu, movie);  // 1.7.0-test10
            RE::GFxValue list;
            const bool   hasList = movie->GetVariable(&list, kItemList) && list.IsObject();
            if (hasList) {
                list.Invoke("requestUpdate");  // rows drawn before the wrap get setEntry again
            }
        }

        // Main thread: a fresh wanted list, then the menu's rows.
        void MarkMenu(const std::string& a_name)
        {
            if (InMenus()) {
                RefreshWanted(a_name.c_str(), true);
            }
            SKSE::GetTaskInterface()->AddUITask([a_name] {
                g_menu = a_name;
                WrapMenu(a_name, 10);
            });
        }

        void LootWindow(const char* a_why);

        class MenuWatch final : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
        {
        public:
            RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
            {
                if (!a_event) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                const std::string name = a_event->menuName.c_str();
                if (!a_event->opening && (name == RE::JournalMenu::MENU_NAME || name == RE::DialogueMenu::MENU_NAME)) {
                    ListChanged();  // 1.9.0: tracked in the game's own journal, or a quest changed while talking
                }
                if (std::ranges::find(kKeyMenus, name) != std::end(kKeyMenus)) {
                    ForgetCursor();
                    g_hint = 0;
                    if (!a_event->opening && Overlay::ItemListOpen()) {  // 1.7.0-test9: its item menu went away below it
                        SKSE::GetTaskInterface()->AddTask([] {
                            if (Overlay::ItemListOpen()) {
                                Overlay::Close("the item menu below it closed");
                            }
                        });
                    }
                }
                if (!InMenus()) {  // read live: off = no menu is touched
                    return RE::BSEventNotifyControl::kContinue;
                }
                if (a_event->opening && name == "LootMenu") {  // does nothing unless the window path is in use
                    SKSE::GetTaskInterface()->AddTask([] { LootWindow("QuickLoot window opened"); });
                }
                if (std::ranges::find(kMenus, name) == std::end(kMenus)) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                if (a_event->opening) {
                    SKSE::GetTaskInterface()->AddTask([name] {
                        SKSE::GetTaskInterface()->AddUITask([] {
                            g_rowCalls = g_rowMarks = g_rowsNoForm = g_rowsFlagged = 0;
                            g_marked.clear();
                        });
                        MarkMenu(name);
                    });
                } else {
                    SKSE::GetTaskInterface()->AddUITask([name] {
                        if (g_rowCalls == 0) {
                            return;
                        }
                        logger::info("Item highlight: {} closed: {} item(s) marked ({} bar(s) in {} row update(s)){}{}.", name, g_marked.size(),
                            g_rowMarks, g_rowCalls,
                            g_rowsFlagged ? std::format(", {} row update(s) of the game's own quest items left plain", g_rowsFlagged) : std::string(),
                            g_rowsNoForm ? std::format(", {} row(s) without a formId", g_rowsNoForm) : std::string());
                    });
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };
        MenuWatch g_watch;

        // 1.9.0: a quest started, stopped or moved on.
        class QuestWatch final : public RE::BSTEventSink<RE::TESQuestStageEvent>, public RE::BSTEventSink<RE::TESQuestStartStopEvent>
        {
        public:
            RE::BSEventNotifyControl ProcessEvent(const RE::TESQuestStageEvent*, RE::BSTEventSource<RE::TESQuestStageEvent>*) override
            {
                ListChanged();
                return RE::BSEventNotifyControl::kContinue;
            }
            RE::BSEventNotifyControl ProcessEvent(const RE::TESQuestStartStopEvent*, RE::BSTEventSource<RE::TESQuestStartStopEvent>*) override
            {
                ListChanged();
                return RE::BSEventNotifyControl::kContinue;
            }
        };
        QuestWatch g_quests;

        // ---- 1.7.0-test11: QuickLoot IE before 4.1 (LoreRim's 3.4.1): no API for names, so its popup's rows ----
        // Every row of the popup is drawn by QuickLoot.ListItemRenderer.setData(data), which colours the name with
        // data.textColor, or in its own colours when that is empty. We wrap it like SkyUI's setEntry: set textColor on the row
        // data of a wanted item, then call the original. The list calls setData again for every visible row when it scrolls, when
        // an item is taken and for a new container, with data that names its item (formId), so a colour cannot stay behind on
        // another item. The popup keeps its movie between containers (menu caching): it is wrapped once per movie.
        // No code patch, and nothing of QuickLoot IE's own data changes.
        constexpr const char* kLootMenu = "LootMenu";
        constexpr const char* kLootClass = "_global.QuickLoot.ListItemRenderer.prototype";
        constexpr const char* kLootList = "_root.lootMenu.itemList";
        constexpr const char* kLootOriginal = "_qsoSetData";  // the prototype's own setData, kept here
        constexpr const char* kLootOurs = "_qsoColour";       // on a row's data: the colour we gave it
        constexpr const char* kLootWas = "_qsoWas";           // ... and the textColor it had

        std::mutex                        g_lootLock;       // g_lootProtected
        std::unordered_set<std::uint32_t> g_lootProtected;  // wanted items of which this container holds a copy the game protects
        std::atomic<std::uint32_t>        g_lootRef{ 0 };   // the container under the crosshair
        std::atomic<std::uint32_t>        g_lootRows{ 0 };  // row updates since the game started
        std::atomic<bool>                 g_lootWrapped{ false };

        void PaintLoot(const RE::GFxValue& a_data)
        {
            auto         data = a_data;
            RE::GFxValue ours, now, formId;
            if (data.GetMember(kLootOurs, &ours) && ours.IsNumber()) {  // the same row data again: first as it was
                if (data.GetMember("textColor", &now) && now.IsNumber() && now.GetNumber() == ours.GetNumber()) {
                    RE::GFxValue was;
                    data.GetMember(kLootWas, &was);
                    data.SetMember("textColor", was);
                }
                data.SetMember(kLootOurs, RE::GFxValue());
            }
            if (!InQuickLoot() || !data.GetMember("formId", &formId) || !formId.IsNumber()) {
                return;
            }
            const auto form = static_cast<std::uint32_t>(static_cast<std::int64_t>(formId.GetNumber()));
            Look       look;
            if (!form || !Find(form, look)) {
                return;
            }
            {
                std::scoped_lock l{ g_lootLock };
                if (g_lootProtected.contains(form)) {
                    return;
                }
            }
            const auto   rgb = static_cast<double>(LootTextColour(look.ready));
            RE::GFxValue was;
            data.GetMember("textColor", &was);
            data.SetMember(kLootWas, was);
            data.SetMember("textColor", RE::GFxValue(rgb));
            data.SetMember(kLootOurs, RE::GFxValue(rgb));
            if (g_qlWanted++ == 0) {
            }
        }

        class SetData final : public RE::GFxFunctionHandler
        {
        public:
            void Call(Params& a_params) override
            {
                if (!a_params.thisPtr) {
                    return;
                }
                ++g_lootRows;
                if (a_params.argCount > 0 && a_params.args[0].IsObject()) {
                    PaintLoot(a_params.args[0]);
                }
                a_params.thisPtr->Invoke(kLootOriginal, a_params.retVal, a_params.args, a_params.argCount);
            }
        };
        SetData g_setData;

        // UI task. Wraps the popup's movie if it is a new one; a_redraw: its rows are drawn again.
        void WrapLoot(bool a_redraw)
        {
            const auto ui = RE::UI::GetSingleton();
            const auto menu = ui && g_lootPath.load() == kLootWindow ? ui->GetMenu(kLootMenu) : nullptr;
            if (!menu || !menu->uiMovie) {
                return;  // not made yet: its opening calls again
            }
            const auto   movie = menu->uiMovie.get();
            RE::GFxValue proto, original;
            if (!movie->GetVariable(&proto, kLootClass) || !proto.IsObject()) {
                g_lootPath = kLootUnsupported;
                Settings::SetQuickLoot(kLootPathNames[kLootUnsupported]);
                logger::info("Item highlight: QuickLoot IE {}: its popup is not the one QSNO knows; names there are not coloured.", g_lootVersion);
                return;
            }
            if (!proto.GetMember(kLootOriginal, &original) || original.IsUndefined()) {
                if (!InQuickLoot()) {
                    return;  // off: nothing is touched
                }
                if (!proto.GetMember("setData", &original) || original.IsUndefined()) {
                    g_lootPath = kLootUnsupported;
                    Settings::SetQuickLoot(kLootPathNames[kLootUnsupported]);
                    logger::info("Item highlight: QuickLoot IE {}: its rows have no setData; names there are not coloured.", g_lootVersion);
                    return;
                }
                RE::GFxValue fn;
                movie->CreateFunction(&fn, &g_setData);
                proto.SetMember(kLootOriginal, original);
                proto.SetMember("setData", fn);
                a_redraw = true;
                if (!g_lootWrapped.exchange(true)) {
                    logger::info("Item highlight: older QuickLoot IE {}, window: its popup's rows are ready to be coloured.", g_lootVersion);
                }
            }
            RE::GFxValue list;
            if (a_redraw && movie->GetVariable(&list, kLootList) && list.IsObject()) {
                list.Invoke("invalidateData");
            }
        }

        // Main thread: the wanted items the container protects. True = not the same as before.
        bool RefreshLootProtected()
        {
            std::unordered_set<std::uint32_t> next;
            const auto                        ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(g_lootRef.load());
            const auto                        changes = ref ? ref->GetInventoryChanges(true) : nullptr;
            if (changes && changes->entryList) {
                for (auto* const entry : *changes->entryList) {
                    Look look;
                    if (entry && entry->object && Find(entry->object->GetFormID(), look) && IsProtected(entry)) {
                        next.insert(entry->object->GetFormID());
                    }
                }
            }
            std::scoped_lock l{ g_lootLock };
            const bool       changed = next != g_lootProtected;
            g_lootProtected = std::move(next);
            return changed;
        }

        // Main thread: a container came under the crosshair, or the popup opened.
        void LootWindow(const char* a_why)
        {
            if (!InQuickLoot() || g_lootPath.load() != kLootWindow) {
                return;
            }
            const bool list = ListIsOld() && RefreshWanted(a_why, false);
            const bool own = RefreshLootProtected();
            SKSE::GetTaskInterface()->AddUITask([redraw = list || own] { WrapLoot(redraw); });
        }

        // QuickLoot IE 3.4 keeps its menu open all the time once it was shown, so a menu opening does not tell us about the
        // next container; SKSE's crosshair event does. (Only listened to on the window path.)
        class Crosshair final : public RE::BSTEventSink<SKSE::CrosshairRefEvent>
        {
        public:
            RE::BSEventNotifyControl ProcessEvent(const SKSE::CrosshairRefEvent* a_event, RE::BSTEventSource<SKSE::CrosshairRefEvent>*) override
            {
                if (!a_event || !InQuickLoot() || g_lootPath.load() != kLootWindow) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                const auto ref = a_event->crosshairRef.get();
                const auto base = ref ? ref->GetBaseObject() : nullptr;
                const bool loot = base && (base->Is(RE::FormType::Container) || (base->Is(RE::FormType::NPC) && ref->IsDead()));
                const auto now = loot ? ref->GetFormID() : 0;  // looking away counts: the same container is looked at afresh
                if (g_lootRef.exchange(now) != now && now != 0) {
                    g_qlWanted = 0;
                    SKSE::GetTaskInterface()->AddTask([] { LootWindow("QuickLoot window"); });
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };
        Crosshair g_crosshair;

        // ---- 1.7.0-test11: the count follows the player's bags ----
        // Main thread. The marks of whatever is open change when an item reaches its number, or falls below it.
        void BagsChanged()
        {
            if (!InMenus()) {
                return;
            }
            const auto  ui = RE::UI::GetSingleton();
            const char* open = nullptr;
            for (const auto* name : kMenus) {
                if (ui && ui->IsMenuOpen(name)) {
                    open = name;
                    break;
                }
            }
            if (!RefreshWanted("bags changed", false)) {
                return;
            }
            if (open) {
                SKSE::GetTaskInterface()->AddUITask([menu = std::string(open)] { WrapMenu(menu, 0); });
            } else if (InQuickLoot() && g_qlReady.load() && g_qlOpen.load()) {
                QuickLoot::API::QuickLootAPI::RefreshLootMenu();
            } else if (InQuickLoot() && g_lootPath.load() == kLootWindow) {
                SKSE::GetTaskInterface()->AddUITask([] { WrapLoot(true); });
            }
        }

        class BagsWatch final : public RE::BSTEventSink<RE::TESContainerChangedEvent>
        {
        public:
            RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent* a_event, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override
            {
                constexpr std::uint32_t player = 0x14;
                if (!a_event || (a_event->oldContainer != player && a_event->newContainer != player) || !InMenus()) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                {
                    std::scoped_lock l{ g_lock };
                    if (!g_wanted.contains(a_event->baseObj)) {
                        return RE::BSEventNotifyControl::kContinue;
                    }
                }
                if (!_pending.exchange(true)) {  // "take all" sends one event per item: one look is enough
                    SKSE::GetTaskInterface()->AddTask([this] {
                        _pending = false;
                        BagsChanged();
                    });
                }
                return RE::BSEventNotifyControl::kContinue;
            }

        private:
            std::atomic<bool> _pending{ false };
        };
        BagsWatch g_bags;

        // ---- QuickLoot IE 4.1 and newer ----
        void OnLootOpen(QuickLoot::API::OpenLootMenuEvent*)
        {
            g_qlOpen = true;
            g_qlWanted = 0;
            if (!InQuickLoot()) {
                return;
            }
            SKSE::GetTaskInterface()->AddTask([] {
                if (InQuickLoot() && ListIsOld() && RefreshWanted("QuickLoot popup", false) && g_qlOpen.load()) {
                    QuickLoot::API::QuickLootAPI::RefreshLootMenu();
                }
            });
        }

        void OnLootClose(QuickLoot::API::CloseLootMenuEvent*)
        {
            g_qlOpen = false;
        }

        void OnItemData(QuickLoot::API::ModifyItemDataEvent* a_event)
        {
            if (!InQuickLoot() || !a_event || !a_event->stack || !a_event->stack->entry || !a_event->stack->entry->object) {
                return;
            }
            const auto entry = a_event->stack->entry;
            const auto form = entry->object->GetFormID();
            Look       look;
            if (!Find(form, look) || IsProtected(entry)) {
                return;
            }
            const auto rgb = LootTextColour(look.ready);
            a_event->data.SetMember("textColor", RE::GFxValue(static_cast<double>(rgb)));
            if (g_qlWanted++ == 0) {
            }
        }
    }

    void PostLoad()
    {
        // Registered whatever the setting says: every callback reads it live.
        if (!QuickLoot::API::QuickLootAPI::Init("QuestSearchOverlay")) {
            if (REX::W32::GetModuleHandleA("QuickLootIE.dll")) {
                g_lootPath = kLootWindow;  // 1.7.0-test11: before 4.1
            }
            return;
        }
        QuickLoot::API::QuickLootAPI::RegisterOpenLootMenuHandler(OnLootOpen);
        QuickLoot::API::QuickLootAPI::RegisterCloseLootMenuHandler(OnLootClose);
        QuickLoot::API::QuickLootAPI::RegisterModifyItemDataHandler(OnItemData);
        g_qlReady = true;
        g_lootPath = kLootApi;
    }

    void DataLoaded()
    {
        ResolveQuestObject();
        if (const auto ui = RE::UI::GetSingleton()) {
            ui->AddEventSink<RE::MenuOpenCloseEvent>(&g_watch);
        }
        if (const auto events = RE::ScriptEventSourceHolder::GetSingleton()) {
            events->AddEventSink<RE::TESContainerChangedEvent>(&g_bags);
            events->AddEventSink<RE::TESQuestStageEvent>(&g_quests);
            events->AddEventSink<RE::TESQuestStartStopEvent>(&g_quests);
        }
        if (REX::W32::GetModuleHandleA("QuickLootIE.dll")) {  // 1.9.0: asked first: CommonLib logs an [error] line for a plugin that is not there
            if (const auto info = SKSE::GetPluginInfo("QuickLootIE")) {
                g_lootVersion = std::format("{}.{}.{}", info->version >> 24, (info->version >> 16) & 0xFF, (info->version >> 4) & 0xFFF);
            }
        }
        const auto path = g_lootPath.load();
        if (path == kLootWindow) {
            if (const auto source = SKSE::GetCrosshairRefEventSource()) {
                source->AddEventSink(&g_crosshair);
            }
        }
        Settings::SetQuickLoot(kLootPathNames[path]);
        const auto mode = Settings::ItemHighlightMode();
        logger::info("Item highlight: {} (iItemHighlight={}); QuickLoot path: {}.", mode == 0 ? "off" : mode == 1 ? "item menus" : "item menus + QuickLoot IE",
            mode, path == kLootApi ? "QuickLoot IE " + g_lootVersion + ", API" : path == kLootWindow ? "older QuickLoot IE " + g_lootVersion + ", window" : "none");
    }

    void OnGameLoaded()
    {
        if (InMenus()) {
            RefreshWanted("game loaded", true);
        }
    }

    void ListChanged() noexcept { g_changedAt = GetTickCount64(); }

    void OnSettingsChanged()
    {
        ListChanged();
        static int  lastMode = -1;
        static auto lastColour = FrameColour();
        const int   mode = Settings::ItemHighlightMode();
        const auto  colour = FrameColour();  // 1.8.0: a preset's, or the look's own
        const bool  changed = mode != lastMode || colour != lastColour;
        if (mode == 0) {
            ForgetCursor();
        }
        lastMode = mode;
        lastColour = colour;
        if (!changed) {
            return;
        }
        const auto ui = RE::UI::GetSingleton();
        for (const auto* name : kMenus) {
            if (ui && ui->IsMenuOpen(name)) {
                MarkMenu(name);
            }
        }
        if (g_qlReady.load() && g_qlOpen.load()) {
            if (InQuickLoot()) {
                RefreshWanted("settings", false);
            }
            QuickLoot::API::QuickLootAPI::RefreshLootMenu();
        }
        if (g_lootPath.load() == kLootWindow) {
            if (InQuickLoot()) {
                RefreshWanted("settings", false);
            }
            SKSE::GetTaskInterface()->AddUITask([] { WrapLoot(true); });
        }
    }

    const char* KeyMenu()
    {
        const auto ui = InMenus() ? RE::UI::GetSingleton() : nullptr;
        for (const auto* name : kKeyMenus) {
            if (ui && ui->IsMenuOpen(name)) {
                return name;
            }
        }
        return nullptr;
    }

    std::uint32_t MarkedUnderCursor() noexcept { return g_cursorMarked.load() ? g_cursorForm.load() : 0; }

    void OpenList(std::uint32_t a_form, bool a_byPad)
    {
        // The menu's thread: is that still the row under the cursor, and does the menu take input (not while SkyUI asks for
        // an amount)?
        SKSE::GetTaskInterface()->AddUITask([a_form, a_byPad] {
            const auto* name = KeyMenu();
            const auto  ui = RE::UI::GetSingleton();
            const auto  menu = name && ui ? ui->GetMenu(name) : nullptr;
            if (!menu || !menu->uiMovie) {
                logger::info("Item list: not opened, the item menu closed.");
                return;
            }
            RE::GFxValue list, entry, off;
            if (!menu->uiMovie->GetVariable(&list, kItemList) || !list.IsObject() || !list.GetMember("selectedEntry", &entry) || !entry.IsObject()) {
                ForgetCursor();
                logger::info("Item list: not opened, nothing is under the cursor any more.");
                return;
            }
            if (list.GetMember("disableInput", &off) && off.IsBool() && off.GetBool()) {
                logger::info("Item list: not opened, the menu is asking something (its list takes no input).");
                return;
            }
            const auto form = static_cast<std::uint32_t>(Number(entry, "formId"));
            if (form != a_form) {
                logger::info("Item list: not opened, the cursor moved to another item ({} -> {}).", Hex(a_form), Hex(form));
                return;
            }
            SKSE::GetTaskInterface()->AddTask([form, a_byPad] {
                std::string                item;
                std::vector<std::uint32_t> quests;
                if (KeyMenu() && QuestsWanting(form, item, quests)) {
                    Overlay::OpenForItem(a_byPad, item, quests);
                }
            });
        });
    }

    void OnQuestsChanged(const char* a_why)
    {
        ListChanged();
        const auto ui = InMenus() ? RE::UI::GetSingleton() : nullptr;
        for (const auto* name : kMenus) {
            if (ui && ui->IsMenuOpen(name)) {
                RefreshWanted(a_why, true);
                SKSE::GetTaskInterface()->AddUITask([menu = std::string(name)] { WrapMenu(menu, 0); });
                return;
            }
        }
    }

    bool QuestsWanting(std::uint32_t a_form, std::string& a_item, std::vector<std::uint32_t>& a_quests)
    {
        std::scoped_lock l{ g_lock };
        const auto       it = g_wanted.find(a_form);
        if (it == g_wanted.end()) {
            return false;
        }
        a_item = it->second.item;
        a_quests = it->second.quests;
        return true;
    }

}

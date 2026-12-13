#pragma once
// SolCitrinInput.h -- version 3 (2026-12-11). The ONE shared input-hook helper for every SolCitrin mod.
// Rules: INPUT-HOOK-RULES.md. Copy this file into your mod's src/ unchanged; never edit a copy (change the master and
// bump kVersion). Needs only Windows and the C++ std. Ships in public source: no private paths or names in here.
// v2: comments only (no private path); code identical to v1.
// v3: WriteVfunc no longer makes a data page executable (a vtable slot is data). Shared memory layout unchanged, so
//     mods built with v1, v2 and v3 work side by side.
//
// What it gives you:
//   WriteCall5   -- hook a 5-byte CALL safely while another thread may run it (stub first, previous target stored
//                   first, then ONE atomic store of the call's target; SCAB 1.0.1-test12 method). R1 still applies:
//                   call it at kInputLoaded. The atomic write is the second safety net, not a licence to hook late.
//   WriteVfunc   -- the same for a vtable slot (one atomic pointer swap, previous stored first).
//   Gate         -- R2: the hook passes everything through until your mod is ready.
//   Owner        -- R4: one SolCitrin screen owns input at a time, across separate DLLs (named shared memory).
//
// Licence: public domain / CC0 (no GPL): free to put in any of our mods, public or not.

#include <Windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>

namespace SolCitrinInput
{
    inline constexpr std::uint32_t kVersion = 3;

    // ---------------------------------------------------------------------------------------------------- hooking
    // a_site: address of a 5-byte relative CALL (E8 xx xx xx xx). a_stub14: 14 bytes of executable memory within
    // +-2 GB of a_site (SKSE::GetTrampoline().allocate(14)). a_storePrevious(std::uintptr_t previous) must save the
    // previous target into your thunk's func BEFORE we swap (it is called before the swap). a_how: set to a short text
    // for your log. Returns false (nothing written) if the site is not a CALL, the stub is out of reach or the page
    // cannot be unprotected.
    template <class StorePrevious>
    bool WriteCall5(std::uintptr_t a_site, const void* a_thunk, void* a_stub14, StorePrevious&& a_storePrevious, const char** a_how = nullptr)
    {
        const auto set = [&](const char* s) {
            if (a_how) {
                *a_how = s;
            }
        };
        if (!a_site || !a_thunk || !a_stub14 || *reinterpret_cast<const std::uint8_t*>(a_site) != 0xE8) {
            set("not a CALL (E8): nothing written");
            return false;
        }
        std::int32_t oldRel = 0;
        std::memcpy(&oldRel, reinterpret_cast<const void*>(a_site + 1), sizeof(oldRel));
        const auto previous = static_cast<std::uintptr_t>(static_cast<std::int64_t>(a_site + 5) + oldRel);

        // the stub is complete before anything points at it: jmp [rip+0] ; <thunk address>
        auto* jump = static_cast<std::uint8_t*>(a_stub14);
        const auto thunk = reinterpret_cast<std::uintptr_t>(a_thunk);
        DWORD stubProtect = 0;
        VirtualProtect(jump, 14, PAGE_EXECUTE_READWRITE, &stubProtect);
        jump[0] = 0xFF;
        jump[1] = 0x25;
        std::memset(jump + 2, 0, 4);
        std::memcpy(jump + 6, &thunk, sizeof(thunk));
        FlushInstructionCache(GetCurrentProcess(), jump, 14);

        const auto rel = static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(jump)) - static_cast<std::int64_t>(a_site + 5);
        if (rel < INT32_MIN || rel > INT32_MAX) {
            set("stub out of reach (more than 2 GB away): nothing written");
            return false;
        }
        const auto newRel = static_cast<std::int32_t>(rel);

        a_storePrevious(previous);  // BEFORE the swap: a thread that enters the thunk right after it finds func set
        std::atomic_thread_fence(std::memory_order_seq_cst);

        DWORD oldProtect = 0;
        if (!VirtualProtect(reinterpret_cast<void*>(a_site), 5, PAGE_EXECUTE_READWRITE, &oldProtect)) {
            set("could not unprotect the call site: nothing written");
            return false;
        }
        const auto target = a_site + 1;
        if (target % 4 == 0) {
            InterlockedExchange(reinterpret_cast<volatile LONG*>(target), static_cast<LONG>(newRel));
            set("one atomic 4-byte store");
        } else if ((target & ~std::uintptr_t{ 7 }) == ((target + 3) & ~std::uintptr_t{ 7 })) {
            auto*      word = reinterpret_cast<volatile LONG64*>(target & ~std::uintptr_t{ 7 });
            const auto shift = (target & 7) * 8;
            const auto mask = std::uint64_t{ 0xFFFFFFFF } << shift;
            for (;;) {
                const LONG64 seen = *word;
                const auto   wanted = static_cast<LONG64>((static_cast<std::uint64_t>(seen) & ~mask) |
                                                        (static_cast<std::uint64_t>(static_cast<std::uint32_t>(newRel)) << shift));
                if (InterlockedCompareExchange64(word, wanted, seen) == seen) {
                    break;
                }
            }
            set("one atomic 8-byte swap");
        } else {
            // The 4 bytes cross an 8-byte boundary: no single atomic store exists. Safe ONLY because R1 puts us before
            // the input thread runs (kInputLoaded).
            std::memcpy(reinterpret_cast<void*>(target), &newRel, sizeof(newRel));
            set("a plain copy (the target crosses an 8-byte boundary; safe only at kInputLoaded)");
        }
        VirtualProtect(reinterpret_cast<void*>(a_site), 5, oldProtect, &oldProtect);
        FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(a_site), 5);
        return true;
    }

    // a_slot: the vtable entry (e.g. &REL::Relocation<std::uintptr_t*>{ VTABLE_x[0] }.get()[index]). Same contract.
    template <class StorePrevious>
    bool WriteVfunc(std::uintptr_t* a_slot, const void* a_thunk, StorePrevious&& a_storePrevious)
    {
        if (!a_slot || !a_thunk) {
            return false;
        }
        // A vtable slot is data: read + write is enough. Only a page that is executable already keeps that right
        // (protection covers the whole 4 KB page: taking it away would crash a thread running code there).
        MEMORY_BASIC_INFORMATION page{};
        if (!VirtualQuery(a_slot, &page, sizeof(page))) {
            return false;
        }
        constexpr DWORD kExecutable = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
        const DWORD     writable = (page.Protect & kExecutable) ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE;

        a_storePrevious(*a_slot);
        std::atomic_thread_fence(std::memory_order_seq_cst);
        DWORD oldProtect = 0;
        if (!VirtualProtect(a_slot, sizeof(void*), writable, &oldProtect)) {
            return false;
        }
        InterlockedExchangePointer(reinterpret_cast<PVOID volatile*>(a_slot), const_cast<void*>(a_thunk));
        VirtualProtect(a_slot, sizeof(void*), oldProtect, &oldProtect);
        return true;
    }

    // ------------------------------------------------------------------------------------------------------- R2
    // Gate: the hook is written at kInputLoaded; call Open() LAST in kDataLoaded. Until then the thunk only forwards.
    class Gate
    {
    public:
        void Open() { _ready.store(true, std::memory_order_release); }
        bool IsOpen() const { return _ready.load(std::memory_order_acquire); }

    private:
        std::atomic<bool> _ready{ false };
    };

    // ------------------------------------------------------------------------------------------------------- R4
    // One SolCitrin screen (menu, wheel, overlay, map) owns input at a time, across our separate DLLs.
    // Claim() before opening; if it fails, do not open. Release() on close. While open, call Heartbeat() each frame
    // (the dispatch thunk is a good place): a claim not refreshed for kStaleMs counts as free (a mod that crashed or
    // forgot to release does not lock the others out). OwnedByOther() in your open-key check: true = do nothing.
    // a_mod: your mod's short name ("MKM", "QSNO", "SCAB", "FCW", "SSA", ...), at most 31 characters.
    namespace detail
    {
        struct Shared
        {
            volatile LONG      lock;        // 0 free, 1 being written
            volatile LONG      version;     // kVersion of the creator (layout only grows at the end)
            char               owner[32];   // "" = nobody
            volatile LONG64    heartbeat;   // GetTickCount64() of the owner's last refresh
        };

        inline Shared* Get()
        {
            static Shared* s = [] {
                const auto map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Shared),
                    L"Local\\SolCitrinInputOwner.v1");
                if (!map) {
                    return static_cast<Shared*>(nullptr);
                }
                const bool fresh = GetLastError() != ERROR_ALREADY_EXISTS;
                auto*      p = static_cast<Shared*>(MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared)));
                if (p && fresh) {
                    p->version = kVersion;  // the mapping starts zeroed: owner "" and lock 0
                }
                return p;  // the handle stays open for the life of the game
            }();
            return s;
        }

        struct Lock
        {
            Shared* s;
            explicit Lock(Shared* a) : s(a)
            {
                while (s && InterlockedCompareExchange(&s->lock, 1, 0) != 0) {
                    YieldProcessor();
                }
            }
            ~Lock()
            {
                if (s) {
                    InterlockedExchange(&s->lock, 0);
                }
            }
        };

        inline bool Live(const Shared* s, std::uint64_t a_staleMs)
        {
            return s->owner[0] != '\0' && GetTickCount64() - static_cast<std::uint64_t>(s->heartbeat) < a_staleMs;
        }
    }

    inline constexpr std::uint64_t kStaleMs = 5000;

    inline bool Claim(const char* a_mod)
    {
        auto* s = detail::Get();
        if (!s || !a_mod) {
            return true;  // no shared block: behave as before (never block a mod's own screen)
        }
        detail::Lock lock(s);
        if (detail::Live(s, kStaleMs) && std::strncmp(s->owner, a_mod, sizeof(s->owner)) != 0) {
            return false;
        }
        strncpy_s(s->owner, a_mod, _TRUNCATE);
        s->heartbeat = static_cast<LONG64>(GetTickCount64());
        return true;
    }

    inline void Heartbeat(const char* a_mod)
    {
        auto* s = detail::Get();
        if (!s || !a_mod) {
            return;
        }
        detail::Lock lock(s);
        if (std::strncmp(s->owner, a_mod, sizeof(s->owner)) == 0) {
            s->heartbeat = static_cast<LONG64>(GetTickCount64());
        }
    }

    inline void Release(const char* a_mod)
    {
        auto* s = detail::Get();
        if (!s || !a_mod) {
            return;
        }
        detail::Lock lock(s);
        if (std::strncmp(s->owner, a_mod, sizeof(s->owner)) == 0) {
            s->owner[0] = '\0';
        }
    }

    // true = another SolCitrin screen is open: your open key must do nothing, and your hook must not take keys
    inline bool OwnedByOther(const char* a_mod)
    {
        auto* s = detail::Get();
        if (!s || !a_mod) {
            return false;
        }
        detail::Lock lock(s);
        return detail::Live(s, kStaleMs) && std::strncmp(s->owner, a_mod, sizeof(s->owner)) != 0;
    }

    // for logs: "" when free
    inline void OwnerName(char (&a_out)[32])
    {
        a_out[0] = '\0';
        auto* s = detail::Get();
        if (!s) {
            return;
        }
        detail::Lock lock(s);
        if (detail::Live(s, kStaleMs)) {
            strncpy_s(a_out, s->owner, _TRUNCATE);
        }
    }
}

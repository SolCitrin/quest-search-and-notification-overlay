#pragma once

#include <functional>
#include <string>

// 1.9.0: the mod that draws QSNO's page. Two exist, Prisma UI and Magelight UI; View.cpp picks one at kDataLoaded and is
// the only file that talks to it. Neither is linked or required: both are looked up at run time.
namespace QSO
{
    class Host
    {
    public:
        // kDataLoaded or later: the mod is installed and new enough. Creates nothing.
        virtual bool Found() = 0;
        // kDataLoaded, main thread: finds the mod and creates the (hidden) view. False = not usable; a_why says why.
        virtual bool Start(const char* a_page, std::string& a_why) = 0;

        virtual const char* Name() const noexcept = 0;

        // Any thread. Exists: the view can be used. Ready: its page has loaded (boxes can show). CanOpen: the overlay may
        // be opened now (Magelight loads a page at once when it is shown; after HostEvents::Failed it is false).
        virtual bool Exists() const noexcept = 0;
        virtual bool Ready() const noexcept = 0;
        virtual bool CanOpen() const noexcept = 0;

        // Main thread.
        virtual void Call(const char* a_function, const char* a_argument) = 0;
        virtual void SetShown(bool a_shown) = 0;
        // True = the view has the keyboard and the cursor, or (Magelight) will get them in a moment. If it does not get
        // them after all, or loses them by itself, HostEvents::FocusLost follows.
        virtual bool Focus() = 0;
        virtual void Unfocus() = 0;
        virtual bool OtherViewHasFocus() = 0;
        // Runs a_fn once the host has let go of the game's controls (main thread, never inside this call).
        virtual void AfterUnfocus(std::function<void()> a_fn) = 0;
        virtual std::string FocusText() = 0;

    protected:
        ~Host() = default;
    };

    // Each returns the one object of its kind.
    Host& PrismaHost();
#if QSO_HOST_MAGELIGHT
    Host& MagelightHost();
#endif

    // What a host reports back; implemented by View.cpp. Main thread (as an SKSE task).
    namespace HostEvents
    {
        void Command(const std::string& a_text);     // the page called qsoCommand(text)
        void FocusLost(const std::string& a_why);    // Focus() said yes, but the focus did not come or is gone
        void PageReady();                            // the page has loaded (Magelight UI: also every time it is loaded again)
        void PageReloaded();                         // the page was loaded again: everything sent to it is forgotten
        // The host cannot show the page, for the rest of this game session (Magelight UI only). a_why = for the player, ends a
        // sentence that starts with the host's name.
        void Failed(const std::string& a_why);
        void Recovered();                            // 1.9.1: after Failed, the page loaded after all: everything works again
    }
}

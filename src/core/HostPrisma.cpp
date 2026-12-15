#include "Host.h"

#include "PrismaUI_API.h"

// Prisma UI (V1 API). The same calls in the same order as in View.cpp up to 1.7.0.
namespace QSO
{
    namespace
    {
        PRISMA_UI_API::IVPrismaUI1* api = nullptr;
        PrismaView                  view = 0;
        std::atomic<bool>           domReady{ false };

        void OnDomReady(PrismaView)
        {
            // May run under Prisma UI's own locks: no API calls here, only the flag and a task.
            domReady.store(true);
            SKSE::GetTaskInterface()->AddTask([] {
                logger::info("Page loaded (DOM ready): boxes and the overlay can show now.");
                HostEvents::PageReady();
            });
        }

        void OnCommand(const char* a_text)
        {
            const std::string text = a_text ? a_text : "";
            SKSE::GetTaskInterface()->AddTask([text] { HostEvents::Command(text); });
        }

        class Prisma final : public Host
        {
        public:
            bool Found() override { return PRISMA_UI_API::RequestPluginAPI(PRISMA_UI_API::InterfaceVersion::V1) != nullptr; }

            bool Start(const char* a_page, std::string& a_why) override
            {
                api = static_cast<PRISMA_UI_API::IVPrismaUI1*>(PRISMA_UI_API::RequestPluginAPI(PRISMA_UI_API::InterfaceVersion::V1));
                if (!api) {
                    a_why = "not installed";
                    return false;
                }
                view = api->CreateView(a_page, OnDomReady);
                if (!view) {
                    a_why = std::format("it refused to create the view {}", a_page);
                    api = nullptr;
                    return false;
                }
                api->Hide(view);
                api->RegisterJSListener(view, "qsoCommand", OnCommand);
                logger::info("View {} created (Prisma UI V1 API); the overlay and every notification box share it.", a_page);
                return true;
            }

            const char* Name() const noexcept override { return "Prisma UI"; }
            bool        Exists() const noexcept override { return api && view; }
            bool        Ready() const noexcept override { return api && view && domReady.load(); }
            bool        CanOpen() const noexcept override { return Ready(); }

            void Call(const char* a_function, const char* a_argument) override { api->InteropCall(view, a_function, a_argument); }
            void SetShown(bool a_shown) override { a_shown ? api->Show(view) : api->Hide(view); }
            bool Focus() override { return api->Focus(view, true, false); }
            void Unfocus() override { api->Unfocus(view); }
            bool OtherViewHasFocus() override { return api->HasAnyActiveFocus(); }
            void AfterUnfocus(std::function<void()> a_fn) override { SKSE::GetTaskInterface()->AddTask(std::move(a_fn)); }

            std::string FocusText() override { return api->HasFocus(view) ? "held" : "none"; }
        };
    }

    Host& PrismaHost()
    {
        static Prisma host;
        return host;
    }
}

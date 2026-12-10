#pragma once
#include <array>
#include <cstdint>
#include <ios>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// 1.6.0 bug report (MENU-STYLE-GUIDE section 16): Create bug report also packs the report folder into ONE .zip next to
// it, so a player drags a single file into a GitHub issue or uploads it once. Stored zip (no compression): no library,
// any Windows / 7-Zip / GitHub opens it. Based on NPC Builder (SolCitrin Actor Builder) 0.7.122 ReportZip.h; rc2 writes it
// entry by entry (Writer). Pure standard C++; BugReport.cpp writes the file.
namespace QSO::ReportZip
{
    // Shared by the Settings page and summary.txt. Text inside the download never names a mod site (user rule
    // 2026-12-04): "the site you downloaded QSNO from".
    inline constexpr const char* issueUrl = "https://github.com/SolCitrin/quest-search-and-notification-overlay/issues/new?template=bug_report.yml";  // rc3: the guided form ("QSNO Public Release/.github/ISSUE_TEMPLATE/bug_report.yml")
    inline constexpr const char* whereToSend =
        "Where to send it: drag the .zip into a new issue on QSNO's GitHub page (Report on GitHub opens it), or post on the "
        "bug / issue tab of the site you downloaded QSNO from with a link to the .zip (Google Drive, Dropbox).";

    inline std::uint32_t Crc32(std::string_view data)
    {
        static const auto table = [] {
            std::array<std::uint32_t, 256> t{};
            for (std::uint32_t i = 0; i < 256; ++i) {
                auto c = i;
                for (int k = 0; k < 8; ++k) {
                    c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
                }
                t[i] = c;
            }
            return t;
        }();
        std::uint32_t crc = 0xFFFFFFFFu;
        for (const auto ch : data) {
            crc = table[(crc ^ static_cast<unsigned char>(ch)) & 0xFF] ^ (crc >> 8);
        }
        return crc ^ 0xFFFFFFFFu;
    }

    // MS-DOS time and date as zip stores them (local time; 2-second steps; years from 1980).
    inline std::pair<std::uint16_t, std::uint16_t> DosTime(int year, int month, int day, int hour, int minute, int second)
    {
        if (year < 1980) {
            year = 1980;
        }
        const auto time = static_cast<std::uint16_t>((hour << 11) | (minute << 5) | (second / 2));
        const auto date = static_cast<std::uint16_t>(((year - 1980) << 9) | (month << 5) | day);
        return { time, date };
    }

    // 1.6.0-rc2 (NPCB review of 0.7.121-0.7.124, finding 1): the report's .zip is written entry by entry, so only one
    // file is in memory at a time (Build below held every file plus the whole archive: ~110 MB peak with 16 MB logs).
    // `Sink` is any type with write(const char*, std::streamsize) and good(), e.g. std::ofstream.
    template <class Sink>
    class Writer
    {
    public:
        Writer(Sink& a_out, std::uint16_t a_dosTime, std::uint16_t a_dosDate) : out(a_out), dosTime(a_dosTime), dosDate(a_dosDate) {}

        // False when the archive would pass a plain zip's limits (4 GB, 65535 entries) or the sink failed.
        bool Add(std::string_view name, std::string_view data)
        {
            if (data.size() >= 0xFFFFFFFFull || name.size() > 0xFFFF || offset + 30 + name.size() + data.size() >= 0xFFFFFFFFull ||
                count >= 0xFFFF) {
                return false;
            }
            const auto crc = Crc32(data);
            const auto size = static_cast<std::uint32_t>(data.size());
            std::string head;
            U32(head, 0x04034B50u);
            U16(head, kVersion);
            U16(head, kUtf8Names);
            U16(head, kStored);
            U16(head, dosTime);
            U16(head, dosDate);
            U32(head, crc);
            U32(head, size);
            U32(head, size);
            U16(head, static_cast<std::uint16_t>(name.size()));
            U16(head, 0);
            head += name;
            out.write(head.data(), static_cast<std::streamsize>(head.size()));
            out.write(data.data(), static_cast<std::streamsize>(data.size()));
            if (!out.good()) {
                return false;
            }
            U32(central, 0x02014B50u);
            U16(central, kVersion);
            U16(central, kVersion);
            U16(central, kUtf8Names);
            U16(central, kStored);
            U16(central, dosTime);
            U16(central, dosDate);
            U32(central, crc);
            U32(central, size);
            U32(central, size);
            U16(central, static_cast<std::uint16_t>(name.size()));
            U16(central, 0);
            U16(central, 0);
            U16(central, 0);
            U16(central, 0);
            U32(central, 0);
            U32(central, static_cast<std::uint32_t>(offset));
            central += name;
            offset += head.size() + data.size();
            ++count;
            return true;
        }

        // The central directory and end record. True = a complete archive was written.
        bool Finish()
        {
            if (offset + central.size() >= 0xFFFFFFFFull) {
                return false;
            }
            std::string tail = central;
            U32(tail, 0x06054B50u);
            U16(tail, 0);
            U16(tail, 0);
            U16(tail, static_cast<std::uint16_t>(count));
            U16(tail, static_cast<std::uint16_t>(count));
            U32(tail, static_cast<std::uint32_t>(central.size()));
            U32(tail, static_cast<std::uint32_t>(offset));
            U16(tail, 0);
            out.write(tail.data(), static_cast<std::streamsize>(tail.size()));
            out.flush();
            return out.good();
        }

        std::size_t Count() const { return count; }
        std::uint64_t Bytes() const { return offset + central.size() + 22; }

    private:
        static constexpr std::uint16_t kVersion = 20, kUtf8Names = 0x0800, kStored = 0;
        static void U16(std::string& s, std::uint16_t v)
        {
            s.push_back(static_cast<char>(v & 0xFF));
            s.push_back(static_cast<char>(v >> 8));
        }
        static void U32(std::string& s, std::uint32_t v)
        {
            U16(s, static_cast<std::uint16_t>(v & 0xFFFF));
            U16(s, static_cast<std::uint16_t>(v >> 16));
        }

        Sink&         out;
        std::uint16_t dosTime, dosDate;
        std::string   central;
        std::uint64_t offset = 0;
        std::size_t   count = 0;
    };
}

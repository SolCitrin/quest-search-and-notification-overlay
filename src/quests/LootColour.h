#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

// 1.7.0-test12: the text colour of a wanted item in QuickLoot IE's window. No game types in here, so
// tools/test_loot_colour.cpp can check every preset without Skyrim. The item menus do not use this: they get a bar in the
// preset's own colour.
namespace QSO::LootColour
{
    // QuickLoot writes names in white (and grey) on a nearly black window (#181818 in the picture of test11's step B7; a
    // little lighter here, for a bright place behind it).
    constexpr std::uint32_t kWindow = 0x1E1E1E;
    constexpr std::uint32_t kInstead = 0xC9A961;  // gold, for presets whose own colour is (nearly) white or grey
    constexpr int           kGreyish = 36;        // the strongest and the weakest of red, green, blue are closer than this
    constexpr double        kFullContrast = 4.8;  // text you must see
    constexpr double        kDimContrast = 2.6;   // Frontier colony's dim colour, which the author read without trouble (test11)
    constexpr int           kDimPercent = 55;

    constexpr int Part(std::uint32_t a_rgb, int a_shift) { return static_cast<int>((a_rgb >> a_shift) & 0xFF); }

    // Nearly white, or grey: QuickLoot's own names look the same.
    constexpr bool LooksPlain(std::uint32_t a_rgb)
    {
        const auto [low, high] = std::minmax({ Part(a_rgb, 16), Part(a_rgb, 8), Part(a_rgb, 0) });
        return high - low < kGreyish;
    }

    // The same hue, brighter or darker. Never beyond what the screen can show.
    constexpr std::uint32_t Scaled(std::uint32_t a_rgb, int a_percent)
    {
        std::uint32_t out = 0;
        for (int shift = 16; shift >= 0; shift -= 8) {
            out |= static_cast<std::uint32_t>(std::min(255, Part(a_rgb, shift) * a_percent / 100)) << shift;
        }
        return out;
    }

    // WCAG contrast, 1 (the same) to 21 (black on white).
    inline double Luminance(std::uint32_t a_rgb)
    {
        const auto linear = [](int a_part) {
            const double v = a_part / 255.0;
            return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * linear(Part(a_rgb, 16)) + 0.7152 * linear(Part(a_rgb, 8)) + 0.0722 * linear(Part(a_rgb, 0));
    }
    inline double Contrast(std::uint32_t a_one, std::uint32_t a_two)
    {
        const double one = Luminance(a_one), two = Luminance(a_two);
        return (std::max(one, two) + 0.05) / (std::min(one, two) + 0.05);
    }

    // You still need more of it: the preset's colour, or gold; a colour too dark for text gets brighter.
    inline std::uint32_t Full(std::uint32_t a_preset)
    {
        const auto base = LooksPlain(a_preset) ? kInstead : a_preset;
        int        percent = 100;
        while (percent < 200 && Contrast(Scaled(base, percent), kWindow) < kFullContrast) {
            ++percent;
        }
        return Scaled(base, percent);
    }

    // You carry enough: the same hue, darker, but still readable.
    inline std::uint32_t Dim(std::uint32_t a_preset)
    {
        const auto full = Full(a_preset);
        int        percent = kDimPercent;
        while (percent < 100 && Contrast(Scaled(full, percent), kWindow) < kDimContrast) {
            ++percent;
        }
        return Scaled(full, percent);
    }

    inline std::uint32_t Of(std::uint32_t a_preset, bool a_enough) { return a_enough ? Dim(a_preset) : Full(a_preset); }
}

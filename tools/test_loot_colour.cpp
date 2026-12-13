// 1.7.0-test12: checks the colours of wanted items in QuickLoot IE's window (src/quests/LootColour.h) for every colour
// preset, without Skyrim. Reads the preset table from src/quests/ItemHighlight.cpp (argument 1 = that file), so a new
// preset is checked too. Run with tools\Test-GatherRules.ps1.
#include "../src/quests/LootColour.h"

#include <array>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <regex>
#include <string>
#include <vector>

using namespace QSO;

namespace
{
    int passed = 0, failed = 0;

    void Check(bool a_ok, const std::string& a_what)
    {
        ++(a_ok ? passed : failed);
        if (!a_ok) {
            std::printf("FAIL  %s\n", a_what.c_str());
        }
    }

    // CIE Lab, for "how different do two colours look" (about 2 = just seen side by side; 20 = clearly another colour).
    std::array<double, 3> Lab(std::uint32_t a_rgb)
    {
        std::array<double, 3> c{};
        for (int i = 0; i < 3; ++i) {
            const double v = LootColour::Part(a_rgb, 16 - 8 * i) / 255.0;
            c[static_cast<std::size_t>(i)] = v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
        }
        const auto   f = [](double q) { return q > 0.008856 ? std::cbrt(q) : 7.787 * q + 16.0 / 116.0; };
        const double x = f((0.4124 * c[0] + 0.3576 * c[1] + 0.1805 * c[2]) / 0.95047);
        const double y = f(0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]);
        const double z = f((0.0193 * c[0] + 0.1192 * c[1] + 0.9505 * c[2]) / 1.08883);
        return { 116.0 * y - 16.0, 500.0 * (x - y), 200.0 * (y - z) };
    }
    double Apart(std::uint32_t a_one, std::uint32_t a_two)
    {
        const auto a = Lab(a_one), b = Lab(a_two);
        return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
    }
    // How far from the nearest grey, white and black included.
    double FromGrey(std::uint32_t a_rgb)
    {
        double best = 1e9;
        for (std::uint32_t g = 0; g < 256; ++g) {
            best = std::min(best, Apart(a_rgb, g * 0x010101u));
        }
        return best;
    }
    std::string Hex(std::uint32_t a_rgb)
    {
        char s[8];
        std::snprintf(s, sizeof(s), "%06X", a_rgb);
        return s;
    }
}

int main(int a_count, char** a_args)
{
    std::ifstream     in(a_count > 1 ? a_args[1] : "");
    const std::string text((std::istreambuf_iterator<char>(in)), {});
    const auto        start = text.find("kFrameColours[] = {");
    std::vector<std::uint32_t> presets;
    if (start != std::string::npos) {
        const auto       block = text.substr(start, text.find("};", start) - start);
        const std::regex hex("0x([0-9A-F]{6})", std::regex::icase);
        for (std::sregex_iterator it(block.begin(), block.end(), hex), end; it != end; ++it) {
            presets.push_back(static_cast<std::uint32_t>(std::stoul((*it)[1].str(), nullptr, 16)));
        }
    }
    Check(presets.size() >= 29, "the preset table was read");

    // The five the author named: gold instead of their near-white.
    for (const auto white : { 0xD9D9D9u, 0xF1EBE3u, 0xECEBE6u, 0xEFE5D2u, 0xC3C7CDu }) {
        Check(LootColour::Full(white) == LootColour::kInstead, Hex(white) + " shows gold");
    }
    int replaced = 0, brighter = 0;
    for (std::size_t id = 0; id < presets.size(); ++id) {
        const auto preset = presets[id], full = LootColour::Full(preset), dim = LootColour::Dim(preset);
        const auto name = "preset " + std::to_string(id) + " (" + Hex(preset) + "): ";
        const bool plain = LootColour::LooksPlain(preset);
        replaced += plain ? 1 : 0;
        brighter += !plain && full != preset ? 1 : 0;
        if (full != preset) {
            std::printf("      id %zu: %s -> %s%s, dim %s\n", id, Hex(preset).c_str(), Hex(full).c_str(), plain ? " (gold instead)" : " (brighter)",
                Hex(dim).c_str());
        }
        Check(Apart(full, 0xFFFFFF) >= 20.0, name + "differs from QuickLoot's white names");
        Check(Apart(full, 0xC4C4C4) >= 15.0, name + "differs from QuickLoot's grey");
        Check(LootColour::Contrast(full, LootColour::kWindow) >= LootColour::kFullContrast, name + "is readable");
        Check(LootColour::Contrast(dim, LootColour::kWindow) >= LootColour::kDimContrast, name + "dim is readable");
        Check(Apart(full, dim) >= 25.0, name + "dim differs from full");
        Check(Apart(dim, 0xFFFFFF) >= 40.0 && FromGrey(dim) >= 10.0, name + "dim is neither white nor grey");
        Check(LootColour::Of(preset, true) == dim && LootColour::Of(preset, false) == full, name + "Of() picks the right one");
    }
    Check(replaced == 5, "exactly five presets are near-white (now " + std::to_string(replaced) + ")");
    Check(brighter <= 1, "at most one preset is too dark for text (now " + std::to_string(brighter) + ")");
    std::printf("loot colours: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}

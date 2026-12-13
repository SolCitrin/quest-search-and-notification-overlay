#pragma once

#include <cstdint>
#include <string>

// core (1.8.0): the looks. A look is one folder beside the page: PrismaUI/views/<page folder>/looks/<folder>/ with
// look.txt (its number, name and colours), look.css and whatever files that style uses. "Plain" is the page without
// any of it. The page does the drawing (view/looks.js); this part finds the folders and knows the picked one's colours.
namespace QSO::Look
{
    // The number the page and the boxes get instead of a colour preset when a look's own colours are used.
    constexpr int kOwnColours = -1;

    // Once, at plugin load: reads every look.txt. No folder = only Plain, and no message to the player.
    void Load();
    // iLook names a look that is here. False = Plain is drawn, also when its folder has gone.
    bool Active();
    // The picked look brings colours and bLookColours is on.
    bool OwnColours();
    // The colour preset for the page: iTheme, or kOwnColours.
    int Theme();
    // The look's colour for "active" things (the item marks use it); only with OwnColours().
    std::uint32_t Mark();
    // "Plain", a look's name, or which number is missing (the bug report).
    std::string Name();
    // The looks that are here, as a JSON list: [{"folder":"..","id":1,"name":"..", ...every line of look.txt}]
    const std::string& Json();
}

#pragma once

// A game given for a console the launcher cannot play yet (PS3, PS4, and most Wii and Wii U games) or for a 3DS: which console
// and which game, read from the file's own header, never from its name. The formats: docs/install.md, "Other consoles".
#include "launcher/launcher.h"
#include <optional>
#include <string>

struct ConsoleFile
{
    GamePlatform platform{};
    const GameInfo* game = nullptr; // its first edition; nullptr: another game, or one the file does not name
    bool otherFormat = false; // a kind of image of that console no kit reads (.wbfs, .wux)
};

// A few small reads. Empty for an Xbox 360 disc, a phone game, and what is not recognised: CheckGameSource's to say.
std::optional<ConsoleFile> ReadConsoleFile(const std::string& path);

// What to tell the player who gives such a file, translated; empty when the launcher plays it or does not know it.
std::string NotPlayableText(const std::string& path);

// What the system's dialog offers for a console's edition: the files its kit reads, and the images of that console
// NotPlayableText refuses with the right one's name.
struct SourceFileTypes
{
    const char* name; // English, for Tr
    const char* extensions; // SDL_DialogFileFilter's
};
SourceFileTypes FileTypesOf(GamePlatform platform);

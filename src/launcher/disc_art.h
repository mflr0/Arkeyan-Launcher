#pragma once

#include "assets/launcher_assets.h"
#include "launcher/launcher.h"
#include <string>

// What the launcher and the game's Toy Box show of a game, read from the player's own file into the game's data folder:
// its title and icon, its logo and background, its toys' pictures, names and upgrades, its achievements.
struct GameArt
{
    TitleMetadata meta; // an Xbox 360 game's; only the icon of a 3DS game
    LauncherAssets::Provider assets;
};

// Reads what is missing: up to half a minute the first time, nothing much after. `image`: a file CheckGameSource
// accepted, `xexSha256` its program's.
GameArt ReadGameArt(const GameInfo& game, const std::string& image, const std::string& xexSha256);

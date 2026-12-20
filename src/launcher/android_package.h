#pragma once

// An Android game's file as the player has it (docs/install.md): an .xapk, a zip of the game's .apk and of its data file
// (.obb), or the .apk with the data file beside it. The releases the kit builds are the AndroidRelease of the games'
// table, so nothing here names a game.
#include "launcher/disc_check.h"
#include "launcher/launcher.h"
#include "shared/art/game_art.h"
#include <memory>

namespace androidpackage
{
    // By its name's end, in any case: .xapk or .apk.
    bool IsPackageName(const std::string& path);

    // CheckGameSource for such a file. Hashes the .apk (a few megabytes); the data file is only looked for.
    GameSourceCheck Check(const std::string& path, const GameInfo& game, const GameSourceProgress& progress);

    // disccheck::ComputeDigest for such a file: its fingerprint is the data file's SHA-256.
    disccheck::Digest DataDigest(const std::string& path, std::atomic<uint64_t>* done, std::atomic<uint64_t>* total,
        const std::atomic<bool>* cancel);

    // The archives inside the data file, for art::Extract: an art.json names one by the end of its path there.
    art::Disc ReadData(const std::string& path);
}

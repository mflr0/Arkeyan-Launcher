// ArkeyanLauncherTest's checks for the saved gamepad's key (shared/pad_key.h, the game reads the same): Steam virtual
// pads with one GUID told apart by their real vendor and product, two identical pads by their order, an older GUID-only
// value naming the first pad, and the list's labels. Called from launcher_test.cpp's main; returns the number of failures.
#include "shared/pad_key.h"
#include <cstdio>

namespace
{
    int g_failures = 0;

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL %s line %d: %s\n", __FILE__, __LINE__, #condition);                                  \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

    const std::string SteamGuid = "03000000de2800ffff11000001000000";
}

int PadKeyChecks()
{
    // A Steam Deck's own controls and a PS4 pad, both Steam virtual pads.
    const std::vector<padkey::Pad> deck = { { SteamGuid, 0x28de, 0x1205, "Steam Deck" },
        { SteamGuid, 0x054c, 0x09cc, "PS4 Controller" } };
    const std::vector<std::string> keys = padkey::Keys(deck);
    CHECK(keys.size() == 2);
    CHECK(keys[0] == SteamGuid + "-28de-1205");
    CHECK(keys[1] == SteamGuid + "-054c-09cc");
    CHECK(padkey::Find(deck, keys[0]) == 0);
    CHECK(padkey::Find(deck, keys[1]) == 1);
    CHECK(padkey::Find(deck, SteamGuid) == 0); // an older value
    CHECK(padkey::Find(deck, "") == -1);
    CHECK(padkey::Find(deck, SteamGuid + "-054c-05c4") == -1);

    // Two identical pads: the second one's key has its rank, the labels too.
    const std::vector<padkey::Pad> twins = { { SteamGuid, 0x054c, 0x09cc, "PS4 Controller" },
        { SteamGuid, 0x054c, 0x09cc, "PS4 Controller" }, { "0300", 0, 0, "" }, { "0301", 0, 0, "" } };
    const std::vector<std::string> twinKeys = padkey::Keys(twins);
    CHECK(twinKeys[0] == SteamGuid + "-054c-09cc");
    CHECK(twinKeys[1] == SteamGuid + "-054c-09cc-2");
    CHECK(twinKeys[2] == "0300-0000-0000");
    CHECK(padkey::Find(twins, twinKeys[1]) == 1);
    CHECK(padkey::Find(twins, SteamGuid) == 0);
    CHECK(padkey::Find(twins, "0301") == 3);
    CHECK(padkey::Find({ twins[0] }, twinKeys[1]) == -1); // the second one gone
    const std::vector<std::string> labels = padkey::Labels(twins, "Gamepad");
    CHECK(labels[0] == "PS4 Controller");
    CHECK(labels[1] == "PS4 Controller (2)");
    CHECK(labels[2] == "Gamepad");
    CHECK(labels[3] == "Gamepad (2)");

    return g_failures;
}

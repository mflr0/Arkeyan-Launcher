// ArkeyanLauncherTest's checks for a figure card's name line (launcher/ui/name_row.h): the room the icons leave the name,
// and the element icon, name and type icon centred together, with and without a type icon. Called from
// launcher_test.cpp's main; returns the number of failures.
#include "launcher/ui/name_row.h"
#include <cstdio>

namespace
{
    int g_failures = 0;

#define ROW_EXPECT(condition)                                                                                          \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL %s line %d: %s\n", __FILE__, __LINE__, #condition);                                  \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)
}

int NameRowChecks()
{
    g_failures = 0;
    using namespace launcher_ui;
    const float icon = 16, gap = 4;

    ROW_EXPECT(NameRoom(160, icon, gap, true) == 160 - 2 * (icon + gap));
    ROW_EXPECT(NameRoom(160, icon, gap, false) == 160 - (icon + gap));

    // A short name with a type icon: the group centred on the card.
    NameRow row = PlaceNameRow(100, 60, icon, gap, true);
    ROW_EXPECT(row.element == 100 - (60 + 2 * (icon + gap)) / 2);
    ROW_EXPECT(row.name == row.element + icon + gap);
    ROW_EXPECT(row.type == row.name + 60 + gap);
    ROW_EXPECT(row.type + icon - 100 == 100 - row.element);

    // No type icon: the element icon and the name centred together.
    NameRow alone = PlaceNameRow(100, 60, icon, gap, false);
    ROW_EXPECT(alone.element == 100 - (60 + icon + gap) / 2);
    ROW_EXPECT(alone.name + 60 - 100 == 100 - alone.element);

    // A name cut to its room fills the card's text width exactly.
    NameRow cut = PlaceNameRow(100, NameRoom(160, icon, gap, true), icon, gap, true);
    ROW_EXPECT(cut.element == 100 - 160 / 2.0f);
    ROW_EXPECT(cut.type + icon == 100 + 160 / 2.0f);

    return g_failures;
}

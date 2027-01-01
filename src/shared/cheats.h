#pragma once

// [<game>] cheats (docs/runtime/host/cheats.md): what the player turned on, read by the games' hooks while they run. A
// hook changes what the game reads, never what it saves: turning a cheat off gives the real state back. Infinite gold is
// the exception: it really fills the gold, which the figures keep. Header only, so
// the engines' hooks and the tests read the same set without another source file.
#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>

namespace cheats
{
    enum Cheat : uint32_t
    {
        Gold = 1, // gold held at the cap; unlike the others, the figures keep it
        Invincible = 2, // the players' health never goes down
        Levels = 4, // every level of the map open
        Gates = 8, // every gate open, whatever the figure
        Revive = 16, // a Skylander out of health plays again once taken off the portal and put back
        // Offered only (an adapter's mask), never in force: XP and gold gains multiplied by [<game>] cheat_multiplier.
        Multiplier = 32,
    };
    inline constexpr uint32_t All = Gold | Invincible | Levels | Gates | Revive | Multiplier;
    inline constexpr uint32_t Multipliers[] = { 1, 2, 5, 10 }; // [<game>] cheat_multiplier; 1 is off

    struct Name
    {
        Cheat cheat;
        std::string_view key; // [<game>] cheats, ARKEYAN_CHEATS, --cheats
        const char* english;
        const char* french;
    };
    inline constexpr Name Names[] = {
        { Gold, "gold", "Infinite gold", "Or infini" },
        { Invincible, "invincible", "Invincible", "Invincible" },
        { Levels, "levels", "Every level open", "Tous les niveaux ouverts" },
        { Gates, "gates", "Every gate open", "Toutes les portes ouvertes" },
        { Revive, "revive", "Revive on the portal", "Réanimer sur le portail" },
    };

    // "gold,invincible" (spaces allowed; "0", "none" and "" are none). An unknown name is skipped and added to `unknown`.
    inline uint32_t Parse(std::string_view list, std::string* unknown = nullptr)
    {
        uint32_t mask = 0;
        while (!list.empty())
        {
            const size_t comma = list.find(',');
            std::string_view word = list.substr(0, comma);
            list = comma == std::string_view::npos ? std::string_view{} : list.substr(comma + 1);
            while (!word.empty() && word.front() == ' ')
                word.remove_prefix(1);
            while (!word.empty() && word.back() == ' ')
                word.remove_suffix(1);
            if (word.empty() || word == "0" || word == "none")
                continue;
            bool known = false;
            for (const Name& name : Names)
                if (name.key == word)
                {
                    mask |= name.cheat;
                    known = true;
                }
            if (!known && unknown != nullptr)
                *unknown += (unknown->empty() ? "" : ",") + std::string(word);
        }
        return mask;
    }

    // The launcher.ini spelling: names in Names' order, "none" for none.
    inline std::string Format(uint32_t mask)
    {
        std::string text;
        for (const Name& name : Names)
            if ((mask & name.cheat) != 0)
                text += (text.empty() ? "" : ",") + std::string(name.key);
        return text.empty() ? "none" : text;
    }

    // The cheats in force; set at start (host/game_options.cpp) and by the F3 menu (host/gamemenu.cpp).
    inline std::atomic<uint32_t> g_active{ 0 };
    inline void Set(uint32_t mask) { g_active.store(mask, std::memory_order_relaxed); }
    inline uint32_t Active() { return g_active.load(std::memory_order_relaxed); }
    inline bool On(Cheat cheat) { return (Active() & cheat) != 0; }

    // Revive: one player's Skylander, followed frame by frame. The game gives a Skylander put back its saved health
    // a few frames after it comes back, so the check waits `ReviveSettle` frames.
    struct ReviveSeat
    {
        uint32_t character = 0;
        uint32_t frames = 0;
        bool pending = false;
    };
    inline constexpr uint32_t ReviveSettle = 60;

    // `character`, the player's Skylander this frame (0: none), with its `health`. True once when a Skylander that came
    // back to the player (taken off and put back) is still out of health once settled.
    inline bool ReviveDue(ReviveSeat& seat, uint32_t character, float health)
    {
        if (character != seat.character)
        {
            seat = { character, 0, character != 0 };
            return false;
        }
        if (!seat.pending || ++seat.frames < ReviveSettle)
            return false;
        seat.pending = false;
        return health <= 0.0f;
    }

    // "1", "2", "5" or "10" ("off" is 1); 0 for anything else.
    inline uint32_t ParseMultiplier(std::string_view text)
    {
        if (text == "off")
            return 1;
        for (uint32_t factor : Multipliers)
            if (text == std::to_string(factor))
                return factor;
        return 0;
    }

    // The XP and gold multiplier in force (1: off); set like the cheats, 1 online. The figures keep what it gives.
    inline std::atomic<uint32_t> g_multiplier{ 1 };
    inline void SetMultiplier(uint32_t factor) { g_multiplier.store(factor, std::memory_order_relaxed); }
    inline uint32_t ActiveMultiplier() { return g_multiplier.load(std::memory_order_relaxed); }

    // The XP lock ([<game>] cheat_xp_lock): no gain of XP, gold at the multiplier; offered with it, off online too.
    inline std::atomic<bool> g_xpLock{ false };
    inline void SetXpLock(bool on) { g_xpLock.store(on, std::memory_order_relaxed); }
    inline bool XpLocked() { return g_xpLock.load(std::memory_order_relaxed); }
    inline uint32_t XpFactor() { return XpLocked() ? 0 : ActiveMultiplier(); }
    inline bool GainsChanged() { return XpLocked() || ActiveMultiplier() != 1; }
}

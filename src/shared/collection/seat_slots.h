#pragma once

// Where each seat of a game sits on the portal: the one layout the runtime and the launcher both use, so a figure the
// launcher puts on a seat is the one the game and the Toy Box read on that seat (an online session's slots included).

#include "catalogue.h"

#include <algorithm>
#include <cstddef>

namespace collection
{
    // A player's Skylander seat ("p1", "p2"), not a player's vehicle seat.
    inline bool IsPlayerSeat(const Seat& seat) { return seat.player > 0 && seat.id.starts_with('p'); }

    // A game whose seats take swappers gives each player seat two slots (top, bottom); every other seat has one.
    inline bool HasTwoSlotSeats(const Game& game)
    {
        return std::any_of(game.seats.begin(), game.seats.end(), [](const Seat& seat) {
            return std::find(seat.accepts.begin(), seat.accepts.end(), Category::SwapTop) != seat.accepts.end();
        });
    }

    // How many slots a seat takes.
    inline int SeatSlotCount(const Game& game, size_t seat)
    {
        return seat < game.seats.size() && HasTwoSlotSeats(game) && IsPlayerSeat(game.seats[seat]) ? 2 : 1;
    }

    // The slot of a seat's figure (half 1: a swapper's bottom), in seat order; -1 for no such seat or half.
    inline int SeatSlot(const Game& game, size_t seat, int half = 0)
    {
        if (seat >= game.seats.size() || half < 0 || half >= SeatSlotCount(game, seat))
            return -1;
        int slot = 0;
        for (size_t i = 0; i < seat; ++i)
            slot += SeatSlotCount(game, i);
        return slot + half;
    }

    // The seat a slot belongs to; -1 past the game's seats.
    inline int SlotSeat(const Game& game, int slot)
    {
        for (size_t seat = 0, first = 0; seat < game.seats.size() && slot >= 0; ++seat)
        {
            const size_t next = first + size_t(SeatSlotCount(game, seat));
            if (size_t(slot) < next)
                return int(seat);
            first = next;
        }
        return -1;
    }
}

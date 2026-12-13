#pragma once

#include "launcher/online/lobby_protocol.h"
#include "launcher/online/net_socket.h"
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace online
{
    // Numeric addresses keep joining independent of DNS and of the host's interface names.
    std::string EncodeRoomCode(std::span<const net::Endpoint> endpoints, const RoomSecret& secret);
    // A digest of a code's addresses, the part that is not secret: the same for every secret, so an old code of a room
    // still names it.
    uint64_t RoomId(std::span<const net::Endpoint> endpoints);
    bool DecodeRoomCode(std::string_view text, std::vector<net::Endpoint>& endpoints, RoomSecret& secret);
}

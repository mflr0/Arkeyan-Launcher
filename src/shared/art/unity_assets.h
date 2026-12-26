#pragma once

// A Unity 4 game's data (Cloud Patrol's), read for its pictures and its menu music: the package's files as a zip, its
// serialized files (format 9: a header, the types, then a table of objects), a texture by name decoded to RGBA, a sound
// by name as stored. Only what the launcher's pages need; docs/runtime/host/game_art.md.
#include "game_art.h"
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace art::unity
{
    // A zip's files as a Disc, by their path in the zip ("assets/bin/Data/sharedassets1.assets"); stored or deflated.
    // An Android game's data file (.obb) is such a zip. `read` reads the zip's bytes. Empty (size 0 for every name) when
    // it is not a zip.
    Disc ZipDisc(std::function<bool(uint64_t offset, size_t size, uint8_t* out)> read, uint64_t size);

    // A serialized file's bytes: `path`, or its parts `path.split0`, `path.split1`... joined, as Unity splits big ones.
    // Empty when neither is there.
    std::vector<uint8_t> ReadFile(const Disc& disc, const std::string& path);

    struct Object
    {
        int32_t classId = 0; // 28: Texture2D, 83: AudioClip
        std::span<const uint8_t> data;
    };
    // The objects of a serialized file (format 9, either byte order); empty when it is not one or is damaged.
    std::vector<Object> Objects(std::span<const uint8_t> file, bool& littleEndian);

    // The texture named `name` in the serialized file `path`, its first level decoded (RGBA4444, ARGB4444, RGB24, RGBA32,
    // ETC1 or PVRTC 4 bits) and turned upright (Unity keeps the bottom row first). False when it is not there.
    bool Picture(const Disc& disc, const std::string& path, const std::string& name, Image& out);

    // The sound named `name` in `path`: Unity's sound type (13: MPEG, 14: Ogg Vorbis...) and its bytes as stored.
    struct Sound
    {
        int32_t type = 0;
        std::vector<uint8_t> bytes;
    };
    std::optional<Sound> FindSound(const Disc& disc, const std::string& path, const std::string& name);

    // PVRTC 4 bits per pixel (PowerVR's format, square, blocks in Morton order) as RGBA bytes; empty when `size` is too
    // small or the size is not square and a power of two.
    std::vector<uint8_t> DecodePvrtc4(const uint8_t* blocks, size_t size, uint32_t width, uint32_t height);
}

#pragma once

// Reader of .wua archives, one file holding decrypted Wii U titles: a folder per title ("<title ID>_v<version>"), all
// the files' bytes joined in one stream, cut in 64 KiB blocks compressed with zstd. The layout:
// docs/runtime/wiiu/title_archive.md.
#include "shared/platform/platform.h"
#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace disc
{
    class WuaArchive
    {
    public:
        static constexpr uint32_t BlockSize = 0x10000;

        struct File
        {
            std::string path; // from the archive's root, as stored, '/' separated
            uint64_t offset;  // in the joined stream
            uint64_t size;
            bool directory;
        };

        WuaArchive() = default;
        WuaArchive(const WuaArchive&) = delete;
        WuaArchive& operator=(const WuaArchive&) = delete;
        ~WuaArchive();

        static bool IsWua(const std::filesystem::path& path); // by its extension
        // False: not a whole .wua (a copy cut short has no index), or a damaged index.
        bool Open(const std::filesystem::path& path);

        const std::map<std::string, File>& Files() const { return m_files; } // by path, in lowercase
        const File* Find(std::string_view path) const;                       // any case
        // False when a block cannot be read or unpacked. Any thread.
        bool Read(uint64_t offset, void* out, uint64_t size) const;

    private:
        struct Block
        {
            uint64_t index = UINT64_MAX;
            uint64_t used = 0;
            std::vector<uint8_t> data;
        };

        bool ReadIndex(uint64_t fileSize);
        const Block* Load(uint64_t index) const;

        PlatformFile m_file = InvalidPlatformFile;
        std::map<std::string, File> m_files;
        std::vector<uint64_t> m_blocks; // where each block starts in the file, then the last one's end
        mutable std::mutex m_mutex;     // the cache and the decompressor
        mutable std::array<Block, 16> m_cache;
        mutable std::vector<uint8_t> m_packed;
        mutable uint64_t m_clock = 0;
        mutable void* m_zstd = nullptr;
    };
}

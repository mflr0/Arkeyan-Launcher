#include "shared/disc/wua.h"

#include <algorithm>
#include <cstring>
#include <system_error>
#include <zstd.h>

namespace disc
{
    namespace
    {
        namespace fs = std::filesystem;

        constexpr uint32_t Magic = 0x169F52D6, Version = 0x61BF3A01;
        constexpr uint32_t FooterSize = 144, NodeSize = 16;
        constexpr uint32_t BlocksPerRecord = 16, RecordSize = 8 + 2 * BlocksPerRecord;
        constexpr uint64_t MaxTableSize = 64u << 20; // a real title's tables are under 1 MB
        constexpr size_t MaxPath = 1024; // a real title's longest is under 200
        constexpr uint32_t NoName = 0x7FFFFFFF, FileBit = 0x80000000;

        uint64_t Be(const uint8_t* bytes, int count)
        {
            uint64_t value = 0;
            for (int i = 0; i < count; i++)
                value = value << 8 | bytes[i];
            return value;
        }

        std::string Lower(std::string_view text)
        {
            std::string lower(text);
            for (char& c : lower)
                if (c >= 'A' && c <= 'Z')
                    c += 32;
            return lower;
        }
    }

    WuaArchive::~WuaArchive()
    {
        if (m_zstd != nullptr)
            ZSTD_freeDCtx(static_cast<ZSTD_DCtx*>(m_zstd));
        if (m_file != InvalidPlatformFile)
            PlatformCloseFile(m_file);
    }

    bool WuaArchive::IsWua(const fs::path& path)
    {
        const std::u8string extension = path.extension().u8string();
        return Lower({ reinterpret_cast<const char*>(extension.data()), extension.size() }) == ".wua";
    }

    bool WuaArchive::Open(const fs::path& path)
    {
        std::error_code error;
        const uint64_t size = fs::file_size(path, error);
        if (error || size < FooterSize || m_file != InvalidPlatformFile)
            return false;
        const std::u8string text = path.u8string();
        m_file = PlatformOpenFile(std::string(text.begin(), text.end()).c_str());
        m_zstd = ZSTD_createDCtx();
        if (m_file != InvalidPlatformFile && m_zstd != nullptr && ReadIndex(size))
            return true;
        m_files.clear();
        return false;
    }

    // Every offset and count comes from the file: each one is checked before it is used.
    bool WuaArchive::ReadIndex(uint64_t fileSize)
    {
        uint8_t footer[FooterSize];
        if (PlatformReadFile(m_file, footer, FooterSize, fileSize - FooterSize) != FooterSize ||
            Be(footer + 140, 4) != Magic || Be(footer + 136, 4) != Version || Be(footer + 128, 8) != fileSize)
            return false;
        const uint64_t end = fileSize - FooterSize;
        auto range = [&](int section, uint64_t& offset, uint64_t& size) {
            offset = Be(footer + section * 16, 8);
            size = Be(footer + section * 16 + 8, 8);
            return offset <= end && size <= end - offset;
        };
        auto table = [&](int section, std::vector<uint8_t>& bytes) {
            uint64_t offset = 0, size = 0;
            if (!range(section, offset, size) || size == 0 || size > MaxTableSize)
                return false;
            bytes.resize(size);
            return PlatformReadFile(m_file, bytes.data(), uint32_t(size), offset) == int64_t(size);
        };
        uint64_t dataOffset = 0, dataSize = 0;
        std::vector<uint8_t> records, names, tree;
        if (!range(0, dataOffset, dataSize) || !table(1, records) || !table(2, names) || !table(3, tree) ||
            records.size() % RecordSize != 0 || tree.size() % NodeSize != 0)
            return false;

        // A record: where 16 blocks start, then each one's packed size less one. The last record's unused sizes are zero.
        m_blocks.clear();
        for (size_t at = 0; at < records.size(); at += RecordSize)
        {
            uint64_t start = Be(&records[at], 8);
            if (start > dataSize || (!m_blocks.empty() && start != m_blocks.back()))
                return false;
            if (m_blocks.empty())
                m_blocks.push_back(start);
            for (uint32_t i = 0; i < BlocksPerRecord && start < dataSize; i++)
            {
                start += Be(&records[at + 8 + 2 * i], 2) + 1;
                if (start > dataSize)
                    return false;
                m_blocks.push_back(start);
            }
        }
        for (uint64_t& block : m_blocks)
            block += dataOffset;
        const uint64_t streamSize = (m_blocks.size() - 1) * uint64_t(BlockSize);

        // The tree: a folder's node gives its children's range, which always follows it (so no loop).
        const size_t nodes = tree.size() / NodeSize;
        std::vector<std::string> folders(nodes);
        std::vector<bool> reached(nodes, false);
        reached[0] = true;
        for (size_t i = 0; i < nodes; i++)
        {
            const uint8_t* node = &tree[i * NodeSize];
            const uint32_t type = uint32_t(Be(node, 4));
            if (!reached[i] || (i == 0) != ((type & NoName) == NoName))
                return false;
            std::string path = folders[i];
            if (i != 0)
            {
                size_t at = type & NoName;
                size_t length = at < names.size() ? names[at++] : 0;
                if ((length & 0x80) != 0 && at < names.size())
                    length = (length & 0x7F) | size_t(names[at++]) << 7;
                if (length == 0 || at > names.size() || length > names.size() - at)
                    return false;
                const std::string name(reinterpret_cast<const char*>(&names[at]), length);
                if (name == "." || name == ".." || name.find_first_of("/\\:") != std::string::npos)
                    return false;
                path += name;
                if (path.size() > MaxPath) // a crafted tree's would fill the memory
                    return false;
            }
            File file{ path, 0, 0, (type & FileBit) == 0 };
            if (file.directory)
            {
                const uint64_t first = Be(node + 4, 4), count = Be(node + 8, 4);
                if (count != 0 && (first <= i || first > nodes || count > nodes - first))
                    return false;
                for (uint64_t child = first; child < first + count; child++)
                {
                    if (reached[child])
                        return false;
                    reached[child] = true;
                    folders[child] = path.empty() ? path : path + "/";
                }
            }
            else
            {
                file.offset = Be(node + 4, 4) | Be(node + 14, 2) << 32;
                file.size = Be(node + 8, 4) | Be(node + 12, 2) << 32;
                if (file.offset > streamSize || file.size > streamSize - file.offset)
                    return false;
            }
            if (i != 0 && !m_files.emplace(Lower(path), std::move(file)).second)
                return false;
        }
        return true;
    }

    const WuaArchive::File* WuaArchive::Find(std::string_view path) const
    {
        const auto found = m_files.find(Lower(path));
        return found != m_files.end() ? &found->second : nullptr;
    }

    const WuaArchive::Block* WuaArchive::Load(uint64_t index) const
    {
        Block* block = &m_cache.front();
        for (Block& kept : m_cache)
        {
            if (kept.index == index)
            {
                kept.used = ++m_clock;
                return &kept;
            }
            if (kept.used < block->used)
                block = &kept;
        }
        block->index = UINT64_MAX;
        const uint32_t packed = uint32_t(m_blocks[index + 1] - m_blocks[index]);
        m_packed.resize(packed);
        if (PlatformReadFile(m_file, m_packed.data(), packed, m_blocks[index]) != int64_t(packed))
            return nullptr;
        // A block zstd cannot make smaller is stored as it is.
        if (packed == BlockSize)
            block->data.swap(m_packed);
        else
        {
            block->data.resize(BlockSize);
            if (ZSTD_decompressDCtx(static_cast<ZSTD_DCtx*>(m_zstd), block->data.data(), BlockSize, m_packed.data(),
                    packed) != BlockSize)
                return nullptr;
        }
        block->index = index;
        block->used = ++m_clock;
        return block;
    }

    bool WuaArchive::Read(uint64_t offset, void* out, uint64_t size) const
    {
        std::lock_guard lock(m_mutex);
        const uint64_t streamSize = m_blocks.empty() ? 0 : (m_blocks.size() - 1) * uint64_t(BlockSize);
        if (offset > streamSize || size > streamSize - offset)
            return false;
        for (uint8_t* to = static_cast<uint8_t*>(out); size != 0;)
        {
            const Block* block = Load(offset / BlockSize);
            if (block == nullptr)
                return false;
            const uint64_t skip = offset % BlockSize, part = std::min(size, BlockSize - skip);
            std::memcpy(to, block->data.data() + skip, part);
            to += part;
            offset += part;
            size -= part;
        }
        return true;
    }
}

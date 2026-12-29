#include "shared/disc/layer.h"
#include "shared/platform/platform.h"
#include <algorithm>
#include <cstring>

// The file: "ARKLAYER", its version (4 bytes), 4 zeros, where its list starts (8 bytes, 0 until it is whole), the parts'
// bytes, then the list to the end. All little-endian, as every computer the games run on.
namespace disc
{
    namespace
    {
        constexpr char Magic[8] = { 'A', 'R', 'K', 'L', 'A', 'Y', 'E', 'R' };
        constexpr uint64_t HeaderSize = 24;
        constexpr uint64_t OwnBit = 1ull << 63; // a part's `from` is in the game's file

        // The list's numbers, in order; `ok` is false once one is past the end.
        struct Reader
        {
            const std::vector<uint8_t>& bytes;
            size_t at = 0;
            bool ok = true;

            template <typename T>
            T Number()
            {
                T value = 0;
                if (bytes.size() - at < sizeof(T))
                    ok = false;
                else
                {
                    memcpy(&value, bytes.data() + at, sizeof(T));
                    at += sizeof(T);
                }
                return value;
            }
            std::string Text(size_t length)
            {
                if (bytes.size() - at < length)
                {
                    ok = false;
                    return {};
                }
                const auto start = bytes.begin() + ptrdiff_t(at);
                at += length;
                return { start, start + ptrdiff_t(length) };
            }
        };

        bool ReadExactly(PlatformFile file, void* into, uint32_t size, uint64_t at)
        {
            return PlatformReadFile(file, into, size, at) == int64_t(size);
        }

        struct Header
        {
            char magic[8];
            uint32_t version, zero;
            uint64_t list;
        };
        static_assert(sizeof(Header) == HeaderSize);

        std::shared_ptr<const LayerFile> OpenLayer(const std::filesystem::path& path, Header& header, uint64_t& size)
        {
            std::error_code error;
            size = std::filesystem::file_size(path, error);
            const std::u8string name = path.u8string();
            const PlatformFile handle =
                error ? InvalidPlatformFile : PlatformOpenFile(reinterpret_cast<const char*>(name.c_str()));
            if (handle == InvalidPlatformFile)
                return nullptr;
            auto file = std::make_shared<LayerFile>(handle);
            if (!ReadExactly(handle, &header, sizeof(header), 0) || memcmp(header.magic, Magic, sizeof(Magic)) != 0 ||
                header.list < HeaderSize || header.list > size || size - header.list > UINT32_MAX)
                return nullptr;
            return file;
        }
    }

    LayerFile::~LayerFile() { PlatformCloseFile(file); }

    LayeredFile::LayeredFile(uint32_t ownSize) : m_ownSize(ownSize), m_size(ownSize)
    {
        if (ownSize != 0)
            m_parts[0] = { 0, ownSize, 0, nullptr };
    }

    void LayeredFile::Put(LayerPart part)
    {
        if (part.size == 0)
            return;
        const uint64_t end = uint64_t(part.at) + part.size;
        auto it = m_parts.upper_bound(part.at);
        if (it != m_parts.begin())
            --it;
        while (it != m_parts.end() && it->first < end)
        {
            const LayerPart old = it->second;
            const uint64_t oldEnd = uint64_t(old.at) + old.size;
            if (oldEnd <= part.at)
            {
                ++it;
                continue;
            }
            it = m_parts.erase(it);
            if (old.at < part.at)
                m_parts[old.at] = { old.at, part.at - old.at, old.from, old.layer };
            if (oldEnd > end)
                it = m_parts
                         .insert_or_assign(uint32_t(end),
                             LayerPart{ uint32_t(end), uint32_t(oldEnd - end), old.from + (end - old.at), old.layer })
                         .first;
        }
        Grow(uint32_t(end));
        m_parts[part.at] = std::move(part);
    }

    int64_t LayeredFile::Read(uint8_t* into, uint32_t bytes, uint64_t at, const ReadOwn& own) const
    {
        if (at >= m_size)
            return 0;
        bytes = uint32_t(std::min<uint64_t>(bytes, m_size - at));
        auto it = m_parts.upper_bound(uint32_t(at));
        if (it != m_parts.begin())
            --it;
        for (uint32_t done = 0; done < bytes;)
        {
            const uint64_t place = at + done;
            uint32_t count = bytes - done;
            while (it != m_parts.end() && uint64_t(it->second.at) + it->second.size <= place)
                ++it;
            if (it == m_parts.end() || it->second.at > place)
            {
                if (it != m_parts.end())
                    count = uint32_t(std::min<uint64_t>(count, it->second.at - place));
                memset(into + done, 0, count);
                done += count;
                continue;
            }
            const LayerPart& part = it->second;
            const uint64_t inside = place - part.at;
            count = uint32_t(std::min<uint64_t>(count, part.size - inside));
            const int64_t got = part.layer != nullptr
                                    ? PlatformReadFile(part.layer->file, into + done, count, part.from + inside)
                                    : own(into + done, count, part.from + inside);
            if (got <= 0) // these bytes exist: an end here is a file cut short since
                return done != 0 ? int64_t(done) : -1;
            done += uint32_t(got);
        }
        return bytes;
    }

    bool LayerWriter::Open(const std::filesystem::path& path, uint32_t version)
    {
        m_file.open(path, std::ios::binary | std::ios::trunc);
        const char empty[HeaderSize] = {};
        m_file.write(empty, HeaderSize);
        m_end = HeaderSize;
        m_version = version;
        return m_file.good();
    }

    void LayerWriter::File(const std::string& path, uint32_t ownSize, uint32_t size)
    {
        m_entries.push_back({ path, ownSize, std::max(ownSize, size), {} });
    }

    void LayerWriter::Put(uint32_t at, const void* data, uint32_t size)
    {
        m_entries.back().parts.push_back({ at, size, m_end });
        m_file.write(static_cast<const char*>(data), std::streamsize(size));
        m_end += size;
    }

    void LayerWriter::Move(uint32_t at, uint64_t from, uint32_t size)
    {
        m_entries.back().parts.push_back({ at, size, from | OwnBit });
    }

    bool LayerWriter::Finish()
    {
        auto number = [this](auto value) { m_file.write(reinterpret_cast<const char*>(&value), sizeof(value)); };
        number(uint32_t(m_entries.size()));
        for (const Entry& entry : m_entries)
        {
            number(uint32_t(entry.path.size()));
            m_file.write(entry.path.data(), std::streamsize(entry.path.size()));
            number(entry.ownSize);
            number(entry.size);
            number(uint32_t(entry.parts.size()));
            for (const Part& part : entry.parts)
            {
                number(part.at);
                number(part.size);
                number(part.from);
            }
        }
        // Its header last: a list that could not be written whole leaves a file that is not a layer.
        m_file.flush();
        if (!m_file.good())
            return false;
        Header header{ {}, m_version, 0, m_end };
        memcpy(header.magic, Magic, sizeof(Magic));
        m_file.seekp(0);
        m_file.write(reinterpret_cast<const char*>(&header), sizeof(header));
        m_file.close();
        return !m_file.fail();
    }

    uint32_t LayerVersion(const std::filesystem::path& path)
    {
        Header header;
        uint64_t size = 0;
        return OpenLayer(path, header, size) != nullptr ? header.version : 0;
    }

    bool ReadLayer(const std::filesystem::path& path, uint32_t version,
        const std::function<LayeredFile*(const std::string& path)>& find, std::string& error)
    {
        Header header;
        uint64_t size = 0;
        const std::shared_ptr<const LayerFile> layer = OpenLayer(path, header, size);
        if (layer == nullptr || header.version != version)
        {
            error = layer == nullptr ? "it is missing or not whole" : "another version made it";
            return false;
        }
        std::vector<uint8_t> list(size_t(size - header.list));
        if (!ReadExactly(layer->file, list.data(), uint32_t(list.size()), header.list))
        {
            error = "it cannot be read";
            return false;
        }

        struct Laid
        {
            LayeredFile* file;
            uint32_t size;
            std::vector<LayerPart> parts;
        };
        std::vector<Laid> laid;
        Reader reader{ list };
        const uint32_t files = reader.Number<uint32_t>();
        for (uint32_t i = 0; i < files && reader.ok; i++)
        {
            const std::string name = reader.Text(reader.Number<uint32_t>());
            const auto ownSize = reader.Number<uint32_t>();
            Laid file{ reader.ok ? find(name) : nullptr, reader.Number<uint32_t>(), {} };
            const auto parts = reader.Number<uint32_t>();
            if (!reader.ok)
                break;
            if (file.file == nullptr || file.file->OwnSize() != ownSize)
            {
                error = "it was made for another version of the game (" + name + ")";
                return false;
            }
            for (uint32_t p = 0; p < parts && reader.ok; p++)
            {
                LayerPart part;
                part.at = reader.Number<uint32_t>();
                part.size = reader.Number<uint32_t>();
                part.from = reader.Number<uint64_t>();
                const bool own = (part.from & OwnBit) != 0;
                part.from &= ~OwnBit;
                const uint64_t end = own ? ownSize : header.list;
                if (part.from > end || part.size > end - part.from || uint64_t(part.at) + part.size > file.size)
                    reader.ok = false;
                if (!own)
                    part.layer = layer;
                file.parts.push_back(std::move(part));
            }
            laid.push_back(std::move(file));
        }
        if (!reader.ok)
        {
            error = "it is damaged";
            return false;
        }
        for (Laid& file : laid)
        {
            file.file->Grow(file.size);
            for (LayerPart& part : file.parts)
                file.file->Put(std::move(part));
        }
        return true;
    }
}

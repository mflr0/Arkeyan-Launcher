#include "disc/ctr.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <system_error>

namespace disc
{
    namespace
    {
        constexpr uint32_t NcchHeaderSize = 0x200;
        constexpr uint32_t ExtendedHeaderSize = 0x400;
        constexpr uint32_t ExeFsHeaderSize = 0x200;
        constexpr uint32_t ExeFsEntries = 10;
        constexpr uint32_t CiaHeaderSize = 0x2020;
        constexpr uint32_t RomFsNone = 0xFFFFFFFF;
        constexpr uint32_t MetadataLimit = 64u << 20; // a RomFS's tables; the five games' are under 1 MiB

        uint16_t Le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
        uint32_t Le32(const uint8_t* p)
        {
            return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
        }
        uint64_t Le64(const uint8_t* p) { return Le32(p) | uint64_t(Le32(p + 4)) << 32; }
        uint16_t Be16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }
        uint32_t Be32(const uint8_t* p)
        {
            return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
        }
        uint64_t Be64(const uint8_t* p) { return uint64_t(Be32(p)) << 32 | Be32(p + 4); }
        uint64_t Align(uint64_t value, uint64_t to) { return (value + to - 1) / to * to; }

        std::string Text(const uint8_t* p, size_t size)
        {
            size_t n = 0;
            while (n < size && p[n])
                n++;
            return std::string(reinterpret_cast<const char*>(p), n);
        }

        // A RomFS name (UTF-16) as UTF-8. Empty when it could escape its folder or is not valid UTF-16.
        std::string Name(const uint8_t* p, uint32_t bytes)
        {
            std::string out;
            for (uint32_t i = 0; i + 1 < bytes; i += 2)
            {
                uint32_t c = Le16(p + i);
                if (c >= 0xD800 && c < 0xDC00)
                {
                    if (i + 3 >= bytes)
                        return {};
                    const uint32_t low = Le16(p + i + 2);
                    if (low < 0xDC00 || low >= 0xE000)
                        return {};
                    c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
                    i += 2;
                }
                else if (c >= 0xDC00 && c < 0xE000)
                    return {};
                if (c == 0 || c == '/' || c == '\\' || c == ':')
                    return {};
                if (c < 0x80)
                    out += char(c);
                else if (c < 0x800)
                {
                    out += char(0xC0 | c >> 6);
                    out += char(0x80 | (c & 0x3F));
                }
                else if (c < 0x10000)
                {
                    out += char(0xE0 | c >> 12);
                    out += char(0x80 | (c >> 6 & 0x3F));
                    out += char(0x80 | (c & 0x3F));
                }
                else
                {
                    out += char(0xF0 | c >> 18);
                    out += char(0x80 | (c >> 12 & 0x3F));
                    out += char(0x80 | (c >> 6 & 0x3F));
                    out += char(0x80 | (c & 0x3F));
                }
            }
            if (out == "." || out == "..")
                return {};
            return out;
        }
    }

    bool CtrDecompressCode(const uint8_t* in, size_t size, std::vector<uint8_t>& out)
    {
        // The last 8 bytes: the compressed part's size (from the end, footer included) and the footer's size, then
        // what decompression adds. The part is read backwards from below the footer, and written backwards from the
        // end of the larger buffer; what lies below it is stored as is.
        out.clear();
        if (size < 8)
            return false;
        const uint32_t footer = Le32(in + size - 8);
        const uint32_t compressed = footer & 0xFFFFFF, footerSize = footer >> 24;
        const uint32_t added = Le32(in + size - 4);
        if (footerSize < 8 || footerSize > compressed || compressed > size || added > 0x10000000)
            return false;
        out.assign(in, in + size);
        out.resize(size + added);
        const size_t bottom = size - compressed;
        size_t src = size - footerSize, dst = out.size();
        while (src > bottom)
        {
            uint8_t flags = in[--src];
            for (int bit = 0; bit < 8 && src > bottom; bit++, flags <<= 1)
            {
                if (flags & 0x80)
                {
                    if (src < bottom + 2)
                        return false;
                    const uint32_t hi = in[--src];
                    const uint32_t code = hi << 8 | in[--src];
                    const size_t length = (code >> 12) + 3, distance = (code & 0xFFF) + 3;
                    if (dst < bottom + length)
                        return false;
                    for (size_t i = 0; i < length; i++)
                    {
                        dst--;
                        if (dst + distance >= out.size())
                            return false;
                        out[dst] = out[dst + distance];
                    }
                }
                else
                {
                    if (dst <= bottom)
                        return false;
                    out[--dst] = in[--src];
                }
            }
        }
        return true;
    }

    CtrTitle::~CtrTitle()
    {
        if (m_file != InvalidPlatformFile)
            PlatformCloseFile(m_file);
    }

    bool CtrTitle::Read(uint64_t offset, void* out, uint64_t size) const
    {
        if (m_file == InvalidPlatformFile || offset > m_fileSize || size > m_fileSize - offset)
            return false;
        auto* bytes = static_cast<uint8_t*>(out);
        while (size)
        {
            const uint32_t piece = uint32_t(std::min<uint64_t>(size, 1u << 30));
            if (PlatformReadFile(m_file, bytes, piece, offset) != int64_t(piece))
                return false;
            bytes += piece;
            offset += piece;
            size -= piece;
        }
        return true;
    }

    bool CtrTitle::Open(const char* path, std::string& error)
    {
        if (m_file != InvalidPlatformFile)
            PlatformCloseFile(m_file);
        m_fileSize = m_ncch = m_programId = m_romFsOffset = m_romFsSize = 0;
        m_productCode.clear();
        m_program = {};
        m_exeFs.clear();
        m_files.clear();
        m_file = PlatformOpenFile(path);
        if (m_file == InvalidPlatformFile)
        {
            error = "cannot open the file";
            return false;
        }
        std::error_code ec;
        m_fileSize = std::filesystem::file_size(
            std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(path))), ec);
        if (ec)
        {
            error = "cannot read the file's size";
            return false;
        }
        return FindNcch(error) && ReadNcch(error);
    }

    bool CtrTitle::FindNcch(std::string& error)
    {
        uint8_t head[0x200];
        if (!Read(0, head, sizeof(head)))
        {
            error = "not a 3DS file: too short";
            return false;
        }
        if (memcmp(head + 0x100, "NCCH", 4) == 0)
        {
            m_ncch = 0;
            return true;
        }
        if (memcmp(head + 0x100, "NCSD", 4) == 0)
        {
            // A cartridge: partition 0 is the game, in media units of 0x200 << flags[6].
            const uint8_t exponent = head[0x188 + 6];
            if (exponent > 20)
            {
                error = "damaged cartridge header";
                return false;
            }
            m_ncch = uint64_t(Le32(head + 0x120)) * (0x200u << exponent);
            if (m_ncch == 0 || Le32(head + 0x124) == 0)
            {
                error = "the cartridge has no game partition";
                return false;
            }
            return true;
        }
        if (Le32(head) == CiaHeaderSize)
        {
            // An installable title: the certificates, the ticket, the title metadata and the contents, each from a
            // 64-byte boundary. The metadata lists the contents in order; content 0 is the game.
            const uint64_t certificates = Align(CiaHeaderSize, 64);
            const uint64_t ticket = Align(certificates + Le32(head + 0x08), 64);
            const uint64_t metadata = Align(ticket + Le32(head + 0x0C), 64);
            const uint32_t metadataSize = Le32(head + 0x10);
            const uint64_t contents = Align(metadata + metadataSize, 64);
            uint8_t signature[4];
            if (metadataSize > MetadataLimit || !Read(metadata, signature, 4))
            {
                error = "damaged installable title (CIA)";
                return false;
            }
            uint32_t header = 0;
            switch (Be32(signature))
            {
            case 0x10000: // RSA-4096, SHA-1 then SHA-256
            case 0x10003: header = 0x240; break;
            case 0x10001: // RSA-2048
            case 0x10004: header = 0x140; break;
            case 0x10002: // ECDSA
            case 0x10005: header = 0x80; break;
            default: error = "damaged installable title (CIA): unknown signature"; return false;
            }
            const uint32_t firstRecord = header + 0xC4 + 64 * 0x24;
            std::vector<uint8_t> tmd(metadataSize);
            if (firstRecord + 0x30 > metadataSize || !Read(metadata, tmd.data(), metadataSize))
            {
                error = "damaged installable title (CIA): title metadata";
                return false;
            }
            const uint8_t* record = tmd.data() + firstRecord;
            if (Be16(tmd.data() + header + 0x9E) == 0 || Be16(record + 4) != 0)
            {
                error = "the installable title (CIA) has no game content";
                return false;
            }
            if (Be16(record + 6) & 1)
            {
                error = "encrypted: the installable title (CIA) must be decrypted first";
                return false;
            }
            if (Be64(record + 8) < NcchHeaderSize)
            {
                error = "damaged installable title (CIA): content size";
                return false;
            }
            m_ncch = contents;
            return true;
        }
        error = "not a 3DS file (CIA, CCI/3DS or NCCH)";
        return false;
    }

    bool CtrTitle::ReadNcch(std::string& error)
    {
        uint8_t h[NcchHeaderSize];
        if (!Read(m_ncch, h, sizeof(h)) || memcmp(h + 0x100, "NCCH", 4) != 0)
        {
            error = "damaged 3DS file: no program content (NCCH)";
            return false;
        }
        const uint8_t* flags = h + 0x188;
        if (!(flags[7] & 0x04))
        {
            error = "encrypted: the game must be decrypted first";
            return false;
        }
        if (!(flags[5] & 0x02))
        {
            error = "the content is not a program";
            return false;
        }
        if (flags[6] > 20)
        {
            error = "damaged program header";
            return false;
        }
        const uint64_t unit = 0x200u << flags[6];
        m_programId = Le64(h + 0x118);
        m_productCode = Text(h + 0x150, 0x10);

        uint8_t x[ExtendedHeaderSize];
        if (Le32(h + 0x180) < ExtendedHeaderSize || !Read(m_ncch + NcchHeaderSize, x, sizeof(x)))
        {
            error = "damaged program: no extended header";
            return false;
        }
        Program& p = m_program;
        p.title = Text(x, 8);
        p.compressedCode = x[0x0D] & 1;
        const auto segment = [&](const uint8_t* s) { return Segment{ Le32(s), Le32(s + 4), Le32(s + 8) }; };
        p.text = segment(x + 0x10);
        p.stackSize = Le32(x + 0x1C);
        p.readOnly = segment(x + 0x20);
        p.data = segment(x + 0x30);
        p.bssSize = Le32(x + 0x3C);
        p.saveDataSize = Le64(x + 0x1C0);
        for (uint32_t i = 0; i < 34; i++)
        {
            std::string name = Text(x + 0x250 + i * 8, 8);
            if (!name.empty())
                p.services.push_back(std::move(name));
        }
        for (uint32_t i = 0; i < 28; i++)
        {
            const uint32_t descriptor = Le32(x + 0x370 + i * 4);
            if ((descriptor & 0xFE000000) == 0xFC000000) // 1111110 then the release
                p.kernelRelease = descriptor & 0xFFFF;
        }
        for (const Segment* s : { &p.text, &p.readOnly, &p.data })
            if (uint64_t(s->size) > uint64_t(s->pages) * 0x1000)
            {
                error = "damaged extended header: a segment larger than its pages";
                return false;
            }

        const uint64_t exeFs = uint64_t(Le32(h + 0x1A0)) * unit, exeFsSize = uint64_t(Le32(h + 0x1A4)) * unit;
        const uint64_t romFs = uint64_t(Le32(h + 0x1B0)) * unit, romFsSize = uint64_t(Le32(h + 0x1B4)) * unit;
        if (!exeFsSize)
        {
            error = "damaged program: no ExeFS";
            return false;
        }
        if (!ReadExeFs(m_ncch + exeFs, exeFsSize, error))
            return false;
        return !romFsSize || ReadRomFs(m_ncch + romFs, romFsSize, error);
    }

    bool CtrTitle::ReadExeFs(uint64_t offset, uint64_t size, std::string& error)
    {
        uint8_t h[ExeFsHeaderSize];
        if (size < ExeFsHeaderSize || !Read(offset, h, sizeof(h)))
        {
            error = "damaged ExeFS";
            return false;
        }
        for (uint32_t i = 0; i < ExeFsEntries; i++)
        {
            const uint8_t* e = h + i * 16;
            std::string name = Text(e, 8);
            if (name.empty())
                continue;
            const uint64_t at = Le32(e + 8);
            const uint32_t length = Le32(e + 12);
            if (at + length > size - ExeFsHeaderSize || offset + ExeFsHeaderSize + at + length > m_fileSize)
            {
                error = "damaged ExeFS: " + name + " past its end";
                return false;
            }
            m_exeFs.push_back({ std::move(name), offset + ExeFsHeaderSize + at, length });
        }
        if (std::none_of(m_exeFs.begin(), m_exeFs.end(), [](const ExeFsEntry& e) { return e.name == ".code"; }))
        {
            error = "damaged ExeFS: no .code";
            return false;
        }
        return true;
    }

    bool CtrTitle::ReadRomFs(uint64_t offset, uint64_t size, std::string& error)
    {
        // The IVFC hash tree; its level 3 is the file system, after the master hash, on its block size.
        uint8_t ivfc[0x60];
        if (offset > m_fileSize || size > m_fileSize - offset)
        {
            error = "damaged RomFS: the file is cut short";
            return false;
        }
        if (size < sizeof(ivfc) || !Read(offset, ivfc, sizeof(ivfc)) || memcmp(ivfc, "IVFC", 4) != 0 ||
            Le32(ivfc + 4) != 0x10000)
        {
            error = "damaged RomFS: no IVFC header";
            return false;
        }
        const uint32_t masterHash = Le32(ivfc + 8), blockLog2 = Le32(ivfc + 0x4C);
        const uint64_t levelSize = Le64(ivfc + 0x44);
        if (blockLog2 < 6 || blockLog2 > 24 || masterHash > size)
        {
            error = "damaged RomFS: IVFC header";
            return false;
        }
        const uint64_t level = Align(sizeof(ivfc) + masterHash, uint64_t(1) << blockLog2);
        uint8_t l3[0x28];
        if (level + sizeof(l3) > size || levelSize > size - level || !Read(offset + level, l3, sizeof(l3)) ||
            Le32(l3) != sizeof(l3))
        {
            error = "damaged RomFS: no file system";
            return false;
        }
        m_romFsOffset = offset + level;
        m_romFsSize = levelSize;
        const uint32_t dirAt = Le32(l3 + 0x0C), dirSize = Le32(l3 + 0x10);
        const uint32_t fileAt = Le32(l3 + 0x1C), fileSize = Le32(l3 + 0x20), dataAt = Le32(l3 + 0x24);
        if (dirSize > MetadataLimit || fileSize > MetadataLimit || dirAt + uint64_t(dirSize) > levelSize ||
            fileAt + uint64_t(fileSize) > levelSize || dataAt > levelSize)
        {
            error = "damaged RomFS: tables past its end";
            return false;
        }
        std::vector<uint8_t> dirs(dirSize), files(fileSize);
        if (!Read(offset + level + dirAt, dirs.data(), dirSize) ||
            !Read(offset + level + fileAt, files.data(), fileSize))
        {
            error = "damaged RomFS: tables";
            return false;
        }
        const uint64_t data = offset + level + dataAt, dataSize = levelSize - dataAt;

        // Depth first from the root (directory 0, no name). Each entry is visited at most once, so a loop in the
        // links ends the walk as damaged.
        std::vector<bool> seenDir(dirSize / 4 + 1), seenFile(fileSize / 4 + 1);
        struct Pending
        {
            uint32_t dir;
            std::string path;
        };
        std::vector<Pending> stack{ { 0, "romfs" } };
        const auto bad = [&](const char* what) {
            error = std::string("damaged RomFS: ") + what;
            m_files.clear();
            return false;
        };
        while (!stack.empty())
        {
            Pending at = std::move(stack.back());
            stack.pop_back();
            if (at.dir % 4 || at.dir + uint64_t(0x18) > dirSize || seenDir[at.dir / 4])
                return bad("directory entry");
            seenDir[at.dir / 4] = true;
            const uint8_t* d = dirs.data() + at.dir;
            if (at.dir != 0)
                m_files.push_back({ at.path, 0, 0, true });
            for (uint32_t f = Le32(d + 0x0C); f != RomFsNone; f = Le32(files.data() + f + 4))
            {
                if (f % 4 || f + uint64_t(0x20) > fileSize || seenFile[f / 4])
                    return bad("file entry");
                seenFile[f / 4] = true;
                const uint8_t* e = files.data() + f;
                const uint32_t nameSize = Le32(e + 0x1C);
                if (f + uint64_t(0x20) + nameSize > fileSize)
                    return bad("file name");
                const std::string name = Name(e + 0x20, nameSize);
                const uint64_t at64 = Le64(e + 8), length = Le64(e + 0x10);
                if (name.empty() || at64 > dataSize || length > dataSize - at64)
                    return bad("file entry");
                m_files.push_back({ at.path + "/" + name, data + at64, length, false });
            }
            // Children pushed in reverse so they come out in their listed order.
            std::vector<Pending> children;
            for (uint32_t c = Le32(d + 8); c != RomFsNone;)
            {
                if (c % 4 || c + uint64_t(0x18) > dirSize || children.size() > dirSize / 0x18)
                    return bad("directory entry");
                const uint8_t* e = dirs.data() + c;
                const uint32_t nameSize = Le32(e + 0x14);
                if (c + uint64_t(0x18) + nameSize > dirSize)
                    return bad("directory name");
                const std::string name = Name(e + 0x18, nameSize);
                if (name.empty())
                    return bad("directory name");
                children.push_back({ c, at.path + "/" + name });
                c = Le32(e + 4);
            }
            stack.insert(
                stack.end(), std::make_move_iterator(children.rbegin()), std::make_move_iterator(children.rend()));
        }
        return true;
    }

    bool CtrTitle::ExeFsFile(const char* name, std::vector<uint8_t>& out) const
    {
        for (const ExeFsEntry& e : m_exeFs)
            if (e.name == name)
            {
                out.resize(e.size);
                return Read(e.offset, out.data(), e.size);
            }
        return false;
    }

    bool CtrTitle::ExtendedHeader(std::vector<uint8_t>& out) const
    {
        out.resize(ExtendedHeaderSize);
        return Read(m_ncch + NcchHeaderSize, out.data(), ExtendedHeaderSize);
    }

    bool CtrTitle::Code(std::vector<uint8_t>& out, std::string& error) const
    {
        std::vector<uint8_t> stored;
        if (!ExeFsFile(".code", stored))
        {
            error = "cannot read .code";
            return false;
        }
        if (!m_program.compressedCode)
            out = std::move(stored);
        else if (!CtrDecompressCode(stored.data(), stored.size(), out))
        {
            error = "damaged .code: its compression";
            return false;
        }
        const Program& p = m_program;
        const uint64_t needed = (uint64_t(p.text.pages) + p.readOnly.pages) * 0x1000 + p.data.size;
        if (out.size() < needed)
        {
            error = "damaged .code: shorter than its segments";
            return false;
        }
        return true;
    }
}

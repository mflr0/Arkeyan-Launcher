#include "launcher/edition_file.h"
#include "launcher/launcher.h"
#include "launcher/sha256.h"
#include "shared/collection/datadir.h"
#include "shared/disc/wiiu_title.h"
#include "shared/wiiu/loader/rpx.h"
#include <algorithm>
#include <fmt/format.h>
#include <image.h>
#include <iterator>
#include <map>
#include <set>
#include <vector>
#define MINIZ_HEADER_FILE_ONLY
#define MINIZ_NO_STDIO
#define MINIZ_NO_TIME
#define MINIZ_NO_ARCHIVE_APIS
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include <miniz.c>

namespace
{
    // The masks and the hash are the forge's (tools/arkeyan-builder/fingerprint.cpp): the fields a link changes (branch
    // targets, the halves of an address) are left out, so the same function has the same hash in another build.
    constexpr uint64_t FnvBasis = 0xCBF29CE484222325ull, FnvPrime = 0x100000001B3ull;
    constexpr uint32_t Bctr = 0x4E800420;

    uint32_t Word(const Image& image, uint32_t address)
    {
        const uint8_t* p = image.data.get() + (address - uint32_t(image.base));
        return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
    }

    uint64_t Mix(uint64_t hash, uint32_t word)
    {
        for (int shift = 24; shift >= 0; shift -= 8)
            hash = (hash ^ ((word >> shift) & 0xFF)) * FnvPrime;
        return hash;
    }

    // The register holding the high half, for an instruction that takes an address's low half: addi, ori, the D-form loads
    // and stores, ld and std.
    int LowHalfSource(uint32_t word)
    {
        const unsigned op = word >> 26;
        if (op == 24)
            return int((word >> 21) & 31);
        return op == 14 || (op >= 32 && op <= 55) || op == 58 || op == 62 ? int((word >> 16) & 31) : 0;
    }

    std::optional<uint32_t> CallTarget(uint32_t address, uint32_t word)
    {
        if (word >> 26 != 18 || (word & 3) != 1) // bl, relative
            return {};
        const uint32_t offset = word & 0x03FFFFFC;
        return address + (offset & 0x02000000 ? offset - 0x04000000 : offset);
    }

    using Ranges = std::vector<std::pair<uint32_t, uint32_t>>; // [start, end)

    bool Holds(const Ranges& code, uint32_t address)
    {
        return (address & 3) == 0 && std::ranges::any_of(code, [&](const auto& range) {
            return address >= range.first && address < range.second;
        });
    }

    // A function's line: where, how long, its hash, what it calls, the addresses it builds and, when it has a jump table,
    // the hash of how it starts.
    std::string Line(const Image& image, const Ranges& code, uint32_t start, uint32_t words)
    {
        const uint64_t end = image.base + image.size;
        constexpr uint32_t DispatchWords = 12; // a table's address is built right before its jump
        uint64_t hash = FnvBasis, tables = FnvBasis;
        uint32_t high[32] = {}, loaded = 0;
        bool jumps = false;
        std::string calls, refs;
        std::vector<std::pair<uint32_t, uint32_t>> built; // at which word, the address
        for (uint32_t i = 0; i < words; i++)
        {
            const uint32_t address = start + i * 4, word = Word(image, address);
            uint32_t masked = word;
            if (word >> 26 == 18)
                masked = word & 0xFC000003;
            else if (word >> 26 == 15 && ((word >> 16) & 31) == 0) // lis
            {
                high[(word >> 21) & 31] = word << 16;
                loaded |= 1u << ((word >> 21) & 31);
                masked = word & 0xFFFF0000;
            }
            else if (const int source = LowHalfSource(word); source != 0 && (loaded >> source & 1) != 0)
            {
                masked = word & 0xFFFF0000;
                const uint32_t made = word >> 26 == 24 ? high[source] | (word & 0xFFFF)
                                                       : high[source] + uint32_t(int32_t(int16_t(word & 0xFFFF)));
                if (made >= image.base && made + 16ull <= end)
                {
                    refs += fmt::format("{}{:X}", refs.empty() ? "" : ",", made);
                    built.emplace_back(i, made);
                }
            }
            if (word == Bctr)
            {
                jumps = true;
                for (const auto& [at, table] : built)
                    for (uint32_t k = 0; at + DispatchWords >= i && k < 16; k += 4)
                    {
                        const uint32_t held = Word(image, table + k);
                        if (held < image.base || held >= end || Holds(code, held)) // data moves between two editions
                            tables = Mix(tables, held);
                    }
            }
            if (const auto target = CallTarget(address, word))
                calls += fmt::format("{}{:X}", calls.empty() ? "" : ",", *target);
            hash = Mix(hash, masked);
        }
        return fmt::format("{:X} {} {:016X} {} {} {}\n", start, words, hash, calls.empty() ? "-" : calls,
            refs.empty() ? "-" : refs, jumps ? fmt::format("{:016X}", tables) : "-");
    }
}

CodeMap MapCode(const Image& image)
{
    CodeMap map;
    Ranges code;
    map.text = "Sections: name, address, size, SHA-256\n";
    for (const Section& section : image.sections)
    {
        const uint64_t offset = section.base - image.base;
        if (section.base < image.base || offset + section.size > image.size)
            continue;
        std::string name = section.name.empty() ? "-" : section.name.substr(0, 8); // one of 8 letters has no end mark
        std::ranges::replace_if(name, [](char c) { return c <= ' ' || c > '~'; }, '?');
        map.text += fmt::format("{} {:X} {:X} {}\n", name, section.base, section.size,
            Sha256Hex({ image.data.get() + offset, section.size }));
        if (section.flags & SectionFlags_Code)
            code.emplace_back((uint32_t(section.base) + 3) & ~3u, uint32_t(section.base + section.size) & ~3u);
    }
    auto inCode = [&](uint32_t address) { return Holds(code, address); };

    // The functions the disc lists itself (.pdata: a start, then 22 bits of length), and where the others start: every
    // address called or held in the data.
    std::map<uint32_t, uint32_t> listed;
    std::set<uint32_t> starts;
    for (const Section& section : image.sections)
    {
        if (section.base < image.base || section.base - image.base + section.size > image.size)
            continue;
        const uint32_t from = (uint32_t(section.base) + 3) & ~3u, to = uint32_t(section.base + section.size) & ~3u;
        if (section.name == ".pdata")
        {
            for (uint32_t at = from; at + 8 <= to; at += 8)
                if (const uint32_t start = Word(image, at), words = Word(image, at + 4) >> 8 & 0x3FFFFF;
                    words != 0 && inCode(start) && inCode(start + (words - 1) * 4))
                    listed[start] = words;
            continue;
        }
        const bool isCode = (section.flags & SectionFlags_Code) != 0;
        for (uint32_t at = from; at < to; at += 4)
        {
            const uint32_t word = Word(image, at);
            if (const auto target = isCode ? CallTarget(at, word) : std::optional(word); target && inCode(*target))
                starts.insert(*target);
        }
    }

    size_t count = 0;
    std::string places, lines;
    auto add = [&](uint32_t start, uint32_t words) {
        while (words > 1 && Word(image, start + (words - 1) * 4) == 0) // the alignment after it: no instruction is zero
            words--;
        count++;
        places += fmt::format("{:X} {}\n", start, words);
        lines += Line(image, code, start, words);
    };
    for (const auto& [from, to] : code)
        for (uint32_t at = from; at < to;)
        {
            if (const auto known = listed.find(at); known != listed.end())
            {
                add(at, known->second);
                at += known->second * 4;
                continue;
            }
            uint32_t next = at + 4;
            if (Word(image, at) != 0)
            {
                while (next < to && Word(image, next) != 0 && !listed.contains(next) && !starts.contains(next))
                    next += 4;
                add(at, (next - at) / 4);
            }
            at = next;
        }
    map.functions = fmt::format("Functions: {}, places {}\n", count,
        Sha256Hex({ reinterpret_cast<const uint8_t*>(places.data()), places.size() }));
    map.text += "Code: address, words, hash, calls, addresses, jump tables\n" + lines;
    return map;
}

namespace
{
    // An executable's line for the summary, and the CRC-32 of every name a hook could take.
    void AddExecutable(EditionFile& file, std::string& names, const disc::WiiUTitle& title, const char* rpx)
    {
        const char* which = title.HasUpdate() ? "Executable of the update" : "Executable";
        std::string bytes;
        if (!title.Read(rpx, bytes))
            return;
        const auto* data = reinterpret_cast<const uint8_t*>(bytes.data());
        file.summary +=
            fmt::format("{}: {} bytes, SHA-256 {}\n", which, bytes.size(), Sha256Hex({ data, bytes.size() }));
        wiiu::loader::Rpx read;
        std::string error;
        if (!wiiu::loader::ReadRpx(data, bytes.size(), read, error))
            return;
        std::set<uint32_t> sums;
        for (const wiiu::loader::Symbol& symbol : read.symbols)
        {
            const std::string_view name = read.Name(symbol);
            if (symbol.section != 0 && symbol.section < read.sections.size() && !name.empty() &&
                std::ranges::all_of(
                    name,
                    [](char c) {
                        return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
                    }))
                sums.insert(
                    uint32_t(mz_crc32(MZ_CRC32_INIT, reinterpret_cast<const uint8_t*>(name.data()), name.size())));
        }
        names += fmt::format("{}, CRC-32 of its {} names:\n", which, sums.size());
        size_t column = 0;
        for (const uint32_t sum : sums)
            fmt::format_to(
                std::back_inserter(names), "{:08x}{}", sum, ++column % 16 == 0 || column == sums.size() ? "\n" : "");
    }
}

EditionFile MakeEditionFile(const std::string& path, const std::string& details, const std::string& update,
    std::atomic<uint64_t>* done, std::atomic<uint64_t>* total, const std::atomic<bool>* cancel)
{
    EditionFile file{ details, {} };
    if (const GameInfo* game = WiiUGameOfFolder(path))
    {
        // The game's executable (its .wua's update's when it holds one), then the update's.
        std::string names;
        const std::filesystem::path base = datadir::FromText(path);
        disc::WiiUTitle title;
        if (title.Open(base, {}) == disc::WiiUProblem::None)
            AddExecutable(file, names, title, game->wiiu.front().rpx);
        if (!update.empty() && title.Open(base, datadir::FromText(update)) == disc::WiiUProblem::None)
            AddExecutable(file, names, title, game->wiiu.front().rpx);
        file.text = file.summary + names;
        return file;
    }
    if (CtrGameOfFile(path) != nullptr) // the details hold its program's fingerprint
    {
        file.text = file.summary;
        return file;
    }
    const disccheck::Digest digest = disccheck::ComputeDigest(path, done, total, cancel);
    using Outcome = disccheck::Digest::Outcome;
    if (digest.outcome == Outcome::Cancelled)
        return file;
    file.summary += digest.outcome == Outcome::Done ? fmt::format("Disc files: {} files, {} bytes, SHA-256 {}\n",
                                                          digest.files, digest.bytes, digest.sha256)
                                                    : "Disc files: can't all be read (a damaged copy?)\n";
    CodeMap map;
    if (const Image image = ReadDiscImage(path); image.data != nullptr)
        map = MapCode(image);
    file.summary += map.functions;
    file.text = file.summary + map.text;
    return file;
}

EditionFileJob::~EditionFileJob()
{
    m_cancel = true;
    if (m_thread.joinable())
        m_thread.join();
}

void EditionFileJob::Start(const std::string& path, const std::string& details, const std::string& update)
{
    if (Running())
        return;
    m_done = m_cancel = false;
    m_bytes = m_total = 0;
    m_thread = std::thread([this, path, details, update] {
        m_result = MakeEditionFile(path, details, update, &m_bytes, &m_total, &m_cancel);
        m_done = true;
    });
}

float EditionFileJob::Fraction() const
{
    const uint64_t total = m_total;
    return total == 0 ? 0.0f : float(double(m_bytes.load()) / double(total));
}

std::optional<EditionFile> EditionFileJob::Take()
{
    if (!Running() || !m_done)
        return {};
    m_thread.join();
    return m_cancel ? EditionFile{} : std::move(m_result);
}

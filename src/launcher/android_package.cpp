#include "launcher/android_package.h"
#include "launcher/i18n.h"
#include "launcher/sha256.h"
#include "launcher/updater.h"
#include "miniz.h"
#include "shared/art/unity_assets.h"
#include "shared/collection/datadir.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <fmt/format.h>
#include <optional>

namespace androidpackage
{
    namespace
    {
        // The largest .apk hashed: the games' are under 60 MB, and a crafted zip may claim any size.
        constexpr uint64_t MaxApkSize = 512ull << 20;
        constexpr size_t BlockSize = 1u << 20;

        std::string Lower(std::string text)
        {
            for (char& c : text)
                c = char(std::tolower(static_cast<unsigned char>(c)));
            return text;
        }

        std::string BaseName(const std::string& name) { return name.substr(name.find_last_of("/\\") + 1); }

        class File
        {
        public:
            bool Open(const std::string& path)
            {
                m_io.reset(SDL_IOFromFile(path.c_str(), "rb"));
                const int64_t size = m_io ? SDL_GetIOSize(m_io.get()) : -1;
                m_size = size > 0 ? uint64_t(size) : 0;
                return m_size != 0;
            }
            uint64_t Size() const { return m_size; }
            bool Read(uint64_t offset, size_t size, void* out)
            {
                return offset <= m_size && size <= m_size - offset &&
                       SDL_SeekIO(m_io.get(), int64_t(offset), SDL_IO_SEEK_SET) == int64_t(offset) &&
                       SDL_ReadIO(m_io.get(), out, size) == size;
            }

        private:
            struct Close
            {
                void operator()(SDL_IOStream* io) const { SDL_CloseIO(io); }
            };
            std::unique_ptr<SDL_IOStream, Close> m_io;
            uint64_t m_size = 0;
        };

        class Zip
        {
        public:
            struct Entry
            {
                mz_uint index;
                std::string name;
                uint64_t size;
            };

            ~Zip()
            {
                if (m_open)
                    mz_zip_reader_end(&m_archive);
            }
            bool Open(const std::string& path)
            {
                if (!m_file.Open(path))
                    return false;
                m_archive.m_pIO_opaque = &m_file;
                m_archive.m_pRead = [](void* file, mz_uint64 offset, void* out, size_t size) -> size_t {
                    return static_cast<File*>(file)->Read(offset, size, out) ? size : 0;
                };
                m_open = mz_zip_reader_init(&m_archive, m_file.Size(), 0) != MZ_FALSE;
                if (!m_open)
                    return false;
                for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&m_archive); i++)
                    if (mz_zip_archive_file_stat stat; mz_zip_reader_file_stat(&m_archive, i, &stat) &&
                                                       !std::string_view(stat.m_filename).ends_with("/"))
                        m_entries.push_back({ i, stat.m_filename, stat.m_uncomp_size });
                return true;
            }
            const std::vector<Entry>& Entries() const { return m_entries; }

            // Every byte of an entry, its CRC checked; false when one can't be read or `take` returns false.
            bool Read(const Entry& entry, const std::function<bool(std::span<const uint8_t>)>& take)
            {
                auto callback = [](void* context, mz_uint64, const void* data, size_t size) -> size_t {
                    const auto& give = *static_cast<const std::function<bool(std::span<const uint8_t>)>*>(context);
                    return give({ static_cast<const uint8_t*>(data), size }) ? size : 0;
                };
                return mz_zip_reader_extract_to_callback(&m_archive, entry.index, callback,
                           const_cast<std::function<bool(std::span<const uint8_t>)>*>(&take), 0) != MZ_FALSE;
            }

            // Where an entry that is not compressed starts in the file.
            std::optional<uint64_t> StoredAt(const Entry& entry)
            {
                mz_zip_archive_file_stat stat;
                uint8_t header[30]; // the local header: its name and extra field's sizes are its last two words
                if (!mz_zip_reader_file_stat(&m_archive, entry.index, &stat) || stat.m_method != 0 ||
                    !m_file.Read(stat.m_local_header_ofs, sizeof header, header))
                    return std::nullopt;
                return stat.m_local_header_ofs + sizeof header + (header[26] | header[27] << 8) +
                       (header[28] | header[29] << 8);
            }

        private:
            File m_file;
            mz_zip_archive m_archive{};
            bool m_open = false;
            std::vector<Entry> m_entries;
        };

        bool IsBundle(const std::string& path) { return Lower(path).ends_with(".xapk"); }

        bool IsData(const std::string& name) { return Lower(name).ends_with(".obb"); }

        const GameInfo* OwnerOf(const std::string& apkSha256, const GameInfo& first)
        {
            auto owns = [&](const GameInfo& game) {
                return game.android != nullptr && apkSha256 == game.android->apkSha256;
            };
            if (owns(first))
                return &first;
            for (const GameInfo& game : g_games)
                if (owns(game))
                    return &game;
            return nullptr;
        }

        // Another release of a known game: its data file or its .apk is named after the game's package.
        const GameInfo* NamedAfter(const std::vector<std::string>& names, const GameInfo& first)
        {
            auto named = [&](const GameInfo& game) {
                return game.android != nullptr && std::any_of(names.begin(), names.end(), [&](const std::string& name) {
                    return name.find(game.android->package) != std::string::npos;
                });
            };
            if (named(first))
                return &first;
            for (const GameInfo& game : g_games)
                if (named(game))
                    return &game;
            return nullptr;
        }

        // Every byte of a file; false when one can't be read or `take` returns false.
        bool ReadWhole(File& file, const std::function<bool(std::span<const uint8_t>)>& take)
        {
            std::vector<uint8_t> block(BlockSize);
            for (uint64_t at = 0; at < file.Size(); at += block.size())
            {
                block.resize(size_t(std::min<uint64_t>(BlockSize, file.Size() - at)));
                if (!file.Read(at, block.size(), block.data()) || !take(block))
                    return false;
            }
            return true;
        }

        std::string HashOf(File& file)
        {
            Sha256 hash;
            return ReadWhole(file, [&](std::span<const uint8_t> data) { return hash.Update(data), true; })
                       ? hash.FinishHex()
                       : std::string();
        }

        // The data file beside an .apk: the one of the game that .apk belongs to, else the first by name.
        std::string DataBeside(const std::string& path)
        {
            const std::filesystem::path folder = datadir::FromText(path).parent_path();
            std::error_code error;
            if (File apk; apk.Open(path) && apk.Size() <= MaxApkSize)
                if (const std::string hash = HashOf(apk); !hash.empty())
                    for (const GameInfo& game : g_games)
                        if (game.android != nullptr && hash == game.android->apkSha256)
                            return datadir::Text(folder / game.android->data);
            std::string first;
            for (const auto& entry : std::filesystem::directory_iterator(folder.empty() ? "." : folder, error))
                if (std::string name = datadir::Text(entry.path());
                    IsData(name) && entry.is_regular_file(error) && (first.empty() || name < first))
                    first = std::move(name);
            return first;
        }
    }

    bool IsPackageName(const std::string& path)
    {
        const std::string name = Lower(path);
        return name.ends_with(".xapk") || name.ends_with(".apk");
    }

    GameSourceCheck Check(const std::string& path, const GameInfo& game, const GameSourceProgress& progress)
    {
        using enum GameSourceStatus;
        auto report = [&](float fraction) {
            if (progress)
                progress(fraction, Tr("Checking the file"));
        };
        report(0.10f);
        const char* const incomplete = N_("This file is incomplete. Copy or download it again.");
        const bool bundle = IsBundle(path);
        std::vector<std::string> hashes, names{ BaseName(path) };
        Zip zip;
        if (!zip.Open(path)) // the list of a zip is at its end: a file cut short has none
            return { Damaged, Tr(incomplete) };
        if (bundle)
        {
            for (const Zip::Entry& entry : zip.Entries())
            {
                names.push_back(BaseName(entry.name));
                if (!Lower(entry.name).ends_with(".apk") || entry.size > MaxApkSize)
                    continue;
                Sha256 hash;
                if (!zip.Read(entry, [&](std::span<const uint8_t> data) { return hash.Update(data), true; }))
                    return { Damaged, Tr(incomplete) };
                hashes.push_back(hash.FinishHex());
            }
        }
        else
        {
            File file;
            if (!file.Open(path) || file.Size() > MaxApkSize)
                return { NotXboxDisc, Tr("This isn't a Skylanders game the launcher knows.") };
            hashes.push_back(HashOf(file));
            if (hashes.back().empty())
                return { Unreadable, Tr("Can't read the file. Check that it's on this device.") };
        }
        report(0.80f);

        const GameInfo* owner = nullptr;
        std::string apk;
        for (const std::string& hash : hashes)
            if (owner == nullptr && (owner = OwnerOf(hash, game)) != nullptr)
                apk = hash;
        const GameInfo* named = owner != nullptr ? owner : NamedAfter(names, game);
        if (named == nullptr)
            return { NotXboxDisc, Tr("This isn't a Skylanders game the launcher knows.") };
        if (std::string_view(named->id) != game.id)
            return { WrongGame, Tf("This file is {}, not {}.", named->name, game.name), {}, named->id };
        if (owner == nullptr)
        {
            GameSourceCheck check{ WrongVersion,
                Tf("This isn't the original version {} of {}: another version, or a modified one.",
                    game.android->version, game.name) };
            check.discDetails =
                fmt::format("Arkeyan Launcher {}: a release it doesn't know\nGame: {}\n", LauncherVersion(), game.name);
            for (const std::string& hash : hashes)
                check.discDetails += "APK: SHA-256 " + hash + "\n";
            for (const std::string& name : names)
                if (IsData(name))
                    check.discDetails += "Data: " + name + "\n";
            return check;
        }
        if (bundle)
        {
            if (std::find(names.begin(), names.end(), game.android->data) == names.end())
                return { Damaged, Tr(incomplete) };
        }
        else
        {
            std::error_code error;
            if (!std::filesystem::is_regular_file(datadir::FromText(path).parent_path() / game.android->data, error))
                return { Damaged, Tf("The game's data is missing. Put {} beside this file, or choose the .xapk.",
                                      game.android->data) };
        }
        if (progress)
            progress(1.0f, Tr("Verified"));
        return { Ok, {}, "apk-" + apk };
    }

    disccheck::Digest DataDigest(const std::string& path, std::atomic<uint64_t>* done, std::atomic<uint64_t>* total,
        const std::atomic<bool>* cancel)
    {
        using Outcome = disccheck::Digest::Outcome;
        disccheck::Digest digest;
        Sha256 hash;
        auto take = [&](std::span<const uint8_t> data) {
            if (cancel != nullptr && *cancel)
                return false;
            hash.Update(data);
            digest.bytes += data.size();
            if (done != nullptr)
                *done = digest.bytes;
            return true;
        };
        bool whole = false;
        if (IsBundle(path))
        {
            Zip zip;
            if (!zip.Open(path))
                return digest;
            const auto& entries = zip.Entries();
            const auto data = std::find_if(
                entries.begin(), entries.end(), [](const Zip::Entry& entry) { return IsData(entry.name); });
            if (data == entries.end())
                return digest;
            digest.file = BaseName(data->name);
            if (total != nullptr)
                *total = data->size;
            whole = zip.Read(*data, take);
        }
        else
        {
            const std::string data = DataBeside(path);
            File file;
            if (data.empty() || !file.Open(data))
                return digest;
            digest.file = BaseName(data);
            if (total != nullptr)
                *total = file.Size();
            whole = ReadWhole(file, take);
        }
        if (cancel != nullptr && *cancel)
            digest.outcome = Outcome::Cancelled;
        else if (!whole)
            digest.outcome = Outcome::CutShort;
        else
        {
            digest.outcome = Outcome::Done;
            digest.files = 1;
            digest.file.clear();
            digest.sha256 = hash.FinishHex();
        }
        return digest;
    }

    art::Disc ReadData(const std::string& path)
    {
        using art::alchemy::IgaArchive;
        struct Data
        {
            File file;
            uint64_t base = 0;
            std::optional<IgaArchive> archive;

            std::optional<size_t> Find(const std::string& name) const
            {
                const std::optional<size_t> index = archive ? archive->Find(name) : std::nullopt;
                return index && archive->StoredAt(*index) ? index : std::nullopt;
            }
        };
        auto data = std::make_shared<Data>();
        uint64_t size = 0;
        if (IsBundle(path))
        {
            // shortcut: a data file compressed in its .xapk gives no pictures (they need random access); unpack the few
            // megabytes wanted if a store ever compresses them.
            Zip zip;
            if (zip.Open(path) && data->file.Open(path))
                for (const Zip::Entry& entry : zip.Entries())
                    if (const auto at = IsData(entry.name) && size == 0 ? zip.StoredAt(entry) : std::nullopt)
                        data->base = *at, size = entry.size;
        }
        else if (const std::string beside = DataBeside(path); !beside.empty() && data->file.Open(beside))
            size = data->file.Size();
        if (size != 0)
            data->archive =
                IgaArchive::Open([raw = data.get()](uint64_t offset, size_t count,
                                     uint8_t* out) { return raw->file.Read(raw->base + offset, count, out); },
                    size);
        if (!data->archive && size != 0) // a Unity game's data file is a zip
            return art::unity::ZipDisc([data](uint64_t offset, size_t count,
                                           uint8_t* out) { return data->file.Read(data->base + offset, count, out); },
                size);
        return {
            [data](const std::string& name) -> uint64_t {
                const auto index = data->Find(name);
                return index ? data->archive->Size(*index) : 0;
            },
            [data](const std::string& name, uint64_t offset, size_t count, uint8_t* out) {
                const auto index = data->Find(name);
                return index && offset <= data->archive->Size(*index) &&
                       count <= data->archive->Size(*index) - offset &&
                       data->file.Read(data->base + *data->archive->StoredAt(*index) + offset, count, out);
            },
            {},
        };
    }
}

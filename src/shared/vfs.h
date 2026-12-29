#pragma once

#include "shared/platform/platform.h"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace disc
{
    class LayeredFile;
    class WiiDisc;
    class WuaArchive;
}

// Read-only view of the game's files: the disc's XDVDFS file system read straight from the ISO, a folder holding a copy of
// them ("Copy the game data", host/collection/game_data.h), a Wii disc's RVZ image (its game partition, laid out as
// sys/ and files/: disc/wii_disc.h), or a Wii U game's decrypted folder or .wua archive (disc/wiiu_title.h): Open takes
// any of them.
class DiscFileSystem
{
public:
    struct Entry
    {
        uint64_t offset; // byte offset in the ISO (or the Wii game partition's data)
        uint32_t size;
        bool directory;
        std::string name; // as on the disc (paths are looked up in lowercase)
        std::string host; // folder mode: the file's path on the host (opened for each read: no handle is kept)
        std::shared_ptr<const disc::WuaArchive> archive = nullptr; // a .wua's file: `offset` is in its stream
        std::shared_ptr<disc::LayeredFile> layered = nullptr; // with AddLayer's parts; `size` is what it became
    };

    DiscFileSystem();
    DiscFileSystem(const DiscFileSystem&) = delete;
    DiscFileSystem& operator=(const DiscFileSystem&) = delete;
    ~DiscFileSystem();

    // `path`: a disc image, or a folder with the disc's files (it needs a default.xex), or a Wii disc's RVZ (it needs a
    // sys/main.dol), or a Wii U game's folder or .wua (code/app.xml).
    bool Open(const char* path);
    // A Wii U game's decrypted folder and its update's (null or empty: none), whose files win: what is in content/, its
    // paths from there ("archives/a.pak"). Open takes the base folder alone.
    bool OpenWiiU(const char* base, const char* update);
    // Lays a file of parts over the game's files (disc/layer.h). False with `error` set, and nothing changed.
    bool AddLayer(const std::filesystem::path& path, uint32_t version, std::string& error);
    bool FromFolder() const { return m_folder; }
    const disc::WiiDisc* Wii() const { return m_wii.get(); } // the Wii disc, when Open took one

    // `path` is relative to the disc root, any case, '\' or '/' separators. Empty means the root.
    const Entry* Find(const std::string& path) const;
    uint32_t Read(const Entry& entry, uint64_t position, void* buffer, uint32_t size) const;
    std::vector<uint8_t> ReadAll(const std::string& path) const;

    // The entries of a directory (`path` as for Find), sorted by name without case.
    std::vector<const Entry*> List(const std::string& path) const;

    // Every file (no directory) with its path as Find takes it (lowercase), sorted by path.
    std::vector<std::pair<std::string, const Entry*>> Files() const;

    static std::string Normalize(std::string path);

private:
    PlatformFile m_file = InvalidPlatformFile;
    uint64_t m_partition = 0;
    std::unordered_map<std::string, Entry> m_entries;
    uint64_t m_imageSize = 0; // the image file's length (0: unknown)
    std::unordered_set<uint32_t> m_directories; // the extents indexed so far, while Open walks
    bool m_folder = false;
    std::unique_ptr<disc::WiiDisc> m_wii;

    void Reset();
    uint32_t ReadOwn(const Entry& entry, uint64_t position, void* buffer, uint32_t size) const;
    bool IndexFolder(const std::string& path);
    bool OpenFolder(const char* path);
    bool OpenWii(const char* path);
    // A real disc's directories are a few sectors and a few levels deep.
    static constexpr uint32_t MaxDirectorySize = 16u << 20;
    static constexpr int MaxDirectoryDepth = 64;
    static constexpr size_t MaxEntries = 1u << 18;
    // False: the tree loops, is too deep or too big. Each directory extent is walked once (m_directories).
    bool IndexDirectory(uint32_t sector, uint32_t size, const std::string& prefix, int depth = 0);
};

extern DiscFileSystem g_disc;

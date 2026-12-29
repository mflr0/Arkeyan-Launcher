#pragma once

// A layer: a file made on the player's computer whose bytes take the place of parts of the game's own files, which stay
// as they are. A layered file is a list of parts, each from the layer or from the game's file (at another place too), so
// a file can grow, or have pieces of it moved, without being copied. Several layers lie on top of each other, the last
// one wins.
#include "shared/platform/platform.h"
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace disc
{
    class LayerFile
    {
    public:
        explicit LayerFile(PlatformFile file) : file(file) {}
        LayerFile(const LayerFile&) = delete;
        LayerFile& operator=(const LayerFile&) = delete;
        ~LayerFile();
        const PlatformFile file;
    };

    struct LayerPart
    {
        uint32_t at = 0, size = 0; // in the file the game sees
        uint64_t from = 0;         // where these bytes are: in `layer`, or in the game's own file when it is null
        std::shared_ptr<const LayerFile> layer;
    };

    // One file under its layers.
    class LayeredFile
    {
    public:
        // Bytes read into the buffer (0: the end), -1 on failure.
        using ReadOwn = std::function<int64_t(uint8_t* into, uint32_t bytes, uint64_t at)>;

        explicit LayeredFile(uint32_t ownSize);
        void Put(LayerPart part); // over what is there
        void Grow(uint32_t size) { m_size = size > m_size ? size : m_size; }
        uint32_t Size() const { return m_size; }
        uint32_t OwnSize() const { return m_ownSize; }
        // As ReadOwn. A place no part covers reads as zeros. Any thread.
        int64_t Read(uint8_t* into, uint32_t bytes, uint64_t at, const ReadOwn& own) const;

    private:
        std::map<uint32_t, LayerPart> m_parts; // by `at`, none over another
        uint32_t m_ownSize, m_size;
    };

    // Writes a layer: the parts in any order, then Finish. A file without Finish is refused by ReadLayer.
    class LayerWriter
    {
    public:
        bool Open(const std::filesystem::path& path, uint32_t version);
        // `path` as DiscFileSystem::Find takes it; `ownSize` is the game's file's, `size` what it becomes (at least).
        void File(const std::string& path, uint32_t ownSize, uint32_t size);
        // Of the last File: new bytes, or the game's own ones moved.
        void Put(uint32_t at, const void* data, uint32_t size);
        void Move(uint32_t at, uint64_t from, uint32_t size);
        bool Finish();

    private:
        struct Part
        {
            uint32_t at, size;
            uint64_t from;
        };
        struct Entry
        {
            std::string path;
            uint32_t ownSize, size;
            std::vector<Part> parts;
        };
        std::ofstream m_file;
        uint64_t m_end = 0;
        uint32_t m_version = 0;
        std::vector<Entry> m_entries;
    };

    // The version a layer was written with; 0: not a whole layer.
    uint32_t LayerVersion(const std::filesystem::path& path);
    // Lays `path` over `files`. `find` gives a path's LayeredFile (made at its first layer); null: the game has no such
    // file. False with `files` untouched: not a whole layer of `version`, or made for other game files.
    bool ReadLayer(const std::filesystem::path& path, uint32_t version,
        const std::function<LayeredFile*(const std::string& path)>& find, std::string& error);
}

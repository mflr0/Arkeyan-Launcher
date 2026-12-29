#pragma once

// A Wii U game from its decrypted folders: the base game (code/, content/, meta/) and, when the player has it, its update,
// a folder of the same shape whose files win over the base's. Encrypted titles are refused: no console key is used.
// The update is only ever the folder the player gave: FindUpdateBeside proposes one, it opens nothing.
// Either may be a .wua archive (disc/wua.h) instead of a folder; a game's archive that holds its update has it too.
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace disc
{
    class WuaArchive;

    // What code/app.xml and meta/meta.xml say of one folder.
    struct WiiUFolder
    {
        uint64_t titleId = 0; // 00050000xxxxxxxx a game, 0005000Exxxxxxxx its update
        uint32_t version = 0; // title_version
        // Of WUP-P-<product>: three characters for the game, the same in every region, then the region's ('E', 'P', 'J').
        // Empty when meta.xml is missing or does not say.
        std::string product;
        bool IsGame() const { return uint32_t(titleId >> 32) == 0x00050000; }
        bool IsUpdate() const { return uint32_t(titleId >> 32) == 0x0005000E; }
    };

    enum class WiiUProblem
    {
        None,
        NotAFolder, // no code/app.xml: not a decrypted Wii U title
        Damaged, // app.xml without a title ID, no content/, or an archive that cannot be read
        UpdateAlone, // the update given as the base game
        NotAGame, // neither a game nor an update (a system title, an add-on)
        NotAnUpdate, // the second folder is not an update
        OtherUpdate, // an update, of another game or region
    };
    const char* WiiUProblemText(WiiUProblem problem); // English, for a log; the launcher words its own

    // The title's folder for what the player picked: the folder itself, one of its code/, content/ and meta/, or a file of
    // code/ or meta/. A .wua stands for itself. Empty when none is a title's.
    std::filesystem::path WiiUTitleFolder(const std::filesystem::path& picked);
    // False with `problem` set: NotAFolder or Damaged. Of an archive: its game, else its update.
    bool ReadWiiUFolder(const std::filesystem::path& folder, WiiUFolder& out, WiiUProblem& problem);
    // The base game beside its update, or the update beside its base (the folders and archives next to `folder`); empty:
    // none.
    std::filesystem::path FindWiiUFolderBeside(const std::filesystem::path& folder, uint64_t titleId);
    // "North America", "Europe", "Japan": a product's last letter; "" for another.
    const char* WiiURegion(std::string_view product);
    constexpr uint64_t WiiUUpdateOf(uint64_t titleId) { return (titleId & 0xFFFFFFFFull) | 0x0005000E00000000ull; }
    constexpr uint64_t WiiUGameOf(uint64_t titleId) { return (titleId & 0xFFFFFFFFull) | 0x0005000000000000ull; }

    // Where a title's files are: a folder, or a folder of an archive (`inside`, with its last '/').
    struct WiiUSource
    {
        std::filesystem::path path;
        std::shared_ptr<const WuaArchive> archive; // null: a folder
        std::string inside;
    };

    class WiiUTitle
    {
    public:
        // `update` empty: the base game alone. A folder inside a title (content) or a file of it stands for the title.
        WiiUProblem Open(const std::filesystem::path& base, const std::filesystem::path& update);

        uint64_t TitleId() const { return m_game.titleId; }
        bool HasUpdate() const { return !m_update.path.empty(); }
        uint32_t Version() const { return HasUpdate() ? m_patch.version : m_game.version; }
        const std::string& Product() const { return m_game.product; }
        const std::filesystem::path& Base() const { return m_base.path; }
        const std::filesystem::path& Update() const { return m_update.path; } // empty without one
        // The host file for a path of the title ("code/game.rpx", "content/a.pak", any case), the update's copy first;
        // empty when neither has it, or when it is in an archive.
        std::filesystem::path Resolve(std::string_view path) const;
        // The same file's bytes, from a folder or an archive. False when it is missing or cannot be read.
        bool Read(std::string_view path, std::string& bytes) const;
        std::vector<WiiUSource> ContentFolders() const; // the base's, then its update's

    private:
        WiiUFolder m_game, m_patch;
        WiiUSource m_base, m_update;
    };
}

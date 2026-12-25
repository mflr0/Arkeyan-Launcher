#pragma once

// A Wii U game from its decrypted folders: the base game (code/, content/, meta/) and, when the player has it, its update,
// a folder of the same shape whose files win over the base's. Encrypted titles are refused: no console key is used.
// The update is only ever the folder the player gave: FindUpdateBeside proposes one, it opens nothing.
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace disc
{
    // What code/app.xml says of one folder.
    struct WiiUFolder
    {
        uint64_t titleId = 0; // 00050000xxxxxxxx a game, 0005000Exxxxxxxx its update
        uint32_t version = 0; // title_version
        bool IsGame() const { return uint32_t(titleId >> 32) == 0x00050000; }
        bool IsUpdate() const { return uint32_t(titleId >> 32) == 0x0005000E; }
    };

    enum class WiiUProblem
    {
        None,
        NotAFolder,   // no code/app.xml: not a decrypted Wii U title
        Damaged,      // app.xml without a title ID, or no content/
        UpdateAlone,  // the update given as the base game
        NotAGame,     // neither a game nor an update (a system title, an add-on)
        NotAnUpdate,  // the second folder is not an update
        OtherUpdate,  // an update, of another game or region
    };
    const char* WiiUProblemText(WiiUProblem problem); // English, for a log; the launcher words its own

    // The title's folder for what the player picked: the folder itself, one of its code/, content/ and meta/, or a file of
    // code/ or meta/. Empty when none is a title's.
    std::filesystem::path WiiUTitleFolder(const std::filesystem::path& picked);
    // False with `problem` set: NotAFolder or Damaged.
    bool ReadWiiUFolder(const std::filesystem::path& folder, WiiUFolder& out, WiiUProblem& problem);
    // The base game beside its update, or the update beside its base (the folders next to `folder`); empty: none.
    std::filesystem::path FindWiiUFolderBeside(const std::filesystem::path& folder, uint64_t titleId);
    constexpr uint64_t WiiUUpdateOf(uint64_t titleId) { return (titleId & 0xFFFFFFFFull) | 0x0005000E00000000ull; }
    constexpr uint64_t WiiUGameOf(uint64_t titleId) { return (titleId & 0xFFFFFFFFull) | 0x0005000000000000ull; }

    class WiiUTitle
    {
    public:
        // `update` empty: the base game alone. A folder inside a title (content) or a file of it stands for the title.
        WiiUProblem Open(const std::filesystem::path& base, const std::filesystem::path& update);

        uint64_t TitleId() const { return m_game.titleId; }
        bool HasUpdate() const { return !m_updateFolder.empty(); }
        uint32_t Version() const { return HasUpdate() ? m_update.version : m_game.version; }
        const std::filesystem::path& Base() const { return m_baseFolder; }
        const std::filesystem::path& Update() const { return m_updateFolder; } // empty without one
        // The host file for a path of the title ("code/game.rpx", "content/a.pak", any case), the update's copy first;
        // empty when neither has it.
        std::filesystem::path Resolve(std::string_view path) const;
        std::vector<std::filesystem::path> ContentFolders() const; // the base's, then its update's

    private:
        WiiUFolder m_game, m_update;
        std::filesystem::path m_baseFolder, m_updateFolder;
    };
}

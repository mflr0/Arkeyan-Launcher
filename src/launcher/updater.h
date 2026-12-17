#pragma once

// Updates from GitHub releases (docs/updates.md): the launcher itself (ArkeyanLauncher.exe, the .app, the AppImage) and, from
// a configurable repository, the player kit. No telemetry: one request to api.github.com for the latest release, at most
// once a day, then the asset. HTTPS is curl (curl.exe ships with Windows 10 and 11, as Arkeyan-Builder already relies on).
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

struct SemVer
{
    int major = 0, minor = 0, patch = 0;
    std::string pre; // "beta.1", "b1": before the release of the same numbers
    bool valid = false;
};
// "v1.2.3", "1.2", "kit-2.0.1-beta", "0.9.8b1" (the first digits found): invalid when there are none.
SemVer ParseSemVer(std::string_view text);
// <0, 0, >0. Pre-releases compare their numbers as numbers: 0.9.8b2 < 0.9.8b10 < 0.9.8.
int CompareSemVer(const SemVer& a, const SemVer& b);
inline bool IsNewer(std::string_view candidate, std::string_view current)
{
    SemVer a = ParseSemVer(candidate), b = ParseSemVer(current);
    return a.valid && b.valid && CompareSemVer(a, b) > 0;
}
// InstallKitZip's work folders beside the kits (<tag>.new, <tag>.old), left by a crash or a locked file: never a kit, and
// "v0.10.0b3.old" would read as 0.10.0, newer than the kit itself.
inline bool IsKitWorkFolder(std::string_view name) { return name.ends_with(".new") || name.ends_with(".old"); }
std::string LauncherVersion(); // the built version, "0.1.0", or a test build's "0.9.8b1"
// A test build's version ("0.9.8b1", "1.0.0-rc.1"): shown with a Beta badge, and it receives betas by default.
bool IsBetaVersion(std::string_view version);

struct ReleaseAsset
{
    std::string name, url;
    uint64_t size = 0;
};
struct ReleaseInfo
{
    std::string tag, name, notes, pageUrl;
    std::string repo; // "owner/name" it was asked of: its assets must be that owner's GitHub release downloads
    bool prerelease = false;
    std::vector<ReleaseAsset> assets;
};
bool ParseRelease(const std::string& json, ReleaseInfo& release, std::string* error = nullptr);
// GitHub's list of releases (an array, newest first); drafts are left out.
bool ParseReleaseList(const std::string& json, std::vector<ReleaseInfo>& releases, std::string* error = nullptr);
// The newest by version: final releases only, or test builds too with `betas`. Null when none has a version.
const ReleaseInfo* NewestRelease(const std::vector<ReleaseInfo>& releases, bool betas);
// Finals keep newer-only updates; leaving a test build for the final channel also permits an older final.
bool OfferLauncherRelease(const ReleaseInfo& release, std::string_view current, bool betas);
bool GameNeedsRebuild(std::string_view offered, std::string_view installed);
const ReleaseAsset* FindAsset(const ReleaseInfo& release, std::string_view name);
// An asset address the launcher downloads: https://github.com/<the repo's owner>/<name>/releases/download/... (the
// owner's, so a renamed repository still matches). With ARKEYAN_LAUNCHER_UPDATE_URL naming a local fake release (file://,
// the tests'), only file:// addresses.
bool TrustedAssetUrl(const std::string& url, const std::string& repo);
// The expected hash of `name` in a SHA256SUMS file ("<64 hex>  <name>" or "<hex> *<name>" lines); empty when absent.
std::string FindChecksum(const std::string& sums, std::string_view name);

// A game's entry in the hidden line of a release's notes (docs/updates.md): <!-- games: ssa=0.9.1 giants=0.8.1 -->. `kit` is the
// tag of that release, which holds the kit that builds this version.
struct GameUpdate
{
    std::string id, version, kit;
};
// Reads the first `<!-- games: id=X.Y.Z ... -->` comment of `notes` into `games` (cleared first). Ids are [a-z0-9]+, versions X.Y.Z;
// other entries are skipped. No such line: `games` stays empty.
void ParseGamesLine(const std::string& notes, const std::string& tag, std::vector<GameUpdate>& games);
// A kit the launcher never replaces (the player's own, Android's in its APK) builds only its own versions: each offered
// version becomes the one `kitVersions` gives (kit.txt's game_version.<id>), none when it has none.
void OfferKitVersions(std::vector<GameUpdate>& games, const std::map<std::string, std::string>& kitVersions);
// `text` without its HTML comments (the notes are shown to the player; the games line is not).
std::string StripHtmlComments(std::string text);

// The release asset for this OS: ArkeyanLauncher.exe, ArkeyanLauncher-macOS.zip, ArkeyanLauncher-x86_64.AppImage,
// ArkeyanLauncher-android-arm64.apk.
std::string LauncherAssetName();
// The kit's: skylanders-kit-windows-x64.zip, skylanders-kit-macos-arm64.zip, skylanders-kit-linux-x64.zip.
std::string KitAssetName();

// ---- Pieces (synchronous, tested on their own) ------------------------------------------------------------------------

// Where the latest release of "owner/name" is told; ARKEYAN_LAUNCHER_UPDATE_URL replaces it (file:// only, tests).
std::string LatestReleaseUrl(const std::string& repo);
// Where its recent releases, test builds included, are listed; with ARKEYAN_LAUNCHER_UPDATE_URL set, "releases.json" next to
// that file.
std::string ReleaseListUrl(const std::string& repo);

struct HttpResult
{
    bool ok = false;
    std::string error;
};
// Downloads `url` into `file` with curl. `progress` gets the bytes so far (about every 150 ms); setting `cancel` stops it.
HttpResult HttpDownload(const std::string& url, const std::filesystem::path& file,
    const std::function<void(uint64_t)>& progress = {}, const std::atomic<bool>* cancel = nullptr);

// Downloads `asset` of `release` into `folder`, then hashes it in fixed-size blocks against the release's SHA256SUMS asset.
// Without SHA256SUMS, or with another hash, it is refused (the file is deleted). Read failure or cancellation during the
// check also deletes it. Returns the file ("" and `error` otherwise).
std::filesystem::path DownloadVerified(const ReleaseInfo& release, std::string_view assetName,
    const std::filesystem::path& folder, const std::function<void(uint64_t)>& progress, const std::atomic<bool>* cancel,
    std::string& error);

// target -> target.old, fresh -> target; if the second move fails the first is undone. False and `error` on failure, with
// `target` as it was. The .old stays (a running exe can't delete itself): CleanupOldUpdate removes it at the next start.
bool ReplaceInPlace(const std::filesystem::path& target, const std::filesystem::path& fresh, std::string& error);
void CleanupOldUpdate(const std::filesystem::path& target);

// Unzips into `folder` (made if needed), refusing names that leave it, a zip past its size budget, and one that does not
// fit in the free space (`freeBytes`; < 0: ask the file system, tests set it). Unix file modes are kept.
bool ExtractZip(
    const std::filesystem::path& zip, const std::filesystem::path& folder, std::string& error, int64_t freeBytes = -1);

// What runs now and can be replaced: the exe (Windows), the .app (macOS, when its folder is writable), the AppImage
// (Linux, $APPIMAGE). Empty when none applies (a build run from a build folder): updates then open the release page.
std::filesystem::path LauncherSelf();

// Installs the kit zip over `kitFolder` (the folder holding Arkeyan-Builder or SSABuild; created when there is none): extracted next to it,
// then swapped in with ReplaceInPlace, so a failure leaves the old kit.
bool InstallKitZip(const std::filesystem::path& zip, const std::filesystem::path& kitFolder, std::string& error);

// Where the kit of release `tag` goes: kitRoot/<tag>.
std::filesystem::path KitFolderFor(const std::filesystem::path& kitRoot, const std::string& tag);

// The release tagged `tag` of "owner/name"; with ARKEYAN_LAUNCHER_UPDATE_URL set, "<tag>.json" next to that file.
std::string TaggedReleaseUrl(const std::string& repo, const std::string& tag);

// Downloads the kit for this OS into `kitRoot`/<release tag>/: from the release tagged `tag` (v<launcher version>), else
// the latest one; verified against its SHA256SUMS, then unpacked. Returns the folder ("" and `error` otherwise).
// `progress` gets the bytes so far and the asset's size (0 when unknown). `into`, when set, is the folder unpacked over
// instead (the Repair of a damaged kit that is not in kitRoot, docs/install.md "File check").
std::filesystem::path DownloadKit(const std::string& repo, const std::string& tag, const std::filesystem::path& kitRoot,
    const std::function<void(uint64_t, uint64_t)>& progress, const std::atomic<bool>* cancel, std::string& error,
    std::string* releaseTag = nullptr, const std::filesystem::path& into = {});

// DownloadKit on a thread, for the INSTALL card to poll.
class KitDownloader
{
public:
    enum class State
    {
        Idle,
        Running,
        Done,
        Failed,
        Cancelled
    };
    struct Snapshot_
    {
        State state = State::Idle;
        uint64_t done = 0, total = 0; // bytes
        std::string error, tag;
        std::filesystem::path folder;
    };
    ~KitDownloader()
    {
        Cancel();
        Join();
    }
    void Start(const std::string& repo, const std::string& tag, const std::filesystem::path& kitRoot,
        const std::filesystem::path& into = {});
    void Cancel() { m_cancel = true; }
    Snapshot_ Snapshot();
    bool Running() const { return m_running; }

private:
    void Join();
    std::mutex m_mutex;
    Snapshot_ m_state;
    std::thread m_thread;
    std::atomic<bool> m_running{ false }, m_cancel{ false };
};

// Remove only downloaded kit directories with valid versions newer than target; a failure stops the update.
bool PruneDownloadedKits(const std::filesystem::path& root, std::string_view target, std::string& error);
// Saves, figures and progress known to the launcher, including the other player profiles.
std::vector<std::filesystem::path> DowngradeDataPaths();
// Copy each existing source into a new sibling <name>-before-<version>-<YYYYMMDD-HHMMSS> folder.
// Never overwrite a copy or change a source. A missing source is fine; any read or copy failure returns false.
bool CopyDowngradeData(const std::vector<std::filesystem::path>& paths, std::string_view version, std::string& error,
    const std::string& stamp = {});

// ---- The manager the window polls -------------------------------------------------------------------------------------

class UpdateManager
{
public:
    enum class Phase
    {
        Idle,
        Checking,
        Copying,
        Downloading,
        Verifying,
        Installing,
        Done,
        Failed
    };
    struct Settings
    {
        std::string repo = "mflr0/Arkeyan-Launcher";
        std::string kitRepo;            // empty: no game updates (the default is the launcher's own repository)
        bool betas = false; // test builds too ("Receive betas"): the newest of the latest betas and finals
    };
    struct State
    {
        Phase phase = Phase::Idle;
        bool checked = false; // a check has answered
        std::string checkError; // why the last check failed
        bool launcherNewer = false; // the channel has an update to offer, including a return to an older final
        bool downgrade = false;
        ReleaseInfo launcher;
        ReleaseInfo kit; // the release that carries the games (its assets' sizes tell the download)
        std::vector<GameUpdate>
            games; // its notes' games line: what each game's latest version is (empty: none published)
        std::string doing; // "launcher" or "kit", what Downloading..Installing is for
        float progress = -1; // 0..1 while downloading, -1 when unknown
        std::string error; // why Failed
        bool restartNeeded = false; // the launcher was replaced: restart to use it
        std::string note; // e.g. "The installer was opened: drag Arkeyan Launcher to Applications."
    };

    ~UpdateManager()
    {
        Cancel();
        Join();
    }
    void Check(const Settings& settings); // the latest launcher release (and the games' manifest), in the background
    void UpdateLauncher(); // download, verify, replace; needs a Check that found one
    void Cancel() { m_cancel = true; }
    void Dismiss(); // clears a failure or a note

    State Snapshot();
    bool Busy() const { return m_busy; }

private:
    void Join();
    void SetPhase(Phase phase, const char* doing = "");
    void Fail(const std::string& message);

    std::mutex m_mutex;
    State m_state;
    Settings m_settings;
    std::thread m_thread;
    std::atomic<bool> m_busy{ false }, m_cancel{ false };
};

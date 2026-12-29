#pragma once

// "Ask for this version" (docs/launcher_ui.md): what it takes to support a disc nobody but the player has, in one file. The
// disc is read once: the fingerprint of its files (disc_check.h), then a map of its game code, to compare with the map of
// a supported disc (the forge's tools/editions/from_report.py --ours). Addresses, sizes and hashes only: no path, no name,
// no byte of the game. A Wii U game's executable keeps its names, which its port goes by: a hash of each is enough.
#include "launcher/disc_check.h"
#include <atomic>
#include <optional>
#include <string>
#include <thread>

struct Image;

// The loaded image of the disc's default.xex; no data when it can't be read. In launcher.cpp, beside the header checks.
Image ReadDiscImage(const std::string& path);

struct CodeMap
{
    std::string functions; // "Functions: <how many>, places <SHA-256 of every start and length>", one line
    std::string text;      // the sections, then one line per function
};
CodeMap MapCode(const Image& image);

struct EditionFile
{
    std::string summary; // for the form: the details, the files' fingerprint, the functions' line
    std::string text;    // the file: the summary, then the map
};
// `details`: GameSourceCheck::discDetails; `update`: a Wii U game's, when it is not in the game's own .wua. A Wii or Android
// game has no map: its file is the summary alone.
EditionFile MakeEditionFile(const std::string& path, const std::string& details, const std::string& update = {},
    std::atomic<uint64_t>* done = nullptr, std::atomic<uint64_t>* total = nullptr,
    const std::atomic<bool>* cancel = nullptr);

// The same on a worker thread, for the game page.
class EditionFileJob
{
public:
    ~EditionFileJob();
    void Start(const std::string& path, const std::string& details, const std::string& update = {});
    bool Running() const { return m_thread.joinable(); } // started and not yet taken
    void Cancel() { m_cancel = true; } // what it was reading no longer matters: Take gives an empty file
    float Fraction() const;
    std::optional<EditionFile> Take(); // once finished, once; empty when cancelled

private:
    std::thread m_thread;
    std::atomic<bool> m_done{ false }, m_cancel{ false };
    std::atomic<uint64_t> m_bytes{ 0 }, m_total{ 0 };
    EditionFile m_result;
};

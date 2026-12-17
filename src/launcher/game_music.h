#pragma once

// The game's main menu theme on its page, very softly (docs/launcher_ui.md, "Game music"). The theme is never shipped: the
// kit's Arkeyan-Builder decodes it from the player's own disc into <data>/<Game>/launcher-cache/menu_music.wav at the disc check,
// next to the game's pictures, and this file plays it with SDL audio (a looping 16-bit WAV: its "smpl" chunk is the loop).
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

struct SDL_AudioStream;

namespace gamemusic
{
    constexpr float FadeSeconds = 1.5f; // in, out, and between two games
    constexpr int DefaultVolume = 50;   // [launcher] game_music_volume, 0-100
    constexpr float DefaultGain = 0.12f; // the theme's gain at DefaultVolume: low, a background

    // The gain of a 0-100 level (clamped): DefaultGain at DefaultVolume, on a square law, so that the slider sounds even.
    float Gain(int volume);

    struct Track
    {
        uint32_t rate = 0;
        std::vector<int16_t> samples; // stereo, interleaved
        uint32_t loopStart = 0, loopEnd = 0; // in frames; loopEnd > loopStart
        uint32_t Frames() const { return uint32_t(samples.size() / 2); }
    };

    // A 16-bit PCM WAV of 1 or 2 channels (mono is doubled); its first "smpl" loop, else the whole file. Null if it is not one.
    std::shared_ptr<const Track> ParseWav(const std::vector<uint8_t>& file);
    std::shared_ptr<const Track> ReadWav(const std::filesystem::path& path);

    // <data>/<Game>/launcher-cache/menu_music.wav; empty when the game has no data folder.
    std::filesystem::path File(const std::string& game);

    // Makes File(game) with the kit's `builder --menu-music` from the disc `image` (a disc image or a copy's folder), if it is
    // missing or was decoded by a different kit build. A kit that cannot (an older one, a game without a theme) is remembered by its `kitVersion` in
    // menu_music.none, so it is asked once, not at every start. True when the file exists afterwards. Blocks (~1 s): run it on
    // the disc check's thread.
    bool Extract(const std::string& game, const std::string& image, const std::filesystem::path& builder,
        const std::string& kitVersion);

    // The fading mixer, apart from any device so that it can be checked: Play() makes `track` the one heard (fading in from
    // nothing, the others out, over FadeSeconds); Play(null) fades all out; Mute() fades everything out whatever is played.
    class Mixer
    {
    public:
        explicit Mixer(uint32_t outputRate) : m_rate(outputRate) {}
        void Play(std::shared_ptr<const Track> track);
        void Mute(bool muted, bool immediately = false);
        void SetVolume(int volume); // reached in a few milliseconds, without a click
        // `frames` stereo float frames, added into `out` (which the caller zeroed).
        void Render(float* out, uint32_t frames);
        bool Silent() const; // nothing audible and nothing to come
        float MasterGain() const { return m_master; }
        float GainOf(const std::shared_ptr<const Track>& track) const; // 0 when it is not playing

    private:
        struct Voice
        {
            std::shared_ptr<const Track> track;
            double position = 0; // in the track's frames
            float level = 0; // 0..1, towards `target`
            float target = 0;
        };
        uint32_t m_rate;
        std::vector<Voice> m_voices;
        float m_master = 1, m_masterTarget = 1;
        float m_gain = DefaultGain, m_gainTarget = DefaultGain;
    };

    struct Playback
    {
        std::string game;
        bool gamePage = true;
        bool running = false;
        bool installing = false;
        bool launching = false;
        bool muted = false;
        int volume = DefaultVolume;
    };

    // The page's player: opens SDL audio at the first track it is given, nothing otherwise (a machine without a sound device
    // stays silent). Call Update() every frame from the UI thread.
    // The output the music plays on: the default unless it is a portal's, never a portal's (a Traptanium portal with a
    // speaker can be an audio device, and Windows makes it the default when it is plugged in). `outputs`: SDL's
    // physical ids and names; 0 when every output is a portal's.
    bool IsPortalOutput(const std::string& name);
    uint32_t ChooseOutput(const std::string& defaultName, const std::vector<std::pair<uint32_t, std::string>>& outputs);
    // Trap Team's portal sound output (its settings page, the game's [trapteam.audio] portal_sound_device): every output
    // but a portal's, once each, in the system's order, then `saved` while it is not connected (false), so the choice
    // stays while a controller is unplugged.
    std::vector<std::pair<std::string, bool>> PortalSoundOutputs(
        const std::string& saved, const std::vector<std::string>& outputs);
    // The names of the system's playback outputs now (opens SDL's audio the first time).
    std::vector<std::string> PlaybackOutputNames();

    class Player
    {
    public:
        Player();
        ~Player();
        Player(const Player&) = delete;
        Player& operator=(const Player&) = delete;

        // `game`: the one whose page is shown, "" on the other pages and while a game runs; `muted`, `volume`: the speaker's
        // settings.
        void Update(const std::string& game, bool muted, int volume = DefaultVolume);
        void Update(const Playback& state)
        {
            Update(
                state.gamePage && !state.running && !state.installing && !state.launching ? state.game : std::string(),
                state.muted, state.volume);
        }
        bool HasTrack(const std::string& game); // the game's file is there (read on first ask)
        bool FadeComplete() const { return m_paused; }
        bool DeviceOpen() const { return m_stream != nullptr; }
        float GainForTest(const std::string& game); // the game's track's loudness now (0: not playing)

    private:
        void Open();
        static void Callback(void* user, SDL_AudioStream* stream, int additional, int total);
        struct Loaded
        {
            std::shared_ptr<const Track> track;
            std::filesystem::path file;
            std::filesystem::file_time_type modified{};
            uint64_t looked = 0;
        };
        std::vector<std::pair<std::string, Loaded>> m_tracks;
        Loaded& TrackOf(const std::string& game);
        std::unique_ptr<Mixer> m_mixer;
        struct Shared;
        std::unique_ptr<Shared> m_shared; // the mutex the callback and Update() share
        SDL_AudioStream* m_stream = nullptr;
        bool m_openFailed = false;
        bool m_paused = true;
        uint32_t m_output = 0; // the physical device the stream plays on
        std::string m_defaultName; // the system's default when it was chosen
        uint64_t m_nextCheck = 0;
    };
}

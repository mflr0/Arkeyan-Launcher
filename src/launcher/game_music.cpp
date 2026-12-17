#include "launcher/game_music.h"
#include "launcher/kit_extract.h"
#include "shared/art/game_art.h"
#include "shared/collection/datadir.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <mutex>

namespace gamemusic
{
    namespace
    {
        constexpr uint32_t OutputRate = 48000;
        constexpr float VolumeRampSeconds = 0.05f; // the whole range: a level change never steps
        constexpr const char* TrackName = "menu_music.wav";

        uint32_t Le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }
        uint16_t Le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }

        // The fade's curve: equal power, so that two games crossing keep one loudness.
        float Curve(float level) { return std::sin(level * 1.5707963f); }

        float Toward(float value, float target, float step)
        {
            return value < target ? std::min(target, value + step) : std::max(target, value - step);
        }
    }

    std::shared_ptr<const Track> ParseWav(const std::vector<uint8_t>& file)
    {
        if (file.size() < 12 || memcmp(file.data(), "RIFF", 4) != 0 || memcmp(file.data() + 8, "WAVE", 4) != 0)
            return nullptr;
        auto track = std::make_shared<Track>();
        uint32_t channels = 0, loopStart = 0, loopEnd = 0;
        bool format = false, loop = false;
        std::vector<int16_t> samples;
        for (size_t at = 12; at + 8 <= file.size();)
        {
            const uint32_t size = Le32(&file[at + 4]);
            const size_t body = at + 8, available = std::min<size_t>(size, file.size() - body);
            if (memcmp(&file[at], "fmt ", 4) == 0 && available >= 16)
            {
                channels = Le16(&file[body + 2]);
                track->rate = Le32(&file[body + 4]);
                format = Le16(&file[body]) == 1 && Le16(&file[body + 14]) == 16 && (channels == 1 || channels == 2);
            }
            else if (memcmp(&file[at], "smpl", 4) == 0 && available >= 60 && Le32(&file[body + 28]) >= 1)
            {
                loopStart = Le32(&file[body + 44]);
                loopEnd = Le32(&file[body + 48]) + 1; // the chunk's end is inclusive
                loop = true;
            }
            else if (memcmp(&file[at], "data", 4) == 0 && format)
            {
                const size_t count = available / 2 / channels * channels;
                samples.resize(count);
                for (size_t i = 0; i < count; i++)
                    samples[i] = int16_t(Le16(&file[body + 2 * i]));
                break;
            }
            at = body + size + (size & 1);
        }
        if (!format || samples.empty() || track->rate == 0)
            return nullptr;
        if (channels == 1)
        {
            track->samples.resize(samples.size() * 2);
            for (size_t i = 0; i < samples.size(); i++)
                track->samples[2 * i] = track->samples[2 * i + 1] = samples[i];
        }
        else
            track->samples = std::move(samples);
        const uint32_t frames = track->Frames();
        if (!loop || loopEnd > frames || loopStart >= loopEnd)
            loopStart = 0, loopEnd = frames;
        track->loopStart = loopStart;
        track->loopEnd = loopEnd;
        return track;
    }

    std::shared_ptr<const Track> ReadWav(const std::filesystem::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        if (!in)
            return nullptr;
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        return ParseWav(bytes);
    }

    std::filesystem::path File(const std::string& game)
    {
        std::filesystem::path folder = art::CacheFolder(game);
        return folder.empty() ? folder : folder / TrackName;
    }

    bool Extract(const std::string& game, const std::string& image, const std::filesystem::path& builder,
        const std::string& kitVersion)
    {
        // "2:": packet-count traversal replaced the incomplete decoder
        return kitextract::Extract(File(game), "--menu-music", image, builder, "2:" + kitVersion,
            [](const std::filesystem::path& file) { return ReadWav(file) != nullptr; });
    }

    void Mixer::Play(std::shared_ptr<const Track> track)
    {
        bool found = false;
        for (Voice& voice : m_voices)
        {
            voice.target = voice.track == track && track != nullptr ? 1.f : 0.f;
            found = found || voice.target > 0;
        }
        if (track != nullptr && !found)
            m_voices.push_back({ std::move(track), 0, 0, 1 });
    }

    float Gain(int volume)
    {
        const float level = float(std::clamp(volume, 0, 100)) / float(DefaultVolume);
        return DefaultGain * level * level;
    }

    void Mixer::SetVolume(int volume) { m_gainTarget = Gain(volume); }

    void Mixer::Mute(bool muted, bool immediately)
    {
        m_masterTarget = muted ? 0.f : 1.f;
        if (immediately)
            m_master = m_masterTarget;
    }

    bool Mixer::Silent() const
    {
        if ((m_master <= 0 && m_masterTarget <= 0) || (m_gain <= 0 && m_gainTarget <= 0))
            return true;
        return std::all_of(
            m_voices.begin(), m_voices.end(), [](const Voice& v) { return v.level <= 0 && v.target <= 0; });
    }

    float Mixer::GainOf(const std::shared_ptr<const Track>& track) const
    {
        for (const Voice& voice : m_voices)
            if (voice.track == track)
                return Curve(voice.level) * Curve(m_master) * m_gain;
        return 0;
    }

    void Mixer::Render(float* out, uint32_t frames)
    {
        const float step = 1.f / (FadeSeconds * float(m_rate));
        const float gainStep = Gain(100) / (VolumeRampSeconds * float(m_rate));
        for (uint32_t i = 0; i < frames; i++)
        {
            m_master = Toward(m_master, m_masterTarget, step);
            m_gain = Toward(m_gain, m_gainTarget, gainStep);
            const float master = Curve(m_master) * m_gain / 32768.f;
            for (Voice& voice : m_voices)
            {
                voice.level = Toward(voice.level, voice.target, step);
                if (voice.level <= 0)
                    continue;
                const Track& track = *voice.track;
                const uint32_t index = uint32_t(voice.position);
                const float fraction = float(voice.position - index);
                uint32_t next = index + 1;
                if (next >= track.loopEnd)
                    next = track.loopStart;
                const float gain = Curve(voice.level) * master;
                for (int c = 0; c < 2; c++)
                {
                    const float a = track.samples[2 * size_t(index) + c], b = track.samples[2 * size_t(next) + c];
                    out[2 * i + c] += (a + (b - a) * fraction) * gain;
                }
                voice.position += double(track.rate) / double(m_rate);
                const double length = double(track.loopEnd - track.loopStart);
                if (voice.position >= track.loopEnd)
                    voice.position = track.loopStart + std::fmod(voice.position - track.loopStart, length);
            }
        }
        m_voices.erase(std::remove_if(m_voices.begin(), m_voices.end(),
                           [](const Voice& v) { return v.level <= 0 && v.target <= 0; }),
            m_voices.end());
    }

    struct Player::Shared
    {
        std::mutex mutex;
    };

    Player::Player() : m_mixer(std::make_unique<Mixer>(OutputRate)), m_shared(std::make_unique<Shared>()) {}

    Player::~Player()
    {
        if (m_stream != nullptr)
            SDL_DestroyAudioStream(m_stream); // closes the device; waits for the callback
    }

    Player::Loaded& Player::TrackOf(const std::string& game)
    {
        for (auto& [id, loaded] : m_tracks)
            if (id == game)
            {
                return loaded;
            }
        Loaded loaded;
        loaded.file = File(game);
        loaded.looked = SDL_GetTicks();
        std::error_code error;
        if (!loaded.file.empty() && std::filesystem::is_regular_file(loaded.file, error))
        {
            loaded.track = ReadWav(loaded.file);
            loaded.modified = std::filesystem::last_write_time(loaded.file, error);
        }
        m_tracks.emplace_back(game, std::move(loaded));
        return m_tracks.back().second;
    }

    bool Player::HasTrack(const std::string& game)
    {
        Loaded& loaded = TrackOf(game);
        // A disc check may create or replace the cached file. Keep it playable when the disc is absent.
        const uint64_t now = SDL_GetTicks();
        if (now - loaded.looked >= 1000)
        {
            loaded.looked = now;
            std::error_code error;
            if (!loaded.file.empty() && std::filesystem::is_regular_file(loaded.file, error))
            {
                const auto modified = std::filesystem::last_write_time(loaded.file, error);
                if (!error && (loaded.track == nullptr || modified != loaded.modified))
                {
                    loaded.track = ReadWav(loaded.file);
                    loaded.modified = modified;
                }
            }
        }
        return loaded.track != nullptr;
    }

    float Player::GainForTest(const std::string& game)
    {
        std::shared_ptr<const Track> track = TrackOf(game).track;
        std::lock_guard lock(m_shared->mutex);
        return m_mixer->GainOf(track);
    }

    void Player::Callback(void* user, SDL_AudioStream* stream, int additional, int)
    {
        Player& self = *static_cast<Player*>(user);
        std::vector<float> buffer;
        for (int left = additional; left > 0;)
        {
            const uint32_t frames = std::min<uint32_t>(uint32_t(left) / (2 * sizeof(float)), 2048);
            if (frames == 0)
                break;
            buffer.assign(size_t(frames) * 2, 0.f);
            {
                std::lock_guard lock(self.m_shared->mutex);
                self.m_mixer->Render(buffer.data(), frames);
            }
            SDL_PutAudioStreamData(stream, buffer.data(), int(frames * 2 * sizeof(float)));
            left -= int(frames * 2 * sizeof(float));
        }
    }

    bool IsPortalOutput(const std::string& name)
    {
        std::string lower = name;
        for (char& c : lower)
            c = char(std::tolower(static_cast<unsigned char>(c)));
        for (const char* word : { "portal", "skylander", "spyro", "traptanium" })
            if (lower.find(word) != std::string::npos)
                return true;
        return false;
    }

    uint32_t ChooseOutput(const std::string& defaultName, const std::vector<std::pair<uint32_t, std::string>>& outputs)
    {
        if (!defaultName.empty() && !IsPortalOutput(defaultName))
            for (const auto& [id, name] : outputs)
                if (name == defaultName)
                    return id;
        for (const auto& [id, name] : outputs)
            if (!IsPortalOutput(name))
                return id;
        return 0;
    }

    std::vector<std::pair<std::string, bool>> PortalSoundOutputs(
        const std::string& saved, const std::vector<std::string>& outputs)
    {
        std::vector<std::pair<std::string, bool>> listed;
        bool savedListed = saved.empty();
        for (const std::string& name : outputs)
        {
            if (IsPortalOutput(name) ||
                std::any_of(listed.begin(), listed.end(), [&](const auto& seen) { return seen.first == name; }))
                continue;
            listed.emplace_back(name, true);
            savedListed |= name == saved;
        }
        if (!savedListed)
            listed.emplace_back(saved, false);
        return listed;
    }

    std::vector<std::string> PlaybackOutputNames()
    {
        std::vector<std::string> names;
        if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO))
            return names;
        int count = 0;
        if (SDL_AudioDeviceID* ids = SDL_GetAudioPlaybackDevices(&count))
        {
            for (int i = 0; i < count; i++)
                if (const char* name = SDL_GetAudioDeviceName(ids[i]))
                    names.push_back(name);
            SDL_free(ids);
        }
        return names;
    }

    namespace
    {
        std::string DefaultOutputName()
        {
            const char* name = SDL_GetAudioDeviceName(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK);
            return name != nullptr ? name : "";
        }
    }

    void Player::Open()
    {
        m_openFailed = true;
        if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
            return;
        // A physical device, never SDL's default: SDL moves a default-opened stream to a new default by itself, a portal too.
        std::vector<std::pair<uint32_t, std::string>> outputs;
        int count = 0;
        if (SDL_AudioDeviceID* ids = SDL_GetAudioPlaybackDevices(&count))
        {
            for (int i = 0; i < count; i++)
            {
                const char* name = SDL_GetAudioDeviceName(ids[i]);
                outputs.emplace_back(ids[i], name != nullptr ? name : "");
            }
            SDL_free(ids);
        }
        m_defaultName = DefaultOutputName();
        if (outputs.empty()) // a driver that lists none: its default, unless that is a portal's
            outputs.emplace_back(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, m_defaultName);
        m_output = ChooseOutput(m_defaultName, outputs);
        m_paused = true;
        if (m_output == 0)
            return;
        const SDL_AudioSpec spec{ SDL_AUDIO_F32, 2, int(OutputRate) };
        m_stream = SDL_OpenAudioDeviceStream(m_output, &spec, &Player::Callback, this);
        m_openFailed = m_stream == nullptr;
    }

    void Player::Update(const std::string& game, bool muted, int volume)
    {
        std::shared_ptr<const Track> wanted;
        if (!game.empty() && HasTrack(game))
            wanted = TrackOf(game).track;
        if (m_stream == nullptr && wanted != nullptr && !m_openFailed)
            Open();
        // The default changed (a device plugged in, the system's settings): follow it, unless it is a portal's.
        if (m_stream != nullptr && SDL_GetTicks() >= m_nextCheck)
        {
            m_nextCheck = SDL_GetTicks() + 1000;
            if (DefaultOutputName() != m_defaultName)
            {
                SDL_DestroyAudioStream(m_stream);
                m_stream = nullptr;
                Open();
            }
        }
        if (m_stream == nullptr)
            return;
        bool silent;
        {
            std::lock_guard lock(m_shared->mutex);
            m_mixer->Play(wanted);
            m_mixer->Mute(muted, muted && m_paused);
            m_mixer->SetVolume(volume);
            silent = m_mixer->Silent();
        }
        if (silent != m_paused)
        {
            m_paused = silent;
            if (silent)
            {
                SDL_PauseAudioStreamDevice(m_stream);
                SDL_ClearAudioStream(m_stream);
            }
            else
                SDL_ResumeAudioStreamDevice(m_stream);
        }
    }
}

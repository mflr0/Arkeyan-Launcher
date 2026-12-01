#pragma once
#include <SDL3/SDL.h>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

// The gamepad [input] gamepad= names, read the same way by the game and by Arkeyan Launcher (which keeps a copy of this
// file), so the saved value means the same pad on both sides. A key is "<SDL GUID>-<vendor>-<product>" (4 hex digits
// each), then "-<n>" on the n-th connected pad (n >= 2) with that same key, in SDL's order. The GUID alone does not
// tell pads apart: under Steam Input (a Steam Deck in Gaming Mode) every pad is a Steam virtual pad with one GUID,
// while SDL gives each one the real pad's vendor and product. An older value, a GUID alone, names the first pad with
// that GUID.
namespace padkey
{
    struct Pad
    {
        std::string guid;
        uint16_t vendor = 0;
        uint16_t product = 0;
        std::string name; // empty when SDL has none
    };

    inline std::string BaseKey(const Pad& pad)
    {
        char tail[16];
        snprintf(tail, sizeof(tail), "-%04x-%04x", unsigned(pad.vendor), unsigned(pad.product));
        return pad.guid + tail;
    }

    // The key of each pad, in the same order.
    inline std::vector<std::string> Keys(const std::vector<Pad>& pads)
    {
        std::vector<std::string> keys;
        for (size_t i = 0; i < pads.size(); i++)
        {
            std::string key = BaseKey(pads[i]);
            int same = 1;
            for (size_t j = 0; j < i; j++)
                same += BaseKey(pads[j]) == key;
            keys.push_back(same > 1 ? key + "-" + std::to_string(same) : key);
        }
        return keys;
    }

    // The index of the pad a saved value names, -1 when none is connected.
    inline int Find(const std::vector<Pad>& pads, const std::string& saved)
    {
        const std::vector<std::string> keys = Keys(pads);
        for (size_t i = 0; i < keys.size(); i++)
            if (keys[i] == saved)
                return int(i);
        for (size_t i = 0; i < pads.size(); i++)
            if (!saved.empty() && pads[i].guid == saved)
                return int(i);
        return -1;
    }

    // What a list shows for each pad: its name (or `unnamed`), then " (2)", " (3)" on the later pads of the same name.
    inline std::vector<std::string> Labels(const std::vector<Pad>& pads, const std::string& unnamed)
    {
        std::vector<std::string> labels;
        for (size_t i = 0; i < pads.size(); i++)
        {
            const std::string name = pads[i].name.empty() ? unnamed : pads[i].name;
            int same = 1;
            for (size_t j = 0; j < i; j++)
                same += (pads[j].name.empty() ? unnamed : pads[j].name) == name;
            labels.push_back(same > 1 ? name + " (" + std::to_string(same) + ")" : name);
        }
        return labels;
    }

    inline Pad Read(SDL_JoystickID id)
    {
        Pad pad;
        char text[64];
        SDL_GUIDToString(SDL_GetGamepadGUIDForID(id), text, sizeof(text));
        pad.guid = text;
        pad.vendor = SDL_GetGamepadVendorForID(id);
        pad.product = SDL_GetGamepadProductForID(id);
        if (const char* name = SDL_GetGamepadNameForID(id))
            pad.name = name;
        return pad;
    }

    // The connected pads, in SDL's order; `ids` gets their instance ids.
    inline std::vector<Pad> Connected(std::vector<SDL_JoystickID>* ids = nullptr)
    {
        std::vector<Pad> pads;
        int count = 0;
        SDL_JoystickID* list = SDL_GetGamepads(&count);
        for (int i = 0; i < count; i++)
        {
            pads.push_back(Read(list[i]));
            if (ids != nullptr)
                ids->push_back(list[i]);
        }
        SDL_free(list);
        return pads;
    }

    // One log line's text for a pad: name, key, the GUID with the vendor and product it holds (28de:11ff is a Steam
    // virtual pad), the real vendor and product, the type.
    inline std::string Describe(SDL_JoystickID id, const Pad& pad, const std::string& key)
    {
        Uint16 guidVendor = 0, guidProduct = 0;
        SDL_GetJoystickGUIDInfo(SDL_GetGamepadGUIDForID(id), &guidVendor, &guidProduct, nullptr, nullptr);
        char text[512];
        snprintf(text, sizeof(text), "\"%s\" key %s, GUID %s (%04x:%04x), vendor:product %04x:%04x, type %s",
            pad.name.c_str(), key.c_str(), pad.guid.c_str(), unsigned(guidVendor), unsigned(guidProduct),
            unsigned(pad.vendor), unsigned(pad.product), SDL_GetGamepadStringForType(SDL_GetGamepadTypeForID(id)));
        return text;
    }
}

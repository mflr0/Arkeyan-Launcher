// The games prepared again after a macOS update (shader_prepare.h): which ones, in what order, and what is noted.
#include "launcher/shader_prepare.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <filesystem>
#include <fstream>

int ShaderPrepareChecks(const std::filesystem::path& scratch)
{
    int failures = 0;
    const auto expect = [&](bool ok, const char* what) {
        if (!ok)
            printf("FAIL shader preparation: %s\n", what), failures++;
    };
    expect(PreparedPercent("") == 0 && PreparedPercent("Progress 0 0\n") == 0, "no progress yet");
    expect(PreparedPercent("Progress 1 4\nready\nProgress 2 4\nProgress 4") == 50, "the last whole line");
    expect(PreparedPercent("Progress 9 4\n") == 100, "never above 100");
#if !defined(_WIN32)
    // Games of three lines of shell: each says its progress and waits for `go`; "broken" prepares nothing.
    const std::filesystem::path go = scratch / "shaders-go";
    std::filesystem::remove(go);
    const auto game = [&](const char* name, const std::string& body) {
        const std::string path = (scratch / name).string();
        std::ofstream(path) << "#!/bin/sh\n[ \"$1\" = --prepare-shaders ] || exit 3\n" << body;
        std::filesystem::permissions(path, std::filesystem::perms::owner_all);
        return path;
    };
    const std::string wait = "echo Progress 1 2\nwhile [ ! -e '" + go.string() + "' ]; do sleep 0.02; done\n";
    const std::string first = game("shaders-first", wait), second = game("shaders-second", wait),
                      broken = game("shaders-broken", "exit 2\n"), current = game("shaders-current", wait);
    LauncherConfig config;
    config["install.1"] = { { "runtime", first }, { "macos", "26A1" } };
    config["install.2"] = { { "runtime", second }, { "macos", "26A1" } };
    config["install.3"] = { { "runtime", current }, { "macos", "26B2" } };
    config["install.4"] = { { "runtime", broken } }; // a build older than this
    config["install.5"] = { { "runtime", (scratch / "gone").string() }, { "macos", "26A1" } };
    const std::vector<std::string> stale = GamesToPrepare(config, "26B2");
    expect(stale == std::vector<std::string>({ first, second }), "the games of another macOS, still installed");
    expect(GamesToPrepare(config, "").empty(), "nothing outside macOS");

    ShaderPreparation shaders;
    shaders.Add(stale);
    shaders.Add({ second, broken });
    const auto poll = [&](const std::string& runtime, int percent) {
        for (int i = 0; i < 500 && shaders.Percent(runtime) != percent; i++, SDL_Delay(10))
            if (shaders.Poll(false, SDL_GetTicks()))
                return false;
        return shaders.Percent(runtime) == percent;
    };
    const auto ended = [&]() -> std::string {
        for (int i = 0; i < 500; i++, SDL_Delay(10))
            if (const auto runtime = shaders.Poll(false, SDL_GetTicks()))
                return *runtime;
        return "nothing";
    };
    expect(!shaders.Poll(true, SDL_GetTicks()) && shaders.Percent(first) == 0, "held while a game runs");
    expect(poll(first, 50), "the first one says how far it is");
    shaders.First(second);
    expect(shaders.Percent(first) == 0 && poll(second, 50) && shaders.Pending(first), "PLAY puts its game in front");
    std::ofstream(go) << "go";
    expect(ended() == second && !shaders.Pending(second), "that one ends first");
    expect(ended() == first && ended() == broken && !shaders.Pending(broken), "a game that cannot is not asked again");
    RecordPrepared(config, first, "26B2");
    expect(GamesToPrepare(config, "26B2") == std::vector<std::string>({ second }), "noted for this macOS");
    RecordPrepared(config, broken, "26B2");
    expect(!config["install.4"].contains("macos"), "an older build stays without the note");

    std::filesystem::remove(go);
    shaders.Add({ first });
    expect(poll(first, 50) && shaders.Poll(false, SDL_GetTicks() + ShaderPreparation::StallMs).has_value(),
        "a game that says nothing more is given up");
#endif
    printf("Shader preparation: %s\n", failures == 0 ? "OK" : "FAILED");
    return failures;
}

#pragma once

// Whether this device's graphics card can run the console games, asked before an install on Windows (docs/install.md,
// "Before an install: the graphics card"): Direct3D 12 as the games use it, or Vulkan. A driver may crash or hang when it is
// asked, so the launcher asks from a second copy of itself, and only a clear "none" counts as an answer.
#include <string>
#include <string_view>
#include <vector>

namespace gpucheck
{
    struct Result
    {
        bool runs = true; // false: the check ended and found neither Direct3D 12 nor Vulkan
        std::vector<std::string> cards; // the graphics cards' names, once each
    };

    // What `ArkeyanLauncher --gpu-check` prints: "card <name>" lines, then "gpu ok" or "gpu none". Cut short or anything
    // else: the games run, as far as the launcher knows.
    Result Parse(std::string_view output);

    // What `--gpu-check` runs. Returns the exit code.
    int Main();

    // Starts the check and waits for its answer, 10 seconds at most (a busy PC takes a few).
    Result Run(const std::string& launcher);
}

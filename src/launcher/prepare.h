#pragma once

// RecompLauncher's setup step (docs/recomplauncher.md): `--prepare --disc-<game>=<disc>` builds each game from its disc
// with the kit beside the launcher, with no window, and prints RecompLauncher's "progress" and "wrong-input" lines. A wrong
// file is named by its row in recomplauncher.json: "<game>", "update-<game>" or "languages-<game>".
#include "launcher/game_install.h"
#include <string>
#include <string_view>

// "progress <0..1> <text>": the fraction clamped, the text on one line.
std::string PrepareProgressLine(float fraction, std::string_view text);
// The game built from this disc is what the kit builds now: the same game version, else (a kit that gives none) the
// same kit.
bool PrepareAlreadyBuilt(const InstalledGame& built, const InstallKit& kit, std::string_view gameId);
// On Windows and Linux the kit's builder downloads its compiler at the first build: RecompLauncher asks the player first.
bool PrepareNeedsCompilerConsent();
// Runs the step for each game of `arguments.discs`, with its update and its languages disc when given; returns the process's
// exit code. Without --download-compiler, a game that must be built where PrepareNeedsCompilerConsent stops the step.
int RunPrepare(const LauncherArguments& arguments);

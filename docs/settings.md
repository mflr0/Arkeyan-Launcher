# Settings file

The launcher and the game runtime share one settings file, `launcher.ini`, at the root of the "Arkeyan" data folder
(`~/Library/Application Support/Arkeyan/` on macOS, `%APPDATA%\Arkeyan\` on Windows, `~/.local/share/Arkeyan/` on
Linux; docs/install.md). Lines are `[section]`, `key=value` or `# comment`. A comment stays with the section or the key it is written over when the
launcher saves the file (a comment over a key that is removed goes with it).

"Runtime" says whether the game runtime applies the key (checked against ArkeyanRuntime's `docs/settings.md`; the game's own log is in `docs/support.md`). Keys it does not know are kept and ignored.

| Section | Key | Values | Meaning | Runtime |
| --- | --- | --- | --- | --- |
| `launcher` | `fullscreen` | `0`, `1` | The launcher window itself | n/a |
| `launcher` | `ui_scale` | `auto`, `0.75` to `3` | The launcher's size: `auto` follows the display's scale (Windows 150 %, 200 %...); Ctrl + / Ctrl - / Ctrl 0 change it | n/a |
| `launcher` | `language` | empty (the system's language), or a code (`en`, `fr`...) | The language of the launcher's own text, never the game's (`docs/translations.md`): a code that has no file in `resources/lang` shows English. An old `game` (follow the shown game) is read as empty and erased at the next save. The environment variable `ARKEYAN_LAUNCHER_LANGUAGE` overrides it (tests, screenshots) | n/a |
| `launcher` | `reduce_motion` | `auto`, `0`, `1` | The logo's fall on the game page, hover and press, toasts and page changes (`docs/launcher_ui.md`): `auto` follows the system (macOS Reduce motion, Windows animation effects), `1` never animates, `0` always does | n/a |
| `launcher` | `game_music` | `1` (default), `0` | The game page's menu music on or off, for every game: the speaker at the page's top right (`docs/launcher_ui.md`, "Game music") | n/a |
| `launcher` | `game_music_volume` | `0`-`100`, `50` (default) | The game music's level, for every game: Settings > Launcher and the speaker's menu. Outside the range: clamped; not a number: 50. Setting it turns `game_music` on | n/a |
| `discord` | `presence` | `1` (default), `0` | Discord Rich Presence (Settings > Launcher > Discord > Show my activity on Discord; `src/launcher/discord_presence.cpp`, application 1570426097903083671). No game running: "In the launcher", the time since the launcher opened, the launcher's icon. A game running: line 1 the game's name (a Wii U edition is its game: same name, same logo, no console); line 2 where the player is, from the runtime's `presence.txt` in the game's player folder (`level=`, `menu=`, `players=`): the level's name as the game shows it (`<data>/<Game>/levels.json`, read from the disc; first `languages/names.json`, for a game that got languages from another disc: `AddedNames`), else "In a level" or "In the menus"; the session's time; the large image the game's logo: the application's art asset named after the game's id, given by its permanent address on Discord's CDN (`cdn.discordapp.com/app-assets/<application>/<asset id>.png`, as Vesktop's arRPC does not resolve keys) (`ssa`, `giants`, `swapforce`, `trapteam`, `superchargers`, `imaginators`: the Wikimedia logos on a 1024 square, as Discord crops a wide picture to a square), its hover the achievements (`3/50`), the time played and the version; the small image player 1's figure as the game plays it, a real toy on a real portal too (`presence.txt`'s `toy=`, `variant=`, `toylevel=`); only for a game that names none (built before 0.9.7), the first toy that levels up in `portal.txt`, and never once a real portal was seen (below) by its picture's address on the Skylanders Fandom wiki (`src/launcher/discord_images.cpp`), its hover its name and level, else the launcher's icon (`resources/icons/arkeyan-launcher-128.png` on `main`, by address); "2 of 2" while a second player plays; buttons "Arkeyan Launcher" (GitHub) and "Discord". Credits in `THIRD_PARTY_NOTICES.md`. It ends when the launcher closes | n/a |
| `launcher` | `builds_at_once` | `auto` (default), `1` to `4`, `all` | Settings > General > Installs: how many games are built at once, the HD textures and the languages included; `auto` looks at the machine (`docs/install.md`, "Builds at once") | n/a |
| `launcher` | `play_beside_builds` | `auto` (default), `1`, `0` | Same section: whether a game can be played while another one is built | n/a |
| `launcher` | `runtime` | path | The game runtime to start, if not next to the launcher | n/a |
| `launcher` | `kit` | folder | The player kit that installs the game, if not next to the launcher (`docs/install.md`) | n/a |
| `launcher` | `games` | folder; empty or absent (default): the data folder | The Games folder (Settings > Launcher > Games folder: **Choose...**, **Show in folder**, **Use default**; hidden in portable mode, where it is ignored; on Android **Choose...** lists the device and its SD cards): every game's built game, `textures-hd/`, `languages/` and `gamedata/` go in `<folder>/<Game>`, the rest stays in `<data>/<Game>`. Changing it moves them (`docs/install.md`, "Games folder"). The launcher passes it to Arkeyan-Builder and the games as `ARKEYAN_GAMES_DIR` (`ApplyGamesFolder`) | yes (`ARKEYAN_GAMES_DIR`, games built by kits from 0.9.9) |
| `update` | `auto_check` | `0`, `1` | Look for a new Arkeyan Launcher and for game updates at every start (default 1; `docs/updates.md`) | n/a |
| `update` | `betas` | `0`, `1` | "Receive betas" (Settings > Launcher): offer test builds of the next version, then the final one (default 0, 1 in a test build; `docs/updates.md`, "Test builds") | n/a |
| `update` | `last_check` | epoch seconds | When the last check ran | n/a |
| `update` | `repo` | `owner/name` | Where Arkeyan Launcher's releases are (default `mflr0/Arkeyan-Launcher`) | n/a |
| `update` | `kit_repo` | `owner/name` | Where the player kit's releases, and the games' versions in their notes, are; empty: no game updates | n/a |
| `update` | `kit_tag` | text | The release of the installed kit, written after a kit download | n/a |
| `update` | `kit_fetched` | release tag | The release whose kit INSTALL or UPDATE fetched: not asked again for it (docs/updates.md) | n/a |
| `install.<sha256>` | `runtime` | path | The game the launcher built for the disc whose `default.xex` has this SHA-256 | n/a |
| `install.<sha256>` | `kit` | text | The kit version it was built with | n/a |
| `install.<sha256>` | `version` | `0.8.2` | The game's version when it was built (from the kit's `kit.txt`); UPDATE is offered when the release's games line has a higher one | n/a |
| `install.<sha256>` | `macos` | `26B123` | macOS: the system's build the game's shaders were compiled under; another one, or `moved` (the games folder was moved), has the launcher prepare them again | n/a |
| `install.<sha256>` | `games_folder` | `1` | Built by a kit whose builder and game read `ARKEYAN_GAMES_DIR` (0.9.9 on). Without it, the build reads `textures-hd/` and `gamedata/` in the data folder only: a move of the Games folder leaves them there | n/a |
| `install.<sha256>` | `languages` | `1` | Built by a kit whose game reads `languages/` (Spyro's Adventure on Wii U, 0.10.2 on). Without it no language is added: the game asks for a reinstall (`docs/install.md`, "More languages") | n/a |
| `install.<sha256>` | `state`, `pid` | `running`, `failed`; process id | An install that runs or stopped: shown again after a restart | n/a |
| `ssa` | `iso` | path | The verified disc image | yes |
| `ssa` | `language` | `en` `fr` `de` `es` `it` `nl` `sv` `no` `da` `fi` | Text language. For every game, empty or absent: the launcher's own language when the disc holds it (the Language tab shows it, the game is started in it; `GameLanguageToPass`), else the game's default. `voice_language` empty or absent (**Same as text**, every game but Trap Team): the text's language when the disc holds it as a voice, else the game's default | yes |
| `ssa` | `voice_language` | same codes | Voice language | yes |
| `giants` | `language`, `voice_language` | `en` `fr` `de` `es` `es-419` `it` `nl` `pt` `sv` `no` `da` `fi` | Text and voice language (the disc's twelve) | yes |
| `swapforce` | `language`, `voice_language` | `en` `fr` (USA, Australia disc) or `es` `it` (Europe disc) | Text and voice language (the disc's two); any language of the list in "Languages a disc holds" below that its disc has | yes |
| `trapteam` | `language` | the codes of the disc (the English and German disc: `en` `de`; the French and Dutch disc: `fr` `nl`; the list below) | Text **and voice** language: Trap Team's language packs hold both, so the Language tab has one choice (a `voice_language` is ignored) | yes |
| `swapforce`, `swapforce_wiiu`, `trapteam`, `trapteam_wiiu`, `imaginators`, `imaginators_wiiu` | `nightmare_from_start` | `0` (default), `1` | The Nightmare difficulty is offered before the story is beaten; the save is not changed (the game's settings > Game > Difficulty). The other games have no locked difficulty | yes |
| `ssa` | `share_pickups` | `1` (default), `0` | Gold, experience and food one player picks up go to every player, the full amount each, as from Swap Force on (the game's settings > Extras > Mods; `0`: only the player who picks them up, as the original game). Always on in online play | yes |
| `ssa`, `trapteam` | `four_players` | `0` (default), `1` | Players 3 and 4 on this computer, each with their own controller and figure (Extras > Mods) | yes |
| `ssa` | `hud_edge` | `0` (default) to `100` | The players' panels from their own place (`0`) toward the corners of the screen, flush at `100` (Extras > Mods, with a small picture; also the game's F3 menu, in game). Off in online play | yes |
| `ssa`, `swapforce`, `swapforce_wiiu`, `trapteam_wiiu`, `superchargers`, `superchargers_wiiu`, `imaginators`, `imaginators_wiiu` | `cheats` | `none` (default), or a list of `gold` `invincible` `levels` `gates` `revive` | The cheats in force (the game's settings > Extras > Cheats; also the game's F3 menu, in game): infinite gold, invincible heroes, every level open (Spyro's Adventure), every elemental gate open (Spyro's Adventure, SuperChargers, Imaginators), revive on the portal (Spyro's Adventure, Swap Force, SuperChargers, Imaginators: a Skylander out of health, taken off the portal and put back, plays again with its full health). Only those the game offers are shown and kept; the save is not changed, except by infinite gold (the gold is set to its cap, 65000, and the figures keep it). Online, the host's apply | yes |
| every game but Racing | `cheat_xp`, `cheat_gold` | `0`, `1` (default, off), `2`, `5` or `10` | XP multiplier and Gold multiplier (the game's settings > Extras > Cheats, x0 to x10; also the game's F3 menu): every gain of XP, of gold, is multiplied, never a purchase; `0` gives none, so at `cheat_xp=0` the figures keep their level. The figures keep what they earn. Local only: off in an online game. A game built before these settings ignores them | yes |
| every game but Racing | `cheat_multiplier` | `1` (default), `2`, `5` or `10` | The one multiplier for both, up to 0.10.3. Still read: it stands for `cheat_xp` and `cheat_gold` until each is chosen; no longer written | yes |
| each game | `hd_textures` | `0` (default), `1` | The HD textures ("Use HD textures" in <game> settings > Video > Textures; every game since 0.9.4, before only Swap Force, Trap Team, SuperChargers and Imaginators), made from the player's disc by the kit's `Arkeyan-Builder --hd-textures auto` into `<game data>/textures-hd/` (2.2 to 4.8 GB: Spyro's Adventure 2.3, Giants 4.8; a few minutes; `docs/tools/hd_textures.md` in the forge). Flipped on a built game: the step runs alone at once (progress and Stop in <game> settings > Video, under Textures); flipped off: `--hd-textures off` removes the folder. On when the game is installed or updated: the build adds the step. A failed or stopped run puts it back to `0` and removes the half-made folder. Off for a kit that does not know the option (before 0.9.1). The game reads this key itself: it alone decides whether `textures-hd/` is used (`texture_packs` has no say in it since 0.9.4) | no |
| `ssa_wiiu` | `languages_disc` | path | The Wii disc whose languages were asked for ("More languages" in the game's Sound and language settings): used now, or at the next install. Empty: none (`docs/install.md`) | no |
| each game | `last_scene` | name of a scene | The background scene of the last start (`docs/launcher_ui.md` "Disc art"): the next start picks another when the game has two or more | n/a |
| each game | `disc_text_languages`, `disc_voice_languages` | codes joined by commas | Written by the launcher at each disc check: the languages the disc holds, which the Language tab lists (absent: the full list; Swap Force English and French, Trap Team English). Not for editing | no |
| `video` | `fullscreen` | `0`, `1` | Play in fullscreen | yes (the key is per game: see "Per-game video" below) |
| `video` | `window_size` | `<width>x<height>`, absent (default) | The game window's size at start when not fullscreen (<game> settings > Video > Window size: Last used, 1280 x 720, 1600 x 900, 1920 x 1080, 2560 x 1440 or Custom, shown while Fullscreen is off). Absent (Last used): the size the window had when the game last closed, which the game writes itself to `[<game>.video] window_last` (not one of the per-game keys: the launcher never copies it), else 1280x720. The game keeps the window inside the screen and at least 640x360 (`WindowSizeOf` raises a smaller value the same way); the 3D resolution stays `resolution_scale`. A shape changed during play shows with bars until the next start | yes |
| `video` | `resolution_scale` | `auto` (default), `1` to `10` | 3D rendered at this multiple of 1120x704; `auto` picks x1 on integrated GPUs. Any other value is shown as Auto by the page and not passed on by PLAY (`ResolutionScaleOf`) | yes |
| `video` | `fps_limit` | `30`, `60` | Frame rate cap (the game is made for 30; 60 is experimental; since 0.9.4 nothing above 60: the page lists 30 and 60, a saved `display`, `120`, `144`, `240` or `0` shows as 60 and the game runs it as 60; with automatic fallback enabled, a computer that cannot hold 60 gets a steady 30). `display` is the display's refresh rate up to 60 and is 60 for now; it is a choice, no game's default. A game with no saved frame rate gets 60 (Giants, Swap Force, and Spyro's Adventure on Wii U, made for 60: `MadeForSixty`) or 30 (SSA, until its 60 at scale 2 is merged), the value its page shows (`DefaultFrameRate`); PLAY writes it, and a saved value is never changed. Another number goes down to the rate below it. **Giants stops at 60**: its page lists `display`, 30 and 60, and a higher value saved for it (`[giants.video]`) becomes 60 once (`[launcher] giants_cap=1`) | yes |
| `launcher` | `frame_rates` | `1` | Written once by `MigrateFrameRates`: older versions ran `fps_limit` 0, 120, 144 and 240 as 60, so a file without this key has them changed to 60 in `[video]` and `[<game>.video]` at the first load; a choice made afterwards stays | no |
| `launcher` | `frame_rates_cap` | `1` | Written once by `MigrateFrameRates` (0.9.4, which offers 30 and 60 only): `fps_limit` 0, 120, 144, 240 and `display` become 60 in `[video]` and `[<game>.video]` | no |
| `launcher` | `defender_notice` | `1` | Written once the Windows Defender notice has been shown (Windows only; before the first install, game update or launcher update; `src/launcher/ui/defender_notice.cpp`): it is not shown again | no |
| `<game>.video` | `fps_auto_fallback` | `1`, `0`; unset: from the GPU | Allow the automatic 60-to-30 FPS drop when the game cannot hold 60 (a quarter of the frames late for 5 s; it then stays at 30 for at least 30 s). Off keeps the chosen limit even if the picture stutters, without a drop notice. Unset (never changed, 0.9.6), the game turns it on for integrated and Apple GPUs and off for discrete ones at its first start and writes that value; until then the page shows on on macOS, off elsewhere. Read directly from the game's section | yes |
| `video` | `show_fps` | `0` (default), `1` | The FPS counter: a small frame rate readout in a corner of the game (<game> settings > Video > FPS counter; the game's F3 menu writes it too) | yes |
| `audio` | `volume` | `0` to `100` (default `100`) | The game's master volume, in `[<game>.audio]` (<game> settings > Sound > Volume; the game's F3 menu writes it too). The runtime reads `[audio]`, then the game's own section | no: the game reads `launcher.ini` itself |
| `audio` | `portal_sound` | `1` (default), `0` | Trap Team only, in `[trapteam.audio]`: the traps' voices from the portal's speaker. A real Traptanium portal plays them itself, any other portal leaves them to the computer, mixed at the game's volume; `0` silences both (Trap Team settings > Sound > Portal sound; the game's F3 menu writes it too) | no: the game reads `launcher.ini` itself |
| `audio` | `portal_sound_device` | empty (default), an output's name | Trap Team only, in `[trapteam.audio]`: the output that plays the traps' voices when the computer plays them, such as a controller's speaker (a DualSense over USB is `Speakers (Wireless Controller)` on Windows); empty, or not connected, they are in the game's sound. A real Traptanium portal's speaker still comes first. The game's volume applies (Trap Team settings > Sound > Portal sound output, shown while Portal sound is on; a portal's own output is not listed) | no: the game reads `launcher.ini` itself |
| `audio` | `speakers` | `auto` (default), `stereo`, `5.1` | The game's sound output, in `[<game>.audio]`, every game: `auto` plays 5.1 when the output device has six channels or more, else stereo (<game> settings > Sound > Speakers: Auto, Stereo, 5.1; the game's F3 menu shows it). Since 0.9.4 | no: the game reads `launcher.ini` itself |
| `video` | `skip_intro_movies` | `0`, `1` | Skip the start-up logos (legal, ATVI, XPEC, Toys for Bob); the story movies still play | yes |
| `video` | `vsync` | `0`, `1` | Wait for the display's refresh | yes |
| `video` | `anisotropy` | `1`, `2`, `4`, `8`, `16` | Texture filtering | yes |
| `video` | `aspect` | `auto` (default), `fill`, `16:9` | Widescreen: `auto` shows more to the sides on a window wider than 16:9; `fill` does the same, and on a taller screen (16:10, the Steam Deck) covers it without bars, cutting a little of each side; `16:9` keeps the game's picture with bars | yes |
| `video` | `texture_packs` | `1` (default), `0` | Use the player's own texture packs, in the game's `textures/` folder (<game> settings > Video > Textures > Custom texture packs). Since 0.9.4 the row, its folder row and Dump textures are greyed, "Coming later", and PLAY starts the game with `texture_packs=0` and `texture_dump=0` (`ApplyGameVideo`), whatever an older version saved | yes |
| `video` | `texture_dump` | `0` (default), `1` | Write the game's textures as DDS files, for pack makers (<game> settings > Video > Textures > Dump textures; greyed and `0` since 0.9.4: it only serves custom packs, which come later) | yes |
| `video` | `original_resolution` | `0` (default), `1` | Swap Force only: keep the console's 3D image (1040x620) stretched to the screen instead of the full frame (<game> settings > Video > Original resolution) | yes |
| `video` | `edge_smoothing` | `game`, `light`, `off` (not set: `light` from resolution scale 2, `game` at 1) | Swap Force, Trap Team and every Wii U edition: the game's FXAA pass, which also softens texture detail. `game` leaves it, `light` filters only strong edges, `off` draws a plain copy (<game> settings > Video > Edge smoothing: Game, Gentle, None; the game's F3 menu writes it too) | yes |
| `video` | `upscaler` | `off` (default), `fsr1`, `fsr3` | AMD FidelityFX Super Resolution, every game: the 3D scene is drawn smaller and upscaled to the window; the HUD and menus stay at full size (<game> settings > Video > Upscaling: None, FSR 1, FSR 3; the game's F3 menu changes it too). FSR 3 (0.9.4) rebuilds the picture over several frames; FSR 1 (0.10.2) enlarges and sharpens each frame alone: lighter, a little softer. Since 0.9.4 | yes |
| `video` | `fsr_quality` | `native`, `quality` (default), `balanced`, `performance`, `ultra_performance` | the upscaler's preset, used while `upscaler` is not `off`: AMD's names, from the sharpest to the fastest (<game> settings > Video > FSR quality: Native AA, Quality, Balanced, Performance, Ultra Performance, shown while an upscaler is on; FSR 1 has no Native AA: a saved `native` shows and runs as Quality there, and FSR 3 finds it again; turned off, the preset is kept; the game's F3 menu changes it too). Native AA (0.9.4) renders the 3D scene at full size, FSR 3 as anti-aliasing only: frame generation without a smaller picture. Since 0.9.4 | yes |
| `video` | `gpu_backend` | `d3d12` (default), `vulkan` | Windows only: the graphics API the game starts first; when it cannot start, the game starts the other and logs why; when Direct3D 12 shows nothing in the game's first seconds, the game writes `vulkan` and `gpu_backend_note` (why, shown on the row) and starts again once (0.9.6) (<game> settings > Video > Display > Graphics API: Direct3D 12, Vulkan; hidden on macOS and Linux; the game's F3 menu writes it too). Since 0.9.5 (before, Vulkan came first) | yes |
| `video` | `fsr_frame_generation` | `off` (default), `on` | **0.9.4: greyed and off, "Coming later"; the games ignore the key** (it does not render well enough yet). FSR 3 frame generation: one generated frame between two real ones, so twice the frames shown for a little more input delay; used while `upscaler=fsr3` (<game> settings > Video > Frame generation, shown while FSR 3 is on, except on Windows, where the games cannot run it yet (`FrameGenerationOffered`); turned off, the choice is kept; the game's F3 menu changes it too and greys it with its reason where a game or backend cannot). Since 0.9.4 | yes |
| `input` | `device` | `auto` (default), `separated` | Automatic: the keyboard, the mouse and the first gamepad are Player 1, the next gamepads Players 2 to 4. Separated: the keyboard and each gamepad are players of their own, in the order of their first press. Before 0.10.0, `keyboard` and `gamepad` (read as `auto`) | yes |
| `input` | `gamepad` | pad key (`src/shared/pad_key.h`: SDL GUID, vendor, product, and `-2`, `-3` on identical pads; an older GUID alone names the first pad with it) | Before 0.10.0, the gamepad chosen when `device=gamepad`; no longer read | yes |
| `input` | `key_<action>` | SDL scancode name (`Space`, `Return`, `W`...): a key's **physical place**, shown with the player's layout | Keyboard binding | yes |
| `<game>.input` | `pad_<button>` | a pad button, or `none` | What a pad button does in that game: `pad_rb=b` gives RB B's job (settings > Controller; "Per-game controller" below) | yes (the game's section) |
| `<game>.input` | `rumble_p1`, `rumble_p2` | `off`, `low`, `normal` (default), `strong` | The strength of the vibration the game asks for, per player | yes (the game's section) |
| `input` | `glyphs` | `auto` (default), `xbox360`, `xboxone`, `playstation`, `nintendo`, `keyboard` (`xbox` is read as Xbox One / Series) | The button pictures the game shows | yes |
| `input` | `touch`, `touch_size`, `touch_opacity`, `touch_stick` | `0` (default), `1`; 50 to 150 (100); 10 to 100 (50); `floating` (default), `fixed` | The on-screen touch buttons the game draws over its picture, their size and opacity in percent, the left stick floating or fixed (Settings > Controls > Touch buttons, Android only). Since 0.10.0 | yes |
| `input` | `keyboard_player` | `shared` (default), `player1`, `player2` | The 0.10.0 betas' two-player entries in the Controller list (with `device=auto`): `player1` and `player2` read as `device=separated`. The list writes `shared` | yes |
| `portal` | `mode` | `auto` (default), `emulated` (Virtual), `real` (`hid` and `usb` still work) | Portal of Power backend | yes (`ARKEYAN_PORTAL`) |
| `portal` | `toybox_auto_open` | `1` (default), `0` | The Toy Box opens by itself when the game asks for a figure | no: the game reads `launcher.ini` itself (Settings > Controls > Portal of Power) |
| `portal` | `keep_real_copies` | `0` (default), `1` | Each toy put on a real portal keeps a copy in the collection, synced with the toy, that plays without it and can be edited in the game's Toy Box (stats, gold), the changes going to the toy the next time it is placed; the Toy Box asks which progress to keep when both changed | no: the game reads `launcher.ini` itself (Settings > Controls > Portal of Power) |
| `portal` | `place` | figure file names, comma separated | Figures put on the emulated portal at start | yes (`ARKEYAN_PORTAL_PLACE`) |
| `collection` | `share` | `0` (default), `1` | Each time a game loads a save, the collection's figures played in any game are added to that game's own collection, as if put on its portal there; never removed, never in online play | no: the game reads `launcher.ini` itself (Settings > Launcher > Collection) |
| `collection` | `favourites` | figure file names, comma separated | Old favorites; moved once into the shared collection's `collection.json` | read once (see `collection_ui.md`) |
| `collection` | `moved` | `1` | Set once the old favorites and `[portal] place` were moved | launcher only |

Removing the settings: Settings > Launcher > Uninstall everything deletes `launcher.ini` with everything else (`docs/install.md`, "Uninstall everything");
the launcher then writes no settings until it is started again.

## Languages a disc holds
The Language tab lists what the disc holds (`[<game>] disc_text_languages` / `disc_voice_languages`, written at each disc check by
`art::LanguagesOnDisc`, `src/shared/art/disc_languages.h`, a copy of the forge's file with its tests). The codes, in the order of
the lists: `en fr de es es-419 it nl pt sv no da fi pl ru cs hu tr el ja ko zh`. Spyro's Adventure: the `text/<folder>/` and
`audio/<folder>/voice.bnk` folders. Swap Force: the `<name>_<code>.pak` archives, any code of the list. Giants: always the twelve first
codes. Trap Team: its files have the same names on every release, so the check reads the entry names of `character/Init_Setup.bld`
(`ENGLISH.pak`, `GERMAN.pak`...: the text) and of the first character archives (the voice folders `german/`, `french/`, `dutch/`...;
English has none); it reads names only, a few hundred kilobytes at most. The English and German disc gives `en,de`, the French and Dutch
disc `fr,nl`, for both lists. A name the font cannot draw is the launcher's word in the launcher's language (Russian/Russe, Greek/Grec,
Japanese/Japonais, Korean/Coréen, Chinese/Chinois); an unknown code is ignored, and a list of unknown codes alone is read as not stored.

## Per-game video

The runtime reads one `[video]` section, but the games do not have to share it. Each game keeps its own copy of the
seventeen keys that belong to a game (`fullscreen`, `window_size`, `resolution_scale`, `fps_limit`, `skip_intro_movies`, `vsync`,
`anisotropy`, `aspect`, `texture_packs`, `texture_dump`, `original_resolution`, `show_fps`, `edge_smoothing`, `upscaler`, `fsr_quality`, `fsr_frame_generation`, `gpu_backend`) in **`[ssa.video]`**, **`[giants.video]`**, **`[swapforce.video]`**, **`[trapteam.video]`**, **`[superchargers.video]`** and **`[imaginators.video]`**:

| Section | Key | Meaning |
| --- | --- | --- |
| `<game>.video` | the seventeen `video` keys above | The game's own video settings. The game's settings page (Video tab) edits this copy. |

- The first time, a game's copy starts from the `[video]` the player already had (`SeedGameVideo`). Trap Team starts at 30 FPS even if the shared limit is 60; later choices are kept.
- **PLAY** puts the copy of the game that starts into `[video]` (keys it lacks are dropped, so the runtime's defaults apply):
  the runtime needs no change (`ApplyGameVideo`).
- The runtime also reads the game's own `[<game>.video]` after `[video]` and lets it win for every key it has, so a game
  started without PLAY (its own icon) gets what its page shows too. Two options a player turns on, `skip_intro_movies`
  and `fps_limit`, travel this way; `tests/settings_test.cpp` follows them from the page's write to the file the game
  parses. With 60 FPS on, with automatic fallback enabled, a computer that cannot hold 60 gets a steady 30 FPS (the game says "30 FPS: 60 not held" once
  per run) and goes back to 60 when it holds.
- **FSR and the speakers** (0.9.4, all six games): the Video tab shows Upscaling (None, FSR 1, FSR 3: `upscaler` `off`/`fsr1`/`fsr3`, a
  select since 0.10.2, a switch before) under Resolution scale, FSR quality (AMD's five presets, Native AA first, `fsr_quality`; four under FSR 1) and Frame generation (`fsr_frame_generation`, every game but not on Windows; greyed and off, "Coming later", in 0.9.4) under it while FSR 3 is on, and Speakers (`speakers` in
  `[<game>.audio]`: Auto, Stereo, 5.1) under Volume, in the Sound tab. A value the page does not offer shows the default. `tests/settings_test.cpp`
  checks, for each game, the defaults (off, quality, auto, nothing passed by PLAY), every preset and output written by the page,
  saved, read back and put in `[video]` by PLAY (and dropped by another game's PLAY), and a 0.9.3 `launcher.ini` without the keys
  (the defaults, and saving does not add them) [V]. What the game does with them is the runtime's: ArkeyanRuntime's
  `docs/settings.md` [?] until the game side ships.
- A game's copy that is still empty (a page only looked at it) is seeded from the `[video]` the player already had, like a
  missing one (`SeedGameVideo`).
- Since 0.6.2 the launcher does not copy `[video]` back when the game ends: the game's own menu (F3: volume, FPS counter,
  fullscreen, frame rate, and the settings that apply at its next start) writes `[<game>.video]` and `[<game>.audio]` itself,
  and those win over `[video]`, so a copy-back would only undo them. (`StoreGameVideo` stays for the tests.)
- What the games share stays in its own section: `[input]` (device, glyphs, the global keys), `[portal]`, and the launcher's
  `[launcher]` and `[update]`. They are in the gear's Settings, not on a game page. The keyboard keys are per game, below.

## The global layout and each game's keys

**`[input]` is the global layout** every game inherits: its `key_<action>`, `pad_<button>`, `rumble_p1` / `rumble_p2`, `mouse`
and `mouse_<action>` lines. **`[ssa.input]`**, **`[giants.input]`**, **`[swapforce.input]`**, **`[trapteam.input]`**,
**`[superchargers.input]`** and **`[imaginators.input]`** hold a game's own lines, which win. The runtime reads `[input]`, then the
game's section; PLAY copies nothing. `device`, `gamepad`, `glyphs` and the Toy Box's keys stay in `[input]` for every game
(`src/launcher/game_keys.{h,cpp}`, the pages in `ui/controls_page.cpp`).

- **Settings > Controls** shows the global layout under the controller choice. **All games**: a row per action every game has
  (`SharedAction`: Move up, down, left, right, Stats / Info on Back, Pause on Start), its **Keyboard** key and its
  **Controller** button side by side; then the pad buttons no game names (the stick clicks, the D-pad, `SharedPadButton`) on the
  Controller side only. All stored in `[input]`. Then the **Mouse** switch, the **Rumble** of both players, the **Toy Box keys**,
  and the Portal of Power. A game's own actions (Jump, Attack 1...) are set on that game's tabs only, in `[<game>.input]`.
- **A game's Keyboard and Controller tabs** list all its rows. A value the game does not set itself (it follows the global layout,
  or its default) is in normal text; one it sets has a **dot** and a **reset arrow** (`GameKeyOwn`, `PadOwn`, `RumbleOwn`,
  `GameMouseOwn`, `GameMouseButtonOwn`): it goes back to the common setting (a game's own row: its default).
  **Reset to defaults** (held) takes every key and mouse line of the game (Keyboard tab), or every pad and rumble line
  (Controller tab): the All games rows take the global values again, the game's own rows their defaults.
- A game's value equal to the global one is no line (`SetGameKey`, `SetPadTarget`, `SetRumbleLevel`, `SetGameMouseOn`): the game
  follows the global layout again.
- **No key** (`NoKey`, the stored `none`): the cross beside a key cap takes the key away, on a game's rows, the All games rows
  and the Toy Box keys; in the movement and right-stick crosses it shows on the cap pointed at or with the pad's focus, and
  the pad's X on a focused cap does the same. The row shows a dash. On a game's tab `[<game>.input] key_<action>=none` is that
  game's own line (its reset arrow brings the inherited key back), kept even when `[input]` is `none` too; on All games
  `[input] key_<action>=none` leaves no key to every game that inherits it. `none` is never a conflict. `key_toybox=none`
  leaves no key to open the Toy Box, Tab included.
- **The upgrade** (`MigrateInput`, the runtime's `commands::Migrate`; once per file, marked by `[input] global=1`). Older launchers
  copied a game's keys into `[input]` at PLAY (`ApplyGameInput`), so `[input]` held the last game played, and each game had its
  copy, seeded once from `[input]` (`seeded=1`). Nobody's keys change: `[input]`'s keys of the All games actions become the global
  ones (Back's too since it is an All games row); a game's line of those equal to it goes; a seeded game that had none (it played with the default) gets the default as its
  own; the other actions' keys leave `[input]` (a game never seeded gets them as its own, as its first copy would have); `[input]`'s
  mouse lines, which nothing read, go; a game's pad, rumble and mouse lines equal to the global ones go; `seeded` goes.
- **An older launcher** reading the upgraded file finds no `seeded`, so it copies `[input]` into each game again: it shows and
  plays the same keys. Its PLAY then writes that game's keys into `[input]` again; the next start of this launcher (or of the game's
  F3 menu) does the upgrade again for the sections an older version seeded, and removes the other actions' keys from `[input]`.
  What stays: `[input]`'s All games keys are those of the last game the older launcher started (the same unless that game had
  its own). An older launcher does not show the global mouse, pad or rumble lines on a game's tabs, and an older game ignores
  `[input]`'s mouse lines.
- **Profiles**: the global layout's lines of `[input]` belong to the player, as the games' sections (`profiles::PersonalKey`).

| Section | Key | Meaning |
| --- | --- | --- |
| `input` | `key_<action>` | The global key of an All games action (an SDL key name). Absent: the default key. |
| `<game>.input` | `key_<action>` | The game's own key for an action. Absent: `[input]`'s, else the game's default key. |
| `input` | `global` | `1` once the file has the global layout (the upgrade's mark). |

- A key used twice is kept and marked red: two rows of one game, or a row and a Toy Box key (`GameKeyConflict`). The
  F3 menu's Commands page does the same (it no longer swaps the two keys).
- **Keys are physical places** (2026-10-28): the runtime reads `key_<action>` as an SDL **scancode** name
  (`SDL_GetScancodeFromName`), so `W` is the key where a US keyboard prints W, which an AZERTY keyboard prints Z. The
  launcher stores the place of the key pressed (`event.key.scancode`, `SDL_GetScancodeName`: `CapturedKeyName`) and shows
  every key with the letter the player's layout prints there (`SDL_GetKeyName(SDL_GetKeyFromScancode(place))`:
  `KeyDisplayName`), the named keys in the player's language. On AZERTY the defaults `W A S D` read **Z Q S D**, the keys
  the player presses and the ones the game's keycaps show. A binding stored before by an older launcher (it stored the
  printed letter, so an AZERTY Z was stored "Z") is kept as it is and now shows as the game reads it. The defaults in
  `game_keys.cpp` are scancodes. Tests: the place/name round trip and the defaults (`tests/settings_test.cpp`; SDL lets a
  test set no AZERTY layout, so the layout's letter is checked on the default US one).

## Mouse and the Toy Box keys

The **Keyboard** tab ends with a **Mouse** section: a switch, **Use the mouse** (off by default), and once it is on a row per action
(movement included) with its mouse button. Click a row, then press a mouse button or turn the wheel (Escape cancels; the click
that starts the wait is not the binding). Once on, left click is the game's attack 1 and right click attack 2 (`GameKey::mouse`);
every other action keeps its keys. A button is on one action at a time: putting it on another takes it from the first (on the
game's own line; a game's default gives way by itself). Settings > Controls has only the switch, for every game; a `mouse_` line
written in `[input]` by hand reaches every game.

| Section | Key | Meaning |
| --- | --- | --- |
| `input`, `<game>.input` | `mouse` | `1`: the mouse is used. Absent or `0`: off, and the game never hides or holds the pointer. The game's line wins. |
| `input`, `<game>.input` | `mouse_<action>` | `Mouse Left`, `Mouse Right`, `Mouse Middle`, `Mouse 4`, `Mouse 5`, `Wheel Up`, `Wheel Down`, or `none`. Absent: the game's default (attacks only). |
| `input` | `key_toybox`, `key_toybox_add`, `key_toybox_clear`, `key_toybox_takeoff` | Open the Toy Box, add the next figure, clear the portal, take off only your own Skylander (the other figures stay): F6, F7, F8, F9 by default (Tab also opens the Toy Box while `key_toybox` is not set), or `none`: no key. Shared by the games, never per game. |
| `input` | `key_screens` | **Change screens** in the Wii U games: moves the GamePad's screen to its next place (`[<id>.video] screens`, below). `none` by default; the 3DS games have their own `key_lt` for it. |

- The mouse names share the runtime's key list (ArkeyanRuntime's `host/mouse.h`).
- **Reset to defaults** also clears the game's `mouse_` lines and its switch.
- The game's F3 menu has the same rows (its Commands page) and writes the same lines in the game's section; the Toy Box keys in `[input]`.
- **Settings > Controls > All games > Toy Box keys**: click a controller picker, then press one physical button for
  **Swap wheel**, or two buttons in order (the same one twice: that button alone) for **Open the Toy Box**,
  **Add a figure**, **Clear the figures**, **Take off your Skylander**, **Change screens** (the Wii U games) and **Game menu** (the in-game F3 menu). Escape cancels. Hold the wheel button to open the wheel; tapping it still
  performs the game's action. Add a figure, Clear the figures and Take off your Skylander work like their keys while the game plays, and
  show a dash until set, as Change screens does; the reset arrow beside a changed shortcut puts its default back (a dash for these four). Keyboard
  bindings remain available beside the controller pickers.
- These global shortcuts are `[input] pad_wheel=back`, `pad_toybox=back+y`, and `pad_menu=back+start` by default;
  `pad_toybox_add`, `pad_toybox_clear`, `pad_toybox_takeoff` and `pad_screens` are `none`, and `none` turns any shortcut but the wheel off.
  Missing or invalid values use those defaults. Names are the same sixteen names as controller remaps, plus `home` (the
  pad's Home, Xbox or PS button); chords use `+` between two different names, and one name is that button alone, which the
  games no longer get. A game built before 0.10.2 reads neither and uses the default until it is updated. Game sections cannot override them, and game remaps never move the physical shortcuts.
- A shortcut is marked red when its physical button performs a game's action in any game, following that game's remaps.
  Home, Back/View as the wheel or first chord button, Y in Back/View + Y, and Start in Back/View + Start are exempt.
  Conflicting bindings keep working. The help on the game page follows the chosen buttons and pad family.
- **Reset to defaults** under the All games controller section clears the global remaps, rumble and these three shortcuts;
  resetting one game's Controller tab keeps the global shortcuts. Profiles and portable game remaps exclude the shortcuts.
- A Toy Box key that another Toy Box key or a key of any game also has is marked red (`ToyboxKeyConflict`), as an All games key
  that a game inheriting it has on another row (`GlobalKeyConflict`).
- Tests: `tests/settings_test.cpp` (off by default, the defaults, one button per action, the global switch, a hand-written `[input]` button, Reset, the
  Toy Box keys and their conflicts, the upgrade).

## Per-game controller

The game's settings page has a **Controller** tab beside Keyboard (`src/launcher/game_keys.{h,cpp}`, `ui/controls_page.cpp`): each of
the pad's 16 buttons (A B X Y, LB RB LT RT, Start, Back, the two stick clicks, the D-pad's four directions), named as the pad in
use prints it (the same family as the Keyboard tab's brackets: Cross on a PS5, B on a Switch for the 360's A), has a list that says
**whose job it does**: its own (shown by its name: "A"), another button's (shown with the game's word for that job: "B (Attack 3 / Back)"),
or Nothing. Above, the **Rumble** of Player 1 and Player 2: Off, Low, Normal, Strong.

Rear paddles start unassigned. Set them in **Settings > Controls > All games**, or override the assignment on a
game's **Controller** tab. The four settings are `pad_right_paddle1`, `pad_left_paddle1`, `pad_right_paddle2` and
`pad_left_paddle2` (upper pair, then lower pair). For example, `pad_left_paddle1=a` makes the upper left paddle send
A. Use a controller layout that exposes the paddles as separate controller buttons.

- Stored as the keys are: `pad_<button>=<button>|none` and `rumble_p1` / `rumble_p2` in `[input]` for every game (Settings >
  Controls), in `[<game>.input]` for one. The button names are the runtime's: `a b x y lb rb lt rt start back ls rs dpad_up
  dpad_down dpad_left dpad_right`. A button given back the global layout's job loses the game's line.
- **The runtime reads `[input]`, then the game's section** (`host/settings.cpp`); PLAY copies nothing.
- They apply to every **real pad**, not to the keyboard (its keys are the Keyboard tab's); the sticks' axes are not remapped; the
  rumble is sent to Player 1's and Player 2's pad. The runtime's docs say how (`docs/runtime/xbox360/input.md`, "Remapping and rumble").
- **Reset to defaults** (hold) gives the All games buttons the global layout's job back, the others their own, and the rumble
  the global level.
- Tests: the stored lines, their precedence over nothing, the reset, the names per pad family (`tests/settings_test.cpp`,
  `PadChecks`); screenshots with `ARKEYAN_LAUNCHER_TEST_PAD=1` (`pad-ssa`, `pad-giants`, `pad-swapforce`, and Swap Force's Game tab).

Keyboard actions the runtime knows: `a`, `b`, `x`, `y`, `start`, `back`, `lb`, `rb`, `lt`, `rt`, `left_up`, `left_down`,
`left_left`, `left_right` (movement), `right_up`, `right_down`, `right_left`, `right_right` (right stick: Spyro's Adventure's Shake / Insert / Swing), `dpad_up`, `dpad_down`,
`dpad_left`, `dpad_right`. Defaults (all three games): A Space, B X, X C, Y V, Start Return, Back Backspace, W S A D for the
left stick, I K J L for the right stick, the arrow keys for the D-pad. `key_<action>=none`: no key for that action (the
game's on-screen button shows the pad's).

### What each game's Keyboard tab lists (`src/launcher/game_keys.cpp`)

A row names what the key does **in that game, in the game's own words**, with the pad button in brackets ("Attack 1 (X)";
the sticks in the player's language: "(stick gauche)"). The bracket names the button **as the pad in use prints it**
(`PadButtonName`, 2026-10-28), the family the games' button pictures follow: a fixed `[input] glyphs` style wins; else
the pad chosen in Controls when it is connected, else the last pad connected, else the first one there, else the Xbox 360
names. Xbox 360: A B X Y, Back, Start, LB RB LT RT. Xbox One / Series: View, Menu. PlayStation 4 / 5: Cross, Circle,
Square, Triangle (translated: Croix, Rond, Carré, Triangle), Touchpad (the game's Back: the touchpad's click, or
Share / Create), Options, L1 R1 L2 R2. PlayStation 3: Select, Start. Nintendo Switch, **by place**: the 360's A (south)
is the Switch's B, B is A, X is Y, Y is X, Back is -, Start is +, L R ZL ZR. Only the actions the game uses have a row; the other actions keep
the runtime's default. The names are English; the French is the disc's own
wording (`resources/lang/fr.txt`); the other launcher languages show English until translated. A key's name is shown in the
player's language where the launcher has one ("Espace", "Entrée", "Retour arrière", "Échap", "Flèche haut"); the stored value
stays SDL's English name. The sources are each game's disc, read in the running game; nothing from it is in the repository (the
names are short words, written in the table).

Verified [V] (2026-10-28) by running each game (keyboard device, `ARKEYAN_PRESS`, an emulated portal with a figure) and reading its
own Controls screen (pause menu: Options > Controls in Spyro's Adventure and Swap Force, Settings > Controls in Giants), in
English and, for Spyro's Adventure, French. The Back button was pressed in play in all three.

| Game | Rows (pad button) | Proof |
| --- | --- | --- |
| Spyro's Adventure | Move up, down, left, right (L stick); **1st Power / Accept** (A), **2nd Power** (X), **Use / Talk** (Y), **Special Power / Back** (B), **Skylander Info** (Back), **Pause** (Start); **Shake / Insert / Swing** up, down, left, right (R stick; the last three rows read "Same") | The Controls screen: A "1st Power/Accept", X "2nd Power", Y "Use/Talk", B "Special Power/Back", Back "Skylander Info", Start "Pause", left stick "Move Character/Menu Navigation", D-pad "Menu Navigation", right stick "Shake/Insert/Swing" (French "1er pouvoir/Accepter", "2e pouvoir", "Utiliser/Parler", "Pouvoir spécial/Retour", "Infos du Skylander", "Agiter/Insérer/Balancer"). Back in play opens the "Skylander Info" screen. **No camera**: the screen has no camera label |
| Giants | Move up, down, left, right (L stick); **Attack 1 / Accept** (A), **Attack 2** (X), **Action** (Y), **Attack 3 / Back** (B), **Skylander Info** (Back), **Pause** (Start) | The Controls screen (Settings > Controls): A "Attack 1", X "Attack 2", Y "Action", B "Attack 3", Back "Skylander Info", Start "Pause", left stick "Move"; "Accept" and "Back" from the menus' legend (A "Accept", B "Back"). Back in play opens "Skylander Info" (Stats, Hats, Upgrades, Quests, Manage). No right stick on the screen: no camera rows |
| Swap Force | Move up, down, left, right (L stick); **Jump** (A), **Attack 1** (X), **Attack 2** (B), **Attack 3** (Y), **Attack 2** (RB), **Attack 3** (LB), **Interact** (LT), **Interact** (RT), **Skylanders Stats** (Back), **Pause** (Start) | The Controls screen (Options > Controls): A "Jump", X "Attack 1", B "Attack 2", Y "Attack 3", the right shoulder "Attack 2", the left shoulder "Attack 3", both triggers "Interact", Back "Skylanders Stats", Start "Pause", left stick "Move" (French "Sauter", "Attaque 1/2/3", "Interagir", "Stats Skylanders"). Back in play opens the Skylander screen (Stats, Hats, Upgrades, Quests). The pause legend shows B as "Back" and Y as "Leaderboard". No right stick on the screen: no camera rows |

**Not settled [?]**: the Controls screens are the proof for every row, and the Back button was pressed in play; the other
buttons were not seen doing their action. In particular: the shoulders and triggers of Swap Force (`ARKEYAN_PRESS` has no `lb`,
`rb`, `lt`, `rt`, so they could not be pressed; the diagram is the proof); the direction each way of Spyro's Adventure's right
stick ("Shake/Insert/Swing") takes (`ARKEYAN_PRESS` has no right stick); and whether Swap Force or Giants moves a camera with the
right stick at all (their screens show none, so there are no rows). Giants' French "Infos
Skylander" and Spyro's Adventure's "Infos du Skylander" share one English key ("Skylander Info"): the launcher shows the second.
On the French pad names, the Back button reads "Retour" (the Xbox 360 French name), as the action "Retour" of the B button.

## Figures

The launcher and the game share one collection folder (`collection::Folder()`: `Skylanders/Collection` in the user's data
folder, or `ARKEYAN_COLLECTION`), with `collection.json` (labels, favorites, views, trash), `<dump>.lock` (JSON written by
the game while a figure is on its portal), `backups/` and `trash/`. `docs/collection_ui.md` describes the page; the
format is ArkeyanRuntime's `docs/collection.md`. The old `figures` folder next to `launcher.ini` is copied in once, never
changed.

- The seats of the next session are `portal.txt` in the game's save folder (`ARKEYAN_SAVE_DIR`, else its preference
  folder): the launcher writes it, the game reads it at start. `[portal] place` is no longer written (it would override
  the session file through `ARKEYAN_PORTAL_PLACE`); `[portal] mode` still goes through `ARKEYAN_PORTAL`.
- Before every change the library backs the figure up (newest 10 kept); a figure whose lock belongs to another live
  process is never written.

When it starts the game, the launcher also passes `portal` and the languages through the environment variables in
brackets above, which the runtime already reads.

## Progress files (written by the game, read by the launcher)

Not settings: two small text files in the game's folder (`<root>/SSA`, `<root>/Giants`, `<root>/SwapForce`; `ARKEYAN_SAVE_DIR` in test runs), kept
by the game runtime and shown on the game page (`docs/launcher_ui.md`, "Achievements and play time"):

| File | Lines | Meaning |
| --- | --- | --- |
| `achievements.txt` | `<id> <unix time>` | An achievement the game unlocked, with the time; the first time of an id stays. The ids are the disc's (SSA 1 to 38, Giants 200 to 244, Swap Force 7 and 26 to 64) |
| `playtime.txt` | `total=<seconds>`, `last_end=<unix time>`, `sessions=<count>` | The game's play time, written when it starts, every minute and at exit (so a game started from its own icon or a shortcut counts too); `last_end` is the end of the last session, moving while it runs |

Both go with the saves: "Delete saves and data" removes them, "Remove game" keeps them. The achievements' list itself (names, descriptions,
gamerscore, pictures) is not here: it is read from the player's disc at the disc check and cached in `<Game>/launcher-cache/achievements/`.


## Automatic drop to 30 FPS

Each game's Video tab shows **Drop to 30 FPS when needed** directly below **Frame rate limit** at 60 FPS (including Display, currently 60).
It uses the ordinary toggle. Unset, the game picks it from its GPU at its first start (on for integrated and Apple
GPUs, off for discrete ones, since 0.9.6) and writes it; until then the page shows on on macOS, off elsewhere. Like
other rows that do not apply, it is hidden at other limits;
its saved value is kept. French: « Passer à 30 FPS si besoin ».
The hint explains that turning it off keeps the chosen rate even if the picture stutters.
The page writes `[ssa.video]`, `[giants.video]`, `[swapforce.video]` or `[trapteam.video]` `fps_auto_fallback`.
The game reads that section itself, including when started directly; no shared-section copy is needed.
The fallback leaves the selected `fps_limit=60` in the file, returns to 60 once frames fit again with a margin, and keeps
all existing game caps. It is independent of display VSync.

`ArkeyanLauncherTest --fps-fallback-page <isolated run folder> <game> <en|fr>` activates the actual page switch
through ImGui navigation activation, checks the saved per-game value and captures the page in the run folder's `shots/`.
Use the normal isolation variables, offscreen video, disk audio and update checks disabled.

## Graphics API (Windows)
Each game's Video tab, Display section, has **Graphics API** on Windows only: Direct3D 12 (the default) or Vulkan, written
to `[<game>.video] gpu_backend` (`d3d12`, `vulkan`). The game starts that one first and the other when it cannot.
`ArkeyanLauncherTest --gpu-backend-page <isolated run folder> <game>` (also run by `--no-disc`, in a child) draws the real
Video tab: on Windows it writes `vulkan` through the row and checks the file; elsewhere the row is hidden and nothing is
written. The page is captured as `shots/gpu-backend-<game>.png`.

## HD textures on a GPU without BC textures (Android)
Some phones' GPUs (Mali) cannot sample the games' DXT textures: the games decode their own there and ignore HD textures.
`androidapp::GpuReadsBcTextures()` asks the GPU once (Vulkan, BC1 to BC5 sampled; the log's `[android] GPU: BC textures
yes|no`), and on no `App::HdTexturesOffered()` is false: no **Textures** section in the Video tab, no HD textures made by
an install or put in a portable copy, whatever `[<game>] hd_textures` says; the value stays in the file.
`ArkeyanLauncherTest --no-bc-page <isolated run folder> <game>` (also run by `--no-disc`, in a child) checks it on any
system with `ARKEYAN_LAUNCHER_TEST_NO_BC=1`; the page is captured as `shots/hdtex-<game>-no-bc.png`.

## Battlegrounds and Lost Islands (Android)

With `<game>` = `battlegrounds` or `lostislands`: `[<game>] iso=` remembers the original `.xapk` or `.apk`. The game starts without arguments and reads from the settings
file passed as `ARKEYAN_SETTINGS`: `[<game>.video] fullscreen` (F11 or Alt+Enter changes it for the run),
`[lostislands.video] fps_limit` (`30`, the default, or `60`; Battlegrounds has no such row),
`[<game>.audio] volume` and `[<game>] language` (`en`, `fr`, `de`, `es`, `it`).
Saves live in the game's folder, `saves/device/`. Both read figures, from a real portal or the virtual one
(`saves/portal.txt`). See [install.md](install.md#battlegrounds-and-lost-islands-android).

## The Wii U editions

`[superchargers] edition=` is the edition the launcher's one SuperChargers entry opens, `superchargers` or
`superchargers_wiiu`; absent, the one with an `iso=`, else the Xbox 360 one. `[imaginators] edition=` is the same, with
`imaginators` and `imaginators_wiiu`, `[ssa] edition=` with `ssa` and `ssa_wiiu`, `[swapforce] edition=` with `swapforce` and `swapforce_wiiu`, and
`[trapteam] edition=` with `trapteam` and `trapteam_wiiu`. The games do not read it.

`[swapforce_wiiu]`, `[trapteam_wiiu]`, `[superchargers_wiiu]` and `[imaginators_wiiu] iso=` is the game's `.wua` or decrypted folder and `update=` its update's, absent without one or when the
game's `.wua` holds it. The game starts
without arguments and reads them, and the same video, audio, language and `[<game>.input]` keys as an Xbox 360 game, from the
file passed as `ARKEYAN_SETTINGS`. There is no FSR 3, frame generation or Online tab for it. `[ssa_wiiu]` has the same keys, without `update=`. The game
is in Japanese, and its `language=` its F3 menu's, until `languages_disc=`, the player's Wii disc of it, has added others: then
`language=` and `voice_language=` choose among them, `ja` included. See [install.md](install.md#spyros-adventure-wii-u).

The GamePad's screen has the 3DS bottom screen's keys, in `[<id>.video]` (the table below). There `screens` is `top` by default:
the TV alone. In a corner (`inset`, `swapped`) the GamePad's screen shows only while it differs from the TV's.

## The 3DS editions

`[<game>] edition=` may name `ssa_3ds`, `giants_3ds`, `swapforce_3ds`, `trapteam_3ds` or `racing_3ds`. `[<id>] iso=` is the
player's decrypted 3DS file, which the game reads there at each start. `[<id>] language=` is the console's (`en`, `fr`, `de`, `es`, `it`, `nl`,
`pt`). The game also reads the video, audio and `[<id>.input]` keys above that its settings page shows; there is no `fps_limit`, `upscaler` or
`hd_textures`. Its own keys are in `[<id>.video]`:

| Key | Values | Meaning |
|---|---|---|
| `screens` | `inset` (default), `swapped`, `top`, `window` | The bottom screen in a corner; the bottom screen large and the top one in the corner; the top screen alone; the bottom screen in a window of its own. The game writes it too (**Change screens**, its F3 menu, the window's close button). Where a game has one window only (Android, Xbox, a Steam Deck in game mode), `window` is `inset`; the Android launcher does not offer it |
| `inset_corner` | `bottom_right` (default), `bottom_left`, `top_right`, `top_left` | The corner |
| `inset_size` | `10` to `50` (default `25`) | The small screen's height, in % of the window's |
| `screens_window` | `x,y,WxH` | Where the second window was left; written by the game |

See [install.md](install.md#3ds-games).

## SuperChargers Racing (Wii)

`[racing] iso=` remembers the original `.rvz` image. Racing's app starts without arguments and reads that section from
the settings file passed as `ARKEYAN_SETTINGS`. The launcher offers Disc, Saves and Game tabs, plus the shared collection
and portal controls. Its Volume (`[racing.audio] volume`) and Language rows are above Manage; Xbox video, input, speakers and online
pages and HD textures are not offered for this host.
NAND saves live in `Racing/saves/nand/` (the active profile and `ARKEYAN_SAVE_DIR` override apply); its virtual portal reads
`portal.txt` beside `nand/`. See [install.md](install.md#superchargers-racing-wii).

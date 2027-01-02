# Launcher UI Guide

The launcher has its own Skylanders look, created by the designer: dark greys, one light-blue accent, Bungee titles over Outfit
text, each game's own colours on its main action, chunky rounded buttons. This guide is the look's **system**: the tokens
(every size and colour, by role), the components drawn from them, the consistency rules, the gallery that shows them, and
the map of what each screen still has to move over (the migration, "phase B").

**The rule: screens use components only.** A screen lays out components (`src/launcher/ui/components/`) and reads tokens
(`src/launcher/ui/theme/tokens.h`). It never sizes a widget by hand, never writes a colour, a radius, a font size or a
spacing of its own, never draws a button, a field, a dialog or a progress bar with the draw list. What a screen needs and no
component has becomes a component (or an option of one) first, with its states drawn and a place in the gallery.

## Structure
- `src/launcher/ui/theme/tokens.h` - the tokens (below). `launcher_theme.h` beside it - the palette (the designer's colours),
  each game's `GameStyle`, and the ImGui style (`LauncherTheme::Apply`); its old size constants stay until the screens no
  longer use them (phase B removes each one as it goes unused).
- `src/launcher/ui/components/` - the components: `core` (context, states, text styles, colour helpers, focus ring, icons),
  `buttons`, `inputs`, `layout`, `feedback`, `format` (values in the player's language), `navigation` (the pad's model: the
  moves, the pad actions and their legend); `components.h` includes them all. `ui/pad_walk.cpp` - the pad walk test.
- `src/launcher/game_names.h` - every game's full and short name (`GameName`).
- `src/launcher/ui/gallery.cpp` - the component gallery (`ARKEYAN_LAUNCHER_TEST_GALLERY`).
- `src/main.cpp` - picks the game and disc, shows the launcher, starts the runtime.
- `src/launcher/` - the launcher: `launcher.{h,cpp}` (disc checks, settings file), `launcher_games.cpp` (the game table),
  `game_install.{h,cpp}` (installing the game with the kit's Arkeyan-Builder, `docs/install.md`), `ui/`.
- `src/launcher/game_settings.{h,cpp}`, `shortcut.{h,cpp}`, `ui/game_settings_page.cpp` - a game's own settings: its per-game video copy,
  delete data and uninstall (no UI), the desktop shortcut files (no UI, one builder per system), and the page (below).
- `src/assets/` - the game's art for the window (`launcher_assets`): a thin layer over `src/shared/art/` (see "Disc art").
- `src/launcher/ui/launcher_app.h` - the window's class (`App`) and helpers shared by the page files. Its widget helpers
  (`PillButton`, `BigButton`, `HoldButton`, `Toggle`, `BeginCard`, `Chip`, `Badge`, `ProgressBar`, `FocusRing`, `LevelSlider`,
  `DrawTabBar`, `SettingRow`, `DrawMainAction`) are now thin wrappers over the components, kept so the screens build until
  phase B calls the components directly; then they go.
- `src/launcher/ui/launcher_ui.{h,cpp}` - the window (Dear ImGui on SDL_Renderer): backdrop, sidebar, the Home, Play and Settings
  pages, disc verification and the screenshot tests.
- `src/launcher/install_checklist.{h,cpp}`, `ui/install_page.cpp` - the install card (docs/install.md);
  `game_run.{h,cpp}`, `ui/support_page.cpp` - game logs, the crash dialog, the portal test (docs/support.md);
  `updater.{h,cpp}`, `ui/update_page.cpp` - updates, the banner and Help's About (docs/updates.md).
- `src/launcher/ui/collection_*.{h,cpp}` - the collection page on the shared library: the portal at the next start, the bar, the shelf, the figure sheet, Add a figure, Manage (`docs/collection_ui.md`).
- `src/launcher/ui/game_look.cpp` - the game page in each game's own look: the main action's options (`DrawMainAction`), the logo's
  arrival (`LogoDrop`, `DrawHeroLogo`), the disc's pictures as textures (`LoadArt`, `CachedArt`), `SystemReducesMotion`.
- `src/shared/art/` - ArkeyanRuntime's disc picture readers and per-game provider (`game_art`), copied by its
  `tools/sync_launcher.sh`: Xenos textures, SSA's `strm`/APKF, Giants' IGA/IGZ.
- `src/shared/` - what isn't the launcher's alone: the disc reader (`vfs`: each directory extent is walked once, with bounds on depth, entries and sizes, so a looping or oversized image is refused, "Not an Xbox 360 disc image", never a crash; `tests/vfs_test.cpp`), the platform layer, `stb_impl.cpp`, the embedded fonts
  and the figure engine.
- `src/shared/collection/` and `src/shared/figures/` - ArkeyanRuntime's collection library (copied by `tools/sync_collection.sh`:
  tag, crypto, catalogue, folder, locks, backups) and the launcher's `figure_icons` (generated icons and their `IconStyle`).
- `lib/` - third-party code (SDL, Dear ImGui, XenonRecomp, zstd as submodules; stb and miniz vendored), and the forge
  (`lib/forge`, its portal code for `--portal-toys`; `tools/submodules.sh` takes it without its own submodules).
- `resources/fonts/` - licensed fonts (Bungee, Outfit) with their OFL licenses; they are also built into the executable.
- `docs/settings.md` - the settings file the launcher writes and the game reads.

`App::DrawPlay` keeps the page layout and navigation columns together; private helpers draw its heading, main action,
device pickers, hints, disc actions and progress controls. `App::DrawInstall` owns the install card scope and delegates
its title, progress, checklist rows, message, log and actions. `CollectionPage::DrawAdd` delegates the filters, toy grid,
version panel and footer in `collection_add.cpp`. These helpers share the caller's ImGui scopes: widget IDs, submission
order and the page legend belong to the same page as before.

## Tokens
All in `tokens.h`, namespace `ui`. Sizes are launcher points (the window scales them, "Size on high-DPI screens").

**Type: five styles** (`ui::TextStyle`, `ui::Text`, `ui::PushText`). Caption, Body, Label and Title are Outfit; Display is
Bungee, which shows every word in capitals. Bungee is kept for what is loud: page titles, the launcher's name, a game's name
and the main action's label (`type::Action` 24).

| Style | Size | Font | For |
|---|---|---|---|
| `Caption` | 14 | Outfit (SemiBold on badges, chips, key caps) | hints, status lines, badges, a card's meta: the smallest text there is |
| `Body` | 17 | Outfit; buttons in SemiBold | sentences, button labels, fields, menus, list rows |
| `Label` | 20 | Outfit SemiBold | what leads a row: a game in the sidebar, tabs, a big button's label |
| `Title` | 20 | Outfit SemiBold | section, card and dialog titles, in sentence case ("Games", "On the portal") |
| `Display` | 34 | Bungee | page titles; at `type::Action` 24 the main action's label |

The old sizes map onto them: 12, 13 and 14 (`CaptionSize`, `SmallSize - 1`, `SmallSize`, `VersionSize`) are Caption; 16
and 17 (`SidebarSmallSize`, `TextSize`) Body (the sidebar's status: Caption); 19 and 20 (`SidebarTextSize`) Label; 22, 26 and 28
(`TitleSize`, `TitleSize + 4`, `HeadlineSize - 6`, the main action's 40 % of 64) Title; 34 and 48 (`HeadlineSize`, `HeroSize`)
Display. A text that must fit a width shrinks with `ui::FitSize` from its style's size, never from a number of its own.

**Spacing: 4-point steps** (`ui::space`). `XXS` 4 (an icon and its text), `XS` 8 (inside a group), `S` 12 (between controls
of a row or list), `M` 16 (between groups in a card), `L` 24 (a card's padding, between cards; was `Pad`), `XL` 32 (page
margins, before a section, between tabs; was `TabGap` 34), `XXL` 48 (an empty state's air).

**Radii: three, by role** (`ui::radius`). `Control` 10 (buttons, fields, selects, menus, list rows; was `RadiusSmall`),
`Card` 14 (tiles and small cards, the main action, toasts; was `Radius`), `Panel` 22 (a page's big card, dialogs; was
`RadiusLarge`). Chips, pills, badges, toggles, progress bars and icon buttons have round ends (height / 2).

**Hero** (`ui::hero`): `Title` 96 and `TitleWidth` 560 for the fallback game name, `LogoHeight` 144, `PanelWidth` 400 and
`PanelMinWidth` 264, `PanelHeight` 336 and `CompactPanelHeight` 376 (the portal's card: its seats, the Toy Box's button,
the portal's line; taller when the game has more seats than fit at 36 points a row, `CollectionPage::HeroPortalHeight`:
424 for SuperChargers' six, 468 for Imaginators' seven), `StepsHeight` 280 and `CompactStepsHeight` 320 (the three steps' card, before a disc). These sizes let the
two-column composition fit the smallest window.

**Heights** (`ui::height`). `Small` 32 (chips, pills, compact buttons, the toggle, a select's rows), `Normal` 40 (buttons,
fields, selects, tabs, segmented controls, one-line list rows), `Large` 56 (list rows with a subtitle, the sidebar's rows,
settings rows, big buttons; was `GameRowH`), `Main` 64 with `MainWidth` 300 and `MainGear` 64 (the main action; were
`PlayButtonH/W`, `PlayGearW`). `Mark` 22 (a checkbox, a radio, a slider's knob), `SettingControl` 320 (a settings row's control column). `ui::width::Page` 940 is a settings page's column.

**Lines** (`ui::stroke`). `Hairline` 1 (card edges, dividers), `Edge` 1.5 (what shows a state: a toggle's track, a danger
button, a field being edited), `Selection` 3 (the line under the selected tab, the bar of a selected row; was `TabUnderlineH`),
`Ink` 1 (the ink line).

**The ink line** (`ui::ink`, `color::InkLine` 0A0C11): what comes from the games (Home's cards, the next step's card, the main
action, a game's tile, a figure's medallion on the portal) has a 1-point ink edge drawn inside its face (`ui::InkEdge`) and a
flat ink offset under it, no blur (`ui::InkUnder`): `Offset` 2, `SmallOffset` 1 under what is under 48 points. Pressed, the main
action sinks 1 point into its offset; under the pointer a card rises 1 point from it. The launcher's own controls (buttons,
fields, menus) have no ink: they stay flat greys with a hairline, and the knob one moves on a toggle or a slider is one flat light
piece, the same in every state (no ring, no offset), that widens a little when pressed.

**Icons** (`ui::icon`). One family, **Lucide** (ISC, https://lucide.dev): outlined, round ends, its stroke 1/12 of the icon's
size. `Small` 16 on a line of Caption or Body text (a state, a pill, a chip, a select's chevron, a menu's check), `Normal` 20
(buttons, list rows, toasts), `Large` 32 (an empty state's or a drop zone's picture, the main action's gear); no other size.
`ui::DrawIcon(draw, Icon, centre, size, color)` centres Lucide's 24-point grid on `centre`, on whole pixels; `ui::DrawSpinner`
turns Lucide's loader. The icons come from `resources/fonts/Lucide.ttf`, Lucide's icon font cut down to the icons used and
built into the executable (`cmake/embed_fonts.cmake`); to add one, put its Lucide name in `tools/lucide_subset.py`'s list, run
`python3 tools/lucide_subset.py <the lucide-static npm package, untarred>` (it rewrites the font and
`components/lucide.h`), then map it in `DrawIcon` (`components/core.cpp`). The speaker uses `volume-2` and `volume-x`; a key or button back to the global one, `rotate-ccw`. Drawn by hand on Lucide's 24-point grid: the chest
(`Icon::Chest`, Lucide has none), Stop, Monitor, Lucide's globe (`Icon::Globe`, Online; not in the font subset) and what an empty portal seat takes (`Icon::Person`, `Flask`, `Compass`, `Crystal`, `Wheel`); and the GitHub mark (Lucide has no brand marks).

**Text lines** (`ui::CapMiddle`, `ui::CapTop`, `ui::Baseline`). What is centred is the capitals: a line of text beside an
icon or in a control has its capitals' middle on the icon's centre or the control's middle; two sizes on one line share a
baseline (a name and its note, a label and its pad button); lines stacked in a row (a title and its subtitle, a label and its
hint) are centred from the first line's capitals to the last one's baseline.

**Focus** (`ui::focus`). One ring around every focusable control: `Width` 3, `Offset` 3 (the gap), in `Context::accent`:
the shown game's colour on its pages (Spyro's Adventure's blue, Giants' gold, Swap Force's green: `GameStyle::fill`), the
launcher's blue elsewhere. It shows only with the keyboard or the pad: the pointer moving, pressing or scrolling hides it
(`App::HandleEvent`), the next key or button that moves the focus shows it. Never on what is not pressed (the sidebar's
title is a link for the pointer only, not a stop). A page's first stop is its main action: Home, its top button, else the card of the game
shown last; the game page, the main action; a settings page, its selected tab.

**Colours by role** (`ui::color`, values from `launcher_theme.h`).

| Role | Token | Value | Use |
|---|---|---|---|
| Page | `PageFill` (`launcher_theme.h`) | 13161D | every page but a game's, flat |
| Surfaces | `Inset`, `Surface`, `Raised` (+ `Hover`, `Pressed`) | 0E1117, 1B1F28, 252A35 (2B3140, 323948) | fields; cards and the sidebar; buttons and menus |
| On the art | `OverArt` (+ `Hover`, `Pressed`), `OverArtEdge` | 1B1F28 (2D3340, 14171E), 343A47 | buttons on the game's art |
| Lines | `Hairline`, `Edge`, `InkLine` | 2E333E, 6A7387, 0A0C11 | decoration; what shows a state (3:1 on the surfaces); the ink line |
| Text | `Ink`, `InkSoft`, `Dim` | F3F5F9, C2C8D4, 9099AB | body; secondary; hints and disabled labels |
| Accent | `AccentFill` (+ `Hover`, `Pressed`), `OnAccent` | 6BBAFF, 8ECBFF, 2F86E0; 0A1B33 | primary buttons, on states, selections; its ink |
| Meaning | `Info`, `Success`, `Warning`, `Danger` | 6BBAFF, 48D17A, FFC65C, FF817A | status icons and words, toast rings, danger edges |
| Danger fill | `DangerFill` (+ `Hover`, `Pressed`) | 3A2A30 (47323A, 2F2328) | a danger button, with a Danger edge |
| Selection | `Selected` | 6BBAFF | the bar of a selected row that is not a game's (a game's row: its colour) |
| Scrim | `Scrim` at `elevation::ScrimAlpha` 150 | 0E1117 | behind a dialog; the shades over a painting |

**Elevation** (`ui::elevation`): `Flat` (on the page), `Card` (Surface at 235 alpha, a 1.5-point hairline), `Raised`
(Raised at 245, a hairline: menus, tooltips, toasts), `Overlay` (Surface at 250, over the scrim: dialogs).

**Motion** (`ui::motion`, ms): `Fast` 120 (hover, press, a toggle's knob), `Normal` 200 (a toast arriving or going, a
page's content arriving), `Slow` 300 (the logo's drop), `Spin` 900 (a spinner's turn, an indeterminate bar's sweep),
`HoldHint` 2500 (how long "Hold to confirm" stays after a short tap). Hover and press ease (`State::hover`, `State::press`,
`ui::Ease`, on a smoothstep curve, `ui::Smooth`: slow out of the start and into the end): a button's fill, the main action's sink, a game card's rise. A toggle's groove changes colour as its knob
slides, a checkbox's tick and a radio's dot fade or grow in (`Fast`); a segmented control's highlight slides to the new
choice and a chosen pill fades over (`Normal`). A toast slides up `S` and fades in, and fades
out before it goes; a new page's content fades in and rises 6 points (`App::PageRise`); the sidebar and the backdrop stay
still. Nothing loops. Every animation stops with reduced motion (`Context::reduceMotion`, "The logo's arrival"): spinners
stand still, the indeterminate bar becomes still dashes, the rest is at once.

**Disabled**: one look, everything at `DisabledAlpha` 0.45 (`ImGuiStyle::DisabledAlpha` too).

### Contrast
WCAG AA, measured on every surface a colour sits on (inset 0E1117, page 13161D, surface 1B1F28, raised 252A35 and its hover
2B3140 and pressed 323948):

| Colour | On inset / page / surface | On raised | On raised hover / pressed |
|---|---|---|---|
| `Ink` | 15.1 to 17.3 | 13.2 | 11.9 / 10.6 |
| `InkSoft` | 9.8 to 11.3 | 8.6 | 7.7 / 6.9 |
| `Dim` | 5.8 to 6.6 | 5.0 | 4.5 / 4.0 (not for text when pressed) |
| `Accent` / `Info` | 7.9 to 9.1 | 6.9 | 6.3 / 5.6 |
| `Success` | 8.4 to 9.6 | 7.3 | 6.6 / 5.9 |
| `Warning` | 10.6 to 12.1 | 9.2 | 8.3 / 7.4 |
| `Danger` | 6.8 to 7.8 | 5.9 | 5.4 / 4.8 |
| `Edge` (a state's line) | 3.5 to 4.0 | 3.0 | 2.7 / 2.4 (not a state's line there) |

Text needs 4.5:1, large text and the parts that show a control's state 3:1: all pass where they are used. `OnAccent` on
the accent is 8.3:1, `Ink` on `DangerFill` 12.4:1. Each game's ink on its colour: Spyro's Adventure 6.1, Giants 9.1, Swap
Force 8.6, Trap Team 5.3, SuperChargers 7.7, Imaginators 6.7. A game's colour as a focus ring or a bar on the surface: 3.1
(Trap Team's red, lifted to 3:1 where it marks a selected row: `ReadableAccent`) to 9.7. A badge's ink is chosen for
contrast on its fill (`ui::DrawBadge`).

## Components
Every component: one function (or a Begin/End pair, or a small class), sized from the tokens only, every state drawn
(normal, hover, focus, pressed, disabled, loading where it applies, in that order of precedence, the focus ring over
them), reachable with the keyboard and the pad ("Navigation model"; `ui::Hit` is the pressable area and a stop, ImGui's own
square cursor hidden). A label is translated by the caller (`Tr`); "Label##id" gives an id without changing the text. The state
model is `ui::State` read by `ui::ItemState`; the gallery forces one with `ui::PreviewState`. `ui::Ctx()` is set by the
window each frame (`App::Frame`): the fonts, the focus colour, the pad family (`Glyphs`), reduced motion, the time.

### Hero heading and setup steps
`HeroHeading` draws the series overline and the large fallback name in the supplied box. `HeroHeadingHeight` measures
that same wrapping; long words shrink to the column, with XS of room to avoid rounding onto an extra line. A disc logo
replaces the heading when present. `GuideStep` draws a numbered circle, a Label title and a wrapped Body note without
adding a focus stop. `StatusLine` shows a status icon and Body text directly on the painting, ellipsized to its column.
The gallery's feedback page shows the status line and a setup step; the hero screenshots show the heading in context.
`CardOptions::edge` supplies the live panel's status edge; ListRow's `titleStyle`, `subtitleStyle` and `minHeight` keep
portal names prominent and empty seats as tall as occupied ones, without changing other lists' defaults.

### HeroCard and GameCard
| | |
|---|---|
| When | Home's two big pieces (`components/cards.h`): `HeroCard`, the next step at the top; `GameCard`, one game in the grid. |
| API | `ImVec2 ui::HeroCard(at, size, actionSize, HeroCardOptions{art, artSize, artDim, heading, series, name, sentence, logo, logoAspect, detail, aside, asideSide})` draws the card and returns where the caller puts the action (`actionSize` big): under the words when the card is tall enough for them and a `NameMinSize` name, else at the card's right, centred. Over the painting cropped to the card (else the night sky), a shade from the left; then the heading (Caption bold), "Skylanders" and the game's name in Bungee (at most 48, fitted), or a sentence; then `detail`. The disc's logo (`logo`, drawn fitted and centred in the box it is given) goes on the painting's right, past the action, when the action fits under the words, else in the name's place (`logoAspect`, its width over its height); the name is drawn only without it. `aside` draws a square `asideSide` across (Home's figure button) over the action's right end, the words kept clear of it, or at the action's left when the action is at the card's right. `HeroCardMinHeight()`, `HeroCardMaxHeight` 248. `GameCardButton(id, at, size)` is the item (a stop, a hand under the pointer); `DrawGameCard(at, size, state, GameCardOptions{art, artSize, artDim, fill, logo, name, state, status, stateIcon})` the painting in a strip (else the game's `fill`) with the disc's logo on it (`logo`: 76 % of the card's width, the strip's height less S above and below), an ink rule, then the band (`GameCardBandHeight()`): the name in Body bold and the state's icon and words in Caption. |
| States | Both on the ink line. GameCard: under the pointer it rises 1 point from its ink and the game's colour (`fill`) lines the inside of its ink edge (Selection weight); focus ring; pressed opens the game. |

### Button
| | |
|---|---|
| When | Any action. `Primary`: the one action a page or dialog is for (one in view). `Secondary`: every other. `Danger`: what deletes, resets or overwrites (always `hold`, or inside a danger dialog). `Ghost`: a quiet action in a toolbar or a row. |
| API | `bool ui::Button(label, ButtonOptions{kind, size, icon, trailing, width, disabled, loading, hold, overArt, spread, tooltip})`, `ui::ButtonWidth(label, options)`. `size`: Small 32, Normal 40, Large 56 (Label text). `width` 0: the label's; > 0: at least; < 0: the available width. `trailing` `ChevronDown` for one that opens a list. `overArt`: the band's greys, on the game's art. `spread`: a select's face (the game page's controller), the icon and label at the left, `trailing` at the right edge. |
| States | Normal; hover (lighter); focus (ring); pressed (darker, the label 1 point lower); disabled (0.45 alpha); loading (a spinner before the label, not pressable). Hold: no icon of its own; held, a sweep fills it (`HoldConfirm`, one second; Space, Enter and A hold it too; leaving or letting go cancels); its hint "Hold to confirm" (or `tooltip`) shows under it on hover, on focus and for 2.5 s after a tap too short. |

### MainAction
| | |
|---|---|
| When | The game page's main action: PLAY, INSTALL, UPDATE, CHOOSE DISC, with the game's settings in a gear button S on its right; Home's next step (no gear). |
| API | `MainActionResult ui::MainAction(MainActionOptions{label, enabled, progress, indeterminate, style, gearTooltip, takeFocus, showFocus, icon, danger, gear, width})` at the cursor; `result.hit` is `Main`, `Settings` or `None`. `style` is the game's `GameStyle` (its `fill` flat, its `ink` for the label), else the launcher's blue. `gear` false: the action alone. `App::DrawMainAction` calls it on the game page. |
| States | The face on the ink line (`ink::Offset`), its label in Bungee `type::Action`. Hover and focus 18 % away from the label's colour (lighter under a dark label, darker under a white one); a hand cursor under the pointer; pressed, the face sinks 1 point into its offset; disabled: the raised grey with a `Dim` label (5:1; the gear lights again under the pointer); busy with a known end: dark, tinted up to `progress`, a bar along the bottom, the label ending in the percentage; `indeterminate`: a band sweeping along that bar. The gear: `OverArt` grey, its own focus ring. `danger`: Stop alone, `height::Large`, the danger fill and edge, white label. The gallery shows every state, then each game's colour. ("Each game's look".) |

### Pill
| | |
|---|---|
| When | A small, fully round action: in a toolbar, on the game's art (the controller, the portal, the play time), a menu's opener ("Filters"). `selected`: a mode that is on. |
| API | `bool ui::Pill(label, PillOptions{icon, trailing, prefix, iconColor, selected, disabled, overArt, width, tooltip})`, `ui::PillWidth(label, options)`; height `Small`. `prefix`: words before the icon, a dot XS apart from both ("12 h 34 · trophy 6/38"); `iconColor`: the icon in a state's colour (`ColorOf`). |
| States | Normal, hover, focus, pressed, disabled; selected (the accent fill). |

### IconButton
| | |
|---|---|
| When | An icon alone: a close cross, a gear, "more" (three dots), a seat's X. Always with its tooltip: it is the icon's only words. |
| API | `bool ui::IconButton(id, Icon, tooltip, IconButtonOptions{kind, size, selected, disabled, overArt, square})`; square, round; `square`: a rounded square (`radius::Control`), as the buttons beside it (the game page's speaker). |
| States | As Button (Ghost has no fill until pointed at); the tooltip on hover and focus. |

### Tabs
| | |
|---|---|
| When | The pages of a settings screen (two to six words). |
| API | `TabChange ui::Tabs(id, labels, &current, TabsOptions{bumpers, focusSelected, showFocus})`: `None`, `Click` or `Bumper`. LT / RT change tab (LB / RB change the main page), in a dialog's tabs too; with a pad in use their key caps (LT and RT) show at the row's ends. Height `Normal`, `space::XL` between tabs; a row too long for its room narrows the gaps to `M`, then the labels (down to `Caption`). |
| States | The selected tab bold `Ink` with the accent line (`stroke::Selection`); others `Dim`, `Ink` under the pointer with a hairline; focus ring. |

### Segmented
| | |
|---|---|
| When | Two to four exclusive short choices that fit side by side (x1 / x2 / x3, Grid / List). More, or long labels: a Select. |
| API | `bool ui::Segmented(id, labels, &current, width = 0, disabled)`; one track, `Normal` high; `width` 0: each segment as wide as the widest label. |
| States | The chosen segment in the shown game's colour (`Context::accent`, the launcher's blue elsewhere), its label white or dark, whichever reads better (`ui::BestInk`, as a badge's); hover and pressed on the others; focus ring on one segment; disabled. A label too long is cut with "...". |

### Select (combo)
| | |
|---|---|
| When | One choice among many (languages, controllers, scale). |
| API | `if (ui::BeginSelect(id, preview, SelectOptions{width, disabled})) { ui::SelectOption(label, selected, disabled)...; ui::EndSelect(); }`; the value is cut with "..." before the chevron; an option's "label##id" shows its label only. |
| States | Closed: the inset box with the value and a chevron; hover, focus ring, disabled. Open: the accent edge, the chevron up, a list of `Small` rows, a check on the chosen row (not colour alone), the keyboard and pad start on it. |

### Toggle
| | |
|---|---|
| When | A setting that is on or off and acts at once. In a settings row give it "##id": the row's label is its label. |
| API | `bool ui::Toggle(label, &value, disabled)`: the switch (56 by 32), then its label. |
| States | A groove without an edge: grey off (`RaisedPressed`), the shown game's colour on (`Context::accent`, the launcher's blue elsewhere), deepened until the light knob stands out on it (`OnGroove`: 3.5:1, 3:1 under the pointer); the flat light knob (the slider's, `Small` less `XXS` each side) slides (`motion::Fast`); hover lighter, off and on; pressed, the knob widens by `XXS`; focus ring around the track; disabled. |

### Checkbox
| | |
|---|---|
| When | One of several independent options, or an option of an action ("Also delete my saves"). A setting that acts at once is a Toggle. |
| API | `bool ui::Checkbox(label, &value, disabled)`; the box `Mark` (22), its label after it; the whole row is pressable. |
| States | Off: the inset box with its `Edge`; on: the accent box with a check; hover; focus ring; disabled. |

### Radio
| | |
|---|---|
| When | One choice among two to five shown at once. |
| API | `bool ui::Radio(label, selected, disabled)`: true when chosen. |
| States | Off: a ring in `Edge`; on: an accent ring and dot; hover; focus ring; disabled. |

### Slider
| | |
|---|---|
| When | A number in a short range where the position means something (a figure's level). |
| API | `bool ui::Slider(id, &value, min, max, SliderOptions{width, disabled, showValue})`; the arrows and the D-pad step it when focused. |
| States | The toggle's groove (`XS` high, no edge): grey, filled with the shown game's colour up to the knob (lighter on hover and pressed); the toggle's knob (`Mark` across), widening when pressed; focus ring; disabled; the value after it. |

### TextField and SearchField
| | |
|---|---|
| When | Text the player types: a name, a nickname, gold. SearchField: filtering a list. |
| API | `bool ui::TextField(id, buffer, size, TextFieldOptions{hint, width, disabled, flags, callback})`; `bool ui::SearchField(id, buffer, size, hint, width)`: a magnifier, a cross that clears it, Escape clears it. Height `Normal`. |
| States | Empty with its hint in `Dim`; filled; hover; focus ring (keyboard / pad, not editing); editing: the accent edge; disabled. |

### Card
| | |
|---|---|
| When | A group of content on a page. `panel`: a page's big card (Settings); a tile otherwise; `inset`: a sunken area inside a card; `dashed`: a place still to fill (the online room's empty seat), no fill and a dashed edge. |
| API | `ui::BeginCard(id, size, CardOptions{panel, inset, dashed, padding, flags})` ... `ui::EndCard()`; `ImGuiChildFlags_AutoResizeY` for one as tall as its content. |
| States | None of its own (its content has them). |

### Roomy child (a scrolling area)
| | |
|---|---|
| When | Every scrolling area that is not a card: the page columns, the shelf, Add a figure's grid, the dialogs' scrolling bodies (Edit, Manage), the save backups. A plain child window clips at its content's edge and cuts the focus rings, hover boxes and borders there. |
| API | `ui::BeginRoomyChild(id, size, flags, windowFlags, bleed = focus::Reach)` ... `ui::EndRoomyChild()`: the clip rect reaches `bleed` past the content on every side, the padding puts the content back where the cursor was; `size` is the content's (BeginChild's rule); what follows is laid out as after a plain child of that size. The page column (`App::BeginPageColumn`) uses `space::M` (a title's button raised onto its capitals). Its scrollbar runs the room's height: a panel beside it (Add a figure's versions) is as tall. |
| States | None. |

### ListRow
| | |
|---|---|
| When | One row of a list or a menu-like page: a backup, a trashed figure, a setting that opens a page, a game. |
| API | `bool ui::ListRow(title, ListRowOptions{subtitle, trailing, icon, chevron, selected, disabled, width, image, imageWidth, note, status, statusIcon, leadWidth, progress, progressColor, dim, cutTip})`; `Normal` high, `Large` with a subtitle; the whole row is pressable. `image` draws a picture at the row's left, `imageWidth` wide and the row's height less `XXS` above and below (a game's logo, a figure's). `cutTip`: a title or a subtitle cut with "..." shows whole in a bubble (Add a figure's versions). `leadWidth`: the leading column (the icon or the image centred in it), one per list, so every row's title starts on one edge. `status`: the subtitle's state, its icon (`statusIcon`, else the status's) on the subtitle's line, at the title's left edge, centred on its capitals. One line: the title's capitals on the row's middle; two: the title and the subtitle centred as a block; `trailing` on the title's baseline. A title too long for its room is set smaller first (down to Caption, on its baseline), then cut. `progress` (an install running): a bar on the row's bottom edge, under the text's column (from the title's left edge to the row's inner right edge), in `progressColor`; across the whole row it looked too long, close under the subtitle it read as its underline. |
| States | Hover, pressed, focus ring, disabled; selected: the raised grey, a hairline round it and the bar on its left edge, away from its corners (`selectedColor`: a game's row has its colour, else the accent). Title and subtitle are cut with "..." before the trailing part. |

### Settings rows
| | |
|---|---|
| When | Every setting: the one settings idiom (the launcher's tabs, the game tabs). |
| API | `if (ui::BeginSettings(id)) { ui::SettingRow(label, hint, note, picture); <its control>; ...; ui::EndSettings(); }`; the control column is `SettingControl` (320) wide, rows at least `Large`, a hairline between them. The label is drawn once the control is, centred on it (one line: its capitals on the control's middle; with a hint: the two as a block); a hint on two lines moves the control down to the block's middle. `note`: a small word after the label, on its baseline (a key's pad button). `picture`: draws a `Normal` square before the label (the trash's portraits). The hint is drawn, not an item (a table lowers a row's text items to its fields' baseline). **One alignment rule: every control ends on the column's right edge.** A Select, a field or a slider fills the column; a Button, Pill, IconButton, Toggle, Checkbox, Segmented, KeyButton or KeyCap that starts the column's line moves there by itself (`ui::SettingControl`, which they call); `ui::AlignRight(width)` does it for a group of buttons; `BeginSettings(id, controlWidth)` widens the control column for a row of buttons that needs it (never narrower than 320). The table doesn't clip its columns (`ImGuiTableFlags_NoClip`): a control at a column's edge keeps its whole focus ring. |
| States | Those of its controls. |

### Disclosure (fold)
| | |
|---|---|
| When | A row that unfolds what is under it: on every page and in every dialog, the only fold. |
| API | `if (ui::BeginDisclosure(id, title, &open, DisclosureOptions{summary, action, actionPressed, actionOptions, reveal, divider, disabled})) { ...; ui::EndDisclosure(); }` (`components/layout.h`). `summary`: the state, under the title; `action`: a button of the row's own, before the chevron; `reveal`: scroll to it (a link to the section). |
| States | The whole row opens and closes it; the chevron at the right end, right when closed, down when open. |

### SectionHeader
| | |
|---|---|
| When | A section's title inside a card or a page. |
| API | `ui::SectionHeader(title, subtitle = nullptr, divider = true)`: a hairline above (not on the first), the Title text, a Caption under it. |
| States | None. |

### Modal (dialog)
| | |
|---|---|
| When | Every dialog: a question, a sheet, What's new, the problem report. One shell; nothing draws its own. |
| API | `if (ui::BeginModal(id, title, &open, ModalSize::{Small 480, Medium 680, Large 880})) { body; ui::ModalActions(&open, confirm, cancel, ModalKind::{Normal, Danger}); ui::EndModal(); }`; `ui::ConfirmDialog(id, title, body, confirm, cancel, &open, kind)` for a whole question. |
| States | The scrim; the title with a close cross (IconButton, "Close"); actions bottom right, Cancel then the confirm button (Primary, or Danger); the focus starts on the confirm button, on Cancel in a danger dialog; B and Escape close it (= Cancel) unless a field or list inside answers first. | The close cross sits on the title's capitals and is the pointer's only: B and Escape close a dialog, so the keyboard's and the pad's first stop is its content or its action.

### Menu (popover)
| | |
|---|---|
| When | A short list of actions under the item that opens it ("...", a figure's actions). |
| API | `ui::OpenMenu(id, MenuAnchor{above, alignRight})` after the opener (`above`: the menu over it, for one at the window's foot; `alignRight`: the menu's right edge on the opener's, for one at the window's right); `if (ui::BeginMenu(id)) { ui::MenuItem(label, MenuItemOptions{icon, checked, danger, disabled}); ui::MenuSeparator(); ...; ui::EndMenu(); }` |
| States | Rows `Small` high, hover / focus highlight, a check for a checked row, danger rows in `Danger`, disabled rows dim; a row closes the menu. |

### Tooltip
| | |
|---|---|
| When | A control's explanation: an icon's words, what a truncated name is. Never the only place of information a pad or touch player needs (a hold button shows its own hint). |
| API | `ui::Tooltip(text)` after the item; components with a `tooltip` option call it. `ui::Bubble(text, min, max)` draws one under any rectangle. |
| States | Under the item (above it when there is no room), kept inside the window; with the pointer after ImGui's delay, at once with the keyboard / pad focus. |

### EmptyState
| | |
|---|---|
| When | A list or page with nothing to show yet (no figure, no backup, no match). |
| API | `bool ui::EmptyState(icon, line, action = nullptr)`: an icon, one line, the primary action that fills it; true when pressed. |
| States | Those of its button. |

### Badge
| | |
|---|---|
| When | A word on a card that is not pressable: Legendary, Series 2, Dark, P1. |
| API | `ui::Badge(text, fill, ink = 0)` at the cursor; `ui::DrawBadge(draw, at, text, fill, ink = 0)` on a card; ink 0: chosen for contrast. Caption SemiBold, round ends. |
| States | None (a very dark fill gets a light edge). |

### Tag
| | |
|---|---|
| When | A quiet word with its colour's dot, not pressable: Home's games coming later. |
| API | `ui::Tag(text, dot)` at the cursor, `ui::TagWidth(text)`; height `Small`, Caption, round ends, the surface with a hairline. |
| States | None. |

### Chip
| | |
|---|---|
| When | `Filter`: a filter that is on or off (an element, a game). `Sort`: the order of a list; never shown as a filter, never removable. |
| API | `bool ui::Chip(label, ChipOptions{kind, selected, color, direction, disabled})`; height `Small`. |
| States | Filter: round, off grey with a hairline, on in the accent or `color` with a check and a bold label; Sort: square-cornered, inset, an up or down arrow. Hover, focus ring, pressed, disabled. |

### StatusPill and status icons
| | |
|---|---|
| When | A state in a word: ready, needs a disc, checking, failed. Never a coloured dot alone. |
| API | `ui::StatusPill(Status::{Neutral, Info, Success, Warning, Error, Busy}, text, icon)` (`PillHeight` 24; `icon`: the state's own, else the status's; `StatusPillWidth(text)` to place it); `ui::DrawStatusIcon(draw, status, [icon,] centre, size)` for the icon alone (`Icon::Loader` turns in any status's colour); `ColorOf`, `IconOf`. A game's state has its own icon (`IconOf(SlotState)`): a disc (needs a disc), a download (ready to install), an arrow in a circle (update), a pause; else its status's. |
| States | Each status has its colour and its icon: a dashed circle (not known yet), an i, a checked circle, a triangle, a crossed circle, the turning loader. |

### ProgressBar, IndeterminateBar, Spinner
| | |
|---|---|
| When | Progress with a known end (a copy, an install step); a wait without one (reading the disc's pictures, a check); a small wait in a row or a button. One progress look everywhere. |
| API | `ui::ProgressBar(fraction, width, showPercent)`, `ui::IndeterminateBar(width)`, `ui::Spinner(size)`; the bar is 8 points high, round ends; the percentage is `FormatPercent`. The spinner turns about the middle of the loader glyph's quad as drawn (`DrawSpinner`), not the point asked for: the icon font's glyphs sit up to a point and a half off their em square's middle, which made it wobble. |
| States | Determinate: track and fill. Indeterminate: a band sweeping; with reduced motion, still dashes (never read as a percentage). |

### Toasts
| | |
|---|---|
| When | A short message after an action or a job: done, copied, failed. |
| API | `App::Toast(text, ui::ToastKind::{Info, Success, Error, Warning})` (`Toast(text, true)` is an error); the class `ui::Toasts` (`Push`, `Draw(bottomInset, maxTextWidth)`, `HasFocus`, `NextWakeMs`, `Clear`). |
| States | Bottom right, above the band, newest at the bottom, at most 4. Info (an i, the accent ring) and Success (a check, the green ring) go by themselves (2.5 to 6 s); an Error (a crossed circle, the red ring) and a Warning (a warning sign, the amber ring: done, but something to know) stay until closed: a click, or with the keyboard and pad in use it takes the focus (its ring, the A key cap in place of its cross) and A, B, Enter or Escape close it, the focus going back to the page. |

### KeyButton
| | |
|---|---|
| When | A key bound to an action, to press and change (a game's Controls tab, Keyboard). |
| API | `bool ui::KeyButton(id, key, KeyButtonOptions{capturing, conflict, tooltip})`, `ui::KeyButtonWidth(key, options)`: a key cap, `Normal` high and at least as wide, as wide as its name needs; its side shows 3 points under the face (the face is the item, what lines up with a row). |
| States | Hover, pressed (the face goes down onto its side), focus ring (around face and side); `capturing`: the accent, "..." (the next key is the new one, Escape cancels); `conflict`: a warning icon and a warning edge, the tooltip says another action has this key. |

### KeyCap and PadLegend
| | |
|---|---|
| When | KeyCap: a key or a pad button named in the window. PadLegend: the bottom hint bar of a page (A Open, B Back...), shown while a pad is in use. |
| API | `ui::KeyCap(PadButton::{South, East, West, North, LeftBumper, RightBumper, Start, Back, LeftTrigger, RightTrigger}, glyphs)`, `ui::KeyCap("F6")`, `ui::DrawKeyCap`, `ui::PadButtonLabel`; `ui::PadLegend(hints, glyphs, width)` with `PadHint{button, key, label, withNext}` (`key` nullptr: not shown on the keyboard; `withNext`: the next button's cap too, LB RB). A page's legend is `ui::PageLegend` ("Navigation model"): Home and the game page, the Collection, the foot of every settings page (`BeginPageColumn(..., legend)`, under the scrolling column), and the foot of every dialog (`EndModal`). The install card uses the game page's footer; the update banner has its own footer. |
| States | The pad's family: Xbox letters (LB, RB, LT, RT, Menu, View), PlayStation shapes (L1, R1, L2, R2, Options, Share), Nintendo letters by place (B at the bottom, A at the right; L, R, ZL, ZR); the keyboard's keys translated ("Entrée", "Échap"). |

## Consistency
Phase B applies these on every screen it touches.
- **One fold, one dropdown, one menu**, the same in the launcher's settings, a game's and the dialogs: content that unfolds
  in place is a Disclosure (never a chevron Button or a ListRow), one choice among many a Select, a list of actions a Menu.
- **A game's colour**: its sidebar tile (before its disc is read) is its `GameStyle::fill`, the initials in Bungee, white or dark, whichever reads. On
  that game's pages the selected tab's
  line, the step in progress, the progress bars and the focus ring wear it too (`Context::accent`); switches, sliders and
  primary buttons keep the launcher's blue.
- **The pad legend** is at the window's foot, edge to edge, on every page (`App::DrawFootLegend`). A settings page keeps
  its scrollbar's room on every tab and shows the bar only with something to scroll.
- **Game names**: `GameName(id, GameNameForm::Full | Short)` (`game_names.h`) is the only source. The **full** name
  ("Skylanders: Giants") in titles, headers, Home's cards, messages, dialogs and file names; the **short** one ("Giants")
  where room is tight: the sidebar's rows, chips, filters, a select's rows, the coming-later list. A game's own pages,
  and its logo's stand-in, open with the short name and its console, "Giants (Xbox 360)", "SuperChargers (Wii U)"
  (`GameTitle`). All
  the cards of a row use the same form at the same size (`ui::FitSize` over the longest). No screen builds a name ("Skylanders:
  " + ...) or strips one.
- **Casing**: sentence case in the source for every button, label, title and menu ("Show in folder", "Add a figure",
  "Launcher settings"). Capitals come only from the font (Bungee titles, the main action) or never. Each part of a line
  starts with a capital ("Top: Doom Stone · Bottom: Doom Stone").
- **Ellipsis**: three dots, "...", everywhere: in labels that open something ("Change disc..."), in busy states
  ("CHECKING..."), in cut text (`ui::Ellipsize`). Never the single character "…".
- **Formats**, one helper each (`components/format.h`), in the player's language: sizes `ui::FormatSize` ("8.1 GB", "8,1 Go"),
  percentages `ui::FormatPercent` ("46%", "46 %"), numbers `ui::FormatNumber` ("12,345", "12 345"), dates `ui::FormatDate`
  ("28 Oct 2026", "28 oct. 2026"), times `ui::FormatTime` ("15:05", 24 hours), when something happened `ui::FormatWhen`
  ("Today 15:05", "Yesterday 15:05", else the date), the collection's ISO times `ui::ParseIsoUtc`. Local time, never "UTC" in the window.
- **French punctuation**: a no-break space (U+00A0) before ":", "?", "!" and "%" and inside « »; the translation test fails on a
  plain space there. The decimal mark is a comma, the thousands separator a no-break space (the helpers; the font has no narrow one).
- **Numbers and units**: digits, a space and the unit ("6 GB", "10 min", "30 FPS"); sizes rounded as `FormatSize` does;
  durations in minutes; a count with its noun has two strings, singular and plural.
- **Hold buttons**: the label is the plain verb ("Delete", "Reset"); the hint ("Hold to confirm", or a sentence saying what
  goes) is the button's own. French hints say "Maintenez pour ...".
- **Button icons**: one meaning, one icon, everywhere; a button has an icon only when it adds something. Checked against every
  `ui::Button` of every page, tab and dialog (wave 49).

  | Meaning | Icon | Kind |
  |---|---|---|
  | Opens a folder of the system ("Show in folder", "Open logs folder", "Game files", "Logs") | `Folder` | Secondary |
  | Opens a web page ("Open GitHub", "GitHub", "Licenses", "Discord", "Release page") | `External` | Secondary / Ghost |
  | Takes something out of the launcher ("Export for ...", "Export everything...", "Export first") | `ArrowUp` | Secondary |
  | Brings something in ("Import files...") | `Download` | Primary / Secondary |
  | Installs a game | `Download`; updates (the page's action, "Update all") `Update` | Primary |
  | Stops a running job or game | `Stop` | Secondary / the danger outline |
  | Back | `ChevronLeft` | Ghost |
  | Opens a menu or a list (a filter, "Put on the portal"); never a fold (Disclosure) | `ChevronDown` after the label (`ChevronUp` while open) | as the page |
  | Holds to confirm | none (the sweep and the hint say it) | Danger where data is lost, else Secondary |
  | Deletes, no hold (a confirmation follows: "Uninstall everything...", the dialog's button) | `Trash` | Danger |
  | Cancel, Close, Later, Save, Copy, Retry, Resume, Quit, Edit, Put back, Restore, Remove (a disc) | none | as the page |

  Menu rows follow the same icons ("Show in folder" `Folder`, "Delete..." `Trash`). Changed in wave 49: "Update all"
  (`Download` to `Update`), "Export everything...", "Export for ..." and "Export first" (`ArrowUp`; `Folder` or none),
  both "Stop" buttons (`Stop`), the gallery's "Show in folder" (`Folder`). The tester checks: the gallery
  (`ARKEYAN_LAUNCHER_TEST_GALLERY=1`), Settings > General > Uninstall everything (`ARKEYAN_LAUNCHER_TEST_UNINSTALL=1`).
- **Writing** (below) still holds: short help lines, no path in running text, errors say what happened then what to do.

## Gallery
`ARKEYAN_LAUNCHER_TEST_GALLERY=1` with `ARKEYAN_LAUNCHER_SHOTS` (and the usual scratch `HOME`, `ARKEYAN_LAUNCHER_INI`, `ARKEYAN_COLLECTION`,
`ARKEYAN_LAUNCHER_NO_UPDATE_CHECK=1`, offscreen video) draws, in place of the window's pages, every component in every state,
twelve pages, first at 1x then at 2x, and quits:
`gallery-<lang>-<1x|2x>-<NN>-<page>.png`: 01 buttons (each kind by state, the hold's hint, pills, icon buttons, sizes), 02 the
main action (every state, Spyro's Adventure), 03 the main action in Giants' and Swap Force's colours (focus ring included),
04 tabs (keyboard, then with a pad's LT / RT), segmented, select, slider, 05 toggle, checkbox, radio, settings rows,
06 fields, cards, list rows, a section header, an empty state, 07 badges, chips, status pills and shapes, progress, 08 toasts
(the error with the focus), key caps of each pad family and the keyboard, the pad legend, 09 the modal, 10 a danger dialog,
11 a menu and a tooltip, 12 an open select. Run it with `ARKEYAN_LAUNCHER_LANGUAGE=en` and `=fr`. It is the components'
visual test (look at every page after a change to a component) and the designer's review sheet. The sample labels are the
launcher's own translated strings; the captions naming components and states are for developers and stay in English.

## Migration map (phase B)
Three parts, each one piece of work. For each screen: replace the hand-drawn widgets by the components, the literal sizes and
colours by tokens, then delete the App wrapper or the old theme constant once nothing uses it. Check with the gallery, the
screen's own screenshot test (en and fr, 1024x680 and 1600x1000) and `ArkeyanLauncherTest`.

**1. Home, the game page, the sidebar, install and update: DONE** (`launcher_ui.cpp` DrawSidebar, DrawHome, DrawPlay, DrawToast,
DrawQuitPrompt; `game_look.cpp`; `install_page.cpp`; `update_page.cpp` banner and What's new). What is left of the list below is
only what each line says was not possible: see "Done" at the end of this part.
- Sidebar: the rows (hand-drawn, `GameRowH`, `SidebarBarW`) become ListRows (`selected`: the orange bar), which needs an image
  slot for the game's logo or initial (`ListRowOptions` gains one); the status dot becomes `ui::DrawStatusIcon` with a
  `ui::Status` per `SlotState` (in `SlotStatus`); the title's sizes (`TitleSize + 4`, `VersionSize`, `SidebarSmallSize - 2`)
  become Title and Caption; Collection and Settings rows are ListRows with icons.
- Home: "LIBRARY" (`HeadlineSize`) is Display, sentence case; the cards (`CardRadius = RadiusLarge`, the hand-drawn shadow, the
  `IM_COL32` fade) use `radius::Panel` and the elevation tokens; their status dot `ui::DrawStatusIcon`; the coming-later chips
  (drawn by hand) are Badges or Pills; "Report a problem" is a Button (`overArt`); the GitHub mark an IconButton
  (needs an image icon).
- Play: the disc lines (`SmallSize`, `PushFont` by hand) are Text styles; the disc check's `ProgressBar(360, 8)` an
  IndeterminateBar once it reaches its end (the "frozen at 98 %" look); "Use it for {}" a Primary Button; "Change disc..." a
  Pill or Button (`overArt`); the controller picker (190 points, its own popup) a Pill opening a Menu; the portal line
  (`DrawPortalStatus`) a StatusPill; a PadLegend at the bottom of the content (A Play, Y Game settings, B Sidebar).
- Install card: its own bar is a ProgressBar, the step's arc a Spinner, the five PillButtons Buttons (Retry the Primary, first),
  the card `ui::BeginCard`, `fmt::format("{}%")` `ui::FormatPercent`, seven `PushFont` sizes Text styles.
- Update banner: a Card with Buttons; What's new (`BeginPopupModal`, 880 points, its own Close and Escape) `ui::BeginModal(Large)` +
  `ModalActions`.
- Quit prompt (`BeginPopupModal` 520): `ui::BeginModal(Small)` + `ModalActions(&open, "Quit", "Keep installing",
  ModalKind::Danger)`: the focus starts on Keep installing, B / Escape keep installing.
- Toasts: switched; every success passes `ToastKind::Success`, every error `ToastKind::Error`; the "Couldn't" guess in
  `App::Toast` is gone (2026-10-28).

**Done (part 1).** Sidebar rows are `ui::ListRow`s (`ListRowOptions` gained `image`, `status`, `progress`, `dim`): the game's
logo or initial in the image slot, its version in place of the state's words once it is ready to play (the built game's, else the kit's, else the release's), `ui::DrawStatusIcon` through
`StatusOf(SlotState)` (Info: needs a disc, ready to install, update, interrupted; Busy: checking and every build step; Success:
ready; Error: every disc problem and a failed build; Neutral: not opened yet), the install's thin bar on the row's foot; Collection and Settings are
rows with icons; the title is Title-size, fitted, and Caption beside it. Home: "Library" Display, cards on `radius::Panel` with the
elevation shadow and the Scrim fade, the status a `StatusPill`, "Coming later" Badges, "Report a problem" a Button and the GitHub mark an
`IconButton` with an `image`. Game page: one **disc block** card (file, "Change disc..." Button, a StatusPill for the disc, the
install or update note, "Play without updating" a Ghost Button, "Use it for {}" a Primary Button); the disc check's bar is an
`IndeterminateBar` once it passes 97 % (the main action sweeps too: `MainAction::indeterminate`); **first run** (no disc): a dashed
drop zone with the three steps and "Your disc is read on this computer only." (a click chooses, a drop reads); the controller is a
`Pill` opening a `Menu` above it (`OpenMenu(id, {.above = true})`); the portal line a `StatusPill`; a `PadLegend` (Play, Game settings, Sidebar)
in a strip under the band while a pad is in use (`App::PlayBandH`). Install card: `BeginCard`, one `ProgressBar` with its
percentage (the percentage is said once in the card), status icons per step, Retry (Primary) first then Copy log, Open logs folder
(`Icon::Folder`), Show details (Ghost); Cancel stays Secondary (it keeps the install going on a tap, no hold). Update banner:
Buttons (`overArt`), `ProgressBar` or `IndeterminateBar`; What's new `BeginModal(Large)` + `ModalActions`; quit prompt
`BeginModal(Small)` + `ModalActions(Danger)`. Install and update toasts are typed. The sidebar's percentage is `FormatPercent`.
`App::Toast(text, bool)` and its "Couldn't" guess are gone: every call says its `ToastKind` (2026-10-28).

**2. All settings pages: done in phase B** (`launcher_ui.cpp` DrawSettings, DrawControls, DrawLauncherTab, DrawLauncherLanguage; `game_settings_page.cpp`;
`game_data_page.cpp`; `support_page.cpp`; `uninstall_page.cpp`; `update_page.cpp` About and Updates)
- Page titles ("LAUNCHER SETTINGS", the game's name at `HeadlineSize`): Display, sentence case in the source.
- `DrawTabBar` calls `ui::Tabs` directly; every `Title(..., TitleSize, Text)` section a SectionHeader (dividers); every
  setting a settings row (`ui::BeginSettings` / `SettingRow`): today only Video uses rows, Keyboard, Disc, Saves, Game and the
  launcher's four tabs are free stacks with controls under Bungee headings.
- `App::Combo` / `BeginCombo` / `Option` become `ui::BeginSelect` / `SelectOption` / `EndSelect` (40 points, rows 32 with a
  check; today 35 and 26-30); toggles go in the rows' control column ("##id").
- Buttons: fixed widths (120, 140, 190, 200, 260, 320) become 0 (the label's) or the control column; "Create" (desktop shortcut)
  is Secondary, not Primary; Back is a Secondary square IconButton with `ChevronLeft`; Reinstall, Clear caches, Delete saves and data, Remove
  game, Restore, Reset to defaults are Danger with `hold` (the wrapper already draws them so).
- Controls: the key-binding sentence ("F6 or Tab opens the Toy Box...") becomes KeyCaps in a row; Launcher: "Remove Arkeyan
  Launcher" its own danger section at the bottom; the data folder path a Caption and a Button with `Icon::Folder`; "Check now"
  `loading` while it checks.
- Game data: the copy's `ProgressBar(420, 10)` a ProgressBar with its percentage; the `Ok`-coloured result a StatusPill.
- Support: the problem report (`BeginPopupModal`, 880 by the window) a Modal (Large); logs keep `fonts.mono`.
- Uninstall: its list ListRows with the size as `trailing`; "Also delete my saves and my figures" a Checkbox (an option of
  the action, not a setting); Uninstall everything a Danger `hold` Button.

*As built.* `App::BeginSettingsPage` draws the head of every settings-like page (the centred column, a Caption over the Display
title, as the game page's "Skylanders" over its name: "Arkeyan Launcher" over "Settings"; on a game's sub-pages "Game settings",
"Achievements", "Imaginite chests" or "Online room" over the game's short name, with a square Secondary Back IconButton
(`ChevronLeft`, `height::Normal`) at their left). Every setting is a settings row (`ui::BeginSettings`, `SettingRow`) with its control in
the column (`App::SettingSelect` for a choice kept in the settings file); what is an action rather than a setting (the disc,
game data, folders, saves, the game tab's buttons, the data folder, "Remove Arkeyan Launcher") is a `SectionHeader` with its
subtitle, then Buttons at their label's width. States are `StatusPill`s (verified, checking, wrong disc, copied, interrupted,
damaged, the portal test), never a coloured line. The Keyboard page (Controls tab; 2026-10-28 review): what to do in one
line ("Choose a key to change it.", or which key is awaited), then the **movement** as a cross of four `KeyButton`s (up over
down, left and right beside it: the player's letters, Z Q S D on AZERTY, W A S D on QWERTY) titled "Movement" with the
stick after it, the **right stick's** as another cross when the game uses it (titled with its action, "Shake / Insert /
Swing"), a hairline, then a settings row per other action (its name, its pad button as the row's note, the key cap at the
column's right); a key being changed is the accent with "...", a key two actions share a warning icon and edge; a key the game
does not set itself (it follows the global layout or its default) in normal text, one it sets with an accent dot at
the row's left and a reset arrow (an `IconButton` with `Icon::Reset` before the
control; one beside a cross's title for its four keys); one Danger hold "Reset to defaults". Launcher settings >
Controls (`ui/controls_page.cpp`) has, under the controller choice, the Mouse switch and the Rumble, then two
Disclosures, Toy Box shortcuts and, first, **Keys for all games**: one settings table with two control columns
headed Keyboard and Controller (`ui::BeginSettings` with a second width), a row per shared action (its key cap, its pad button's
list; a dash where a side has none), never dimmed. The Toy Box keys are key caps in settings rows, two columns at the
row's right: the keyboard's and physical controller pickers named for the pad in use or chosen, else Xbox's. The rows: the
Toy Box's four actions with a key (Open the Toy Box, Add a figure, Clear the figures, Take off your Skylander), then Swap wheel and Game menu. Swap wheel
captures one held button; the others capture two buttons in order, or the same one twice to use it alone. The Home (Xbox,
PS) button counts too, and choosing it shows a notice: Game Bar and Steam can open with it. Escape cancels, and
so does 5 s without a press (restarted by the first of two buttons): with no keyboard, every button is the binding.
Add, clear and take off keep a controller dash; Game menu shows its fixed F3 key. A controller shortcut used by a game's
action is marked red, except the default Back/View (not alone), Back/View + Y and Back/View + Start buttons. The section ends with a
hold Reset to defaults for the global controller buttons, rumble and shortcuts. The Controller page shows an unchanged button by its own name ("A").
Save backups are ListRows (when, files, size) with a Danger hold "Restore" beside each; the update check's last time and the
backups' times use `FormatWhen`. The problem report is `ui::BeginModal(Large)`: settings rows (the Game select, 1 Save the report,
2 Open GitHub, the step to take Primary), then "See what the report contains", a Disclosure, with the text, Copy and Save as...; Close
at the right (a Button: step 1 keeps the first focus). Uninstall's list is ListRows with the size as `trailing` (not focusable: nobody presses them), "Also delete my saves
and my figures" a Checkbox, Cancel then the Danger hold "Uninstall everything" at the right. Text is Caption, Body and Display
through `ui::Text`; the portal test's verdicts name the game with `GameName`. The shots are listed in "Screenshot test"
(`17-` to `19-` are Help, its About and the report).

**3. The Collection, its sheets and dialogs** (`collection_page.cpp`, `collection_figure.cpp`, `collection_add.cpp`,
`collection_manage.cpp`) - **done (phase B, 2026-10-28)**. What was decided: the portal's game is a Select after "On the portal
for" (tooltip says what it is) over the seats, the count under the title (review, 2026-10-29); Sort and the filters share one
Button, "Sort: Game", opening a Menu with the sort's Select over the three filters' (since 2026-11-22; the sort is not a
filter: no chip, Clear all keeps it); the figure sheet, Add a figure and Manage are one `ui::Modal`
(Large) whose title is the view's, Edit and Swap halves being views of the sheet (Swap halves of Add a figure too) (B steps back); Reset and Delete ask
in a danger `ConfirmDialog` (the hold is for the buttons in a list: Delete for good, Restore, Tidy, Mark as not in use); the
sheet's "Restore a backup..." opens Manage > Backups on that figure (the Menu has no submenu); Edit is a settings list; the
pad legend closes the page while a pad is in use. The list that follows is what was asked.
- Header: "COLLECTION" Display, sentence case; "+ Add a figure" a Primary Button with `Icon::Plus` (the "+" leaves the
  string); "..." an IconButton (`Icon::More`, tooltip "Manage") or a Pill "Manage"; the portal's game dropdown (a 28-point
  pill) a Select with short names.
- Seats: Cards with an IconButton (`Icon::Cross`) for the X; search: a SearchField (its hint ends in "…": three dots);
  Filters: a Pill with `ChevronDown` opening a Menu or a Card; filter tags Chips (`Filter`); "Sort: Level" a `Sort` Chip or a
  Select "Sort by" (it is not a filter).
- Shelf: badges are `ui::DrawBadge` already; stars `Icon::Star`; P1 / P2 Badges; "No figure matches" and the empty
  collection EmptyStates with their action; "Not for {}" a SectionHeader.
- Figure sheet (`BeginPopupModal` 680x520, Close in its footer): a Modal (Large) with its cross; Put on the portal, Edit,
  Favorite a Button row, "..." a Menu; the XP bar a ProgressBar; Details a SectionHeader; its dates (`ShortDate`, "UTC")
  `ui::FormatWhen(ui::ParseIsoUtc(...))`.
- Edit: `LevelSlider` is `ui::Slider`; name, gold, nickname TextFields; Reset and Delete Danger `hold` Buttons.
- Add a figure: the catalogue search a SearchField; its list ListRows (`selected`); versions Radios or ListRows; the Name field a
  TextField; Create and Close as `ModalActions` (Cancel then Create, bottom right; today Create left, Close far right);
  "owned x2" (11 points, green) a Badge; "ADD A FIGURE" sentence case.
- Manage: its tabs (drawn with Chips) Tabs or Segmented; trash rows show file names ("012 Zap.sky"): ListRows with the
  figure's name, `FormatWhen` and the buttons in `trailing` position; Put back a Button, Delete for good a Danger `hold`; the
  backups' chips a Select or ListRows; "Move {} to the trash" Danger, not Primary.

**Inconsistencies seen, for phase B to fix**
(Done in the settings part: 1 for "LAUNCHER SETTINGS", 4 for the save backups, 6, 7 for "Create", 9 and 10 on the settings screens, 12 for the problem report, 13. Done: the Keyboard page's warning is an icon, not red alone.)
(Collection: every item that names it is done: casing, ellipsis, dates, hold wording, Primary, text sizes, raw colours, the
shells, the toast kinds.)
1. Casing: page titles written in capitals in the source ("LIBRARY", "COLLECTION", "LAUNCHER SETTINGS", "ADD A FIGURE",
   "EDIT", "MANAGE", "CHANGE THE BOTTOM", "CHANGE THE TOP") while section titles are sentence case; overline captions in
   capitals ("YOUR GAMES", "COMING LATER", "PORTAL AT THE NEXT START", "CONTROLLER", "DISC IMAGE:").
2. Ellipsis: "Name, element, game, level…" (the collection's search) is the only "…"; everything else is "...".
3. Percent: "Installing 46 %" in the sidebar (English with a space, `Tf("{} {} %")`) against "46%" on the install card
   (`fmt::format("{}%")`); use `FormatPercent`.
4. Dates: the figure sheet and the trash show "2026-10-28 15:05 UTC" (`ShortDate`); save backups "2026-10-26 09:30" built by
   hand in `game_settings_page.cpp`; use `FormatWhen` / `FormatDate`.
5. French hold wording: tooltips "Maintenez pour ..." and button labels "Maintenir pour supprimer", "Maintenir pour
   réinitialiser" (collection); labels become plain verbs ("Supprimer"), the hint says the rest.
6. Hold labels: plain verbs on the settings pages, "Hold to delete" / "Hold to reset" as labels in the collection.
7. Primary misused: "Create" (a rarely used desktop shortcut), "Move {} to the trash" and "Put on the portal" (with a chevron).
8. Sizes in sentences: "about {} min, {} GB" formats its number by hand; "Not enough free space: about 6 GB needed." has it
   in the string.
9. Text sizes off the scale: `SmallSize - 1`, `CaptionSize + 1`, `SidebarSmallSize - 2`, 19, `TitleSize + 4`, `TitleSize + 6`,
   `HeadlineSize - 6`, `VersionSize`, and fitted sizes from the card's width (about 60 `PushFont` call sites).
10. Raw colours: `IM_COL32` literals in `launcher_ui.cpp` (6), `collection_page.cpp` (2), `collection_figure.cpp` (3),
    `game_look.cpp` (2): shadows, fades, hairlines; they become tokens (elevation, `Scrim`, `Hairline`).
11. Status by colour alone: the sidebar's and Home's dots.
12. Four dialog shells (support 880, What's new 880, figure sheet 680x520, quit 520) and the collection's full-column overlays.
13. Two settings idioms (rows on Video, stacks elsewhere) and two toggle layouts (label after it, label in the row).
14. `BigButton` is no longer drawn anywhere (the main action is `ui::MainAction`): delete it with the wrappers.
15. Toast kinds: only "Game installed" is a success yet; the collection's errors are still found by their "Couldn't" prefix.
    (Done: every toast says its kind.)

## Layout
The launcher opens on Home, the menu page (the ARKEYAN LAUNCHER title goes back to it): empty for now, with "Report a problem" (a new
GitHub issue) and the GitHub link bottom right. The launcher's own language is in Settings > General > Language
(`docs/translations.md`); the game's text and voice languages are in that game's settings (Sound and language tab). The game shown last is selected in the sidebar (`[launcher] game=`); the other is one click away.
1. Left sidebar (grey, fixed width; none on a phone: "Compact layout (a phone)") - the nine games as full-width rows (Spyro's Adventure, Giants, Swap Force, Trap Team, SuperChargers,
   SuperChargers Racing, Imaginators, Battlegrounds and Lost Islands enabled; an old `[launcher] experimental_superchargers` line is ignored), but those hidden in Settings > General > Games shown, then Collection and Settings at the bottom. Each enabled row shows its game's icon
   and its live state (every game's disc is checked at start-up, one after the other: "A game's states"); the
   selected game's row has the bar while its Play page is open. Rows are reachable with the keyboard and the pad like the others.
2. Play (no tabs) - a hero over the disc's background, with continuous dark shades on the left and bottom.
   The disc logo (else the name), state, main action and separate settings button, with the controller picker below them, form the left column. The right column shows the three first-run steps before a disc is chosen, otherwise the
   collection's portal seats, an Open the Toy Box link and a Live badge while running. See "Game page hero" below.
3. Collection - see below.
4. Settings (the gear) - **the launcher's own settings and what both games share**, in four tabs: General (language slot, games shown, updates, data folder, **Remove Arkeyan Launcher**: "Uninstall everything", below), Controls (device, glyphs, mouse, rumble, the keys), Portal (state, choice, test, automatic Toy Box), Help (report a problem: the one entry, for the game picked in it; logs, then About: version, credits). The profiles are a dialog, from the profile menu's Manage profiles...
   Clicking a game goes back to Play; clicking the gear again, or B / Escape, goes back to the page you came from.
5. Game settings (the Settings button on a game's Play page) - **that game's own settings**, six tabs: Picture, Controls
   (Keyboard or Controller), Sound and language, Manage (compact rows: disc, saves, desktop shortcut, portable
   copy, folders, then Repair or uninstall; Disc, Saves and the last unfold in place, and a link to one opens it), Extras
   (**Mods**: Players 3 and 4 and Shared pickups on Spyro's Adventure, skip intro movies, Nightmare from the start where
   the game offers it; **Cheats**: the game's cheats and its XP and gold multipliers, a row each (x0, x1, x2, x5, x10), or "No cheats for this game yet". A mod gives nothing; a cheat changes what
   the game gives or its rules), Online
   ([online.md](online.md)); a Wii game shows its Sound (Volume only: its sound is stereo) and Language (the console's: text and
   voices together) above Manage, without tabs, and keeps its Nightmare and cheats in Manage. The
   sidebar keeps the game selected; B / Escape or **Back** return to its Play page:
   - Picture, in three sections: **Display** (fullscreen, widescreen, frame rate limit and Drop to 30 FPS at 60, VSync, FPS
     counter), **Image quality** (resolution scale, Upscaling (None, FSR 1, FSR 3) with FSR quality shown while one is on (no
     Native AA under FSR 1) and Frame generation under FSR 3, Original resolution (Swap Force only), texture filtering, edge smoothing (Swap Force, Trap Team, the Wii U editions)),
     **Textures** (**Use HD textures**: every game; hidden on a phone whose GPU has no BC textures; below). Frame generation is greyed and off ("Coming later"); the frame
     rate limit lists 30 and 60 only.
     The game's own copy, `[<game>.video]` (docs/settings.md).
     **Use HD textures** ("Texture pack" in the first 0.9.4 builds, "HD textures" before) is a switch, off by default, `[<game>] hd_textures`; its line says what
     it does and the disk it takes for that game (2.3 GB Spyro's Adventure, 4.8 Giants, 2.2 Swap Force, 2.6 SuperChargers, 3.0 Imaginators and Trap Team [?]). On a built game with its disc at hand,
     flipping it runs the kit's `Arkeyan-Builder --iso <disc> --hd-textures auto` alone as a background job
     (`GameInstaller::StartHdTextures`; `ui/hd_textures_page.cpp`): under the list a line, a bar with its percentage and **Stop**;
     the launcher stays usable, PLAY, INSTALL and the other game buttons wait ("Wait for the HD textures to finish"), and the
     switch itself is disabled while the game runs. Done: a toast "HD textures ready". Stopped or failed: the switch goes back
     to Off, the half-made `textures-hd/` is removed, and a failure says why under the list (the builder's `@error`, or "These
     game tools can't make the HD textures..." when it could not start). Flipped off: `--hd-textures off` removes the folder.
     A game not built yet keeps the choice and the install makes the pack as its last step (`docs/install.md`). The switch is
     disabled with its reason on a kit that does not know the option (a kit before 0.9.1: "Needs newer game tools: reinstall the
     game to get them."), with no disc image at hand, or while the game runs. Spyro's Adventure and Giants have no switch: their
     disc is not read for textures yet (`docs/tools/hd_textures.md`, [Lux]).
   - Controls > Keyboard: one row per action **the game uses**, named as the game names it with the pad button in brackets ("Attack 1 (X)",
     "1st Power / Accept (A)"), two rows a line: the key's button (click it, press a key; Escape cancels), red when another row of
     the game or a Toy Box key has the same key, with a dot and a reset arrow when the game sets its
     own, and **Reset to defaults** (held). The game's own lines, `[<game>.input]`, over the global `[input]` (docs/settings.md,
     "The global layout and each game's keys", which also lists each game's rows and where their names come from).
   - Sound and language, Sound: volume, speakers (Auto, Stereo, 5.1) and Trap Team's portal sound, with its output while it is on
     (Game sound, then the system's outputs but a portal's; a saved one unplugged shows "(not connected)"), `[<game>.audio]`
     (docs/settings.md).
   - Sound and language, Language: game text and game voices (`[<game>] language`, `voice_language`). Giants' disc has twelve languages for both (English,
     French, German, Spanish, Latin-American Spanish `es-419`, Italian, Dutch, Portuguese, Swedish, Norwegian, Danish, Finnish), Spyro's
     Adventure's ten; Swap Force's disc has English and French (USA, Australia) or Spanish and Italian (Europe); Trap Team's has two (English and German, or French
     and Dutch), one choice for text and voices together (its language packs hold both). Every other game's voices default to
     **Same as text** (an empty `voice_language`): the text's language when the disc has those voices, else the game's own.
     **The lists show only what the disc holds**: read from its file names (Trap Team: the entry names of two or three of its
     archives) at each disc check (`shared/art/disc_languages.h`) and kept in `[<game>] disc_text_languages` / `disc_voice_languages`.
     A saved language the disc lacks shows the list's first entry (the default); a game not checked since this was added shows a
     short list (English and French for Swap Force, English for Trap Team, today's full list for the others). Beyond Giants' twelve a
     disc may hold Polish, Russian, Czech, Hungarian, Turkish, Greek, Japanese, Korean and Chinese (`docs/settings.md`, "Languages a
     disc holds"): Russian, Greek, Japanese, Korean and Chinese are named by the launcher's own word (the font has no glyphs for
     them), translated; a code nobody knows in the stored list is ignored.
   - Manage > Disc: the image's file name and state; **Choose... / Change...**, **Remove** (the launcher forgets it; the file is not
     touched), **Show in folder**. Disabled while the disc check or an install runs. Once the disc is verified, its pill is
     the image check's (docs/install.md, "Image check"): "Checking files, 45 %", then "Good copy", "Readable" (no good copy
     of this edition to compare with) or "Damaged copy", with one line saying what was found; **Check again** reads it
     again. When the game plays from its copied data, the same pill is the copy's.
   - Manage > Saves: **Open saves folder** and the save backups with Restore (held, refused while the game runs).
   - Manage, the rest: **Create** (under Desktop shortcut), the folders, the built game with **Reinstall** (held), **Clear caches**,
     **Delete saves and data** (held), **Remove game** (held), each with the size it frees and what it keeps
     (docs/install.md, "Delete data, uninstall").

**Why the split.** The gear used to hold game things (disc image, graphics, game languages, saves) that looked like the
launcher's. Now the gear is only what is the launcher's or is shared, and anything about one game is on that game's page, so
the two games can differ (30 fps for one, 60 for the other, another disc, deleting one's saves). **The controller, the button
glyphs and the portal stay in the launcher's settings** because the games read the same `[input]` (device, glyphs) and `[portal]`
sections and the same hardware: a game page would only show the same values twice. **The keys, the mouse and the pad are a global
layout with each game's own lines over it** (0.9.9): Launcher settings > Controls holds what every game inherits: the actions every game has (All games: the moves, Stats / Info,
Pause), keyboard and controller side by side. What each game names its own way (Giants' X is "Attack 2", Spyro's Adventure's is
"2nd Power") is set on that game's Controls tab (Keyboard or Controller), which also change an All games row for that game only
(`game_keys.h`).

The launcher opens on **Home**, the menu page (the ARKEYAN name goes back to it), from the top down:
- **The next step** (`ui::HeroCard`): Continue (the game played last, how long and when), else an installed game's state
  (Ready to play), else Get started (the steps); over its painting (else the night sky), the disc's logo, on the right, or
  on the left when the card is too low for the action under the words ("Skylanders" and the game's name until it is read); its action is that game page's main action in the game's colour (`MainAction` without the gear), or
  Choose a disc in the launcher's blue. The card is 248 high at most and lower (down to `HeroCardMinHeight()`) when the
  window is short; the action moves from under the words to the card's right when they no longer fit above it. Over
  the action's right end, player 1's figure in that game's Toy Box in its medallion (`CollectionPage::PlayerOneButton`,
  as the portal card draws it; an empty seat's + when none): it opens Collection choosing for that seat, or the Toy Box
  window while the game runs.
- **Games** (Title), with "Update all" on its row's right when two or more games have an update.
- **A card per playable game**, `GameCardColumns` (four) a row, L apart (`ui::GameCard`): its painting from the disc in a
  strip half the card's width high (shorter once the next step's card is at its least: `ui::SplitHome`), else its colour;
  its short name (smaller, down to Caption, before it is cut) and its state under it.
- **At the foot**: "Coming later" and a tag per game still to come (its colour's dot) on the left; "Report a problem" (the
  report's dialog), the Discord and the GitHub links on the right. When the tags do not fit beside the links they go over
  them, wrapped to the page's width. The pad legend under everything; a toast sits over the links' row.
A card opens its game's page. A disc dropped or chosen on Home selects the game it holds. The launcher's own language is in Settings > General > Language
(`docs/translations.md`); the game's text and voice languages are in that game's settings ("Game text", "Game voices"). The game shown last is selected
in the sidebar (`[launcher] game=`); the other is one click away. At start-up its disc is checked first, then the other games'
discs, one after the other in the background (`App::CheckQueuedDiscs`: each as its first visit would, never two at once), so
every game shows its real state and art at once ("Update all" on the Games heading's row when two or more have an update).
1. **Left sidebar** (grey, fixed width).
   - The name, **ARKEYAN** (Bungee, `type::Title`), and under it "Launcher · v0.10.0" in Caption, dim (from
     `LAUNCHER_VERSION`: `LauncherVersion()`; a Beta badge beside it on a test build); then the profile's row and, S below,
     "Your games"; all on the rows' content edge. The name is Home's link for the pointer (a hand on it), not a keyboard or
     pad stop: no ring.
   - The playable games as rows (Home names the ones to come). Each game has its **disc's logo** in the row's
     left column (`GameLogoW` x `GameLogoH`, 72 x 38) once the disc is read, else its **tile** (`GameTile` 40,
     `radius::Control`): its colour on the ink line, its initials in Bungee (SA, G, SF, SC, SR).
   - The name, then under it the game's state: **its icon and its words on one line** (`IconOf(SlotState)`, "A game's
     states", below), the icon at the name's left edge, centred on the words' capitals. The selected game's row has the
     bar in its colour while its Play page is open (Collection and Settings: the accent).
   - Every row has the same leading column (`GameLogoW` wide: the logo or the tile, the
     icons of Collection and Settings centred in it): all the titles start on one edge.
   - Collection and Settings at the bottom (sentence case), rows with an icon (a chest, `Icon::Chest`, drawn: Lucide has
     none; also on "Open the Toy Box"; a gear), L from the window's foot.
   - Rows are reachable with the keyboard and the pad like the others.
   - The rows share the list's height, from `SidebarGameRowMinH` (52) to `Large`: the nine fit the default window (1080 x
     800). In a smaller one the list scrolls, with a scrollbar, and goes to the game shown.
2. **Play** (the game page, no tabs): see "Game page hero" below. The disc's art fills the page; title,
   state, commands and controller picker sit on it, with the collection's portal at the right. There is no bottom bar.
   - The speaker at the top right switches game music on or off for every game; it is shown only when the disc theme is cached.
3. Collection - see below.
4. Settings (the gear) - General, Controls, Portal, Help. Clicking a game goes back to Play; clicking the gear again,
   or B / Escape, goes back to the page you came from. A game's own settings open from its Play page ("Structure").

## Compact layout (a phone)
A window smaller than `WindowMinW` x `WindowMinH` (1024 x 680 points; `CompactLayout`, `ui/phone_home.cpp`) has no sidebar.
On Android the scale keeps the window at least `CompactMinW` x `CompactMinH` (640 x 480 points) instead of the desktop's
minimum ("Size on high-DPI screens"), so a phone's text keeps a readable size and the phone gets this layout; a tablet
stays on the sidebar. A desktop window keeps its 1024 x 680 minimum and never gets there, but at a zoom too large for the
display.
- **Home** (`App::DrawCompactHome`): the profile button top left; the games as Home's cards (`GameCardOf`; the disc's
  logo, else the game's initials tile), six on screen, 2 x 3 in portrait and 3 x 2 in landscape, the others below in the
  same scrolling grid, the cards left of its scrollbar; **Settings** bottom left and **Collection** bottom right, large buttons for a thumb; the pad's
  legend under them. No Continue card, Update all, Coming later or project links: a game's page, and Settings > Help, have
  them.
- **Every other page** (`App::DrawCompactBar`): a bar in the sidebar's grey on top with **Back**, as B / Escape (a game's
  settings to its page, a page to Home). Android's Back (the button or the gesture, `SDLK_AC_BACK`) is Escape everywhere.
  The page starts at the window's left edge (`PageLeft`), with M margins. A game page too short for its logo or name
  (a phone in landscape) draws them smaller, under the bar (`HeroHeading` takes the height it is given).
- **Focus**: what the sidebar would take goes to the page; on Home, the shown game's card. LB / RB still step through
  Home, the games, Tasks while the sidebar shows its block, Collection and Settings.
- **Started by RecompLauncher on Android** (`App::BareFlow`): this layout at any size, cut down to the games and their pages
  ([recomplauncher.md](recomplauncher.md), "On Android").
- **Test**: `ARKEYAN_LAUNCHER_TEST_PHONE` (`App::TestPhoneScript`, run by `ArkeyanLauncherTest` as "Phone layout"):
  portrait 480 x 854 and landscape 1106 x 497 (a 2400 x 1080 phone), no card under the grid's scrollbar, a game opened by
  a tap and by the pad, Back by a tap, by B and by Android's Back, Settings and Collection by a tap, an SD card chosen
  for the games by a tap, SuperChargers Racing's name under the bar, then the desktop's 1080 x 800 with its sidebar; shots
  `phone-*.png`. With `RECOMPLAUNCHER=1` the script checks the bare flow instead ("Bare flow").

## Game page hero
The page keeps XL margins and an L gap between two columns. The left contains the disc's logo, fitted with its aspect
kept and aligned to the title edge, or a Bungee name under Skylanders. The right panel and the controls share a lower
edge. Continuous dark gradients cover the painting's left and lower edges, under one light dim over the whole painting
(`ArtDim` 0.25 of the Scrim colour, in `launcher_theme.h`; the same on every game's page and on Home's cards, so pale art
keeps the logo and the status line readable). Without art the current night sky remains.
The portal column narrows from 400 to 264 points at small window sizes; longer names wrap or ellipsize inside their column.

- **Ready**: the logo or name, Ready to play (with the recorded play time and last-played date when available), Play,
  a separate settings button, and only the controller picker below: "Controller" in Caption over a select-styled button
  as wide as the main action (`spread`; a pad's long name trimmed in its middle), its menu opening above it. The choices,
  the same as Settings > Controls > Controller (`DeviceChoices`): Automatic or Separated; the button reads the
  choice, its tooltip the gamepads connected (`GamepadsLine`: how many and their names, also in Settings). The top right has, from the left, the chests, Online (once the game is installed), the achievements and the music, `Normal` high as the gear (`overArt`): the speaker a `square` IconButton, the others Secondary Buttons ("Chests · 4" by a chest; "Online", or "Online · Host", by a globe, with a chevron; "12 / 40" by a trophy). The disc
  is changed in the game's settings; Change disc... shows here only for a damaged disc (without one, Choose disc).
- **Needs a disc**: Needs your disc (the sidebar's words), Choose disc and settings; a game with several editions, none given yet, first asks
  what the player has (a system dialog offers files or folders, never both); the hint explains window-wide .iso dropping and local
  reading. The right card gives Choose your disc, Install (the existing time and space estimates), and Play.
- **Installing**: the title stays visible, with the current checklist step, overall percentage and progress bar, four
  milestones, Cancel, Show details and settings. The milestones collect tools/disc, recompilation, shaders, and the
  remaining compile/link/movie/finish work. The detailed checklist and log, failure, retry and resume views remain
  available in the left column. The portal stays visible and usable throughout installation.
- **Running**: a green dot and `Playing now · 0:42 this session` (also translated into French). The elapsed minutes and
  seconds count from the successful process start on a monotonic clock, survive page changes, and reset after the game
  ends. A game detected by its marker counts from its first observation in this launcher.
  STOP has a filled square icon, a dark red tinted fill and a red outline. Show the game has a monitor icon; the two
  actions sit side by side at the same Large height. There is no settings button and no controller picker while running, and the
  portal's line is plain words. The only hint is `Toy Box in the game: {}, or {} on a controller.`, filled with the chosen key and physical buttons, fitted onto one line.
  The portal panel keeps its existing behavior. Stop addresses only the PID started by
  this launcher: WM_CLOSE on Windows, SIGTERM (SDL's quit event) on macOS and Linux, then a forced end after five seconds.
  Polling keeps the page responsive, returns the page and sidebar to their ready states, and suppresses crash reporting
  for a requested stop. A game detected only by its marker cannot be stopped here.
  Show the game appears only when that PID has an activatable window: Windows' foreground window API, macOS'
  NSRunningApplication, or X11's `_NET_ACTIVE_WINDOW` with `_NET_WM_PID`. It is hidden on Wayland, with no window, and
  in builds without X11 headers or systems without Xlib or a supporting window manager. Screenshot fixtures present
  both controls without starting a process; `ARKEYAN_LAUNCHER_TEST_HERO_WINDOW=0` hides Show in the fixture too.

The build time, space and internet hint appears only before the game is built. The Ready display fixture has a built
runtime, so it follows the same rule as an installed game.

The portal reads and polls `CollectionModel`, including the session file and figure stats. Its card: "On the portal" (Title,
with the Live badge while the game runs), the seats, **Open the Toy Box** across the card, then the portal's line. Each seat
is a focusable ListRow with the figure in a round medallion on the ink line (the disc portrait or the collection's generated
icon), the figure's name, seat and level; empty seats use a dashed ring and plus. Activating a seat opens Collection's
existing chooser; while running, Collection keeps its existing read-only rules. Open the Toy Box opens Collection, the
launcher's existing figure view; while the game runs the same button reads **Toy Box window** and opens the game's Toy Box
in a window of its own (`toybox_window.md`). The device picker keeps its
existing menu and choices; a line under the seats says Portal or Virtual portal and opens the portal's settings. Virtual portal is shown even when
no hardware detector is available. Buttons, pills and rows use their usual keyboard and gamepad focus rings.

## A game's states
One function decides: `App::SlotStatus(slot)` returns the game's `SlotState`, its line and the main button's label (its icon and colour: `IconOf` and `StatusOf`)
and whether it can be pressed. The sidebar, Home's cards and the Play page's main button all read it, so they cannot
disagree; the page's other lines (the disc's status, the install card, the game settings' Manage > Disc) say more about the same
`DiscState` / install state. In this order (the first that applies):
| State | Sidebar and Home line | Icon | Main button |
|---|---|---|---|
| the kit being downloaded (the first step of an install or an update) | `Downloading tools 42 %` | the turning loader, blue | INSTALLING... (off) |
| a build waiting for its turn (a place, the end of the game running or of the online room) | Waiting | a pause, blue | INSTALLING... or UPDATING... (off) |
| installing; its last step | `Installing 42 %`; `Finishing 97 %` | the turning loader, blue | INSTALLING... (off) |
| updating a build; its last step | `Updating 42 %`; `Finishing 97 %` | the turning loader, blue | UPDATING... (off) |
| the disc being checked; a remembered disc whose turn in the start-up checks has not come | Checking your disc | the turning loader, blue | CHECKING... (off) |
| no disc chosen (a game never shown reads this too, from `launcher.ini`) | Needs your disc | a disc, blue | CHOOSE DISC |
| the image moved or its drive gone | Disc not found | a crossed circle, red | CHOOSE DISC |
| the image can't be read | Can't read the disc | a crossed circle, red | CHOOSE DISC |
| another game's disc | Wrong disc | a crossed circle, red | CHOOSE DISC |
| this game, a release no build exists for | Not supported yet | a crossed circle, red | CHOOSE DISC |
| a folder, not an Xbox 360 game, damaged | Not a game disc | a crossed circle, red | CHOOSE DISC |
| the last install failed (no build); the last update failed (a build) | Install failed; Update failed | a crossed circle, red | INSTALL; UPDATE (or PLAY) |
| the install was interrupted | Interrupted | a pause, blue | INSTALL, or PLAY if built |
| the copied game data is damaged, and no disc image to fall back on | Game data damaged | a crossed circle, red | CHOOSE DISC |
| the image check found the image damaged (docs/install.md, "Image check"); built or not | Disc image damaged | a crossed circle, red | INSTALL (off); PLAY or UPDATE if built |
| a verified disc, no build yet; its image check still to finish (INSTALL then waits for it) | Ready to install; Checking the disc | a download, blue | INSTALL |
| the release has a newer version of the game than the one built (the release's games line), not set aside with "Play without updating" | Update available | an arrow in a circle, blue | UPDATE |
| languages, HD textures or a copy of the disc being made for a built game | `Languages 42 %`; `HD textures 42 %`; Copying... | the turning loader, blue | PLAY (off, but for a copy) |
| verified disc and built (or an own runtime) | Ready to play | a checked circle, green | PLAY |
| the same while a game is built or gets its languages or HD textures, where the game has to wait (`PlayBlocked`) | Installed; the page says what to wait for | a checked circle, green; a pause on the page | PLAY (off) |
| the game is running (started here, or found running: "A game running") | Running | a play triangle, green | RUNNING (off) |

A disc that fails shows why under the pickers (`check.message`, in red). **Not supported yet** (another edition of the
game, whatever its language or region) adds the languages its files hold and one button, **Ask for this version**
(`App::EditionText`, `DrawPlayDiscError`). It reads the disc once, on a worker thread (`EditionFileJob`, the button shows
the percentage; another disc cancels it), then:
- saves `ArkeyanLauncher-disc-version-<game id>.txt` where the problem reports go and shows its folder;
- opens the "New disc edition" form (`.github/ISSUE_TEMPLATE/new_disc_edition.yml`) with its title, system and report
  filled in (`EditionIssueUrl`, `src/launcher/problem_report.cpp`); the text then says which file to drop in it. The report
  is copied too.

The file (`src/launcher/edition_file.{h,cpp}`) holds what supporting the disc takes, so that nobody has to own it or to ask
the player again. Addresses, sizes and hashes only: no path, no name, no byte of the game.
- **The summary**, the form's text: `check.discDetails`, built by `CheckGameSource` (`src/launcher/launcher.cpp`), in
  English: the launcher's version, the game, its title ID, media ID and version, the region (the XEX's security info,
  `0x178`: North America, Japan and Asia, Europe and Australia, or region free), the languages its files hold
  (`art::LanguagesOnDisc`, "not known" otherwise), `default.xex`'s size and SHA-256, its loaded image's size and SHA-256
  ("not readable" when it can't be decrypted), the image's size; then the fingerprint of the disc's files (the release's
  `contentSha256`) and the functions' count and one hash of all their places.
- **The map of the code**: the sections (address, size, SHA-256), then one line per function: its address, its length in
  instructions, a hash of its code without what a link changes, the functions it calls, the data addresses it uses, and
  the hash of its jump tables.

The forge's `tools/editions/from_report.py <file> --ours <our disc's file>` compares it with a supported disc's, which
`ArkeyanLauncher --edition-file <disc>` prints: the same functions at the same places need one release entry; otherwise it
finds each hooked address on the player's disc. A Wii, phone or 3DS game has the summary alone. A Wii U game's hooks go by name: its
file has, for the game's executable and the update's, the size, the SHA-256 and the CRC-32 of every name a hook could take (about 2 MB
each), and `from_report.py <file>` says which hooks each lacks. Tests: the WrongVersion case
of `tests/launcher_test.cpp` compares the whole details, `tests/edition_file_test.cpp` maps invented code. A Wii disc
(SuperChargers Racing) has four lines of details, from the disc header the RVZ keeps uncompressed: the launcher's version,
the game, the disc ID and its revision (test: `RacingChecks`).

A disc given on Home whose edition is refused stays on its game's page when that game has no other disc, so the reason and
the button are there; a game that has one goes back to it, with a toast (`App::PollSlots`, test: `TestHomeDiscChecks`).

A disc whose `default.xex` is unknown but whose loaded image (decrypted, decompressed) is a supported release's
(`GameRelease::imageSha256`, `src/launcher/launcher_games.cpp`) is that release: `Ok` (only its XEX header differs, as
between Swap Force's two editions). `XexImageReadable` (`launcher.cpp`) checks the header's bounds first, so a damaged or
invented file is refused, not decrypted. Test: the SSA disc's executable under another media ID, version and region is
accepted; with one data byte changed it is `WrongVersion`.

While a game runs, every **other** game's main button is off and says so ("SPYRO'S ADVENTURE IS RUNNING", fitted to the button),
whatever its own state would offer (a busy one, checking or installing, keeps its progress). Its sidebar line is its own.

**UPDATE** (`docs/updates.md`): the main button reads UPDATE and, under it, one muted line says the version on offer, the
download and the time ("0.8.2 · 41 MB · ~15 min"; no size when the kit at hand is the right one); one click fetches the kit if
it is needed, rebuilds the game (Arkeyan-Builder is incremental) and PLAY is back. Under that line a small link,
**Play without updating**, plays what is built (offline, in a hurry): it sets the offer aside until the launcher is closed. The game's version is small, in the
secondary text colour, after its name in the sidebar ("Giants · 0.8.2"); nothing on the page moves for it. While UPDATE runs the progress card is titled
"UPDATING THE GAME" ("INSTALLING THE GAME" for a first install). No tools are ever downloaded without a click on INSTALL or UPDATE.

"Ready to play" needs both the build and a verified source: the disc image, **or the copied game data** ("Game data" below).
With no source or a refused one the game says what it needs, even if it was built (the game reads the disc image while it runs). The Play page's disc line says more
("Disc verified: 8.1 GB", the refusal's reason, "Drop your disc image here..."), the install card is shown while
`installView`, and the game settings' Manage > Disc shows the same `DiscState`. The window has one fixed title.

The percentage is the install card's overall fraction (`MakeInstallChecklist`), the same as the band's button. The text is
cut with "..." to the column (the sidebar is a fixed width at every window size) and the bar is drawn over the row's own
space, so nothing moves when the line changes.

### A game running
PLAY starts the game **beside the window, which stays open** (`GameSession`, `launcher/game_run.h`): one game at a time.
- **Started here**: the runtime is started without waiting for it, its output going straight into `arkeyan-game.log`
  (`docs/support.md`), so it runs on if the launcher is closed. The launcher watches the process (`SDL_WaitProcess`, every
  wake: at most 0.5 s) and goes back to normal when it exits; an unrequested non-zero exit code shows the crash dialog
  (`ShowGameStopped`, over the window).
- **Started again with Vulkan** (Windows, 0.9.6): a game whose Direct3D 12 brings no picture to the screen writes
  `gpu_backend = vulkan` and `gpu_backend_note` in its settings and exits with code 75 (`GameRestartExitCode`). The session
  starts it again once, with `ARKEYAN_GPU_BACKEND=vulkan` (the game gets `ARKEYAN_LAUNCHER_RESTARTS=1` so it leaves the restart to
  the launcher), reports `Ended::restarted` and a toast ("Direct3D 12 showed nothing: the game starts again with Vulkan");
  a second exit 75 ends the session as any exit does. The first run's log is `arkeyan-game.prev.log`. The Graphics API
  row then reads "Vulkan, since Direct3D 12 showed nothing on this PC."; choosing Direct3D 12 there clears the note.
- **Found running**: a game this launcher did not start (one left running when the launcher was closed and opened again, or one
  started by hand) is seen by the marker each game keeps while it runs (`<saves>-backup/game.lock` with its process id:
  `save_backup.h`, `GameRunning`, which drops a crashed game's marker), looked at every second; its end is seen the same way.
- **No race**: PLAY asks `GameSession::Start`, which refuses while any game runs (looking at the markers at that moment too);
  the button is off from the next frame, and a double click, `--play` or a second PLAY start nothing ("Spyro's Adventure is
  running", an error toast).
- **Meanwhile**: the running game's Change disc..., UPDATE, Update all (its turn is skipped), Reinstall, Clear caches, Delete
  saves and data, Remove game and Restore (a save backup) are off; the other games' main buttons are off. Settings, the
  Collection (the running game's seats are read-only: its Toy Box has the portal) and the achievements stay open.
- PLAY returning the choice instead (the window closing, `main()` running the game and waiting) is what `RunLauncherWindow`
  does without `LauncherOptions::startGames`: the test windows and `ARKEYAN_LAUNCHER_TEST_PLAY`.
- Tests: `GameSessionChecks` (`tests/shell_test.cpp`: start, a double click and another game refused, exit codes, a marker
  found and gone, a game started by hand a moment ago, a launcher restarted while its game runs), `GameControlChecks` (`tests/game_session_checks.h`: the one restart with Vulkan) and `RunningChecks`
  (`tests/launcher_test.cpp`, the window with `ARKEYAN_LAUNCHER_TEST_RUNNING`: shots `running-1-game`, `running-2-other`,
  `running-3-ended`).

`ARKEYAN_LAUNCHER_TEST_SIDEBAR=1` (with `ARKEYAN_LAUNCHER_SHOTS`, a `[launcher] kit=` that is the fake kit and both games' `iso=`;
`FAKE_ARKEYAN_BUILDER_HOLD` keeps the build at 100 %) shoots and checks the line through an install and an update at 0, 50 and 100 %,
with the other game shown meanwhile, then a failed build: `ArkeyanLauncherTest` runs it (`SidebarChecks`).

## Online

Online play is a mode of each game, set in its settings' **Online** tab (Solo, Host, Join; the steps of the mode, its
fields, the cross-platform switch and **Details for your router**). In Host or Join, the game page's main action reads
**HOST A ROOM** or **JOIN A ROOM**. The page's **Online** button, at the top right beside the achievements and the speaker,
names the mode ("Online · Host") and opens a menu: the same Solo, Host, Join choice, on Join the **Room code** field (with **Paste** and **Show**, as in the tab), and **Open the Online tab**. The room page uses the settings-page column and card, under a muted line naming the game both run ("Your
game: 30 FPS · text and voices in English"): two player cards of one height (each with its Ready or Not ready status
pill, its figures as rows and its buttons at the foot; the empty one with a dashed edge (`CardOptions::dashed`), the room
code in an inset field, masked until **Show**, and how far it reaches), a Connection settings row once the guest is in
(its status pill at the right), and, under a hairline, one sentence saying what is missing with Leave and Start at the
right. Errors are help cards (warning edge, title, both sides' values, one action
button). The shared controls provide mouse, keyboard and pad focus. During a session the hero reads “Online with <pseudo>”.
After the game ends, recovery shows one translated error toast for an abnormal session end, with a next step; a normal
quit is silent. Startup performs the same recovery after a closed launcher. French Online text uses “vous”.

See [Online co-op](online.md) for the player steps, protocol, launch variables, write-back, router lease and screenshot
fixtures (`ARKEYAN_LAUNCHER_TEST_ONLINE_UI=1` with `ARKEYAN_LAUNCHER_SHOTS`).

While a room is open, the profile row (`DrawProfileButton`) shows the room's status in place of "Change profile", with
the subtitle's status icon (a grey turning loader, `Icon::Loader` in the neutral colour: waiting for the friend; success:
both ready; info: the friend waits for you; warning: a refused guest or an input error), and a "Room · <game>" tooltip;
pressed, it opens the room's game and Online page instead of the profile menu. No row of its own: the games keep their
height. Waiting, connecting, friend present, ready and starting states remain visible across
pages.
Navigating with the sidebar, LB/RB or Back keeps the room open.

**Choose figures** in the local player card opens the shared modal shell in place. A scrolling list groups compatible
figures by the player's seat and, for the host, shared item/adventure-pack seats, each figure in its medallion as the
game page's portal card shows it (`CollectionPage::DrawMedallion`, with that game's pictures). The guest chooses their local first
player seat, which the session maps to player two. Selecting a swapper keeps its paired halves. All rows and actions
use the existing focus and modal navigation, including Escape/B to close. An empty collection offers **Add a figure**
through Collection's add flow. The room continues polling and refreshing its inputs from the same seats file.
Leaving for solo play or another profile uses a danger confirmation with Stay focused first; window close asks only
when a friend is present. Room events on other pages use the standard toast stack.

## Achievements and play time

The games have Xbox 360 achievements; the launcher lists them per game and shows how long the game was played. Nothing is shipped: the list is
read from the player's own disc.

- **The list.** The disc check (`VerifyJob`) reads the title's XDBF in `default.xex` and caches it in `<Game>/launcher-cache/achievements/`:
  `list.tsv` (each achievement's id, gamerscore, picture id and hidden flag, and its name, unlocked text and locked text in en, fr, de, es, it,
  pt) and one `<picture id>.png` each. The cache holds the `default.xex`'s SHA-256: it is rewritten only when the disc's `default.xex`
  changes (older launchers' caches have no list: the next disc check makes it). Code: `src/shared/collection/achievements.{h,cpp}` (also
  the runtime's reader: `tools/sync_launcher.sh`); counts per disc are in ArkeyanRuntime's `docs/runtime/xbox360/xam.md` (SSA 38, Giants 45,
  Swap Force 39, 1000 G each). "Clear caches" removes it; the next disc check makes it again.
- **A Wii U edition** has the same achievements as awards of the game: the check reads their numbers and names, in the game's languages
  (`art::ReadAwardNames`; `art.json`, "awards"). `AwardLists` (`game_progress.cpp`) adds what each asks, in our own words (`resources/lang`). Its pictures and
  points are the Xbox 360 edition's, once that disc was read too (`achievements::AddRewards`); before, a trophy in place of the picture, no score,
  and the bar counts the achievements. A game that got languages from another disc has the names of its levels and awards in each of them too
  (`languages/names.json`, written with the layers; `AddedNames`): its own are in Japanese alone. Imaginators' awards have the developers' names ("Level_508"): what each asks is its name, until the
  Xbox 360 edition's disc gives the real one. Trap Team's have no name on the Wii U disc at all: the list appears once the Xbox 360 edition's disc was read.
- **Spyro's Adventure's Wii U edition** has the game's own 19 titles ("Captain") as achievements, numbered 1 to 19: English names from
  the disc's text keys, what each asks in `AwardLists` too, no points, a trophy for a picture.
- **What was unlocked and the play time** are written by the game runtime, not the launcher (`achievements.txt`, `playtime.txt`:
  `docs/settings.md`, "Progress files"). `src/launcher/game_progress.{h,cpp}` joins them with the cached list in the launcher's language (English
  where a language has no text) and formats the play time line. The page reads them again every 1.5 s, so a game running beside the launcher shows
  its new unlocks.
- **The game page** (Play) shows them at its top right, over the art, in one Pill: "12 h 34 · trophy 6/38" (the play time is left
  out for a game never played); its tooltip says "Last played: today" (today, yesterday, "3 days ago", then the date). A click
  opens the page once the list is cached (Layout, Play).
- **The Achievements page** (`ui/achievements_page.cpp`; `Page::Achievements`, which the sidebar and Back treat like the game's settings: B or Back
  returns to the game page): a settings page's frame (`BeginSettingsPage`: "Achievements" over the game's short name, Back), one card:
  the count as its heading ("6 of 38 unlocked") with the score at its right ("180 of 1000 G"), a ProgressBar (the play time is the
  game page's), then one row per achievement in the game's order: its picture (48 points, `radius::Control`), its name over its
  description (the two centred on the row), its gamerscore on the name's baseline and under it the date for an unlocked one (full
  picture), "Locked" for a locked one.
  A locked one is greyed and shows the game's own text for it (the locked description, else the unlocked one); a hidden one still locked shows
  "Hidden achievement" and the game's locked text, as the game shows it (none of the three discs has one: `BuildProgress` is checked on
  made-up data). The rows are not pressed (no ring on them): up and down on the keyboard or the pad scroll the page.
- **Screenshots**: `ARKEYAN_LAUNCHER_TEST_ACHIEVEMENTS=1` (with `ARKEYAN_LAUNCHER_SHOTS`, `ARKEYAN_LAUNCHER_TEST_DROP=<disc>`, a scratch `ARKEYAN_DATA`, `--game <id>`,
  `ARKEYAN_LAUNCHER_LANGUAGE=en|fr`) verifies the disc, writes six unlocks and 12 h 34 of play in the scratch folder, and shoots
  `achievements-1-game`, `achievements-2-list` and `achievements-3-end`.
- **Tests**: `ArkeyanLauncherTest` (`AchievementChecks`: rows, hidden ones, the play time texts in English and French; per game's disc in the
  "Disc pictures" part: the cache, the counts, the unlocks and the play time read back, French names differ).

## Imaginite chests

Imaginators only (`ChestsOffered`). The player adds chests to the pile in front of the Skylanders Academy; the game itself adds
them and saves them, the launcher never edits a save.

- **The files** (the game's player folder, next to `presence.txt`; the format is the shared `src/shared/collection/chests.{h,cpp}`,
  from ArkeyanRuntime, `tools/sync_launcher.sh`): the game writes `chests.txt` (`slot=` the save slot played last from 0,
  `pile=` its chests not opened yet, one `pile.<kind>=` per kind, `pile.other=`, `limit=99`) each time a game enters a zone; the
  launcher writes `chests_add.txt` (`slot=` and one `<kind>=` per kind) atomically. The game claims it by a rename the next time that
  slot enters the Academy, adds the chests through its own chest award and removes it; a request for another slot waits.
  `src/launcher/game_chests.{h,cpp}` reads both, adds to the waiting request (taken by a rename first, so a claim by the game at the
  same moment never adds a chest twice) and cancels it (removes the file).
- **The kinds**, in this order: Imaginite Chest (the one earned in the levels), Copper, Bronze, Silver, Gold and Platinum Chests (the
  purchased tiers), and Bronze, Silver and Gold Mystery Chests (the portal toy's).
- **At most 99 chests**: the pile and the waiting chests together. Room left = 99 - pile - waiting; the game checks the limit again
  against its pile when it adds them (chests earned since count).
- **The game page** (Play): a Pill "Chests · 4" (just "Chests" before the game read a pile) at its top right, left of Online, the achievements and
  the music; shown when the disc is ready, also while the game runs. A click opens the Chests page.
- **The Chests page** (`ui/chests_page.cpp`; `Page::Chests`, a game sub-page like the achievements: B or Back returns to the game page):
  one card, "Imaginite chests" over "Save slot 1 · 4 in the pile · Room for 95 more", then one Slider per kind (each up to what the others
  leave), **Add N chests** (Primary), and "They appear the next time this save reaches the Academy." While chests wait: "N chests
  waiting" (or "N chests waiting for save slot 2" when another slot was played since, and nothing more can be added) and **Cancel**.
  Before the game read a pile (no save yet, or the Academy not reached), the sliders are greyed and the line says "Reach the Academy
  once in the game to add chests." The page reads the files again every second.
- **Tests**: `ArkeyanLauncherTest` (`ChestsChecks`, `tests/chests_test.cpp`: the room, adding twice, refusals, cancel, a claim by the
  game during an addition, chests waiting for another slot).

## Game data (copy the disc's files, no disc image afterwards)
Game settings > Manage > Disc has two sections: **Disc image** (choose, change, remove, show in folder) and **Game data**, which copies the
disc's files (about the image's size, 8 GB) into `<data>/<Game>/gamedata/` so the disc image is no longer needed. The default is
unchanged: nothing is copied and the game reads the disc image. The files, the manifest and the checks are ArkeyanRuntime's
`game_data.{h,cpp}` (`docs/runtime/host/game_data.md` there); the job and the choice of source are `src/launcher/game_copy.{h,cpp}`;
the window is `ui/game_data_page.cpp` (+ `game_settings_page.cpp` for the tab). What the player sees, by the copy's state:

| Copy | Game data section | The game |
|---|---|---|
| none | **Copy files** (needs a verified disc image and no install running), how much room it takes | plays from the disc image |
| running | a bar "Copying the game data: 3.2 GB of 8.1 GB", **Stop**; the disc image's buttons are off | plays from the disc image (a copy is never read before it is complete) |
| stopped, failed or the launcher quit | "Interrupted: 3.2 GB of 8.1 GB copied", **Carry on copying**, **Remove the copy** | from the disc image; carrying on reads only the missing files |
| complete | "Copied: 8.1 GB, 1142 files", **Remove the copy** (held), Show in folder | **from the copy**: the Play page says "GAME DATA: Game data copied: 8.1 GB", the Disc image section says it is not needed, "Change disc..." is hidden, the state is "Ready to play" (or "Ready to install") **with no disc image at all** |
| damaged (a file is missing or changed since) | the first problem, **Repair the copy** (copies again, only what is wrong), **Remove the copy** | **falls back to the disc image** (the Play page says the copy is damaged); with no disc image the state is "Game data damaged" |

- The copy is made on a worker thread, file by file: each file is written to `.part`, read back and compared with the disc, then renamed. The
  room is checked first ("Not enough space: the copy needs 8.1 GB and this drive has 3.1 GB free.": nothing is written). It resumes
  after a stop, a failure or a quit. When it ends the game is checked again, from the copy.
- **At start** (`App::StartGameDisc`, `PickGameSource`): a complete copy is verified (`CheckGameSource` takes the folder: its `default.xex` must be a
  known release) and used; else the remembered image. The remembered image (`[<game>] iso=`) is never forgotten for a copy: removing the copy
  brings it back. A copy whose `default.xex` is refused counts as damaged. PLAY and INSTALL look at the copy again first (sizes only) and
  fall back to the disc image if it changed. PLAY passes the copy's folder to the game, which reads it too if it is given an image
  (`host/launcher.cpp`, `CopiedGameData`). INSTALL gives it to Arkeyan-Builder as `--iso`.
- **Uninstall keeps the copy** (like the disc image); only "Remove the copy" deletes it. Delete saves and data and Clear caches never touch it.
- `ARKEYAN_LAUNCHER_TEST_COPY=1` (with `ARKEYAN_LAUNCHER_SHOTS`, the fake kit, `[giants] iso=` set to a stand-in SSA disc) drives all of it in an offscreen window
  (`App::TestCopyScript`, run by `ArkeyanLauncherTest`): the wrong disc, not enough space, interrupted and carried on, played with no disc
  image, damaged and the fall back, repaired, removed, and Giants' own copy. `ARKEYAN_LAUNCHER_COPY_FREE_BYTES` fakes the room (tests only).

## Any game's file, given anywhere
The player never says which game or console a file is for: a drop, or a file dialog, takes any of them on any page.
When the check finds the other supported game's disc ("This disc image is Skylanders: Spyro's Adventure, not Skylanders: Giants.", status
`WrongGame`, `GameSourceCheck::otherGame`), the window switches by itself to that game ("Recognised: {}", `PollSlots`, `App::UseDiscForOtherGame`), checks the image there, and remembers it as that game's disc once it is verified. The game it was chosen
for goes back to the disc it had (or none); a stale `iso=` that was this image is dropped. Refused with a toast while the other game installs,
copies or checks its own disc: the Play page and Manage > Disc then keep a button, **Use it for <that game>**. A game that already plays from a copy only switches ("already plays from its copied game data").
A game for a console the launcher cannot play yet is named in a toast ("Giants on PS3 isn't playable yet") and changes nothing
(`App::RefuseConsoleFile`): [install.md](install.md#other-consoles).

## Each game's look
What belongs to the game is drawn in **the game's own colour**, flat, taken from its logo (`GameStyle {fill, ink}` in
`launcher_theme.h`, `StyleOf(id)`): its main action (on its page and on Home), its sidebar tile, its Home card's strip before
its disc is read, its selected row's bar, its focus ring. `ink` is the label on it, 5:1 or more.

| Game | Colour, ink | Tokens |
|---|---|---|
| Spyro's Adventure | sky blue 62B2F5, navy 0C2A5C | `SpyrosAdventureStyle` |
| Giants | gold FBB431, dark brown 3A1404 | `GiantsStyle` |
| Swap Force | lime A9D63D, dark green 0F2E22 | `SwapForceStyle` |
| Trap Team | the title's red D4142A, white | `TrapTeamStyle` |
| SuperChargers (and Racing) | the title's orange F58A0C, its navy outline 081020 | `SuperChargersStyle` |
| Imaginators | the title's blue 3FA6D4, dark navy 061428 | `ImaginatorsStyle` |
| Battlegrounds | the title's orange red FF7A38, its navy outline 0A1030 | `BattlegroundsStyle` |
| Lost Islands | its islands' green 7BD88F, the title's navy 002040 | `LostIslandsStyle` |
| any other | the launcher's own blue | |

**The hero action** uses `ui::MainAction`: the game's colour flat on the ink line, then S of space, then the settings
gear in the over-art grey. Both use `height::Main` (64) and `radius::Card`; the label is Bungee `type::Action`. The main
width is at most `height::MainWidth` (300); the gear is `height::MainGear` (64). Labels fit the available width and retain
their focus when they change. Each control has its own ring in the selected game's focus colour. Busy text remains readable
and the bar shows the real progress. The running state's Stop uses the danger fill and edge; its unavailable operations are
described above.

`NavigationColumns` records enabled controls while the page is drawn: up/down stays within a column, left/right visits
neighbours in the same row before crossing to the other column. It uses ImGui focus, keyboard arrows and gamepad
navigation, and leaves Tab and open menus to ImGui. This prevents wide portal rows from diverting a downward move past
the controller picker. The screenshot test visits every enabled control with both input methods.

`ARKEYAN_LAUNCHER_TEST_BUTTONS=1` (with `ARKEYAN_LAUNCHER_SHOTS`, a `[launcher] kit=` that is the fake kit, and both games' `iso=`)
shoots the button's states: for each game `00-install`, `01-hover`, `02-pressed`, `03-focused`, `04-settings-hover`,
`05-disabled`, `06-installing`, `07-play`, `08-play-hover`, then `09-small` (1024x680), `10-scale150` and `11-scale200`,
named `<game>-<nn>-<state>.png`.

## The logo's arrival
On each arrival on a game's page (from another page, or switching games, or when the logo appears because the disc was
just read), the logo **falls in**: `LogoDropMs` (300 ms) from `LogoDropDistance` (44 points) above, eased out with a
short landing (`EaseOutBack`, most of the way in the first third), fading in over the first 40 %. Once per arrival; a page
already shown doesn't move. `App::IdleWait` draws every frame only while it falls.
**Reduced motion:** with the system's setting (macOS: Accessibility > Display > Reduce motion; Windows: Accessibility >
Visual effects > Animation effects off), or `[launcher] reduce_motion=1`, the logo is simply there. `reduce_motion=0`
always animates (`docs/settings.md`).

## Pictures
Every picture of the figures (cards, seats, the sheet, Add a figure, swappers joined at the waist) and the games' Play
page backdrops and logos are read, decoded, cropped and shrunk on one thread of their own (`PictureLoader`,
`picture_loader.h`); the UI thread only makes the finished ones textures, at most ~2 ms of them per frame
(`App::UploadPictures`), so opening the Collection or scrolling a long shelf never waits for the disk. The newest request
runs first: what was just scrolled into view.
- **While a picture is not ready** the card shows its own fill (no picture, no initials), the Play page its night sky,
  the sidebar the game's tile; the picture **fades in** over 150 ms when it arrives (`FadeIn`), at once with reduced
  motion. A swapper waits for its joined picture instead of showing the top first.
- **Keys:** a figure's picture is kept by toy, variant, kind and use (icon, picture, swapper), not by file, so a card
  already drawn neither reads its file nor looks its path up again; the disc's pictures arriving (`ClearIcons`,
  `ForgetCachedArt`) drop them and their pending reads. The shared library remembers each portraits folder's listing
  (`collection_api.md` in the forge).
- **Prefetch:** after the first frame, the enabled games' backdrops and logos are asked for, so that switching game shows
  them at once.
- **The screenshot test** waits for every pending picture before a shot and shows them without the fade
  (`FinishPictures`).

## Navigation model
The pad and the arrow keys have one model, in the components (`components/navigation.{h,cpp}`), so every page, tab, dialog
and menu behaves the same way, the in-game Toy Box's:
- **LT / RT: tabs where present**, including every launcher settings tab, every game settings tab and Manage's tabs
  (`ui::Tabs`, their key caps at the row's ends). They stay at the ends without wrapping and never switch the underlying
  page. The tabs are stops too: the D-pad reaches them and A selects one. Menus, active fields and deeper dialogs answer first.
- **LB / RB: the main page** before or after, in the sidebar's order: Home, each game, Collection,
  Settings (`App::StepMainPage`; achievements count as the game's page; no wrap at the ends).
- **LT / RT in the Collection** choose the seat before or after. Settings and dialog tabs use LT / RT too.
- **The D-pad and the left stick move spatially** (`ui::NavPick`, on the stops drawn the frame before). Up and down keep the
  column: they go to the nearest row that way with a stop straight over or under the source (else the nearest row), then to the
  stop under the source when only one is (a grid keeps its column), else the one that row last had the focus on (rows
  remember their position), else its first. Left and right stay in the row, else go to the
  nearest stop that way (the portal beside the game page's actions, a side panel). The left stick is a D-pad
  (`ui::FeedPadKeys`, `pad_input.cpp`): one direction at a time, the stronger axis, pressed past half way and let go under a
  third, held to repeat; every connected pad drives the pages. A page with columns says so
  (`ui::NavColumn`: the game page's actions are 0, its portal and the pills over the painting 1): up and down stay in their
  column. A scrolling list scrolls on before the focus leaves it, and a move from outside a list never lands in its hidden part
  (a stop partly scrolled out is where its visible part is, however small that is).
  Nothing that way: the focus stays (no diagonal guess). A move never leaves its top window (the page, a dialog, a menu); the
  update banner, a window of its own over the page, joins the page's (`ui::NavJoin`: it is the page's top row). Tab keeps the
  reading order (the order the page draws).
- **Stops**: every enabled control a component draws (`ui::Hit`; the fields and the selects call `ui::NavItem`). A pointer-only
  twin of a pad action is `ImGuiItemFlags_NoNav` (a dialog's close cross, a seat's X: B and X do them). A disabled control is
  not a stop: its reason is written beside it, never in a tooltip only. Two controls never share an ImGui ID (the focus
  could not tell them apart): the same words twice on a page take a `##` suffix.
- **A selects. B goes back one step**: it closes a menu or a dialog (one step inside one: Edit back to the sheet), stops
  choosing for a seat, clears the collection's search, closes the uninstall list; then it goes out of a game's settings or
  achievements to its page, out of any other page to Home, and on Home to the sidebar (`App::Back`). Whatever is open answers
  it first (`m_backTaken`).
- **X and Y are the page's own actions**, declared where they are done: `if (ui::PadAction(ui::PadButton::North, Tr("Game
  settings"))) GoTo(Page::GameSettings);`. The call puts its hint in the legend and is true when the button is pressed while
  its window has the input (no dialog or menu over it, no field being typed in): a hint never shows without its action, nor an
  action without its hint. The game page: Y Game settings (not while the game runs). The collection: X Take it off (a seat with
  a figure), Select (a card; Done in select mode) or Figure sheet (a card, while choosing for a seat), Y Search, LT / RT
  Other seat.
- **The legend** (`ui::PageLegend(back, width, pages, select)`): the current window's actions, A Select and its B action.
  LB RB Pages appears on main views without tabs; LT RT Tabs is added on tabbed views. Actions come from the
  current frame, scoped to their top window: a tab or page change cannot inherit the previous view's shortcuts.
  At the foot of Home and the game page (edge to edge), every settings page and the Collection (under their scrolling
  column), and every dialog (`ui::EndModal`; a dialog under a question leaves the legend to that question), while a pad
  is in use. The install card shares the game page's footer; the update banner has its own footer above the page.
  `ModalActions` supplies the actual cancellation label; an inner dialog step can override it with Back. A menu shows
  its rows only. An actionless progress banner omits A Select. A legend too long for its band tightens its gaps.
- **Proof**: `tests/navigation_test.cpp` (focus order and legend entries on plain values, in
  `components/navigation_model.{h,cpp}`), and the pad walk (`ARKEYAN_LAUNCHER_TEST_PADWALK=1`,
  `pad_walk.cpp`; "Screenshot test"): every page, tab and dialog shot as a pad player sees it, then walked with the D-pad alone,
  every stop's four moves tried (a list of over 100 stops, Add a figure's catalogue, until every stop is reached). It fails on a
  stop never reached, a move out of reading order (its own check, on the page as it was when the move was made: up and down
  must reach the nearest shown stop of the source's column, left and right the nearest of its row), two stops sharing an ID, a
  view without a legend or with incorrect entries; then on B not going back one step, on settings views on LB / RB not
  changing and restoring the tab, and on main views without tabs on LB / RB not opening the page before and after.
  `ArkeyanLauncherTest` runs it quick (`PadWalkChecks`: each view until every stop is reached, the catalogue for 300 moves),
  with no disc in `--no-disc`.
  It also checks, on arrival or at the end of a view, that Manage's focus is on the tab it opened on (`33-`), that the portable copy's
  dialog is closed for a game not installed (`49-`) and that no figure's tip shows under the pad's focus (`25-`).

The footer uses the selected Button glyphs family in every view (Xbox, PlayStation or Nintendo). The keyboard keeps
its existing layout and shortcuts; pad-only legends and extra banner height are absent when no pad is in use.

| View | Legend while a pad is in use |
|---|---|
| Home | LB RB Pages, A Select, B Back (to the sidebar). |
| Game page | LB RB Pages, Y Game settings when no game is running, A Select, B Back. |
| Install card and compact installation progress | The game-page legend plus X Show details / Hide details. A selects the enabled Retry, Resume, Copy log, Logs, details or Cancel control. Opening a detailed card focuses its first enabled footer action. |
| Settings: General, Controls, Portal, Help | LB RB Pages, LT RT Tabs, A Select, B Back. B closes the uninstall list before leaving Settings. The profile editor's ten color choices use the shared focus ring and navigation stops. |
| Game settings: Picture, Controls, Sound and language, Manage, Extras, Online | LB RB Pages, LT RT Tabs, A Select, B Back to the game page. |
| Achievements | LB RB Pages, A Select, B Back to the game page. |
| Collection | LB RB Pages, the available X action, Y Search, LT RT Other seat when seats exist, A Select, B Back; in select mode A Tick, X Done, B Leave. |
| Figure sheet, Add a figure | A Select, B Close; Edit and Swap halves use B Back for their inner step; in Swap halves left and right spin the row in focus. |
| Manage | LT RT Tabs, A Select, B Close. |
| Confirmations, profile editor and portable export question | A Select, B Cancel (or the question's actual cancellation label). Destructive confirmations keep the safe default focus. |
| Crash/problem report, release notes and file-integrity dialog | A Select, B Close. Game choice, save, GitHub, fold, copy, release-page and repair actions are reachable controls selected with A. |
| Quit during installation and Defender notice | A Select, B Keep installing or B Not now, respectively. |
| Update banner: offer, downloading, failed, done | A Select when buttons exist; B Later, Cancel or Close respectively. B acts on the banner only while it has focus. |
| Update banner: checking/installing or restart required | B Back; A Select appears only when a button exists (Restart now). |

compiler is needed. This covers settings rows and tabs, profile colors, wrapped install actions, modal isolation,
scrolling, both game-page columns reaching the update banner, and page-specific legend entries. `tools/check_format.sh`
checks formatting. With a separately built launcher, the existing pad walk also checks the drawn stops, legend entries,
B and tab bumper behavior; it requires a window and is separate from the standalone model checks.

## Interaction rules
- **Focus.** Every control takes the keyboard and pad focus and shows it: the components draw the one ring (`ui::FocusRing`,
  "Tokens", Focus) in the shown game's colour on its pages; their pressable area is `ui::Hit` (an `InvisibleButton` with
  `ImGuiButtonFlags_EnableNav`, which ImGui 1.91+ needs, and ImGui's own square cursor hidden). The widgets still drawn by
  hand call `App::FocusRing`, which draws the same ring. The page's columns are `ImGuiChildFlags_NavFlattened`.
- **Pad and keyboard** ("Navigation model"). The sidebar and the page are separate windows: B / Escape on Home moves the focus
  to the sidebar's current row; A on a row opens its page with the focus on its first control (`App::GoTo`, `TakeFocus`).
  LT / RT change the tab (`App::DrawTabBar`, Manage), LB / RB the main page; in the Collection LT / RT change the seat the
  Collection chooses for. The launcher starts with the focus in the sidebar. The ARKEYAN name is not a stop (it is Home's link for the pointer):
  B and LB / RB lead there, and the games are the sidebar's rows.
- **Hold to confirm.** What deletes or overwrites is a red button held for a second (`App::HoldButton`, the state in
  `hold_confirm.h`): Reset and Delete (Figure page), Delete for good (trash), Mark as not in use (a stale lock), Restore
  (a save backup), Reset to defaults (a game's keyboard and controller), Reinstall, Delete saves and data, Remove game. The fill shows the time; releasing, or the pointer
  leaving, cancels; it acts once per press; Space, Enter and the pad's A hold it too. The label is a plain verb, the
  instruction is its hint under it (`ui::Button` with `hold`: no icon, "Hold to confirm" or the
  button's own sentence on hover, on keyboard and pad focus, and for 2.5 s after a tap too short, so a pad or touch player
  sees how it works). Buttons are told apart by their ImGui ID.
- **Quitting.** The window's close, Cmd+Q or Alt+F4 during an install asks: Keep installing (default) or Quit.
- **Toasts.** `ui::Toasts` (`App::Toast(text, ui::ToastKind)`): bottom right, stacked upwards (newest at the bottom, at most
  4), above the game page's band and Home's buttons, each at most 420 points of text wide. Info and Success go by themselves
  after 2.5 s, longer for a long message (up to 6 s); the same message again refreshes the one shown. An Error
  (`ToastKind::Error`; every call says its kind)
  stays until it is closed: a click, or, with the keyboard or pad in use, it takes the focus and A, B, Enter or Escape close it
  (the focus goes back to the page). Each kind has its icon and ring colour (an i, a check, a crossed circle). Texts are short,
  sober, no full stop; they are English in the code and go through the string table (`docs/translations.md`).
- **Idle.** The loop sleeps in `SDL_WaitEventTimeout` (`App::IdleWait`): every frame only while something moves (a disc
  check, an install, an update, a held button, a text cursor, the logo's fall) and for three frames after an input; 30 fps for the night
  sky's stars; else it wakes every 0.5 s to poll the jobs, the portal, the collection and the game running.
- **Copy.** New and changed sentences sit at the top of their file (`namespace strings`), ready for #4.

## Desktop shortcut
Game settings > Manage > Desktop shortcut > **Create** (enabled once the disc is verified: the icon comes from it) puts a launcher for
that game on the Desktop. It starts Arkeyan Launcher as `ArkeyanLauncher --game <id> --play`: the window opens on that game's page, checks the
disc, and starts the game as soon as it is ready. If it can't (no disc, a failed check, the game not built yet) the window stays
open and says why, so the shortcut never leaves the player with nothing. Made again, it replaces the old one.
The icon is the built game's own, `game_icon.png` in its folder (the disc's title logo fitted in a transparent 512 px square, made by the kit's Arkeyan-Builder); a game built before that has none, and the shortcut falls back to the title icon decoded from the player's disc (`GameSlot::meta.iconPng`, memory only until the player asks). On Windows a 512 px PNG is halved to 256 px for the `.ico` (an entry is at most 256, `FitIcoPng`).

| System | File on the Desktop | Icon |
| --- | --- | --- |
| macOS | `Skylanders Giants.app`: `Contents/MacOS/launch` (a two-line `sh` script: `exec '<launcher>' --game giants --play`), `Info.plist` | `Contents/Resources/icon.icns`, the PNG as an `icp6` (64 px; the type follows the width) |
| Windows | `Skylanders Giants.lnk` (IShellLink: target ArkeyanLauncher.exe, arguments, working folder) | `<data>\Giants\shortcut.ico`, the PNG inside an .ico (Vista and later) |
| Linux | `skylanders-giants.desktop`, executable (`Exec="<launcher>" --game giants --play`, `Categories=Game;`) | `<data>/Giants/shortcut-icon.png` (some desktops ask "Allow launching" once) |

`<launcher>` is the running file (`SelfExecutable()`: the executable, or the `.AppImage` on Linux, not its temporary mount).
If Arkeyan Launcher is moved afterwards the shortcut needs making again. The macOS bundle id is
`io.github.mflr0.arkeyan.shortcut.<id>`; at each start the launcher gives a shortcut made before 0.10.0
(`io.github.mflr0.skylauncher.shortcut.<id>`) the new id in place, its name, place and icon kept, and points one made by a launcher
before 0.6.0 at itself (`RefreshShortcuts`). On macOS the first write to the Desktop may ask for permission
to access it. The Desktop is `ARKEYAN_LAUNCHER_DESKTOP` when set (tests: nothing writes the real one), else the system's folder.
Windows is not built or run here: its `.ico` bytes and every name and argument are tested on every system; the `.lnk` itself is
the one standard COM call (`#ifdef _WIN32`, checked to compile with MinGW) and needs a look on a real PC.

## Command line
`Arkeyan Launcher [--game <id>] [--play] [--help]`: `--game ssa|giants|swapforce` opens that game's page (else the game shown last),
`--play` starts it once its disc is checked and it is built (under RecompLauncher with no window, [recomplauncher.md](recomplauncher.md)). `--after-update` is added by the self-update's restart (below).
Anything else is ignored with a line on stderr.

## One launcher at a time
One launcher runs per data folder (`src/launcher/single_instance.h`; a portable launcher's own `data` folder is another one,
so it runs beside the installed launcher). `main` decides first, before any window, update check or file write:
- The launcher that runs holds an exclusive lock of the system on `<data>/launcher.lock` (`flock`; `LockFileEx` on Windows),
  with its process id written in it. The system releases the lock when the process ends, crash included: the file left
  behind never blocks the next start, and the games the launcher starts do not inherit it.
- A second start writes its request in `<data>/launcher-request.txt` (written whole, then renamed into place), waits up to
  1.5 s for it to be taken and exits. The running launcher looks for it every 200 ms in its loop, removes it and reads
  `focus` (the window restored if minimized, raised and focused) or `play <id>` (that, then the game's page and PLAY as
  `--play` does: once its disc is checked, else why not in a toast: a game running, its install, copy or export, no disc,
  INSTALL first). Anything else is ignored. On Windows the second start first allows the running one to take the
  foreground (`AllowSetForegroundWindow` with the id from the lock file); on macOS raising the window activates the app.
- If the running launcher ends before taking the request, the second start takes the lock and runs itself.
- The self-update's "Restart now" starts the new launcher with `--after-update`: it waits up to 10 s for the old one to
  close and release the lock, instead of handing it a request.

`ArkeyanLauncherTest` checks the lock, the request and the wait (`tests/single_instance_test.cpp`;
`ARKEYAN_LAUNCHER_TEST_INSTANCE_ONLY=1` runs them alone).

## Collection
See `docs/collection_ui.md`: the page shows ArkeyanRuntime's shared collection (the game's folder, locks, favorites, backups
and six-game catalogue) with the Toy Box's model: the portal at the next start (the game's seats on top), the bar
(the search field, its hint the count of figures, and Sort and filter: Sort by, then Element, Works in, Type; the tags), the shelf (every figure once, in the sort's sections), the figure sheet (Put on the portal, Edit,
Favorite, `...`, Details), Add a figure and Manage. The header is three rows: the title, the game, the portal's state
(where it fits), Add a figure and `...` (Manage); the seats; the bar, whose row the choose banner takes while a seat is
chosen for (Y brings the search back there). The shelf hides what the shown game can't take: Works in > All games shows
those too, dimmed. The icons are the shown game's portraits from its disc, else the
other game's, else the toy's family picture, else the generated ones (`figures::IconStyle`): "Disc art" below.

## Disc art
The launcher never ships Skylanders artwork. After a disc is verified, the check's worker thread calls the shared
provider (`src/shared/art/game_art.h`, the same code as the game's Toy Box; ArkeyanRuntime's `docs/runtime/host/game_art.md`):
`LauncherAssets::Provider::ExtractFromDisc` = `art::Extract(game, disc, titleIcon)`. One flow for every game; what
differs per game is the provider's table.

| Role | Spyro's Adventure | Giants | Swap Force | File |
| --- | --- | --- | --- | --- |
| Logo (game page, sidebar, Home) | `skylanderslogo` in `uiimage.str` (1024x512, DXT5) | composed from the title's sprite sheet (`level/Title.bld`, 1033x541, with the plate and the medallions) | the title picture of `defaultloadscreen.pak` (`juicestandard_title_00.igz`, 872x400, the 32-bit lossless one; the disc has no larger logo) | `<data>/<Game>/launcher-cache/logo.png` |
| Background (game page, Home): the first of the scenes below, kept as `background.png` | `fullscreen_000` in `uiimage.str` (512x512, the painted sky) | `ui_levelfullscreen/mainmenu.png` in `permanent/global.arc` (1600x960) | the main menu's background of `juicedomain_frontend.pak` (1280x720) | `.../background.png` |
| Title icon | `default.xex` XDBF resource | the same | the same | `.../title_icon.png` |
| Toy portraits (collection) | `toy_<name>_hud` (128 px), `<name>_vs` (512 px), 4 items and 3 family icons (potion, compass, paw) of `uigameimage.str`: 81 | the collection screen's 123 portraits (256 px) | the toy collection's portraits and the collectible icons of `toycollectionimages.pak` and `collectibleicons.pak`: 209 | `<data>/<Game>/portraits/` |
| Card icons (collection, Add a figure): the elements, then the types | `elementicon<element>`, `elementiconpet` (Minis), the item and adventure marks of `uigameimage.str` | `elementalicons/*_64.png` of `permanent/global.bld` (grey masks, tinted), `icon_giant.png` | `juicestandard_dn_<element>`, the swappers' `juicestandard_turbo_hud_*` of `permanent.pak` in black on the HUD's yellow hexagon (`juicestandard_turbo_hud_bg` of `juicedomain_permanent.pak`) | `<portraits>/icons/<key>.png` (`art::IconFolder`; the other games' in the manifests) |

- **A random scene of each game.** The game page and the Home card show no character: one painted scene of the game, picked
  at random at each launcher start (no setting, no button). The manifest's `scenes` lists them (the first is the
  background above); each is a whole-window picture of the disc without a character or a word in it, and sharp enough
  at about 1500 px wide: Trap Team's `levelload_3xx` worlds (15 of 22: the others have a character, or are too dark),
  Giants' and Spyro's Adventure's painted skies plus Giants' main menu painting (their `level_*` pictures are thumbnails
  with a baked frame, 1024x430 and posterised: left out), Swap Force's menu painting and the skies of its level summaries
  (`levelsummarymaterials.pak`; `pvpmenu` has a word on it, the 600x340 skies with no shape at all were left out).
  Every other picture of a disc was looked at on a contact sheet; a disc that lacks one of the listed skips it.
  - `art::ExtractScenes` reads them into `launcher-cache/scenes/<name>.png`, **apart from the check**: the worker of
    `VerifyJob::StartScenes` runs it after the check and its page is shown (Giants' take about 2 s), and stops at the next
    scene when the launcher quits. `scenes/done` records that this version of the reader has looked, so a later start reads
    nothing; the first start shows the menu painting (`background.png`) and the scenes come at the next one.
  - `App::SceneOf(game)`, used by `CachedArt` for the background of the page and of the Home card (the same scene on both),
    picks among the scenes cached with `art::PickScene` at the first need of the run and keeps it; never the one of the
    last run (`last_scene` of the game's section of `launcher.ini`, `docs/settings.md`) when there are two or more. The
    dim and the shades of `DrawBackdrop` are the same for all, so the logo, the status and PLAY stay readable on the
    palest sky. `ARKEYAN_LAUNCHER_TEST_SCENE=<name>` shows a given one; the hero screenshot test shows the first.
- Already cached pictures are kept (a second check reads nothing); `manifest.ini` records the reader's version and what
  was found. Deleting the folders is always safe. The cache of older launchers (`SSA/launcher-cache/<title id>/`, for every
  game) is removed at the next check.
- The window loads them as textures through `App::CachedArt(game, role, maxWidth)` (also for games not opened this
  session: the sidebar and Home show any game whose disc was read once). Logos are cropped to their opaque part
  (`LoadArt`); art drawn much smaller than its size (the sidebar's logos, Home's cards) is averaged down on the CPU first,
  since the renderer has no mipmaps.
- **Textures at most 1024 px wide for the backdrop** (`BackdropArtW`): SDL's software renderer (the offscreen screenshot
  test, and the fallback when no GPU renderer opens) drops one triangle of an image wider than that (seen with Giants'
  1600 px painting).
- **A logo is never drawn above its own pixels** (`App::DrawLogo`: one texel per device pixel at most, with the display's
  scale taken in): a picture stretched past its size only blurs, and a game whose disc has a smaller logo (Swap Force's is
  872 px wide, SSA's 1024 and Giants' 1033) is not enlarged to match the others. In a large window the logo stops growing.
- Swapper cards show the swap screen's pictures of both halves, joined at the waist (`docs/collection_ui.md`); they are read from the
  disc with the other artworks (`artworks/`, the `halves` of the catalogue).
- The toys' pictures follow one rule (`collection::PortraitPath`): the shown game's, else the other game's, else the
  toy's family picture, else the generated icon (see `docs/collection_ui.md`).

## Legibility
- Outfit was loaded from its variable file at the font's default axis, **Thin (100)**, and "bold" was that thin text drawn twice.
  It is now `Outfit-Regular.ttf` and `Outfit-SemiBold.ttf`, static instances of the same OFL font (`fontTools.varLib.instancer`
  at wght 400 and 600); bold text (`AddBoldText`, `BoldText`, bold buttons) is SemiBold.
- Contrast, WCAG AA, measured on every text colour against every surface it sits on (the dark greys of the sidebar, panels,
  fields, the band, the raised buttons and the page gradient). Two tokens failed and changed, keeping their hues:
  `TextDim` 0x9C9CA8 -> 0xB8B8C4 (4.1:1 on the raised greys, now 4.5 to 8) and `Danger` 0xF85149 -> 0xFF817A (3.4:1, now 4.5 or
  more). Text, TextSecondary, Accent, Ok and the sidebar ink were already above 4.5 (5.4 to 15). Ink on the accent is 8.3.
- Sizes at 1x: the five text styles ("Tokens", Type): Caption 14 is the floor, Body 17, Label 20, Title 24, Display 34.
- Glyphs are rasterized at the screen's density with no extra oversampling (`OversampleH/V=1`, `PixelSnapH`): stems stay
  one pixel on a 1.5x or 2x display. FreeType (`imgui_freetype`, light hinting) isn't built in: it would be a new library,
  and with static weights the stb rasterizer is crisp enough; revisit if a display shows blur.

## Writing
The launcher's texts are short. A player reads them to decide or to know what to do, not to learn how it works.
1. A **help line is one short sentence**, one line at the default window size: what it does for the player. It leaves out
   how it works (checks, hashes, caches), what happens if you don't, and anything the label already says.
2. **No path in running text.** Where the place matters there is a "Show in folder" button (the existing one) instead.
3. **No help line** when the label is clear on its own.
4. **Errors and notifications** say what happened, then what to do: one short line each, no full stop in a toast.
5. **Numbers that help decide** (sizes, times) stay, rounded. The tone is the same; French keeps "vous" and is as short.
6. **Labels are two or three words**, and a title and its button do not repeat words ("Desktop shortcut" and **Create**,
   not "Create a desktop shortcut").
7. **Each part of a line starts with a capital**: "Top: Doom Stone · Bottom: Doom Stone" (French: "Haut : Doom Stone · Bas : Doom Stone").
8. **Any device**: "device", never "PC" or "computer" (Windows-only text aside; `i18n_test.cpp` checks it). A hint names
   the game menu's shortcut as the player has it, `ui::Ctx().gameMenu` (`GameMenuShortcut`): F3, else with a
   controller connected its Game menu buttons ("Back + Start"), on Android always the controller's. A tip says
   "Select", not "Click"; a "drop it on the window" line is left out on Android, which has no drag and drop.

Developer details (the runtime's name, an option's file, the SHA-256 a check uses) belong in these docs, not in the window.

## Uninstall everything
Settings > General > **Remove Arkeyan Launcher** > **Uninstall everything...** opens, in the tab, the list of what goes (`ui/uninstall_page.cpp`;
what it removes and the safety rules are in `docs/install.md`, "Uninstall everything"):

- **What goes**: one row per built game, then Game data copies, Game tools, Caches and logs, Settings, Desktop shortcuts and Arkeyan Launcher,
  each with its size, and the **Total**. "Your disc images are never touched." sits under the title.
- **Also delete my saves and my figures** (a toggle, off by default) adds Saves and Figures to the list and to the Total; **Export first**
  beside it is the collection's export of every figure (a folder to choose). Under it: "Saves X, figures Y."
- What the launcher already knows will stay is said under the Total ("Skylanders Giants.app is not in its folder: it stays.").
- **Uninstall everything** is a hold button (a second; the existing pattern, `HoldConfirm`); **Cancel** goes back. Both are disabled while a game
  runs, installs or is being checked, and the reason is said in red above them.
- After it ran, the tab shows the result: "Everything is removed", or "Removed, except" with one line for each thing that stayed
  (a disc image in a game's folder, a game the player moved, a link, a file the system refused), the size freed, and where the launcher
  goes ("Arkeyan Launcher goes to the Trash when you quit." on macOS, "...deletes itself when you quit." elsewhere). **Quit** closes the window. Until
  then the window does nothing else: the sidebar and the tabs are off and the settings file is no longer written (`FreezeLauncherConfig`).

The screenshot test is `ARKEYAN_LAUNCHER_TEST_UNINSTALL=1` with `ARKEYAN_LAUNCHER_SHOTS` on a scratch data tree (`ARKEYAN_DATA`, `ARKEYAN_LAUNCHER_DATA`,
`ARKEYAN_LAUNCHER_INI`, `ARKEYAN_COLLECTION`); `ARKEYAN_LAUNCHER_UNINSTALL_SELF` names a dummy bundle to stand for the launcher and, on macOS,
`ARKEYAN_LAUNCHER_UNINSTALL_TRASH` a scratch folder to stand for the Trash (without them a scratch run never removes the launcher).

## Size on high-DPI screens
Every size is in launcher points. `App::UpdateUiScale` picks how many window units a point is: `[launcher] ui_scale`, else
the display's scale beyond its pixel density (Windows at 200 %: 2; a Retina Mac: 2 / 2 = 1, its window units are
already points), capped so the smallest layout fits the display's usable area (on Android the compact layout's, 640 x 480:
"Compact layout (a phone)"). ImGui gets the window size divided by
the scale and a framebuffer scale multiplied by it, so it draws and rasterizes the fonts at the screen's real density.
It follows `SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED`; Ctrl (Cmd) + / - / 0 zoom and reset, saved in `ui_scale`.
The Windows executable declares per-monitor v2 DPI awareness in its manifest (`resources/windows/`).
`ui::DrawIcon` binds the Lucide font before drawing its glyph, so ImGui selects the current window's rasterization
density for icons too. Their point sizes stay the same at integer and fractional display scales and after display changes.
`ArkeyanLauncherTest --ui-render <scratch>` checks glyph density and bitmap resolution at 1x, 1.5x, 2x and back to 1x,
and writes `icons-0.png` through `icons-3.png`. These checks also run in `--no-disc` under `launcher_test/ui-render/`.

## How to change the look
- Colours and sizes: the tokens (`ui/theme/tokens.h`), named by role; the palette's values in `launcher_theme.h`; ImGui's own
  widget colours in `LauncherTheme::Apply`. Each game's own colours (its main action, its focus ring) are its `GameStyle` there.
- A widget: change its component in `ui/components/`, then look at every gallery page (en and fr, 1x and 2x) and the screens'
  screenshot tests. A new widget is a new component (or an option of one), with every state, in the gallery.
- Fonts: put an OFL- or Apache-licensed font in `resources/fonts/` and load it in `App::LoadFonts`
  (`ARKEYAN_LAUNCHER_FONT_DIR` overrides the folder while trying fonts); `ui::Ctx().fonts` hands them to the components.

## Screenshot test
The scripts that drive the window are in `src/launcher/ui/test_scripts.cpp`, apart from the window's own code.
The launcher can drive itself without opening a visible window:
```sh
SDL_VIDEO_DRIVER=offscreen \
CFFIXED_USER_HOME="$PWD/private/launcher-home" \
HOME="$PWD/private/launcher-home" \
ARKEYAN_LAUNCHER_INI="$PWD/private/launcher-home/launcher.ini" \
ARKEYAN_LAUNCHER_SHOTS="$PWD/private/launcher-shots" \
ARKEYAN_LAUNCHER_TEST_DROP="/path/to/game.iso" \
ARKEYAN_LAUNCHER_FONT_DIR="$PWD/resources/fonts" \
./build/ArkeyanLauncher.app/Contents/MacOS/ArkeyanLauncher
```
It writes `01-no-iso.png`, `02-verified.png`, `03-graphics.png`, `04-controls.png`, `05-collection.png`, `06-home.png`,
`07-figure-sheet.png`, `08-new-figure.png`, `09-play-with.png` (the controller menu), `10-language.png`, `11-game-disc.png`,
`12-game-saves.png`, `13-game-data.png`, `14-launcher-settings.png`, `15-disc-gone.png`, `16-logo-drop.png`, `17-launcher-support.png`, `18-launcher-about.png` and `19-problem-report.png` (INSTALL on an image that moved; `03-` is the
game's Picture tab, `04-` the launcher's Controls) (it creates a few figures in `ARKEYAN_COLLECTION` first: set it to a scratch folder). With `ARKEYAN_LAUNCHER_TEST_COLLECTION=1` it shows the collection's screens instead (`docs/collection_ui.md`).

`07-figure-sheet.png`, `08-new-figure.png`, `09-play-with.png` (the controller menu), `10-language.png`, `11-disc-gone.png`
(INSTALL on an image that moved) and `12-logo-drop.png` (the logo early in its fall) (it creates a few figures in `ARKEYAN_COLLECTION` first: set it to a scratch folder). With `ARKEYAN_LAUNCHER_TEST_COLLECTION=1` it shows the collection's screens instead (`docs/collection_ui.md`).
With `ARKEYAN_LAUNCHER_TEST_NAV=1` it sends keys as a player would (`40-` to `53-`): B to Home, B to the sidebar, down past the eight other
games, A into Collection, Y for the search, the D-pad to a seat, A to choose for it, down once (the
shelf) and A to put a card there, X for a card's sheet, B back, then down to Settings, A, RT to its Controls tab, Escape. Each step's page is checked ("FAIL nav step";
a timeout stops a run that went astray); `ArkeyanLauncherTest` runs it (`NavChecks`).
With `ARKEYAN_LAUNCHER_TEST_PADWALK=1` it walks every page, tab and dialog with the pad ("Navigation model"; `pad_walk.cpp`):
`00-first-start` to `58-` (`50-` the Sound tab, 0.9.4; `51-` and `52-` the Online tab as Host and Join, `53-` through `58-` the rooms; `60-` the Tasks page; since 0.9.2 with the profile menu, editor and dialog, the file check's dialog, the pages and game settings of Trap Team, SuperChargers and Imaginators with their portal panel and Toy Box button), each shot as a pad player arrives there, then walked, every result a `padwalk` line
(`FAIL padwalk` for a stop never reached, a move out of reading order, B or LB / RB not doing their job). The Spyro's Adventure
views want `ARKEYAN_LAUNCHER_TEST_DROP`; without a disc they show its no-disc state. `ARKEYAN_SAVE_DIR` and `ARKEYAN_COLLECTION` scratch.
With `ARKEYAN_LAUNCHER_TEST_INSTALL=1` and `ARKEYAN_LAUNCHER_KIT=$PWD/build/fake-kit` it shows the install screens instead
(`docs/install.md`). With `ARKEYAN_LAUNCHER_TEST_GALLERY=1` it shoots the component gallery ("Gallery").

### Hero screenshots
Build with `ninja -j4 -C build ArkeyanLauncher ArkeyanLauncherTest FakeArkeyanBuilder`, then run:
```sh
python3 tests/hero_shots.py --disc /absolute/path/to/supported-game.iso
```
The script sets `ARKEYAN_LAUNCHER_TEST_HERO=1` and `ARKEYAN_LAUNCHER_SHOTS` to `.scratch/shots/hero/`, isolates every data
folder in `.scratch/hero/`, uses offscreen rendering and bounds the launcher to 150 seconds (only its own process can be
stopped). `--scratch` and `--shots` select separate directories inside `.scratch/`; `--no-show` captures a running game
without a window; `ARKEYAN_LAUNCHER_TEST_HERO_REAL_PORTAL=1` shows the running card with a real portal plugged in
(toybox_window.md). Run at `--size 1024x720` and `--size 1600x900`, with and without `--no-show`, and with
`--language fr` to check the translated row. Each running capture checks the action bounds, translated session status
and navigation controls: the settings button, the controller picker and the portal's link must be absent, and Show must match the fixture's window
availability.
Compare the Ready captures with the same size's previous captures to verify its layout remains unchanged.
It writes `hero-<ready|needs-disc|installing|running>-<art|noart>.png`. The four states and two figures are in-memory display
fixtures: no game, installer or figure writing runs. Disc verification and the existing art reader still run read-only
against the supplied image; cache writes stay in scratch data. The no-art shots explicitly hide the hero art even if
cached. A missing logo or background is logged as `FAIL hero`, and the script fails even if fallback screenshots exist.
Each pair also compares 36 pixels in the clear upper sky; at least half must differ visibly, so a loaded texture hidden
by a rendering failure fails the check. The SSA reader already extracts `fullscreen_000` from `uiimage.str`: the missing
sky was a page-sized textured triangle overflowing the software renderer's fixed-point arithmetic. The page now draws
the same image and crop in small quads before applying the left and bottom gradients.
Trap Team has no art manifest in the current reader, so its disc
cannot validate the art shots. Use a supported disc for that check.

`--language fr`, `--size 1024x680` and `--pad` exercise French, the smallest window and focus rings. The default is English
at 1600x1000; each run replaces the eight files. After the eight captures, keyboard Tab and gamepad directional input must reach every enabled control in all four states.
The render log reports unreachable controls as failures and stays in `build/scratch/hero/screenshots.log`.
`ArkeyanLauncherTest --no-disc <absolute-scratch-dir>` also checks a fake child process's clean stop, forced stop after the
deadline, repeated requests, a second instance of the same executable surviving both stops, and window capability and
activation routed to the owned PID. The test executable's `--fake-game` mode handles termination or deliberately ignores
it; no game runs. Window callbacks make supported and unsupported activation paths testable without a desktop.
An offscreen launcher check also verifies the drawn STOP state, the missing Show button for a windowless process, the
page and sidebar returning to Ready, other games becoming available again, and the absence of a crash report.

## Other screenshot variables
`ARKEYAN_LAUNCHER_TEST_SCREENS=mouse` (or `pad`) with `ARKEYAN_LAUNCHER_TEST_DROP=<SSA disc>` shoots the three model screens,
`screen-home`, `screen-game` and `screen-keys` (Spyro's Adventure verified and built by hand, Giants opened with no disc,
Swap Force not opened); with `pad` each page's first stop has its ring and the pad legend shows. `ARKEYAN_LAUNCHER_LANGUAGE`,
`ARKEYAN_LAUNCHER_TEST_SIZE` and `ARKEYAN_LAUNCHER_TEST_SCALE=2` (a Retina screen's density, the same layout) set the rest
(`docs/polish_audit.md`, "Model screens").
`ARKEYAN_LAUNCHER_TEST_SCREENS=portal` (0.9.5; `ARKEYAN_LAUNCHER_TEST_DROP=<SSA disc>`, `ARKEYAN_LAUNCHER_TEST_SIZE=1280x1000` shows the
whole result) shoots `portal-not-answering` (Settings > Portal, a probe fixture: the original Wii portal on Linux, opened,
no answer), `portal-found` (an Xbox 360 portal that answers beside a Wii portal that won't open), `portal-driver` (Windows, "Set up the portal", never pressed) and `portal-chip` (the game
page with an Xbox 360 portal on the chip). Nothing runs the game: the probe's output is a fixture.
`ARKEYAN_LAUNCHER_TEST_EXPERIMENTAL=<id>` (`superchargers`, `imaginators`, `trapteam`...; `1` is SuperChargers, `ARKEYAN_LAUNCHER_TEST_TRAPTEAM=1` Trap Team) with `ARKEYAN_LAUNCHER_TEST_DROP=<that game's disc>` verifies the disc and shoots Home, the game's page and Home again with its card (`<id>-01-home`, `<id>-02-page`, `<id>-03-home`), in its colours.
`ARKEYAN_LAUNCHER_TEST_INPUT=pad` shoots any script as a pad player sees it: the pad's glyphs and legends, the focus on each page's (or tab's)
first stop with its ring.
`ARKEYAN_LAUNCHER_TEST_RUNNING=1` (with `ARKEYAN_LAUNCHER_RUNTIME` a stand-in game and `ARKEYAN_LAUNCHER_TEST_DROP` Spyro's Adventure's disc)
shoots one game at a time ("A game running"): `running-1-game`, `running-2-other`, `running-3-ended`.
`ARKEYAN_LAUNCHER_TEST_GAMETABS=<game>` shoots every tab of that game's settings, FSR 3 and frame generation on so their rows show
(`tabs-<game>-<NN>-<tab>`; `ARKEYAN_LAUNCHER_LANGUAGE` the language, `ARKEYAN_LAUNCHER_TEST_SIZE=1280x1650` a window tall enough for the Picture tab; a Wii game shoots only Manage's).
`ARKEYAN_LAUNCHER_TEST_KEYS=1` shoots each game's Controls tab on Keyboard (`keys-<game>` for the six Xbox 360 games; `ARKEYAN_LAUNCHER_LANGUAGE=fr` for the French ones).
`ARKEYAN_LAUNCHER_TEST_PAD=1` shoots each game's Controls tab on Controller with a few buttons given other jobs (`pad-ssa`, `pad-giants`, `pad-swapforce`)
and Swap Force's Extras tab with Nightmare from the start on (`game-swapforce`).
`ARKEYAN_LAUNCHER_TEST_LOGO=1` shoots each game's page (`logo-ssa`, `logo-giants`, `logo-swapforce`) from the art already cached in
`ARKEYAN_DATA`; `ARKEYAN_LAUNCHER_TEST_SIZE=<w>x<h>` sets the window (the default one, a large one).
`ARKEYAN_LAUNCHER_TEST_HDTEX=<game>` (with `ARKEYAN_LAUNCHER_TEST_DROP=<its disc>`, `ARKEYAN_LAUNCHER_KIT=<a kit>`, scratch data) records the game as built with a
stand-in executable, opens its Picture tab at the bottom, flips the Use HD textures switch as a click would and shoots `hdtex-<game>-1-off`,
`-2-running` and `-3-done` (`-3-failed`, or `-3-stopped` with `ARKEYAN_LAUNCHER_TEST_HDTEX_CANCEL=1`); each outcome is checked ("ok hdtex: ...", "FAIL hdtex: ...").
With the tests' fake kit (`build/fake-kit`, `FAKE_ARKEYAN_BUILDER_FAIL=hdtextures` for a failure) or a real one. A kit that does not know the option ends after `-1-off`.
`ARKEYAN_LAUNCHER_TEST_TASKS=1` (with the fake kit as `[launcher] kit=`, scratch data, no disc) starts installs that wait, run
together, are stopped and fail beside each other, then quits during two of them; it shoots the Tasks page and the sidebar at each step
(`App::TestTasksScript`, run by `ArkeyanLauncherTest`).

`ARKEYAN_LAUNCHER_TEST_LANGUAGES=<Wii disc>` (with `ARKEYAN_LAUNCHER_TEST_DROP=<Spyro's Adventure for Wii U>`, a real kit, scratch data) records the
game as built, has a wrong file refused, adds the disc's languages, checks the lists, then removes them: `languages-1-play`, `-2-refused`, `-3-running`, `-3b-other-edition` to `-3e-page` (the Xbox 360 edition picked meanwhile, its **Edition** menu, Home, then back), `-4-added`,
`-5-play`, `-6-removed`, each outcome checked ("ok languages: ...", "FAIL languages: ...").
`ARKEYAN_LAUNCHER_TEST_UPDATE=1` with `ARKEYAN_LAUNCHER_UPDATE_URL=file://<fake latest.json>` shows the update screens (`20-` to `24-`).
`ArkeyanLauncherTest --no-disc <absolute scratch dir>` runs only the checks that need no disc image (the unit parts; `tools/ci/run.sh` runs it on
the three systems); the full run is `ArkeyanLauncherTest <disc> <scratch dir>`.
Its `ARKEYAN_LAUNCHER_TEST_RUNNING=controls` subprocess checks the live session timer, hidden window action, missing running
picker and gear, disabled STOP during a delayed clean stop, and the return to Ready, using only a windowless stand-in.
`ArkeyanLauncherTest` removes its scratch folder at the end; `ARKEYAN_LAUNCHER_TEST_KEEP=1` keeps it with its screenshots.
`ARKEYAN_LAUNCHER_TEST_INSTALL=real` runs the real kit. `private/shoot.sh <out dir> [VAR=value...]` is the wrapper used in this
repository's working copy (its own HOME, the offscreen driver).

## Game music
The visible game's main menu theme plays at the level of `[launcher] game_music_volume` (0-100, default 50,
`gamemusic::DefaultVolume`). The gain is `gamemusic::Gain`: 0.12 of full scale at 50 (`DefaultGain`), on a square
law (0.48 at 100, silent at 0). A level change ramps over at most 50 ms, so dragging the slider never clicks. A
1.5-second fade brings the theme in; selecting another game cross-fades between their themes. Home, Collection,
Settings, achievements and game settings are silent. Any install or kit download silences the launcher too.

The speaker sits at the top right over the painting, beside the achievement pill when present, using
`ui::IconButton` with Lucide's volume and mute glyphs (mute when off or at 0). It opens a small menu
(`ui::BeginMenu`, right-aligned) with the **Game music** switch, its hint, and the level's slider after "Volume". Settings > General has
the same two in its **Game music** section. Both set every game through `launcher.ini`: `[launcher] game_music`
(on by default, `0` off) and `game_music_volume`, remembered across restarts. Moving the slider while the music
is off turns it back on. Muting fades out; unmuting fades in. Starting muted is silent immediately. The
slider's keys and the D-pad step by 5. A game without a cached theme shows no speaker and no error.

PLAY fades the theme out before starting a game. The launcher waits for the audio stream to pause and
clears its queued data; there is one game session. A normal exit, STOP or crash allows the visible game's
page to fade back in, provided sound is on. Other pages stay silent. Changing page or game during a queued
launch cancels that launch.

**No music is shipped.** At disc verification the worker runs the kit's
`Arkeyan-Builder --iso <disc, copied data folder or Android package> --menu-music <cache file>`, after reading pictures. The WAV
lives in `<data>/<Game>/launcher-cache/menu_music.wav`, with a `smpl` loop. The launcher reads PCM only.
A missing kit is retried on the next disc check; an extraction failure is remembered in `menu_music.none`
per kit build identity. A later build retries without a version bump. A `menu_music.kit` stamp records the decoder generation and kit build: a later build refreshes the theme atomically, and the player reloads a changed WAV without restarting. A failed refresh retains the previous playable file. Cached music remains usable when
the disc is absent. If the kit is first acquired during installation, the next disc check extracts music.

| Game | Disc source | Result |
|---|---|---|
| Spyro's Adventure | `audio/streaming.pck`, stream `0x0C45FC64` | 44.1 kHz stereo, 62.8 s |
| Giants | `level/Title.arc`, `mu_title_main_loop.wav` | 48 kHz stereo, 54.9 s |
| Swap Force | `archives/inter_streamed_launch_bank.pak`, `INTER_Results_Screen` | 48 kHz stereo, 64.5 s |
| Trap Team | `level/title.arc`, `mu_title_main_loop.wav` | 48 kHz stereo, 52.7 s |
| Battlegrounds | `sounds/MUSIC_Streaming.pak` in its data file's `Game.iga`, `MU_TitleScreen_01.wav` | 48 kHz stereo, 96.0 s |
| Lost Islands | the `.obb` of its Android package, `MU_Title_01` | 48 kHz stereo, 91.2 s |

Swap Force's menu scene requests `INTER_Menu_Screen`; its sound-bank object points to the sample named
`INTER_Results_Screen.wav`. The menu is stereo, despite the adaptive music used elsewhere. Trap Team's
main title loop is named explicitly in its title archive. These choices follow disc data; listening
confirmation on a running game remains useful. The forge's `docs/runtime/host/game_music.md` records
the evidence and decoder details, including the correction to the old half-silent extraction.

Code: `src/launcher/game_music.{h,cpp}`. `Mixer` owns fades, equal-power cross-fades, resampling and loops.
`Player` opens one SDL stream lazily, pauses when silent, and follows `Playback` (page, running game,
install, pending launch, mute). `tests/music_test.cpp` covers these transitions, missing files, extraction,
the WAV reader and preference persistence. `ArkeyanLauncherTest --no-disc <scratch>` runs them;
`ARKEYAN_LAUNCHER_TEST_MUSIC_ONLY=1` selects them alone. Forge `ArkeyanBuilderMusicTest` checks all four discs.
All sound tests use `SDL_AUDIO_DRIVER=dummy` and disposable HOME and data paths.

## Notes
- Drag & drop ISO is supported through `SDL_EVENT_DROP_FILE`.
- Verification progress is saved to `launcher.ini`; the SSA title/icon come from the player's own XEX.
- The game catalog lives in `LauncherGameCatalog()`: every game but those the player hid.
- **Games shown** (Settings > General, one dropdown listing every game with its check, for the whole launcher, not per
  profile; the list stays open while games are ticked, its box shows "All games" or the short names shown): a hidden game is
  listed in `[launcher] hidden_games=` (`giants,racing`). `FindEnabledGame` and `LauncherGameCatalog` leave it out, so it
  leaves the sidebar, Home (its card and "last played"), LB / RB, the start-up disc checks, a disc found or dropped for
  it, Update all (`UpdateAvailable`), the desktop shortcuts, `--game`, the profile's last game and Settings > Help's
  report. Its files, saves, figures and Collection stay; the games-folder move, Uninstall and the save transfer still
  see it. The row of the last game shown and of the game running is locked on (dimmed, the reason in the setting's hint); a list hiding every game (edited by
  hand) hides none. Hiding the game shown selects `DefaultGame` (Spyro's Adventure, else the first game shown).
  A game's editions (SuperChargers' Wii U one) share its switch, listed under the first edition's id (`FirstEdition`).
- `ARKEYAN_LAUNCHER_TEST_HIDE=1` (with `ARKEYAN_LAUNCHER_SHOTS` and `ARKEYAN_LAUNCHER_RUNTIME` a stand-in game) drives the
  Games shown dropdown as a player would (`App::TestHideScript`, shots `hide-<step>-<name>`): the list opened by a tap,
  Giants hidden by a tap (the sidebar and Update all follow), the game shown hidden (the window moves to the first game
  shown), Giants shown again with the pad (the list closed: D-pad down to the dropdown, A, up to its row, A), every game
  but Trap Team hidden and its row locked, then a running game's row locked. `ARKEYAN_LAUNCHER_TEST_HIDE=restart`, on the same settings, checks the next start keeps them.
  `ArkeyanLauncherTest` runs both.
- **Switching games is in place.** Choosing the other game in the sidebar keeps the window: the pages draw that game's state
  (`App::SelectGame`). Each game the player opens has a `GameSlot` for the session: its disc and check, art and icon, install
  (progress, kit download, built game), save backups and collection page (the collection's game filter starts on that game).
  The first time a game is shown its remembered disc is checked on a worker thread (art extraction included), as at start; a
  game seen before is shown as it was left, instantly. Every slot's checks and installs are polled each frame (with that game's
  folders in place), so an install goes on while the other game is shown; closing the window asks first if any game is
  installing. The last game shown is written to `[launcher] game=` and opens at the next start. PLAY starts the shown game's
  own build (Skylanders Spyro's Adventure, Skylanders Giants...) with its settings (`PrepareGameLaunch`) beside the window ("A game running"). The settings
  pages (language, game data, reinstall) follow the shown game. Since 0.4 the game page arrives with its logo's fall and
  its own look ("Each game's look").
- `ARKEYAN_LAUNCHER_TEST_SWITCH=1` (with `ARKEYAN_LAUNCHER_SHOTS`, a `[launcher] kit=` that is the fake kit, and both games' `iso=` in
  the config) runs the switch script: SSA and Giants checked, an install of each with the fake Arkeyan-Builder (SSA shown while
  Giants builds), a switch back and forth with each state kept, and PLAY on each returning its game and build. It is run by
  `ArkeyanLauncherTest` when `ARKEYAN_LAUNCHER_TEST_GIANTS_ISO` is set.
- `ARKEYAN_LAUNCHER_TEST_SEATX=1` (with `ARKEYAN_LAUNCHER_SHOTS`, `ARKEYAN_COLLECTION`, `ARKEYAN_SAVE_DIR` on scratch paths) runs the seat X script
  (`App::TestSeatXScript`): the Collection page's four seat tiles (player 1, player 2, item, adventure) each emptied by the mouse on the X,
  by Delete and by the pad's X, checking after every try that only that seat is empty. It is run by `ArkeyanLauncherTest`.
- `ArkeyanLauncherTest` checks verification, settings (`tests/settings_test.cpp`: per-game video, the command line, the shortcut files,
  delete data and uninstall on scratch folders), font/text helpers, the disc texture decoder, the seat X and the in-place game switch
  (build it with `--target ArkeyanLauncherTest FakeArkeyanBuilder`; set `ARKEYAN_LAUNCHER_TEST_GIANTS_ISO` for the switch, and
  `ARKEYAN_LAUNCHER_TEST_SWAPFORCE_ISO` for the Swap Force disc and its pictures). A swapper in the Collection is one card
  (`docs/collection_ui.md`, "Swappers").
- `launcher: ui scale` is logged once, then only when the scale changes (a display change, Ctrl +/-/0), not at every window event.

## Room connection and tunnels

The room connects over reliable UDP, using the same port as the game. The guest sees **Trying to reach your friend's
room...** while the launcher tries every address in the code at once. After ten seconds without an answer, the help card
says the friend's router may block it: the host's room shows how to fix it.
The invite's **How to fix it** help names Radmin VPN, ZeroTier and Tailscale for players without an open port.
The router details describe UDP only. One room code holds public, home and virtual network paths; the line below
names them. Virtual networks are found automatically, with interfaces refreshed every five seconds while the room
is open. A code change asks the host to copy it again once. Details keeps **Tunnel address**, a UDP `host:port`
(name or IP); DNS runs on the `Discovery` worker and the resolved endpoint joins the same code. Its caption explains
that a tunnel such as playit.gg supplies an address and port. The launcher uses no server for the room.
See [Online co-op](online.md) for the transport and virtual network or tunnel setup.

## Battlegrounds and Lost Islands

The phone games appear after Imaginators. What one needs is called a **file**, never a disc
(`SourceText` picks between the two wordings). Its settings are one page without tabs: Display, Sound, Language, Manage. Its
Play page has no controller choice and no Online button; the portal card shows for a game the figure catalogue lists
(Battlegrounds: Player 1, the 2nd Skylander, a magic item; Lost Islands: Player 1), as does Manage's Figures button;
its three steps say "Mouse or controller". Its
logo and background come from the player's file. See [install.md](install.md#battlegrounds-and-lost-islands-android).

## Consoles, editions and versions

Every console game's page has **Edition**, with the consoles still to come greyed out ("PS3 · Coming later"):
`PlannedConsoles` in `launcher_games.cpp`, the consoles with an open issue. A console leaves that list when a kit builds
its version (a new line in the games' table, with `editionOf`). "Choose your disc" follows the edition picked there:
the system's dialog with that console's files only (`FileTypesOf`), at once except for Wii U, which asks first for a file
or a folder. A file dropped on the window still goes to its own edition, whichever is shown (`GiveSource`).
A version is shown with its console in front, `360-0.2.8`, `WiiU-0.1.0`, `Wii-0.1.0`, `Android-0.1.0`, `3DS-0.1.0` (`VersionLabel`): the
sidebar, an update's offer, Discord, two friends' versions that differ. What is stored, sent or compared stays `0.2.8`.
On Discord a Wii U edition is its game: the same name and logo, the version alone (`GameLogoUrl`, `UpdatePresence`).

**Work in the background** (an install, an update, HD textures, languages, a copy of the disc, an export; `tasks_page.cpp`):
- The sidebar has a block over the Collection on every page, **In progress**: the game, its console, the work, how far, with the bar
  (`App::DrawTasks`, `WorkingSlots`). Two rows at most, what failed first, what waits last; the heading counts them when there are
  more. What ended stays there until its game's page or the Tasks page is opened; what went well also leaves after 30 s with the
  window in front (`NewResults`). Any row opens the Tasks page. Nothing to show: no block. The game rows keep their place and
  height when it comes or goes, the list only gets shorter. On a phone, Home has one row for it over Settings and Collection.
- The **Tasks** page (`DrawTasksPage`): what runs, with its step, time left, bar and **Stop**; what waits, why, and **Cancel**; then
  **Finished**, the last 20 that ended since the launcher opened, with the time (`TaskResult`, never saved). A row opens the page
  of the work, which says more. Under them, how many installs run at once, which opens the setting.
- An end is also said by a message that names the game (`TaskEnded`). A failed install says it on its page alone when that is open.
- The launcher's button in the taskbar shows how far the work is, on average, and is red after a failure nobody saw
  (`UpdateTaskbar`; Windows, and the Linux desktops that support it).
- The game's row and its Home card show it too, also when its other edition was picked meanwhile: "Wii U · 42%" (`GameLine`), as
  does that edition's line in the **Edition** menu.
- **On a machine that is not powerful enough** for both, or with the setting on Never (docs/install.md, "Builds at once"), no game
  starts while one is built or gets its HD textures or languages, whatever the game (`PlayBlocked`): PLAY is grey on every page and
  on Home, with "Wait for the installation to finish" beside it. The other way round, such work waits until the game running is
  closed (`BuildMayStartNow`). On every machine it waits for the end of an online room, and a game never starts while its own files are
  worked on. Downloading the tools and copying a disc block nothing.
- Closing the launcher during any of it asks first (`RequestQuit`).

## The Wii U editions

Spyro's Adventure, Swap Force, Trap Team, SuperChargers and Imaginators are **one entry** each (sidebar, Home, LB / RB) for their two editions, Xbox 360 and Wii U
(`GameInfo::editionOf`). What goes by game (its colours, keys, chests, install steps) is the first edition's: `FirstEdition(id)`.
**Edition**, beside Controller on the page, switches between them; hidden while the game runs, like Controller. The page,
the settings, the build, the saves and the Toy Box are the shown edition's. An edition whose own files were never read shows the other's backdrop and logo
(`App::CachedArt`). The collection's lists of games name the shown edition only.
What the Wii U edition needs is called a **file**, as a phone game's (`SourceText`): a `.wua`, or the game's folder. Choosing it, or
its update, first asks which of the two (`DrawSourceAsk`).
Its Play page shows the version under the pickers ("Version 1.0", "Version 1.0 with update 97") with **Add the update
(optional)**, for Imaginators **Add the update (two more levels)**, or **Change the update** beside it (neither when the game's
`.wua` holds its update), which opens Manage, Game file. A region or an update no kit was made with shows "Version 1.0, never
tested" and **Ask for this version** there instead: it can be installed, and its file sent whether it works or not. There, "Update (optional)" says which one is
used, offers one found beside the game, and has Add, Change and Remove; once the version changed, **Install the game** is under
them. A game with no update to add (`HasUpdate`, Spyro's Adventure) has none of this; its version line says "In Japanese only"
(`JapaneseOnly`) with **Add languages (optional)** beside it, until a Wii disc has added some. That button opens Sound and language, whose
last section, **More languages (optional)**, asks for the disc, shows the work and removes the languages (`DrawAddedLanguages`). The settings have every tab but Online. **GamePad
screen**, in Picture, is the 3DS editions' **Bottom screen** (below), hidden by default ([settings.md](settings.md#the-wii-u-editions)). See
[install.md](install.md#spyros-adventure-wii-u).

## The 3DS editions

Spyro's Adventure, Giants, Swap Force, Trap Team and SuperChargers Racing have one, as above. What it needs is a **file**.
Its Play page is the first edition's; a file of another region or version shows "North America, never tested" and **Ask for this
version** under the pickers. The settings have four tabs (`GameTabCount`): Picture, Controls, Sound and language, Manage. There is no cheat, achievement, online
play or HD texture, and no frame rate row: the games run at 60. **Bottom screen**, in Picture, places the console's second screen: in a corner,
large with the top screen in the corner, hidden, or in its own window; then, in a corner, which one and its size ([settings.md](settings.md#the-3ds-editions)).
The keys are the console's buttons, at the same places on a pad. See [install.md](install.md#3ds-games).

## SuperChargers Racing

Racing appears after SuperChargers. It accepts Wii RVZ images and uses SuperChargers' colours with its own logo and
scenes (its races' loading screens), read from its disc by the launcher at the disc check, with no kit; before that its name is written out, and its game page keeps the drawn sky. Its settings show its Language (the console's) above Manage, without tabs; the shared portal and collection
remain available. Its image check reads the whole disc; copied data, portable exports, HD textures and Xbox runtime settings are hidden.
The source, install and runtime contracts and missing art are listed in [install.md](install.md#superchargers-racing-wii).
`ARKEYAN_LAUNCHER_TEST_GAMETABS=racing` captures Sound, Language and Manage with Disc, Saves and Repair unfolded; the pad walk includes its Play page and that tab.

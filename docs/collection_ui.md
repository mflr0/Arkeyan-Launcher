# The Collection page on the shared collection

The launcher shows the same figures as the game and the Toy Box: ArkeyanRuntime's collection library (option A of
`figures_overlap.md`, now done). **One model for both apps** (ArkeyanRuntime's `docs/runtime/host/toybox_ux.md`, the
2026-10-26 redesign): the portal's seats on top, the shelf below (every figure once, in the sort's sections), the same cards
and words, a sheet with three main actions. The look is dorydev's: the colours, fonts and widgets are untouched
(`launcher_theme.h`).

## One engine

- `src/shared/collection/` and `src/shared/figures/` (all but `figure_icons.*`) are the forge's files, copied by
  `tools/sync_collection.sh [--check] <forge>` (same file list as the forge's `tools/sync_launcher.sh`); `tools/ci/run.sh`
  runs the check when a `forge` checkout is beside this one. Change them in the forge, where the tests are, and copy them
  over. The catalogue
  (`resources/collection/catalogue.json`) is built into the executable (`cmake/embed_file.cmake`).
- `figures/figure_icons.*` is the launcher's: `IconStyle` (outline, fills, badge colours) draws the generated icons for any
  catalogue toy and variant kind; the library's own `collection/icons.*` is not used for drawing, only for
  `PortraitPath` (which disc picture a toy gets).
- **Pictures.** Every page uses the same game order, regardless of the game being viewed: the player's own picture of
  the card, the card's chosen game, then the choice for every figure (Settings > Launcher > Collection > **Figure
  pictures**: Original game, the default; Newest game; or one game whose pictures were read), then the figure's original
  game (a variant's: the game of its year), the later games, the earlier ones. A variant's own picture takes priority
  over plain art; then a family glyph, then the generated icon. `collection::PortraitPath(game, toy, variant, large)` implements
  this with `BestPicturePath` and `HalfPicturePath` through one shared selector. Icon sizes choose the same game and
  variant. A large figure view prefers artwork within that game, while an icon prefers its portrait, with artwork as
  a fallback. A plain portrait from a game earlier in the order beats a plain artwork from a later one. Trap Team's and Swap Force's portraits are rounded squares: the cards and
  the sheet cut them to a disc (`collection::RoundTile`), so every game's portrait shows round; a cut-out figure, a round
  portrait and the player's own picture stay as they are. Known figures pass their exact variant id, including
  in the seats and half chooser; a kind alone is resolved with `VariantFor` when the id is unavailable.
  Existing `<data>/<Game>/portraits/` and `portraits/artworks/` files are used as they are: no cache version change or
  re-extraction. Missing pictures are added by the normal disc check. The shared library's `game_art.md` has the full
  lookup audit and the formats.
- **Variants.** The catalogue lists every variant Spyro's Adventure, Giants and Swap Force know (Series 2, LightCore, Legendary and
  the alternate decos, with the ids Giants reads), and the later games' from public lists; ArkeyanRuntime's
  `docs/runtime/host/collection.md` ("The games' own toy tables") has the sources. Variants of kind `base` are the
  plain figure as sold with a non-zero id (named after the toy).
- **Upgrades.** `collection::Upgrades(toy, game, language, variant)` (`shared/collection/upgrades.h`) gives every
  upgrade of a toy in all six games, group by group (basic, the two paths, the Soul Gem, the Wow Pow of the figure's
  year; a SuperChargers vehicle's shield and weapon levels), with the game's own names, descriptions and prices in every
  language its disc has (English, then the disc's first language, when the launcher's is missing); the texts are read
  from the player's disc when it is checked (`<data>/<Game>/upgrades.json`, part `art::Upgrades`), else a plain list
  ("Upgrade 1"...). Which game's texts: `UpgradeTextGame`, the one in the selector when it reads the figure, else the
  newest installed game that does. ArkeyanRuntime's `docs/runtime/host/figures.md` ("Upgrades") has the bit layout.
  Every game also gives each upgrade the game's own picture (`Upgrade::icon`, read with the texts: part
  `art::UpgradeIcons`, `<data>/<Game>/portraits/upgrades/`): Swap Force and later their previews (#756), SSA, Giants and
  Trap Team their poses (#757). Which game's: the toys' picture rule
  (`collection::UpgradePicturePaths`: the chosen game, the default, the original game, then the others; Eruptor shows
  Swap Force's), looked up by `CollectionPage::UpgradePictures` every 2 s and when a picture choice changes. A creation
  crystal's tiles (`DrawCrystalUpgrades`) show its class's and its element's pictures (`collection::CrystalUpgradeIcon`);
  its class's localized mastered-upgrade names (`collection::CrystalUpgradeName`) are the tiles' hover text.
  In the Edit sheet each tile is its picture (#796): a 3:2 card as wide as its column, at most 180 points, centred, the
  bought mark on its corner, the title and price under it; a group's heading is centred over fewer than 4 tiles a line.
- **Level names for presence.** The same disc check reads all six games' localized level names into
  `<data>/<Game>/levels.json` (`art::LevelNames`, included in `art::All`). The file maps complete runtime identifiers
  to names by text language and has its own reader version stamp. Unknown or empty names are omitted, preserving
  the “In a level” fallback. See [Level names from the disc](level_names.md) for sources, schema and checks.
- Removed: `figure_file.*` and `figure_collection.*` (the old engine), replaced by `figure_tag`/`figure_crypto`/
  `figure_data` and `collection`.
- Folder: `collection::Folder()` (`%APPDATA%\Arkeyan\Collection`, `~/Library/Application Support/Arkeyan/Collection`).
  `ARKEYAN_COLLECTION` overrides it (tests, portable installs).

## Swappers (Swap Force): one card, two halves

A Swap Force swapper is two toys, a top and a bottom, each its own dump. The library links them (`Figure::partner`,
`collection::Cards`, `CardName`, `CardLevelText`, `CreateSwapper`, `Pair`, `ChangeHalf`) and the page shows the pair as
**one card** everywhere: the shelf, the seat tile, the sheet, Add a figure and the search.
- **The card**: the swapper's picture, then its name ("Doom Stone", "Magna Jet" for a top and a bottom of two different
  swappers, as the game names them: `collection::CardName`, or the label the player gave), the top's level and favorite
  star, one seat badge. A half on its own (no partner) is a card of its own. A search or a filter that lets one half
  through brings the whole card.
- **The picture** is the game's swap screen: the top's artwork joined to the bottom's at the waist, the
  same on the shelf, the seats, the sheet and Add a figure (and in the game's Toy Box). The game draws each half in place
  on one shared square frame, so each half's picture from the Swap Force disc is brought to the larger frame's size, the
  top is laid over the bottom and the result is cut to its visible pixels (`collection::SwapperPicture`, `JoinHalves`,
  shared with the game, with a unit test on synthetic images); the result is fitted into the card's square. A matched or a mixed swapper, and each version (Dark, Legendary...), has its own halves.
  When a half has no such picture (the pictures are read from the player's disc, so before the first disc check), the card
  shows the top's picture with the bottom small at its corner, as when either half has the player's own picture. Each
  individual half first uses its own half picture in the order above, then whole-figure art, then its generated icon. A bottom can use its matching top's whole-figure picture
  (Trap Team lists only tops). Whole-figure fallbacks are never joined at the waist; plain halves never replace a dedicated variant picture.
  Neither half is left empty.
- **Putting it on the portal**: a click on a seat, a drag, or the sheet's "Put on the portal" places **both halves**. The seat
  holds the top; `portal.txt` gets two lines for it, the top in the first slot of its seat and the bottom in the next.
  Every game whose seats take swappers (all of them today) gives each player seat two slots, as the game's Toy Box and an
  online session do: **Player 1: 0 and 1, Player 2: 2 and 3**, then one per other seat in order (Swap Force: Magic item
  4, Adventure 5); a figure that is not a swapper takes the first slot of its seat. Reading the file back, a bottom whose top is on the portal too is not a seat.
- **The sheet** (the top's page) shows both halves ("Top: Doom Stone · Bottom: Doom Stone"), the top's level and **Swap halves**
  (#572, `collection_swap.cpp`): a carousel, the joined picture over a row for the top and a row for the bottom, each with
  an arrow either side; up and down pick the row, left and right spin it through the 16 halves in the catalogue's order
  (the row's keys are its own while it has the focus). The next two halves either way sit small and dim beside the row,
  so the player sees which way to spin; a click goes straight to one. Beside the joined picture, what Confirm gives: the
  swapper's name and its sheet's badges (the elements, the bottom's movement by its Swap Zone name: Bounce, Climb, Dig,
  Rocket, Sneak, Speed, Spin, Teleport). Each row says how many of that half the player owns. A spin picks
  the half the carousel opened on, else a copy of the player's on its own and free, else a new one. The panel on the right
  lists both sides' exact choices: the player's copies by their own name ("Jet") with the swapper each is part of now (a
  top's level before it; a bottom has none) ("Now with Blast Jet", "On its own"), greyed with the reason when it can't be taken (in use by a game, on
  the portal, an untouched starter), then "New: <version>" for each version. Nothing is written before Confirm
  (`ApplySwap`): one half changed, the card keeps the other and takes it, and a swapper that lost it gets the old one;
  both changed, the button reads **Create swapper** and makes a new swapper, the old one whole; a swapper a half is taken
  from without getting one back keeps its other half on its own, said in a warning over the buttons. A half that has to be
  made is made then, and goes to the trash if the link is refused. A card on a seat can't be swapped ("Take it off the
  seat first"). A half on its own opens with its matching half picked. **Original bottom**, under the bottom's row, puts
  back the bottom of the top's character by the same rule as a spin; greyed when it is already the one picked.
  Reset, Back up and the favorite act on the top. Edit has a **Top / Bottom** choice (#338): Top edits the name, level,
  gold, hat, hero points, nickname and the top's upgrades; Bottom only the bottom's upgrades (the top carries the rest; a
  half on its own that is a bottom shows only its upgrades too). Each half keeps its changes while switching, and Save
  writes both.
- **Delete** (hold) sends both halves to the trash and takes the card off its seat; a half on its own deletes alone. Duplicate
  copies both halves, linked. A swapper is in use when either half is held by a running game: the whole card is read-only.
  Export and the other Manage actions work on dumps, so they carry both halves.
- **A figure that was never played** says "New: never played" and shows no "Last played" row.
- **Add a figure** lists a swapper once, by its top ("Doom Stone", 16 of them), and **Create** makes both halves, linked;
  its versions are those of the top, the bottom of the same version when it has one. **Swap halves**, beside Create,
  opens the carousel on the chosen top and version, each side a new half by default; Confirm creates what is picked
  as Create would (the name typed, the seat of the +).
- **Add a figure** keeps a toy the chosen game refuses outright (its `rejects` in the catalogue: the Nintendo figures in
  the Xbox 360 SuperChargers and Imaginators) under "Later games", with **Create** greyed out (`CanCreateFor`): such a
  figure would never show in that game's collection.

## Migration (never loses a figure)

At the first visit to the page (`CollectionPage::Open`):

1. `collection::Migrate(collection::LegacyFolder())` **copies** the old `<SSARecomp prefs>/figures` dumps into the
   collection; originals are never moved, changed or deleted, a second pass copies nothing. The game does the same at
   its start, so either side may go first.
2. The launcher's own earlier state moves once (`[collection] moved=1` in `launcher.ini` records it): favorites
   (`[collection] favourites`, file names) become `collection.json` favorites on the copies; the figures that
   started on the portal (`[portal] place`) become the next session's seats; `[portal] place` is then emptied, because
   `ARKEYAN_PORTAL_PLACE` overrides the session file at the game's start. The old keys are left in `launcher.ini` otherwise.
3. The never-played starters the game made on its own (37 of them, one per character) are not the player's: My
   Skylanders hides them (the header counts them), Manage > Tidy moves them to the trash.

## The portal at the next start

- What the game reads at start is `portal.txt` in its data folder (`ARKEYAN_SAVE_DIR` in tests, else the game's folder in
  the data root): `<slot> <path>` lines, rewritten by the game at every change. The launcher writes it with seat *i* in
  slot *i* (`WriteSeats`) and reads it back (`ReadSeats`): a figure goes to its slot's seat when it fits, else to the
  first seat that takes it (as the Toy Box does). The seats are per game (`catalogue.json` `games[].seats`):
  SuperChargers and Imaginators also have a Trap seat (a trap gives a boost in SuperChargers, gold in Imaginators), and
  their `rejects` keep the Wii-only toys off their seats: Clown Cruiser and Barrel Blaster, and their drivers Hammer
  Slam Bowser and Turbo Charge Donkey Kong (neither disc defines them). A vehicle seat never takes a racing villain's
  vehicle (Toaster Bomber and the 13 others, `villain_vehicle` in the catalogue; #256): SuperChargers crashes when one
  comes outside a race. `SeatTakes` is the library's `Seat::Takes`, so the Toy Box and the Collection agree. A player
  seat has two slots (see "Swappers"): `SeatFirstSlot` and `SlotSeat` map the seats to them, through the library's
  `collection::SeatSlot` (`src/shared/collection/seat_slots.h`), the runtime's own layout.
- **While the game runs** the seats are read-only here, with "<game> is running: use its Toy Box" and a **Toy Box window**
  button beside the game's Select (Manage has it too): the Toy Box window is this page, live, the seats changed through
  the game (`toybox_window.md`).
- **Which games**: under the title, on a row of its own, "On the portal for" and a Select ("Spyro's Adventure", as narrow
  as the longest name, with a tooltip) that lists the games that can start with prepared seats,
  those the launcher has a runtime for (`SessionFile` not empty): Spyro's Adventure, Giants (Player 1, Player 2, Item or
  adventure) and Swap Force (Player 1, Player 2, Magic item, Adventure). The page opens on the game chosen in the sidebar
  when it is one of them.
- **One row of seats, or two** (#190): compact seats (#796: a small picture, the seat's name and the figure's; the
  figure's detail, or "Real figure · on the portal", is the hover text; the seat's name turns green when the figure is on
  the real portal or in use; the X is a small badge on the picture's corner; the real portal's row under them shows only while a toy is on it).
  They share the page's width on one row
  while every seat's name fits beside its picture (measured in the launcher's language, at the window's width); else two rows, the
  players' seats first (players and vehicles), then the shared ones (item, adventure, trap), each row sharing the width
  (`launcher/ui/seat_rows.h`). Imaginators' seven seats take two; Spyro's Adventure's four take two in a narrow
  window. Only the drawing order changes: a seat keeps its index (the session file, dragging, LT / RT).
- **Placing, two steps**: click a seat (A on it, or LT / RT), it lights up and a band in the Info tint takes the bar's place:
  the info icon, "Choose a figure for Player 1 · only what Spyro's Adventure reads", a search button (it brings the bar
  back, as F3 and Y do) and Cancel; the shelf then shows only what goes there and the game reads; click a figure: it
  goes on the seat ("Player 1: Splash's"), and the choosing ends. Click the seat again, Cancel, B or Escape stops
  choosing. Dragging a card onto a seat also works; a figure already on the other seat moves (it is on one seat only).
- **An empty seat's picture** is an icon of what goes there (`SeatIcon`, #1): a person (a Skylander), a flask (a magic item,
  Giants' "Item or adventure" too), a compass (an adventure), a crystal (a trap) or a wheel (a vehicle); a seat whose figure is
  missing shows it too.
- **Its `+`** (#258), in the icon's place under the pointer: its own `ui::Hit` over the picture (after the tile's, which
  allows the overlap, like the X; tooltip "Add a figure") opens Add a figure for that seat (`OpenAdd(seat)`, `m_addSeat`); the rest of the tile still
  chooses. The figure **Create** makes there goes straight onto the seat and Add a figure closes; one the seat refuses
  (`Refusal`) stays off it, with the footer's "Put it on ..." as before. Add a figure opened any other way puts nothing
  on a seat. The pad's X on a focused empty seat does the same. The list opens on what the seat takes (#254): the Type
  Select's first row "Fits <seat>" (`m_addFits`, `SeatTakes`), chosen; "All types" and the single types below it widen
  it. Every opening resets the type: from a seat "Fits <seat>", from anywhere else All types. Check:
  `ArkeyanLauncherTest`'s `seat-add` review, the screenshot `70-add-for-trap-seat`.
- **Dragging** (#181, as the game's Toy Box): the figure's picture follows the pointer, a little transparent, at the
  size of the card or seat it left and held where it was grabbed (#851); the seats
  that would refuse it are greyed out, with the rule of the toast a drop would show (`CollectionPage::Refusal`, shared
  with `PutOn`), and the seat under the pointer is outlined. A tile dragged onto an empty seat moves there; a player onto
  a taken player seat asks "Swap players?" (`CollectionModel::SwapSeats`; in the Toy Box window the game's `swap`); onto
  any other taken seat it replaces that seat's figure, as a card does.
- **Taking off**: the X on the tile (**fixed** in #9: `SetNextItemAllowOverlap()` before the tile's button lets the X win
  where it is; `ARKEYAN_LAUNCHER_TEST_SEATX` checks all four seats by mouse, keyboard and pad), Delete or the pad's X on a
  focused tile (or Delete with the mouse over it), the tile's right-click menu ("Take it off", "Choose another", "Open its
  sheet"), or dragging the tile onto the shelf. A seat whose figure is gone shows "Missing figure" and can be emptied.
- **A tile** (a card, its picture with M round it: 72 points high; M between the tiles): the picture, then three lines: the seat's name (blue while choosing for it), the
  figure's name, its level for that game ("Level 10 (15)"); empty: a `+`, "Empty", "Choose". The X is an `IconButton`
  (`Icon::Cross`, tooltip "Take it off") at the corner.
- **Live**: figures a game holds (JSON lock of a live process) read "Playing now"; while the shown game runs a status pill
  "Spyro's Adventure is running: use its Toy Box" follows the game's Select above the seats, the seats are
  read-only and Edit, Reset, Delete are disabled for those figures (favorites and names stay editable). "Mark as not in
  use" (held) breaks a stale lock. A lock only counts as the game running when the game says it runs (its marker,
  `GameIsRunning`): a live process that merely took over the number of a game that crashed holds nothing, the seats stay
  editable, and Manage > Tidy offers "Mark as not in use · N" (held) for those locks.
- Refresh: every 1.5 s the model compares a signature of the folder (names, sizes, times of dumps, locks,
  `collection.json`, the session file) and whether each lock's process still runs; any change reloads the shelf. Both
  run on a thread of their own (`CollectionModel::PollInBackground`): the new figures are swapped in on a later frame,
  and a reading started before the page's own reload (a seat set, a figure deleted) is dropped. Writing the seats
  updates only the session file's part of the signature, so a figure another game's page added meanwhile is still
  read. The game page's portal card polls the same model: the page redraws its shelf after any reading
  (`CollectionModel::Reads`), wherever it was polled. The
  launcher window closes when the game starts (`main.cpp`), so this is seen when the launcher is opened beside a running
  game or after it.

## A real portal (no game running)

With a real portal plugged in and no game running, the seats give way to **On your portal** (#680): a tile per toy on it,
live, as the seats are drawn ("Put a figure on your portal" while it is empty). A click opens the toy's sheet; Edit, then
Save, writes to the collection's dump and then to the toy.
- **How it reads the portal:** the launcher runs itself with `--portal-toys` (`src/main.cpp`), so no game needs to be
  installed. That loop is the forge's own portal code (`lib/forge`, a pinned submodule; the contract is the forge's
  `docs/runtime/host/portal_toys.md`, built as `ArkeyanPortalToys` in `CMakeLists.txt`): it reads each toy put on whole,
  and writes the blocks that changed, each read back. `src/launcher/portal_toys_client.{h,cpp}` starts it and reads its
  lines (`App::UpdatePortalToys`): only while the Collection page or a game's page is shown (or a save it was sent has
  not ended), a portal is detected, no game or online session runs and the portal test is not running, and it is stopped
  before a game starts. It keeps the portal active, and an active wireless portal runs its battery down (#799): leaving
  the page stops it, and so do two minutes on a game's page without a touch of the launcher or a toy put on or lifted
  (the next touch starts it again). The loop deactivates the portal (`A 00`) as it ends, and a new one starts a second
  later at the soonest: a portal just let go can stay silent. One that ends by itself, or whose portal sends no status
  (`{"status":true}`) within 3 s, is started again, at most 3 times until the page is opened again or a game ends
  (`portaltoys::CheckStatus`); the seats stay then. `launcher.log` gets its `portal toys:` lines (started, first status,
  restarting, stopped and why). The screenshot and test scripts (`ARKEYAN_LAUNCHER_SHOTS`) never open a real portal,
  only the fake one (`ARKEYAN_PORTAL=fake-real`). A portal fix in the forge reaches the launcher by moving the
  `lib/forge` pin.
- **Keep a copy of real toys on** (Settings > Controls > Portal of Power): the toy is synced with its copy
  (`collection::SyncRealCopy`) and the tile is that copy's card, which stays on the shelf. A copy played since gets its
  blocks written to the toy at once; when both were played, "Which progress do you keep?" asks (`ChooseRealCopy`;
  closing it keeps the toy's; the side replaced is backed up first). Each block written is reported with
  `RealCopyWritten`, so one the toy did not confirm is sent again at the next placement.
- **Off:** the toy's image goes to a scratch dump, `<launcher data>/portal-toys/slot-<n>.sky`, deleted when it is lifted
  (`CollectionModel::portalToys`: `Find`'s, never the shelf's). Its sheet has Edit, and Reset to new for a toy with
  progress or a crystal (a made crystal is made again only from blank; its portrait goes with the reset), and no Put on the portal, Favorite or menu. Saving backs the dump up first, as every edit does.
- **Save:** the sheet says "Save writes to the toy too: keep it on the portal until it says Saved." The toast says
  "Saving to the toy...", then "Saved to the toy", or "Saved here, but not to the toy: keep it on the portal, then save
  again" when a block was refused, never confirmed, or the toy was lifted. A toy lifted while its sheet is open closes the
  sheet ("The figure was lifted off the portal").
- **Swappers, copies off:** the halves are linked in memory only (`PairHalvesBySlot`). The portal reads a swapper's
  bottom just before its top, so a top goes with the nearest free bottom read before it: Wash Zone then Blast Buckler stay
  as built. A link holds while both halves stay on the portal.
- **While a game runs** nothing here edits a figure the game has on its portal: close the game first. The game's Toy Box
  says so on a real toy's seat.
- An unreadable toy (a block that never answers) shows "Can't read this figure · Lift it, then put it back".
- Code: `src/launcher/ui/collection_toys.cpp` (sync, writes, the question), `CollectionPage::DrawPortalToys`.
  Check: `ArkeyanLauncherTest`'s `PortalToysChecks` (the lines, and a session with the test binary as a fake runtime).

## The screens

- **Header** (phase B, on the component library; `docs/launcher_ui.md`): the title "Collection" with the real portal's
  state ("Portal: not detected") beside it (the Toy Box window: its link to the game), `+ Add a figure` (Primary) and
  **Manage** (a Secondary button with a chevron, its menu right-aligned under it: Trash, Backups, Import and export,
  Unknown toys, Tidy the starters: Manage on that tab; Show the collection folder). Under the title, a Caption: "14
  figures · 3 favorites". M below: "On the portal for [Spyro's Adventure]" (the game the seats are for), S below it the
  seats, then the bar.
- **The seats** (above).
- **The bar** (2026-10-27, the Toy Box's too, same words and order; `docs/runtime/host/toybox_ux.md` of the game's repo
  holds the design): the **search field** first and wide ("Search 20 figures"), then one **Sort and filter**
  button (its tooltip) that says the sort and how many filters are on ("Sort: Element (2)"), as wide as its longest text.
  It opens a small panel: **Sort by** (a Select), a divider, **Show only** over three Selects, **Element** (a swapper under either half's), **Works in**
  (the toys a game reads: Giants reads every Spyro's Adventure toy, Spyro's Adventure no Giants toy) and **Type** (the
  types the collection has), then **Clear all** (a quiet Ghost link at the right; it keeps the sort). Works in starts on the shown game: the shelf hides
  what it can't take; All games shows those too, dimmed, to manage them. Last, **Select** (issue #187): select mode,
  below.
  Under the bar, only when something is on, the **tags**: one filter Chip per filter (a check; a click turns it off), **Clear
  all**, and the count at the right ("12 figures", "1 figure"; French "12 figurines"). Nothing matches: an EmptyState "No figure
  matches" with "Clear search and filters"; an empty collection: an EmptyState with "Add a figure" and, under it, "Create the <game> starter pack" (the game chosen: its starter pack's figures).
- **The starter pack's banner**, between the seats and the search: while the player has figures but no character that
  first came with the game chosen (`collection::OffersStarterPack`: a Giant is none for Swap Force; nor a trap, an item,
  a vehicle, a sidekick in Giants), a card says "No Swap Force Skylanders yet", what the box holds, and has **Create
  starter pack**. Not with a real portal plugged in, nor while choosing for a seat. It makes only what is missing
  (`collection::CreateStarterPack`; each game's box is the catalogue's `starter`) and leaves the portal as it is, then a
  toast: "The starter pack is in your collection".
- **The smart search** (`collection::SearchMatches`, shared with the game): the words all have to match; a name
  (label, nickname, toy, version, file), an element ("fire", "feu"), a game ("giants", "swap force"), a type ("item",
  "objet", "adventure", "mini", "swapper"), a version ("legendary", "lightcore"), "level 10" / "niveau 10"; case and
  accents do not matter, English and French both always work, and one typo is tolerated in a word of 5 letters or more
  ("giatns"). A swapper is found by either half and stays one card.
- **Sort** (`ShelfFilter::sort`, `CollectionPage::ChangeSort`): Game (the default), Recent, Element, Category, Name,
  Level (highest first), Favorites, Custom. Saved for the launcher alone, with each profile's collection
  (`collection::GetSort("launcher")`; the Toy Box has its own).
- **Custom** (`collection::MoveBefore`, `CollectionPage::MoveCard`): the player's own order, one order for the launcher
  and the Toy Box (`"order"` in each figure's `collection.json` entry); the cards without a place (new figures, imports)
  last, in the Recent order. In Custom a card dragged onto another goes just before it (the gaps count as the card);
  dropped off the cards, last. The sheet's **More > Move** (any sort: it switches to Custom) picks the card up for the
  pad and keyboard: the arrows move the focus, which shows the carried card's picture, A puts it before the focused
  card, B cancels.
- **The shelf** (`CollectionModel::Shelf`, `collection::Shelf`): every figure once. Game, Element and Category cut it
  into titled sections (`ui::SectionHeader`: the title and the count; none foldable, none empty); the other sorts are one
  shelf, untitled. Game: newest to oldest; with a game in Works in (or "fits the game") that game's section first, a
  re-release with the game it came out with. Element: the menus' order, then the toys without one, by family. Category: Skylanders (Giants, swappers,
  Trap Masters, SuperChargers, Senseis included), Minis, Creation Crystals, Traps, Vehicles, Magic Items, Adventure
  Packs, Trophies, Villains. In a section, and in Recent: favorites first, then the ones that game took (newest first),
  then by element. "Unknown toys" follow.
  Figures the selected game cannot read stay in their usual places and sections for every sort, greyed, with "Not for Trap
  Team" in place of the level line ("Not for this game" where the card is too narrow; the tooltip names the game). Clicking one shows the existing incompatibility toast and leaves the seats unchanged;
  right click still opens its sheet. The saved `fold_foreign` setting has no effect on this shelf.
  The untouched starters the game made on its own
  are left out (Manage > Tidy). A card: the picture, the name (the label, else the toy's name with the game's nickname:
  "Gill Grunt (Splash)"; the version is in it; round its picture, as round a seat's, a ring behind a cut-out figure (a head or horns past the circle stay over it), over a picture that fills the circle's edge (`collection::FillsEdge`, `DrawIcon`), in the colour of the
  game the toy came with (`Catalogue::BaseColor`, from `Catalogue::Origin`: Spyro's Adventure green, Giants
  orange, Swap Force blue, Trap Team red, SuperChargers engine grey, Imaginators gold; on every toy, items,
  traps, vehicles and crystals too, a swapper's top's; none on a swapper's two halves joined from Swap Force's disc, so a swapper shown by its top's portrait
  (Swap Force not read, another game's picture chosen) has it); a made creation crystal puts its creation first, "Zapper (Air Angel
  Crystal)", `collection::CreationName`, and sorts by it; its picture is the game's portrait of the creation once the game made
  one, `collection::CreationPicturePath`), the level line for the portal's game with the type's title first
  ("Giant · Level 15", `collection::LevelText`; each piece translated), under it the figure's gold ("1,200 gold",
  `GoldLabel`: a readable Skylander's, mini's or made crystal's, any game; a swapper's is its top's), the element icon left of the name (a disc in the
  element's colour until a disc gives the icons, `collection::ElementIconPath`; a swapper whose halves differ splits it
  from top right to bottom left, the top's element above, the bottom's below) and the type icon right of it when there
  is one (a swapper's bottom movement, a Giant, a Trap Master, a Sensei's or a made crystal's class: `TypeIconPath`,
  `ClassIconPath`), the group centred and the name cut with "..." to the room the icons leave (`name_row.h`), and top right P1/P2/"On" for the seats, then the star, with a "Toy" badge left of it on a real toy's
  copy (`Figure::realCopy`, Settings > Controls > Portal of Power > Keep a copy of real toys); its sheet says that changes
  made here go to the toy the next time it is placed. The Toy Box draws the same card.
- **The sheet** (a click on a card when no seat is being chosen, right click, X, F2): the picture with its badges
  (`SheetBadges`, `ui::MarkBadge`), each an icon then its word on a tint of its colour: the version (its drawn mark,
  `collection::VariantKindMark`), the element ("Fire / Water" for a swapper whose halves differ, `CardElementName`: one
  badge cut diagonally as the card's corner; Kaos: his own icon and name) with the disc's icon (a dot in its colour
  without one), and the type (the disc's type icon when it has one, on grey; a swapper: the bottom's movement, its icon and
  its Swap Zone name ("Speed"); magic items, adventure packs and trophies: their family's mark in its colour), in a Modal (Large, titled with the figure's name, the cross at the top right; B and Escape close it); the toy's
  name when the title is a label, then its version and the game it came with ("Series · Giants", when the catalogue knows
  them), where it sits (a status pill "On Player 1 at the next start of Spyro's Adventure", "Not on the portal") or which
  game holds it (a warning pill); **three actions** in a row: **Put on the portal** (Primary, the sheet's one, with a chevron; a menu of the seats: "(replaces
  Bash)", a check on its own seat, disabled where it doesn't fit; Take it off), **Edit**, **Favorite** (a star), and a
  "More actions" icon: On the wheel, Move (the Custom sort), Duplicate, Back up now, Restore a backup... (opens Manage > Backups on this figure),
  Show in folder, then Reset to new... and Delete... (red menu rows: a danger dialog asks first, the focus on Cancel;
  backed up first; Delete goes to the trash; Reset to new is there for a figure with progress or a creation crystal, which
  goes back to blank, its factory signature kept, and is written to the toy at once when it is a real one on the portal); "Level 10 (15)" with "1,000 XP to level 11" at its right, a ProgressBar to
  the next level, then one Caption: the experience, gold, play time and where and when it was last played
  (`ui::FormatWhen`; a figure with no level keeps a "Last played" row); **Details** (a Ghost button with a chevron; open by default in a window 800 points high or
  more): nickname, hero points, **Hats** (the hat each game that takes the figure shows, by name: "Giants:
  Pirate Hat", one line per hat, "All games: ..." when every one shows the same, each line with the hat's icon when an installed game's disc has it: Swap
  Force's up to 154, SuperChargers' all, read with the disc's other pictures when the launcher checks it (`art::Hats`, `art::HatFolder`), or by the kit's builder; `HatLines`, `collection::HatIconPath`), the games it plays in, the toy in words
  ("Skylanders · Series"; its name, type and variant ids in the tooltip), an Imaginators toy's **Signature** ("factory", or
  "none (a real game would refuse it)" for one made here; `SignatureLabel`), file and origin, backups ("3 · last: Today
  09:12"); then **Upgrades** (`DrawUpgradeList`, `SheetUpgrades`): one list per group under its title (the game's word
  when the disc has one), each upgrade's picture when the disc has one (`DrawUpgradePicture`), its name after a read-only
  box, checked when it is bought, and its description under it, only the chosen path's once a path is chosen, no prices.
  A swapper or a half on its own adds "Swap halves"; a figure held by a game, the Danger hold button "Mark as not in use".
- **Edit** (a view of the same Modal, titled "Edit", Cancel and Save bottom right; B goes back to the sheet): one column of
  settings rows (`ui::BeginSettings`: label and hint left, the control right), the name in the lists ("Name in the lists"; empty: the toy's name) and, for a figure that keeps them, the level in
  the portal's game (Spyro's Adventure 1-10 on its own part of the experience, so a figure Giants took to 15 keeps those
  levels; Giants 1-15 on the first two parts of the experience; Swap Force 1-20, the game's own table), experience, the **hat picker** of the portal's game (Giants and later: that game's
  hats by name, each with its icon as on the sheet, a Select; the hat is given as that game gives one, `figures::SetHatFor`: its hint "As Giants gives one"), gold, hero points (text fields that take digits), Heroic challenges (a Slider, 0 to 32: that many done, the first ones,
  as the Toy Box sets them; only for a toy Spyro's Adventure or Giants reads, the games that have them), the nickname the game shows (16 characters at most).
  Save re-reads the figure and writes only the fields changed (a game may have played it meanwhile); a name alone
  writes no stats (and makes no backup).
- **A creation crystal** (#711, Imaginators): its Edit has two tabs, **Stats** and **Advanced** (`ui::Segmented`, as a
  swapper's Top / Bottom). Stats is a Skylander's Edit (`CollectionPage::DrawCrystalStats`): the name in the lists, the
  creation's name (31 letters, in capitals as the game writes them), the level (1 to 80, the game's table), experience,
  gold, then the Upgrades (`DrawCrystalUpgrades`: its count, All and None, then elemental attack, primary attack,
  specialist attack and Soul Gem, `figures::CrystalUpgradeGroups`). Each kind of attack shows its attacks by the disc's
  names (`collection::CrystalAttackPart`, `PartName`): the tile picked is the creation's attack of that kind (the same
  power as in Advanced, `collection::SetCrystalAttack`), and **Mastered** under the row buys its mastered upgrade
  (`collection::SetCrystalMastered`). Each attack keeps its own mastered bit, at its place in the class's tree
  (`collection::CrystalMasteredBit`: the specialist attacks are ordered their own way in each class); a mastered attack
  not picked keeps its check mark. The specialist unlock (bit 10, no price or picture) is not shown: mastering a
  specialist attack sets it, and nothing here clears it. Advanced has the class, the element (a crystal
  made here only: Save writes a new tag of that element, `collection::ReplaceDump`) and the 74 parts by the game's names:
  a list of the disc's names (`collection::PartName`) for a named part, a slider for a shape or a colour; the class has its
  icons and the help line "Sizes look different in each class" (the game scales each class with its own animations,
  so the same six size sliders give another shape), and the powers are the class's own (`figures::CrystalParamValues`). Each tab opens at its top.
  A blank crystal opens on Advanced ("Make its creation in Advanced first" on Stats); Save on the Advanced tab writes its
  first creation, else nothing. Save writes only when a crystal field changed (`collection::WriteCrystal`).
- **A trap's villain** (#906): Edit lists **None**, then the villains of the trap's element. None, once saved, empties the
  trap: every villain it holds and their evolutions, a backup first (`collection::SetTrapVillain` with 0). When the trap
  holds villains the sheet does not show (`collection::HoldsHiddenVillains`), Save asks first and says that they go too.
- **A racing trophy's villains** (#256, SuperChargers' Sky, Land and Sea Trophies): the sheet's "Captured" row names the
  villains the trophy holds ("None yet"), and its Edit has one switch per villain it can capture (the catalogue's
  `racing_villains`, four each), "Captured: it races in Racing"; Save writes them (`collection::SetTrophyVillains`). In
  the game, Racing's driver select offers a captured villain with its own vehicle; the Kaos Trophy brings Kaos with no
  switch. The racing villains and their vehicles are no toys: Add a figure never offers them and the shelf never shows a
  dump of one (`Toy::FromTrophy`, the library's `List`). Check: `ArkeyanLauncherTest`'s `trophy` review, the screenshots
  `73-trophy-sheet` and `74-trophy-edit`.
- **A vehicle's gearbits and garage upgrades** (#669, SuperChargers): once the game used the vehicle
  (`collection::EditsVehicle`), the sheet has a "Gearbits" row and its upgrades (the shield's and the weapon's five
  levels), and its Edit a Gearbits field (0 to 65,535) and the two gauges, ticking a level ticks the ones below; Save
  writes them as a character's stats, the vehicle's own bytes kept. A vehicle never driven has only its name in Edit,
  with "Drive it once in the game to edit its gearbits and upgrades." (the game writes the fields beside the gearbits
  on its first use). Its mods are not mapped. Check: `ArkeyanLauncherTest`'s `vehicle` review.
- **The gold bank** (#726): under Gold in a Skylander's Edit, a "Gold bank" row ("600 gold, kept in this collection, not
  on the toys"), an Amount field, Deposit and Withdraw. They act at once, not on Save (`collection::DepositGold`,
  `WithdrawGold`; the balance is `"bank"` in `collection.json`), each greyed when the amount is out of range: at most the
  figure's saved gold in, at most the bank's and up to 65,000 on the figure out. A toy on the real portal is then written
  as Save writes it. Only for the collection's own figures with progress (not a room's folder, not a portal toy without
  a copy); the Collection header adds "· 600 gold in the bank" when it holds some. Check: `ArkeyanLauncherTest`'s
  collection checks (`bankGold`).
- **Add a figure** (a Modal, Large): a game Select (the six games, by name), a SearchField ("Search toys"), a **Type** Select (as the bar's, led by
  "Fits <seat>" when opened from a seat's `+`). The search is the shelf's smart search (`collection::SearchMatches`,
  `AddSearchHit`) on each toy as a new figure, a swapper with its bottom, then on each of its versions: a name, an
  element, a game, a type or a version, in English or French, one typo; a level word finds nothing (a toy to make has no
  level), and a word only a version has picks that version. Under the bar, a Chip per element of the game's
  characters (the Type menu already picks the other kinds), wrapped onto as many rows as it needs; a chip scrolls the grid
  to its element's section. One wide
  card per character, as the Toy Box's: the element and type icons in a column, the picture, the name with the versions'
  "+3" badge, then "Trap Master · owned x2" ("not owned", "owned"). A name cut with "..." there or in the versions' rows shows whole in a bubble (#1). The toys the game reads first, under "Works in <game>",
  in the Toy Box's sections (each element, Kaos, then Minis, Traps, Vehicles, Creation Crystals, Magic Items, Adventure
  Packs, Trophies), then a last "Show all figures" button that adds "Later games" in one section (until the dialog closes), each card labelled "needs Giants" in place of the owned line until that
  game is installed, then with the owned line as above (a SectionHeader each, with its count). Every category keeps the full "needs <game>" label; the grid's minimum card width
  fits the longest requirement in the current language. The side Card starts with the toy's picture, its name and
  "Fire · Giant". A side Card lists the versions as ListRows (the picture in `image`, "owned x2" as `trailing`)
  (the plain toy under its own name, then the variants the chosen game tells apart and the same-tag editions: a variant the game plays
  as the plain toy is not a row, `Catalogue::Read`); the plain toy makes the figure under the id the toy is sold with, and the
  toy's own entry in the catalogue (its `base` kind) is never a second row; the footer holds the optional name, "Put it on Player 1" after a Create, and Close then "+ Create <name>" at the right (the dialog stays open after a Create, to make another). A toy with
  versions has a "+3" badge on its card; the panel's list is titled "Versions", each row with its picture (the toy's own when
  it has none), its kind (an unknown kind from a newer `catalogue.json` shows as "Other") and the game it came with
  ("Series · Giants", `Catalogue::Origin`; a same-tag edition, the toy's own game); the search also matches
  the versions' names ("polar" finds Whirlwind, with Polar Whirlwind chosen).
  The picture of the sheet and of each version row is `collection::BestPicturePath` (the variant's own artwork when the
  game has one; Giants: 99, about 1000x960; Swap Force's is its collection icon, 192 px), fitted into its box by `CollectionPage::DrawPicture`; the shelf's cards
  keep the round portraits. Shot `41-giants-variant-sheet` shows a Series 2 Eruptor.
- **Chevrons** are drawn, never typed: a Button's `trailing` icon (`ui::Icon::ChevronDown` / `ChevronUp`: Details, Put on the
  portal, Manage, Filters) and the Selects' own.
- **Upgrades in Edit**: `DrawUpgradeEditor` shows tiles grouped as a basic row, two path columns, Soul Gem and Wow Pow.
  Each tile shows the upgrade's picture when available, name, price and bought state; its description appears on focus
  or hover. The other path is dimmed where the game keeps only one, but can still be selected. Creation crystals group
  their tiles by attack; a vehicle has two sliders, shield and weapon, each 0 to 5 (one bit a level), titled
  and hinted with the level's text from SuperChargers' disc (each vehicle's archive in the manifest's `"archives"`),
  then its Mods (`DrawVehicleMods`): four Performance, four Specialty and four Horns, with the disc's names (the
  manifest's `"mods"`: the collectible trackers' titles) and pictures (each vehicle's `<archive>_blueprints` file). A
  tile's click fits the mod, its Unlocked checkbox owns it (always on for the fitted one); All unlocks all twelve, None
  keeps only the fitted ones (`figures::VehicleModsOwned`,
  `VehicleModFitted`: 0x14, 0x4E-0x4F and the extra area's +0x03 and +0x06).
  All / None and the editing rules remain the same as the Toy Box (`collection::ToggleUpgrade`); the Edit fields scroll above the Save row. The
  count ("3 of 8", `collection::MostUpgrades`) is out of what can be bought at once: one path's, both where the game keeps
  them. Without the disc's texts the plain list keeps the toy's layout: a Skylander's 4 basic, 3 per path and the Soul
  Gem; a swapper half's 3 basic, 2 per path and the Soul Gem (#338). Save
  writes `upgrades`, the Wow Pow (`wowPow`, the extra area's +0x06 bit 0) and the other path's (`otherPathUpgrades`,
  +0x06 bits 1-3) only when they changed (`MergeEditedStats`; the editors work on `collection::EditorBits`). The sheet shows a name once, and "Never" under Last played for a figure no game has written.
- **Texts** (2026-10-26): one short sentence per help line, no path or file name in running text, no help when the
  label is clear, errors as what happened then what to do. The intro of Add a figure, the Edit sheet's backup note,
  the empty-state bodies and the portal selector's tooltip were removed; the rules are in `launcher_ui.md`, "Writing".
- **Manage** (a Modal with `ui::Tabs`; the counts in the tab names): Trash (a settings row per figure: its portrait (#1), its **name** (both read
  from the dump, not the file name), when and why, Put back and Delete for good (Danger, held); 30 days), Backups (a
  ListRow per figure with its count, opening its copies: when, level and gold, Restore (Danger, held)), Import and export
  (files, a folder, drop files or a folder on the window; export everything; show in folder), Unknown toys (name one:
  `catalogue.json` of the collection, applied at the next start), Tidy (the starters, but those on a seat; Danger, held).
  The dialog opens with the focus on the tab it opens on (Manage > Backups from the sheet: the Backups tab, not the first one),
  and LT / RT move the focus with the selection when it is on a tab. A figure's copies, opened, are scrolled under its row so their
  Restore buttons show. A card's tip ("Select: sheet · drag to a seat") is for the pointer: it is not drawn while the pad moves the
  focus (`NavVisible`; the pad walk's `25-collection` checks it).
  Import adds a dump whose serial a dump already there has (a played copy and an older copy are one toy: only one can sit
  on a portal) and says so in the toast; byte-identical dumps are skipped, files over 1 MB and non-files are refused, and
  a copy is written whole or not at all. Export never overwrites: a file of the same bytes counts as done, another takes
  " (2)". Backups belong to the figure: Rename moves them, Delete takes them to the trash with it (`trash/<id>.backups`),
  Put back and Delete for good follow, a backup of another serial or type is not listed and Restore refuses it; backups
  within one second sort by their number. Restore, Reset, Edit and Import write a new file and rename it over the old.
  Names are kept to 200 bytes without reserved Windows names or a trailing dot; a label is trimmed, without control
  characters, 64 bytes at most; a nickname takes well-formed UTF-8 only, without control characters.
- **Figure picture** (a Ghost button under the sheet's picture, its menu): **Default (<the choice for every figure>)**,
  each game with a picture of that card (`PictureGames`), **Choose a picture...** (a PNG or JPEG file; kept square, 512
  px at most, in the collection's `pictures/` folder so it travels with the figures), **Remove my picture** when it has
  one. Per card (toy and version: Spyro and Dark Spyro apart); a swapper's sheet lists both halves, each under its name.
  A change shows at once on every page and in a running game's Toy Box (`PictureGeneration`: the pictures are read
  again). The screenshot test's `69-picture-menu` shows the menu open.
- **Pictures**: `collection::PortraitPath` (the variant picture in the order above, then plain art, then the toy's family
  picture from a disc: SSA's potion, compass and paw icons), else `figures::GenerateIcon` (a shape, the element's colour, the
  variant's badge, initials for characters, and the Toy Box's mark for items, packs and sidekicks:
  `collection::KindGlyph`). Never an empty square.
- **Select mode** (issue #187; `CollectionPage::StartSelecting`, `CollectionModel::DeleteCards` / `ResetCards`): opened
  by the bar's **Select**, the pad's X on a card, or a Ctrl-click (Cmd-click on a Mac) on a card, which it ticks. A click
  or A ticks or unticks a card (a swapper is one card), Shift-click ticks the range from the last one in the shelf's order,
  **Select all** (Ctrl+A) every card the search and the filters show. Picks a later search or filter hides stay picked:
  the bar under the shelf says so ("Picked: 7 (2 hidden)"), then Select all; Reset to new..., Delete..., Done on the
  right. No sheet, drag or favorite star meanwhile; the star's corner holds the tick. One danger question for the batch
  (the focus on Cancel), with how many sit on the portal for the next start: Delete empties their spots, as a single
  delete does. A figure a game uses, or one with nothing to reset, is skipped; one toast says how many changed and how
  many were skipped and why. The mode ends after the action, with Done, X, B or Escape (before anything else B does), or
  when a seat is chosen for.
- **Gamepad** (`docs/launcher_ui.md`, "Navigation model"): the d-pad moves in reading order (the seats, the bar, the
  tags, the shelf), A chooses (a seat: choose for it; a card: put it on the seat being chosen for, else its sheet), B goes back
  (closes the overlay one step, leaves select mode, stops choosing, clears the search; then to Home), X on a card starts
  select mode (Done in it; the sheet while choosing for a seat, and F2 on the keyboard; on a seat with a figure: takes it
  off; on an empty seat: Add a figure for it), Y the search, LT / RT choose for the previous/next seat, LB / RB the main page before and after. Cards scrolled out of view aren't drawn; Manage and
  the sheet read the trash and the backups once per change of the collection. While a pad is in use a **PadLegend** closes the
  page (LB RB Pages, X Take it off, Add a figure, Select or Figure sheet, Y Search, LT RT Other seat, A Select, B Back;
  in select mode X Done, A Tick, B Leave), and a card's tooltip shows under the pointer only.
  Settings pages (the launcher's and each game's) end with a PadLegend (A Select, B Back) under their scrolling column, and
  every dialog (`ui::EndModal`) with one (A Select, B Close).

## Files

`collection_page.{h,cpp}` (page, seats, bar, shelf), `collection_figure.cpp` (the overlay's Modal and its footer, the sheet, Edit),
`collection_add.cpp`, `collection_manage.cpp` (Manage, test seed and screens), `collection_model.{h,cpp}` (no UI: seats,
`ShelfFilter` and `Shelf`, signature polling, settings move, naming unknown toys). `launcher_app.h` only holds a
`CollectionPage` and makes it a friend; `launcher_ui.cpp` calls `Draw`, `Drop`, `ClearIcons` and the test hooks.

## Checks

- `ArkeyanLauncherTest` (`SweepChecks`, issue #9): backups that follow Rename, Delete, Put back and Delete for good, Restore of
  another figure's backup refused, backup order within a second, Restore, Reset and stats replacing the file (a second name
  for the old one keeps the old bytes), Import size limit and a write that dies half-way, same-serial Import, Export that
  never overwrites, nickname and label rules, names (reserved, long, case-only), Tidy keeping the seated starter, and sixteen
  processes taking one lock (exactly one wins). `CollectionChecks` adds the lock of a live process that is not the game.
- `ArkeyanLauncherTest` (`StarterPackChecks`, issue #247): each game's pack is its own box; the banner's rule (an empty
  collection, another game's figure, a real portal, choosing for a seat, a character of the game).
- `ArkeyanLauncherTest` (`CollectionChecks`): library, migration (originals intact, second pass copies none), stats,
  backups, restore, reset, duplicate, trash, import dedupe, JSON locks (live, stale), seats and `portal.txt`, live
  refresh, settings move, unknown toy naming, icons for every catalogue toy (and the family's mark on items and packs),
  **the shelf** (every figure once, none left out, favorites first; choosing for the Magic item seat shows only the
  item; for a player seat only characters; the Element, Game and search filters, the smart search in both languages with a typo and a level, the sort;
  six games mixed on one shelf, incompatible figures in every sort, per-game Recent dates, both saved `fold_foreign`
  values, changing games, and refusing an incompatible seat without changing `portal.txt`), the card's level ("Level 10"), and
  that Giants and Swap Force can be prepared but not the games without a runtime, **the swapper cards** (a swapper once on the
  shelf whichever half a search or a filter matches, one seat and two lines of `portal.txt` for it, a bottom first in the
  file still one seat, Change the bottom, the carousel's Confirm (`ApplySwap`: one half new, one taken from another
  swapper, both changed, both new, a refused link leaving nothing behind), Delete and Undelete of both halves, a lone half deleted alone), **select
  mode's batches** (a swapper by either half and its seat emptied, a figure in use and an item with nothing to reset
  skipped and counted). Seat X: 12 of 12. Everything runs in a scratch
  folder (`ARKEYAN_COLLECTION`, `ARKEYAN_SAVE_DIR`, `ARKEYAN_MIGRATE_FROM` set by the test).
- Screenshots: `ARKEYAN_LAUNCHER_TEST_COLLECTION=1` with `ARKEYAN_LAUNCHER_SHOTS=<dir>` seeds a scratch `ARKEYAN_COLLECTION` (it
  refuses without it) and writes `20-collection` to `61-focus-seat`: the shelf, choosing for Player 1 and for the Magic
  item, the Water filter, the sheet, its Details, the delete dialog, Edit, Add a figure (a later game), Manage (trash,
  backups), the live portal (`ARKEYAN_LAUNCHER_TEST_FAKE_LOCKS=1`), after a delete, Giants' portal, a level-15 Eruptor with its
  Details (the Hats row) and its Edit with the hat picker, Add a LightCore, a search with no match, a seat nothing goes on, Swap Force's portal with a
  swapper on Player 1, the swapper's sheet, Swap halves (its bottom spun to Blast Zone's), choosing for Player 1, and a Giants toy's versions (the plain toy, then the versions Giants tells apart, no
  second row with the toy's own name), then the smart search (an element, a level, a typo: `47-` to `49-`), the Filters panel
  (`50-`), the tags with a count (`51-`) and a sort (`52-`), the menus open (`57-` Manage's, `58-` the sheet's, `59-` Put on the portal) and the
  focus ring on a card and on a seat (`60-`, `61-`), a Trap Team trap's sheet and its Edit (`62-`, `63-`: the villain list and the Evolved switch; `81-trap-empty`: the question before None empties a trap that holds villains the sheet does not show), then `collection-bottom` with the shelf scrolled to its end and the space under its last row visible. `ARKEYAN_LAUNCHER_TEST_COLLECTION=pad` shows the page as a pad player sees it (the legend). With `ARKEYAN_LAUNCHER_TEST_SWAPPERS=1` the collection also holds all
  16 swappers matched and four mixed ones, and `53-all-swappers` (Swap Force's swapper cards; use `ARKEYAN_LAUNCHER_TEST_SIZE=1700x1500`
  to see them all), `54-mixed-swapper-sheet` and `55-add-swapper-versions` are written. Set `ARKEYAN_DATA`
  to a folder holding the discs' cached pictures to see them (else the drawn icons). `64-trapteam-greyed` shows figures
  from several games with Trap Team selected, sorted by name, Works in on All games: the ones Trap Team can't read greyed.
  `71-select-mode` shows select mode with every card picked and some hidden by a filter, `72-select-delete` its question.
  `73-trophy-sheet` is a Sky Trophy's sheet with the villains it captured, `74-trophy-edit` its Edit. `75-sheet-upgrades`
  and `76-edit-upgrades` show Gill Grunt's upgrades in Giants (the end of the sheet's Details, then of Edit), from a
  scratch `ARKEYAN_DATA` holding Giants' `upgrades.json` when it has one. `77-swapper-edit-bottom` is Doom Stone's Edit
  on Bottom (#338). `78-legendary-sheet`, `79-item-sheet` and `80-kaos-sheet` show the sheet's badges (#378).
- `ArkeyanLauncherTest`'s `select` review (issue #187): the bar's Select, a tick and an untick, a Shift range, Select all
  keeping a pick the search hides, one question deleting every pick and emptying its seat, the pad's X on a card and B.
- End to end with the real game: seats prepared by the launcher, the game started with the same
  `ARKEYAN_COLLECTION`/`ARKEYAN_SAVE_DIR`, no `ARKEYAN_PORTAL_PLACE`: its log says which figures it took and the launcher shows the
  locks while it runs and the stats after.

## Not done

- Player 2 is a seat in the launcher; the game has no second pad yet ("needs a 2nd controller" in its Toy Box).
- Names for figures are typed with the keyboard; no on-screen keyboard (the Toy Box has one for the TV).
- Real-portal copies ("Save a copy") are a Toy Box action; the launcher shows them as `origin: portal` figures.
- The launcher quits when the game starts, so live refresh is for a launcher opened next to a running game.
- The Toy Box's wheel pins (`GetWheel`) and pad glyph hints are not drawn in the launcher.
- The View menu is gone (2026-10-26): `collection::GetView`/`SetView` (`views.<game>.launcher` in `collection.json`) are
  no longer read.

## Deleting a figure (issue #13)

What was wrong:
- The Delete button returned from the figure sheet between `BeginDisabled` and `EndDisabled`. The disabled state leaked
  into the rest of the frame: the page went grey and the launcher stayed unusable.
- A hold button fired again every second while the mouse stayed down, so a refused action repeated its toast.
- `collection::Delete` moved the dump first and ignored the index write. When `collection.json` did not load (the S-03
  guard refuses writes), the file sat in `trash/` with no entry: it was lost to Manage > Trash.

Now: the index is written first and the move undone if it fails, so a refusal changes nothing and comes back as one
toast with its reason. A hold button acts once per press. After a delete the page returns to the shelf, the focus on the
next figure (`CollectionPage::DeleteFigure`, `CollectionModel::Delete`). Tested by `CollectionChecks` and screenshots
`26-figure-delete` (the danger dialog) and `33-after-delete`.

## What a game makes of a figure; the wheel (2026-10-28)
The collection keeps every figure; the library (`src/shared/collection/`, synced) tells what each game reads
(`Catalogue::Read`, `VersionsFor`: the table is in the game's repo, `docs/runtime/host/collection.md` "What each game reads"). The sheet adds a
row "In Giants: plays as Series 2 Eruptor" when the chosen game does not tell the figure's variant apart. The sheet's `...` menu has
**On the wheel: <game>** (a checked row) for each game with a runtime that reads the figure (a toggle, `SetOnWheel`): the figure goes on the wheel of
every player seat of that game (the in-game quick swap wheel, hold Tab or View) and a fact row lists the games. Stored in `collection.json`
(`views.<game>.wheel`, `wheel_skipped`). The screenshot test's `46-` is now `46-add-versions`.

## Picture lookup audit and verification

| Surface | Shared path |
|---|---|
| Collection cards and seats, bottom inset, half chooser, Add a figure | `CollectionPage::Icon` / `DrawIcon` → `PortraitPath`, then `figures::GenerateIcon` |
| Game-page portal panel, figure sheet and version rows | `DrawPicture` → `BestPicturePath`, then `DrawIcon` |
| Swappers on cards, seats, sheets and Add a figure | `DrawSwapper` → `SwapperPicture`; incomplete art → individual top and bottom icons |
| A trap holding a villain, on cards, seats and its sheet | `DrawIcon` / `DrawPicture` with `HeldVillain` → `TrapPicture`: the trap's picture with the villain's small at its bottom, centred |
| In-game Toy Box, including its wheel | `collection::Portrait` / `Icon` / `PortraitPath`; large views use `BestPicturePath`, pairs use `SwapperPicture` |
| Library icons at any size and disc-image callers | `PortraitPath`, including `DiscImagePath` |
| Individual swapper halves | `HalfPicturePath` and the other picture APIs share the half → whole → generated order |
| Villain vault | `VillainPicturePath` preserves the captured/escaped pictures |
| Traps and items | The ordinary variant → plain → family → generated rule |

The launcher and Toy Box already agreed when using the same API. Portraits previously preferred the viewed game,
large pictures had a separate search and halves searched oldest first. All now use the same selector. The forge's
`ArkeyanCollectionTest` covers separate synthetic game caches, variants, sizes and every incomplete-swapper case;
`ArkeyanLauncherTest --no-disc` checks the synced behavior with synthetic PNGs. No toy family blocks the rule.

A run with the player's discs must confirm that checking them populates these caches, that an older game's page and
the Toy Box show the newest cached portrait of the same figure, and that matched/mixed swappers and their individual
half choosers remain visible when one or both half pictures are absent. It must also check the actual variant art,
trap shapes and captured/escaped villain pictures. These visual checks do not require deleting or re-extracting an
existing art cache.

# Online co-op

Each player uses their own copy of the same game and disc edition, their own profile and their own figures. The host is
Player 1; the guest is Player 2. Both players need the same launcher and installed game version. Sessions between systems
are off by default; both players can turn on **Cross-platform sessions** in the game's Online tab.

## Set it up: the game's Online tab

Online play is set up per game, in its settings (the gear beside PLAY), tab **Online**. **How PLAY starts the game** has
three choices: **Solo** (the game alone, as before), **Host** (PLAY opens a room) and **Join** (PLAY joins the friend's
room). The choice stays after a session, so the same friends play again in one press. The tab shows the four steps of
the chosen mode, then its fields: on Host, **Open my router automatically**; on Join, the
**Room code** the friend sent (hidden until **Show**; **Paste** fills it from the clipboard, without the spaces around it). An address alone cannot open a room. **Details for your router** holds the technical
part: the port (47640, changed only when another program uses it), UDP, what the automatic opening does, and the
virtual networks and tunnels for a router that cannot be opened. The settings live in `[<game>.online]` of
`launcher.ini` (`mode`, `port`, `open_port`, `address`, `cross_platform`). The old room password is ignored and removed when the Online settings are saved.

While a game is set to Host or Join, the sidebar shows `-o` after its version (`360-0.10.0-o`), as the game does in a
session. On the game page, PLAY then reads **HOST A ROOM** or **JOIN A ROOM**, and the **Online** button at the top right (once the game is installed) says which
("Online · Host"); its menu switches between Solo, Host and Join, or opens the Online tab. On Join, the menu also holds the **Room code**, the same field as the tab's (hidden until **Show**, with **Paste**). JOIN A ROOM without a room code opens that menu.

## The room

The host's room shows two cards side by side, the same height. The empty one, a dashed outline, invites: the room code
to send in an inset field (hidden until **Show**; **Copy** works either way), the paths it holds, how far it reaches (a
check when a friend anywhere gets in; see "Room codes") and a reminder to share it only with that friend. When a friend elsewhere cannot get
in, **How to fix it** gives the ways: forward the port (UDP) in the router's settings
(when the router refused or automatic opening is off), or a virtual network on both computers.
There is one room code for every path. Opening the router and finding the public address take a few seconds; the
window stays usable, and no code is shown before the router answers, so a friend never gets one that changes right
after.

The room uses one UDP port, the same for the room and the game (47640 by default). The room's **Details** offers
**Tunnel address** for a tunnel's UDP address and port. A hostname is resolved on the `Discovery` worker;
the resolved endpoint is added to the same room code. Share the code only with the friend you want to let in.
The line below it names the paths it holds: home, internet and recognised virtual networks. A public address the
router did not open stays in the code as a try, but the line does not promise the internet then.

Each player's card shows their name (yours followed by "(you)"), picture, colour and role, a **Ready** or **Not ready**
pill at its top right, and one row per figure on their portal (its picture, its name, its seat), with
**Choose figures** and, once both are in, **I'm ready** at the card's foot. Choose figures opens a picker in the
room, showing only the active profile's figures compatible with this game and seat. Each player chooses their own
Skylander, including both halves of a swapper, shown whole as in Collection (both halves' name and picture); the host
also chooses the shared item and adventure pack. The picker writes the same portal seats as Collection. Escape or B
closes it. With no compatible figures, **Add a figure** opens Collection's add flow while keeping the room open. Each
player brings their own Player 1 figures; the host also brings the shared figures. The guest's figures occupy Player
2's seats in the game. A **Connection** row (the round trip
and the input delay, with a Perfect, Playable, Slow or Very slow pill; a loader while the first test runs) appears once
the guest is in. A muted line above the card names the game both run, the host's frame rate and game languages ("Your
game: 30 FPS · text and voices in English"). Under a hairline, one sentence says what the room waits for, with **Leave**
and **Start** (host only) at the right. **Leave** closes the room.
Back, sidebar navigation and LB/RB keep it open, including when browsing another game, Collection or Settings. While a room is open, the profile row in the sidebar shows the room instead of "Change profile" and returns to
the room's game and Online page; that line shows waiting, connecting, friend present, readiness or starting, after a
grey turning loader while the room waits for the friend, a green check once both are ready, the info icon when the
friend waits for you and the warning icon when something in the room needs fixing. A refused guest leaves a notice in the host's room.

Away from the room, toasts announce a friend joining, becoming ready or leaving, the host starting, and a room ending
with its reason. The room keeps polling on every page; a session started by the host launches from any page.

Playing alone (including a shortcut, a second `--play` request or AutoPlay) and switching profile ask **Leave the room?**
with **Stay** and **Leave**. Leave closes the room before continuing the requested action. When a friend is present,
the confirmation warns that they will be disconnected. Closing the launcher asks the same only while a friend is
present; an empty room closes with the window without a question.

When something fails, the room shows a help card: what happened, both sides' values where they differ (launcher and game
versions, systems, games), what to do, and a button that does it (**Try again**, **Open the Online tab**, **Go to the
game's page** for its update, **Check for updates** for the launcher's).

During play, the game page says **Online with <pseudo>**. Your figures' progress returns to your own Toy Box after the game;
the host keeps the shared save progress. The guest's previous saves stay their own. If you close the launcher during a
session, reopening it waits for the game to finish before recovering the session's files.

## The room in the game's menu

A game started alone has the room in its own menu, F3 > **Online**: open or join, the code to copy, show or type, each
player's figures, ready, start. The room is the same one: this launcher keeps it (`Lobby`) and the game draws it, over a
loopback link (`online/room_server.h`, `shared/room_link.h`; the game gets `ARKEYAN_ROOM_LINK`, a port and a token). The
launcher's own Online tab stays as it is. The port and the tunnel address are only there.

- **Nothing saved changes**: a room opened from the game leaves "How PLAY starts the game" alone. The settings file is read
  again before a room action writes it, since the running game writes it too.
- **Start** (`StartRoom`): the game closes first. `SendLastSave` then reads the save, the figures and the settings again and
  `Lobby::Refresh` sends them if they changed since the room opened; nobody says ready again. The guest's game closes on the
  host's start. What a game had not saved is lost, so its "I'm ready" asks first.
- **The room closes with the game** when nothing was started.
- **The launcher out of sight** (`App::m_unseen`, [recomplauncher.md](recomplauncher.md)): after a session it quits. When both play
  together again, when the game stopped by itself, or when the start failed (`BackToGame`), it starts the game alone again
  with its Online page open.

An older game, or one started without this link (Android), has **Play online** in F3 instead: it closes the game and opens
its Online tab (the game leaves `open-online.txt`, its id, in its saves; the launcher reads and removes it when the
game ends).

## Room protocol

`src/launcher/online/lobby_protocol.h` defines protocol version 5. One reliable UDP stream carries the existing little-endian frames:
`u32 length`, `u8 type`, `u32 sequence`, payload, a 16-byte authentication tag. Frames are at most 4 MB. Text is prefixed
by a 16-bit byte count, blobs by a 32-bit count. Hellos carry random 32-byte nonces, fresh for each connection. Every secret, nonce and session key comes from
`RandomBytes`, which reads the system's cryptographic generator (`src/shared/secure_random.h`); when the system gives
none, the room does not open (or ends) with the connection-failed error. The room key (below) and both nonces derive separate HMAC-SHA256 tag keys and ChaCha20 encryption keys
for each direction. Every payload after the hellos, including proofs, saves and Start, is encrypted before its tag
is computed. The tag covers the type, sequence and ciphertext and is checked before decryption. The frame nonce
is 12 bytes: a little-endian direction word (1 host, 2 guest), the little-endian sequence, then four zero bytes;
the ChaCha20 block counter starts at 1. A sequence must be exactly the next one; a connection closes before the
32-bit sequence can wrap. Headers and hellos are visible; room contents are private.

Every key of a room comes from its room key, `RoomKey` in `lobby_protocol.h`: HMAC-SHA256 keyed by the code's 128-bit
secret over `arkeyan room key v4`. Probes and frames carry tags anyone on the path can capture; with 128 random bits no
offline search of the secret is practical, so the key is not stretched, and `DeriveKeys` salts each session with both
nonces. Protocol 3 launchers used a 40-bit secret stretched by PBKDF2: their codes do not decode here (a wrong code),
and ours do not decode there.

A guest whose proof fails is turned away with WrongCode; there is no pause after several, since only a peer that already
has the secret gets past the punch to send a proof. Existing size, player, seat and save checks still apply. A rejected
guest leaves the host's room open. A full-room refusal is an authenticated punch reply, bound to the guest's nonce. A code with a different
secret is refused before a stream exists only by the host of that code's room: beside each probe the guest sends an ask
(type 6, 46 bytes) with `RoomId`, a digest of the code's addresses (the part that is not secret, the same for an old code
of that host), tagged like the probe. A host whose own shown codes (`Lobby::Published`) have that id and whose tag check
fails answers type 7 (22 bytes, to the sender only): a tag keyed by the guest's nonce over the id, nothing from the
secret, so no offline guess and no amplification. Another launcher at the same LAN address has another id and stays
silent; an older host drops the ask and answers the probe. After three refusals the guest ends with WrongCode (about
300 ms); otherwise it gets the help card of a room that didn't answer after ten seconds. After the hellos every frame requires authentication and encryption.

| Type | Value | Payload and purpose |
|---|---|---|
| Hello | 1 | Protocol, host flag, launcher version, game id, executable SHA-256, game version, platform, cross-platform flag, nonce; compare compatibility |
| Proof | 2 | 16-byte proof of the secret-derived directional key |
| Player | 3 | Pseudo, Xbox id, colour, PNG picture (at most 512 KB), up to 16 figures with type, variant, seat, name and dump bytes |
| Settings | 4 | Frame rate, text and voice languages, Nightmare option, cheats, total save bytes and file count |
| SaveChunk | 5 | Relative file path, whole file length, offset, bytes; chunks at most 64 KB |
| Ping | 6 | Timestamp for a round-trip measurement |
| Pong | 7 | The received timestamp echoed back |
| Ready | 8 | Player's ready flag; changing the player's figures clears readiness |
| Start | 9 | 16-byte session key, input delay in frames, host's UDP port |
| Bye | 10 | Left, full, mismatch, code, protocol or timeout reason |

The hello uses `LauncherVersion()` (the build's `LAUNCHER_VERSION_STRING`), the verified page's executable SHA-256 and
`FindInstalledGame(...).gameVersion`. Platform is the OS and architecture, for example `macos-arm64` or `linux-x64`.
`room_inputs.cpp` resolves languages with the same `GameLanguageToPass` helper as normal PLAY. Save input includes every
regular file below the game's saves folder, with relative slash-separated names; portal seats and backups are excluded.
Symlinks are refused and the total is limited to 64 MB. The profile picture and each figure's source file accompany the
player description; the source paths stay local and are used only for write-back.

## Starting and recovery

`PrepareGameLaunch` builds the normal launch; `PrepareSession` adds the agreed room to it. The guest uses the host endpoint actually reached, including a different public UDP port. The host passes the guest endpoint
it reached. Start stays in the reliable stream until the host receives its transport acknowledgement. The guest keeps
answering duplicates for a two-second handoff interval; each launcher closes the socket before launching its game. The session lives at `<data>/online/session/`:

- `saves/`: the host's save and the session's `portal.txt`.
- `figures/`: the figures from both players; a swapper's bottom half is `<top>-bottom.sky`, seated in the slot after
  its top and written back to the collection file its top names as its partner.
- `pictures/`: both profile pictures when supplied.
- `session.txt`: the local write-back manifest, including the local figure files.

`<data>/online/destination.txt` records the local save destination, game id, other player's pseudo and this player's side (`host` or `join`) for recovery after a launcher restart. No new online
launch may replace a session pending recovery. A game's session save marker is checked before recovering it.

| Variable | What the game receives |
|---|---|
| `ARKEYAN_SAVE_DIR` | Session's saves folder |
| `ARKEYAN_PORTAL` | This player's own portal choice, as offline: their real toys play on their seats; `ARKEYAN_PORTAL_PLACE` is removed |
| `ARKEYAN_PLAYER_NAME`, `ARKEYAN_PLAYER_XUID`, `ARKEYAN_PLAYER_PICTURE` | Host's identity and session picture |
| `ARKEYAN_PLAYER2_NAME`, `ARKEYAN_PLAYER2_XUID`, `ARKEYAN_PLAYER2_PICTURE` | Guest's identity and session picture |
| `ARKEYAN_NETPLAY_FPS` | Host's frame rate |
| `ARKEYAN_LANGUAGE`, `ARKEYAN_VOICE_LANGUAGE` | Host's languages, absent when using the game defaults |
| `ARKEYAN_NIGHTMARE_FROM_START` | Host's choice, `1` or `0` |
| `ARKEYAN_CHEATS` | Host's cheats the game offers (`gold,invincible,levels,gates,revive`), or `none` |
| `ARKEYAN_NETPLAY_DETERMINISTIC` | `1` |
| `ARKEYAN_NETPLAY_DELIVERY` | `frame` |
| `ARKEYAN_NETPLAY_SCHEDULE` | `cooperative` |
| `ARKEYAN_NETPLAY_HOST` | Host only: UDP port |
| `ARKEYAN_NETPLAY_JOIN` | Guest only: host address and UDP port |
| `ARKEYAN_NETPLAY_LOCAL_PORT` | Guest only: the launcher socket's local UDP port; the game binds the same port |
| `ARKEYAN_NETPLAY_PEER` | Host only: the reached guest endpoint, including its public UDP port |
| `ARKEYAN_NETPLAY_ROOM` | For its log only: the room's mark and the path (`5c2e91aa ipv4+router`) |
| `ARKEYAN_NETPLAY_PASSWORD` | Hex session key agreed by the room |
| `ARKEYAN_NETPLAY_DELAY` | Agreed input delay in frames |
| `ARKEYAN_NETPLAY_CROSS_PLATFORM` | `1` when this player allows cross-platform sessions, else unset; the game checks the systems again |

After `GameSession::Poll` reports the game's end (excluding a graphics-backend restart), `FinishSession` writes every file of
the session's `saves/` back to the host's real saves (new ones too; not the session's `portal.txt`, `online-ended.txt`
or `open-online.txt`), backing up overwritten versions in one dated `<saves>-backup/<time>/` folder (listed by Restore), and writes the local player's
figures back to their collection files. The manifest is removed after success, so recovery can be called again. Startup
also runs recovery, deferring it while the session's game marker is live, or a game runs on the real saves (a copy
started outside the launcher). The host's write-back holds the real saves' lock (`savebackup::SavesLock`) and is refused,
changing nothing, while a game holds it. Errors leave the session available for another recovery attempt.

Recovery also reads `saves/online-ended.txt` (`reason=<code>`). A missing reason or `quit` is silent; `timeout`, `desync`,
`transport`, `protocol`, `game`, `image`, `runtime`, `platform`, `fps`, `seats`, `password` and `invalid` show one translated
error toast explaining what happened and what to do (`password`, a game whose session key the host refused, says the
room code is wrong or old). Startup resolves the launcher's language before making the toast.
Unknown codes use a general retry message. Successful recovery removes the end marker along with the destination record,
so another recovery does not repeat the toast. Failed recovery keeps both records for retry, including after leaving
the room.

## Room codes

A room code holds one to six endpoints and a random 128-bit secret chosen with `RandomBytes` the first time a game's
room opens and kept in its `[<game>.online] secret` (32 hex digits; an older 40-bit decimal value is dropped and a new
secret drawn), so reopening the room gives the friend the same code while the
addresses stay the same. **New code**, beside **Copy** until a friend joins, draws another secret and reopens the room;
a friend with the old code then gets the help card of a room that didn't answer, which says the code may have changed. The secret is
required to enter, even when the address and port are known. `src/launcher/online/room_code.h` writes Crockford base 32
(`0-9` and `A-Z` without `I L O U`), in groups of four. Reading ignores case, dashes and whitespace, and reads `O`, `I`,
`L` as `0`, `1`, `1`. The previous single-address format is not supported.

The bits are, most significant first: endpoint count minus one (3 bits), secret (128 bits), then each endpoint's family
and explicit-port flags (one bit each), address (32 or 128 bits), and port (16 bits) only when it differs from the
first endpoint's port (47640 for the first endpoint). Zero padding completes a four-letter group. The final group is
a 20-bit typo check, the high bits of 64-bit FNV-1a over the padded payload packed into bytes, with zero low bits in
the last byte. The decoder checks the count, ports, canonical padding, total length and typo check before returning
any endpoints. One default-port IPv4 takes ten groups; public and home IPv4 together take eleven; one IPv4 with an
explicit port takes eleven; one IPv6 with an explicit port takes fifteen; six IPv6 with their ports, the most, take 52.

`InviteFor` gathers these endpoints in order, without duplicates:

1. The router-opened public IPv4 and its outside UDP port; otherwise the STUN-seen IPv4 when public.
2. The STUN-seen IPv6, only when no public IPv4 was opened by the router. A tunnel's address (Teredo `2001::/32`, 6to4
   `2002::/16`, `net::Ipv6Tunnel`: a computer without native IPv6) stays in the code as a try but does not make the reach
   **IPv6**: it works through relays that can add hundreds of milliseconds.
3. Up to four of this computer's own IPv4 addresses, the LAN first, then virtual networks. Radmin VPN (26/8), Hamachi
   (25/8), Tailscale (100.64/10) and ZeroTier are recognised by range or interface name; other virtual networks can
   use private ranges. Loopback, link-local, down interfaces and VM/container bridges are skipped.
4. The resolved **Tunnel address**, when entered. If two public endpoints and four local addresses would leave no
   place for the tunnel, the last local address is omitted to keep the six-endpoint limit.

`local_addresses.{h,cpp}` reads `getifaddrs` on macOS/Linux and `GetAdaptersAddresses` on Windows. Interface selection
is a pure function over names, descriptions, addresses and up state. While the room is open, interfaces are read again
every five seconds, so joining a virtual network adds its address automatically. A changed code shows once:
**The room code changed: copy it again.** The host then sends the new code. Router warnings and **How to fix it**
still describe whether an internet path needs an open port; a virtual network or tunnel supplies another path.

`net::ParseAddress` still reads codes (returning their first endpoint) and plain addresses. Joining requires
`DecodeRoomCode` to recover every endpoint and the secret before opening a socket; plain addresses show a help card
asking for the code. The game's `ARKEYAN_NETPLAY_JOIN` uses the endpoint that actually answered.

Public endpoints come from STUN binding requests (RFC 5389, `src/launcher/online/stun.h`) over IPv4 and IPv6,
to `stun.l.google.com:19302` and `stun.cloudflare.com:3478`. DNS runs on the `Discovery` worker (`discovery.{h,cpp}`). Requests and responses
use the room's **own UDP socket**, keeping the mapped port rather than borrowing the address of a separate socket.
Transaction ids and source endpoints are checked. Initial probes retry three times, then refresh while waiting.
Without an answer the code holds the computer's LAN address. A public router mapping takes precedence for the invite.

## Reliable UDP and finding a path

`udp_stream.{h,cpp}` implements the stream from datagrams without outside transport code. Each datagram is at most
1200 bytes: magic, 32-bit sequence, cumulative ACK, 64-bit selective ACK bitmap, 16-bit payload size, payload and a
16-byte HMAC-SHA256 tag. All integers are little-endian. Data sequences start at 1; sequence 0 is an ACK/keepalive.
The cumulative ACK is the last contiguous received sequence; bitmap bit 0 covers the next sequence. The 64-segment
send window stays anchored at the earliest unacknowledged sequence, even with selective ACKs beyond a gap. Delivery
is in order and duplicate data is discarded. RTT samples from transmissions not retried estimate a smoothed RTT
and variation; RTO is their sum with four times the variation, clamped to 100–2000 ms (initially 300 ms). Each retry
doubles that segment's timeout, capped at two seconds. An idle stream sends a keepalive every second and closes after
15 seconds without a valid datagram. Queues and receive windows are bounded; sequence exhaustion closes the stream.
The existing lobby frames, their encryption and their tags are unchanged inside this stream.

`punch.{h,cpp}` first establishes the datagram peer. At Join, the guest tries all addresses and ports in the code at
once, sending authenticated probes every 100 ms for up to ten seconds. The host answers incoming probes; the guest's
confirmation selects the endpoint on the host. Replies echo fresh random nonces, and confirmations repeat so a lost
final packet does not strand one peer. Host and guest roles, both fresh nonces and the room key derive distinct
directional stream tag keys. A full room refuses another authenticated guest with RoomFull and preserves its existing
stream, but only once its guest has answered since that knock: the first knock gets no reply, and a guest silent for
`StalledMs` (3 s) after it is dropped so the knocking one gets in. A guest gone without its goodbye (a lost Bye, a
crashed launcher) does not hold the room for the stream's 15-second silence timeout: joining again at once works. The
guest gives every endpoint from the code to `Punch::Add` and probes all of them at once. The first authenticated answer
wins (`Punch::Peer`); later answers cannot change that choice. `Status::endpoint` and `Status::peer` keep the chosen
path, and session preparation passes that endpoint and the same local UDP port to the game.

The connecting view says **Trying to reach your friend's room...**. After ten seconds without an answer, its help card
says the friend's router may block it and that the host's room shows how to fix it (the router, or a virtual network).

## No open port

When the router cannot open or forward a UDP port, both players can run the same virtual network: Radmin VPN,
Hamachi, ZeroTier or Tailscale, joined to the same network. The host's room finds its address automatically and adds
it to the one room code. A network joined after opening the room appears on the next five-second refresh; copy and
send the updated code when the room asks.

A tunnel such as playit.gg can instead forward a public UDP address to the host's room port. Enter that tunnel's
UDP address and port under **Details > Tunnel address**; a hostname works too and resolves on the `Discovery` worker.
Its endpoint is added after the local addresses in the same code. A public playit.gg tunnel runs on the host and the
guest joins with the room code. For a virtual network, both players must use the same one.

The launcher does not use any server for the room: the room's messages, profiles and saves travel directly over UDP
between the two players. Optional STUN requests only discover the public address and port of the room's own socket;
they do not exchange room messages or locate the other player.

## The connection test

The test starts once both players are in and the host's save has crossed: the host's stream has every byte of the
room's opening acknowledged (`UdpStream::Acknowledged`), the guest has the whole save. Before, the pings wait behind
the save in the stream, and on a slow uplink behind the queue it fills: their round trip would be the transfer's
(seconds on a 1 Mbit/s uplink), not the link's, so neither the test nor the live round trip counts them. Then, for ten
seconds, each side pings up to ten times a second, then once a second. Each side keeps one ping in flight and sends
the next only once its answer is back: on a slow, lossy link, pings queued in the stream would hold the room's own
messages (Ready, figures, Start) behind them for a minute. A ping unanswered for 3 s (`Lobby::StalledMs`) marks the
link stuck (`Status::stalled`): the other player's card shows **Very slow** in place of Ready or Not ready, and the
room's line says the connection with them is very slow, until the answer comes. After the test, the room shows a
verdict from the median round trip plus its jitter (the 90th percentile above the median): perfect under 80 ms,
playable under 170, slow under 270, very slow beyond (`ConnectionVerdict`), with the live round trip and input delay
after it, and a line when the jitter reaches 30 ms. The log keeps `[online] connection test: <n> round trips, median
<ms>, jitter <ms>`. The game starts from the input delay of that median (the live round trip only before the test
ends): a few late answers lift the live one for seconds. During play the game's own delay follows the network.

## A slower PC, a slow connection

Each player's card carries the PC's pace in this game: the median of the last twenty `[perf]` lines of the newest game
log when it is this game's (`ReadPerfHint`), and whether the GPU held it back (the CPU waited for it a third of a frame or
more). When one of the two stays under 28 FPS, the room says the session will go at that pace (both games follow the
slower one, frame by frame). A PC whose GPU held it under 28 FPS starts the session one resolution scale lower
(`ARKEYAN_RESOLUTION_SCALE`, this run only; its settings are not changed). Past a 250 ms round trip the room says the game
will be slow to answer; the start stays the players' choice. During play the game's own input delay follows the round
trip (the forge's netplay page, "Step 6").

While a session runs, the launcher's Toy Box window stays closed and Collection is read-only, including figure
imports, edits and deletion. It says: "During the session, change figures in the game (F3 > Toy Box).", with the
controller's Game menu buttons in place of F3 when one is connected. This also applies after a launcher restart while
the session's game is still running; the session's portal and figures belong to the game until write-back completes.

A room ending while Collection or another page is shown reports its reason once in a toast. Dropping another disc
image or losing the room's disc image or game data copy closes the room and shows a toast. Leaving also cancels any
pending rejoin attempts. When a guest leaves, the host keeps the room open with "Your friend left the room."; the
notice clears when a guest joins again. The room's player inputs stop changing as soon as Start is under way, so the
game uses the figures both players agreed on. A completed or failed game launch consumes the lobby's Started state
once; closing it cannot trigger another launch with the old session key.

## Play together again

When a session stops, the room is set up again with the same code once the saves and figures are back. The game's
banner (R or Y while it waits for the other player) and its F3 menu after a session ("Play together again") quit with
`online-replay.txt` in the session's saves: the host's launcher reopens its room with its kept secret and port, the
guest's joins the code it has, again every 3 seconds for 2 minutes while the host's room is not there yet. A game that
stopped without writing `online-ended.txt` (a crash; closing the window writes `quit`) opens the room's page with
"Your game stopped during the session" and **Try again**, which does the same. Both start from the host's last save.

The reopened room and a crash recovery's help card survive the game-ended path. After a launcher restart, reopening
waits for the saved room fields to load and the disc to be verified: the host uses its saved port and the verified
disc edition, and the guest uses its saved room code. `online-replay.txt` is session control data: it is never written
back to the real saves, and a stale copy in the real saves is removed before a new room reads them.

## The log

The room writes `[online]` lines to the launcher's output and to `logs/launcher.log` (the run before:
`launcher.prev.log`), in words and never with an address (players share their logs): the room opening and its port; the router's answer (`port 47640 opened with UPnP after 1.2 s (the same port outside)`, or why
not); whether STUN found an IPv4 and an IPv6 address; the room code's reach when it changes; a guest joining (IPv4 or
IPv6) and the other player's launcher, game, version and system; each side's readiness; the round trip and the input
delay every 10 seconds; a stuck link and its recovery (`no answer for 3 s: the connection is stuck`, `the connection
answers again`); the start (input delay, round trip, frame rate, save size); and every end or refusal with its
reason and, for a mismatch, both sides' values (`game version: 0.10.0 here, 0.9.17 there`).

Additional path logs contain words and counts, never endpoints: `[online] punching: 1 candidates`,
`[online] punched through (IPv4)` (or `IPv6`, or `IPv6, through a tunnel`), and `[online] no path to the host after
10 s`. A path through an IPv6 tunnel (the peer's address is one, or this computer would send from one:
`net::TunnelRoute`) is taken by the guest only after a two-second head start for the direct paths
(`Punch::TunnelGraceMs`); STUN's log says `IPv6, a tunnel's (Teredo or 6to4)` for such an address.
Room secrets, codes, player names and endpoint addresses are never logged; `launcherlog` also replaces any address in a
line by `<address>`.

Each time the player opens or joins a room, `[online] attempt:` starts a new part of the log, and each step then gives
its result and the time since. Once the two launchers agree, `room 5c2e91aa` is the same in both players' logs (a hash
of the hellos' random numbers, `Status::mark`), and the game's own log repeats it. A room that does not open, a game that
does not start and a session that ends each say why. The report and Copy game log carry the last attempt
(`launcherlog::LastOnline`), so a game that never started still tells its story.

## Router lease

The room's `RouterLease` worker calls `netplay::portmap::Map` with `Options::alsoTcp = false` when automatic opening
is enabled. Both room and game now need UDP only. UPnP is tried first, then NAT-PMP. The lease is renewed every hour.
STUN discovery lives with the lobby's shared socket; the router worker no longer opens a different STUN socket.
Closing the room schedules `Unmap` on the same worker. A mapping returned after Leave is removed before the next room.
The worker joins at window shutdown.

## Checks and screenshots

`OnlineUiChecks` in `tests/online_ui_test.cpp` checks the state adapter with generated figures and stand-in save bytes,
startup and game-exit recovery, host and guest write-back, every end reason, and a failed recovery followed by retry.
`ARKEYAN_LAUNCHER_TEST_ONLINE_UI_ONLY=1` selects it in `ArkeyanLauncherTest`. The existing `OnlineChecks` cover the room protocol,
loopback peers, port mapping against local fixtures, room codes (every length, loose reading, typos) and STUN answers,
and session preparation and write-back. A deterministic fake datagram link runs the complete room scenarios without
sockets too, including a lossy link with 1 s each way where a late Ready must cross within seconds and a stuck link
must show on both sides; if the sandbox refuses a UDP bind, the real loopback suite prints its skip reason. Stream tests send 5 MB
in each direction with 20% loss, duplication and reordering, and check window anchoring, SACK, RTO, keepalive and silence.
Punch tests simulate two NATs and a failed direct path, plus a direct handshake with a lost confirmation, and the
wrong-code refusal (another room's host at the same address, a refusal bound to another guest, an older guest's probe).
Discovery checks inject a resolver to cover STUN server lookup, tunnel endpoints and a late lookup after Close,
without DNS or STUN requests. Security checks include the RFC 8439 section 2.3.2 and 2.4.2 vectors,
wire captures without known profile/save plaintext, altered ciphertext, replay, failed proofs,
and oversized players, invalid save chunks and unknown messages followed by a successful join.

With scratch HOME, settings, data and collection folders, `SDL_VIDEO_DRIVER=offscreen`, `ARKEYAN_LAUNCHER_SHOTS=<scratch shots>`
and `ARKEYAN_LAUNCHER_TEST_ONLINE_UI=1` capture the Host and Join tabs, waiting and ready rooms, every room error and mismatch,
and input, launch and recovery failures, the guest view, refusal notice, game button, launcher setting and every session
end toast (including a silent normal end). Set `ARKEYAN_LAUNCHER_LANGUAGE=en` or `fr` for each language and
`ARKEYAN_LAUNCHER_TEST_SIZE=1024x680` or `1600x1000` for each size. The optional `OnlineRoom::preview`
status is only set by this screenshot script; it bypasses sockets, launch and router mapping. No game disc is needed. The pad walk's `51-online-host` through `55-online-guest` views check every enabled control,
reading order, Back and the form tabs; select them with `ARKEYAN_LAUNCHER_TEST_PADWALK_VIEW=51-,52-,53-,54-,55-`.
The router-worker checks inject callbacks, including a late mapping result after Leave, a short renewal interval and the
public address lookup; they never contact a router or a STUN server. `InviteFor` is checked with public, home, virtual and tunnel paths in the same code. A fake-network guest reaches
the third endpoint when the first two do not answer.

# PS5 emulator catalogue

This is the maintained inventory for ORION's PS5-native emulator library. It covers
homebrew emulator apps that run on a jailbreak-enabled PS5, not Windows/Linux
emulators that happen to emulate PlayStation hardware. Projects can be added,
renamed, forked or withdrawn; check the upstream release before installing.

**Status key**
- **Integrated** — ORION currently recognises the app and scans games for it.
- **Catalogue** — listed for discovery; game scanning/launch integration is not
  claimed until its file layout and launch interface have been verified.
- **Experimental/source** — source, test builds or early alpha only; not a
  normal installable release.

## Sony

| App | System | Status | Upstream |
| --- | --- | --- | --- |
| PS5SX3 / RPS5S3 | PlayStation 3 | Catalogue — external/test builds; verify build and helper requirements | [PS5SX3 community build information](https://github.com/topics/ps5sx3) |
| KB-RPCS3 | PlayStation 3 | Experimental/source — alpha source release; no distributable PS5 package stated by project | [kamb205/KB-RPCS3](https://github.com/kamb205/KB-RPCS3) |
| RPCS3-5 | PlayStation 3 | Experimental/community build; verify provenance and licence restrictions | [RPCS3-5 build project](https://github.com/owenksmith24-tech/RPCS3-PS5-Port-Build-) |
| PS5SX2 | PlayStation 2 | Integrated | [Swordpdf/PS5SX2](https://github.com/Swordpdf/PS5SX2) |
| Crux2 | PlayStation 2 | Catalogue — standalone alternative | [RecompStore listing](https://www.recompstore.com/emulators) |
| PSXS5 | PlayStation 1 | Catalogue | [SynoPiia/PSXS5](https://github.com/SynoPiia/PSXS5) |
| SwanStationPS5 | PlayStation 1 | Integrated | [darkxex/SwanStationPS5](https://github.com/darkxex/SwanStationPS5) |
| PSwanStation | PlayStation 1 | Integrated | [RecompStore listing](https://www.recompstore.com/emulators) |
| PSP5 / PPSSPP | PlayStation Portable | Scanning, direct handoff pending | [tsuramatsu1/psp5](https://github.com/tsuramatsu1/psp5) |

## Nintendo

| App | System | Status | Upstream |
| --- | --- | --- | --- |
| Porpoise | GameCube, Wii | Integrated | [elripalda/Porpoise](https://github.com/elripalda/Porpoise) |
| PS5-ECAM | Wii U, 3DS, DS, Switch | Integrated | [premohq/PS5-ECAM](https://github.com/premohq/PS5-ECAM) |
| ProsperoEden | Switch | Integrated | [Swordpdf/ProsperoEden](https://github.com/Swordpdf/ProsperoEden) |
| ForgeNX | Switch | Catalogue — experimental | [RecompStore listing](https://www.recompstore.com/emulators) |
| EglantinePS5 | Switch and Switch 2 | Integrated for supported files | [heydemoura/EglantinePS5](https://github.com/heydemoura/EglantinePS5) |
| PS5GBAX | Game Boy Advance | Catalogue | [RecompStore listing](https://www.recompstore.com/emulators) |

## Microsoft

| App | System | Status | Upstream |
| --- | --- | --- | --- |
| XPSemu | Original Xbox | Integrated for single-file ISO, CHD, CCI and CSO images | [ZiZc3/XPSemu](https://github.com/ZiZc3/XPSemu) |
| PS5X360 | Xbox 360 | Integrated | [BrinooTk/PS5X360](https://github.com/BrinooTk/PS5X360) |
| PX360 | Xbox 360 | Catalogue — fork/alternative | [RecompStore listing](https://www.recompstore.com/emulators) |
| TrinityX360 | Xbox 360 | Catalogue — fork/alternative | [RecompStore listing](https://www.recompstore.com/emulators) |
| XPS360 | Xbox 360 | Catalogue — alternative build | [RecompStore listing](https://www.recompstore.com/emulators) |

## Sega, arcade and other systems

| App | System | Status | Upstream |
| --- | --- | --- | --- |
| PSFlyCast | Dreamcast, Naomi, Naomi 2, Atomiswave | Catalogue | [RecompStore listing](https://www.recompstore.com/emulators) |
| YmirPS5 / YmirStation-PS5 | Sega Saturn | Catalogue | [RecompStore listing](https://www.recompstore.com/emulators) |
| Genesis Plus GX PS5 | Mega Drive/Genesis and related Sega systems | Integrated | [MisterTemaki/genplusgxPS5](https://github.com/MisterTemaki/genplusgxPS5) |
| MegaStation | Mega Drive/Genesis, Sega CD, 32X | Integrated | [JJBurtenshaw/MegaStation-PS5](https://github.com/JJBurtenshaw/MegaStation-PS5) |
| TurboStation-PS5 | PC Engine/TurboGrafx-16, CD-ROM², SuperGrafx | Catalogue | [RecompStore listing](https://www.recompstore.com/emulators) |
| CycleStation-PS5 | Super Nintendo/Super Famicom | Catalogue | [RecompStore listing](https://www.recompstore.com/emulators) |
| Snes9x PS5 | Super Nintendo | Catalogue | [RecompStore listing](https://www.recompstore.com/emulators) |
| Stella PS5 | Atari 2600/5200/7800, Lynx | Catalogue | [RecompStore listing](https://www.recompstore.com/emulators) |
| FBNeo PS5 | Arcade | Catalogue | [RecompStore listing](https://www.recompstore.com/emulators) |
| fceuxs5 | NES/Famicom | Catalogue | [RecompStore listing](https://www.recompstore.com/emulators) |
| Mupen64Plus PS5 | Nintendo 64 | Catalogue | [RecompStore listing](https://www.recompstore.com/emulators) |
| Ruffle Flash | Flash | Catalogue | [RecompStore listing](https://www.recompstore.com/emulators) |
| Seedee5 | Philips CD-i | Catalogue | [RecompStore listing](https://www.recompstore.com/emulators) |
| Capy Mobile | Java ME/J2ME | Catalogue | [RecompStore listing](https://www.recompstore.com/emulators) |
| PICO-8 for PS5 | PICO-8 fantasy console | Catalogue — requires a user-supplied licence | [RecompStore listing](https://www.recompstore.com/emulators) |
| PS64 | Commodore 64 Ultimate companion/streaming client | Catalogue — not a conventional local ROM emulator | [RecompStore listing](https://www.recompstore.com/emulators) |
| RetroArch | Multi-system | Integrated | [mihawk-99/PS5_RetroArch](https://github.com/mihawk-99/PS5_RetroArch) |

## Installed-title detection

ORION recognises these release IDs even if the user renames the app. An app
listed as detection only appears in Setup and Settings when installed. Its
game folders and direct launch need a separate integration.

| App | Release title ID | ORION support |
| --- | --- | --- |
| Trinity 360 | `PPSA83600` | Discovery in ORION-configured folders |
| PSP5 | `PPSA99131` | Scanning, direct handoff pending |
| PS5SX2 | `PPSA99203` | Scanning and launch handoff |
| SwanStationPS5 | `PPSA98510` | Scanning and launch handoff |
| PS5SX3 | `PPSA99303` | Discovery in ORION-configured folders |
| Porpoise | `PPSA99764` | Wii and GameCube scanning and launch handoff |
| Porpoise2 | `PPSA99765` | GameCube detection |
| Genesis Plus GX PS5 | `PPSA99921` | Scanning and launch handoff |
| MegaStation | `PPSA98645` | Scanning and launch handoff |
| XPSemu | `PPSA97358` | Single-file scanning and launch handoff |
| EglantinePS5 / Eglantine2PS5 | `PPSA98515` | Shared title ID, Switch and Switch 2 scanning and launch handoff |
| PS5-ECAM | `PPSA99360` | Scanning and launch handoff |
| PS5-ECAM2 | `PPSA99361` | Nintendo 3DS detection |
| PSFlyCast | `PPSA99247` | Dreamcast detection |

Existing integrations for PSwanStation and PS5X360 retain their separate release
IDs and launch paths.

## Game descriptions and gameplay previews

ORION keeps available local descriptions. For missing descriptions, a Google
Gemini API key in `/data/orion/keys.txt` on a line `gemini=YOUR_KEY` enables
generation from the game name and console. The app labels the result as
AI-generated and caches it locally. This calls the Gemini API directly.

Put an MP4 named for the game ID (for example, `PPSA90101.mp4`) or its
displayed title in `/data/orion/media`. See [Gameplay previews](#gameplay-previews)
for supported files and playback limits.

## PS5SX2 downloads and memory cards

Open a PS2 game's Game Settings with Square. **Memory Cards** lets you assign
files from `/data/PCSX2/memcards` to either slot. Each slot has a separate
enable control. Selecting **Emulator default** and saving removes that slot's
filename override so PS5SX2 can inherit the global assignment.

**Cheats** and **Game Patches** download PNACH files for the exact disc serial
and boot CRC. ORION can derive both from a supported uncompressed ISO.
Other formats can use the emulator's cache after starting the disc in PS5SX2. ORION preserves existing PNACH files and downloads
named groups as opt-in. The categories list PNACH files and texture
replacements directly from PS5SX2's storage. Select a compatible PNACH file
to toggle its named groups, then save the game profile. In Memory Cards,
Square creates an erased 8 MB card, Left/Right cycles the available card
files, and L2 moves focus to the categories.

**Textures** downloads a matching RAR or ZIP from the standalone app's
Internet Archive catalogue. ORION installs PNG and DDS replacements for the
selected serial and preserves an existing installation. Enable **Texture
replacements** and save after installing. The standalone Google Drive
catalogue and pack selection menu are separate. Console access to
`/data/PCSX2` is required for all three download types and for settings.

## Porpoise and SwanStationPS5 per-game settings

Square opens the shared settings panel for original Porpoise builds with a
readable Wii or GameCube disc ID. ORION reads Porpoise's active data location
and edits `game-settings/<disc ID>.ini`. The supported controls include
resolution, anisotropic filtering, VSync, dual core, shader startup, volume,
vibration, texture replacement and the cheat switch. Both discs in a game
share the profile when the emulator assigns them the same ID.

For SwanStationPS5, ORION uses the disc ID from the emulator's serial cache
after checking the image path, size and modification time. Scan the game in
SwanStationPS5 first if the profile panel cannot identify it. ORION saves
resolution, dithering, PGXP, smoothing and vibration in the selected
SwanStationPS5 user's `game-settings/<disc serial>.ini`.

**Advanced Settings → Copy Settings from Another Game** stages recognised
values from another saved profile in the same emulator store. The original
profile and global settings stay intact, and PS5SX2 memory-card assignments
are excluded from copying. Save to apply the changes to the selected game.

Sources: [Porpoise profile path](https://github.com/elripalda/Porpoise/blob/db5b439/src/ui_app_settings.cpp)
and [SwanStationPS5 profile writer](https://github.com/darkxex/SwanStationPS5/blob/0a97ead/src/main.c).

## PSP5 per-game settings

Square opens the shared Game Settings panel for PSP ISO and PBP games with a
readable disc ID. Graphics, frame skipping and audio are read from PSP5’s
PPSSPP profile and saved as overrides in
`memstick/PSP/SYSTEM/<disc ID>_ppsspp.ini`. The profile preserves unrelated
settings, including other games' files. Triangle opens Game Options, which
includes the existing CWCheat control when a cheat file is available. PSP5’s
standalone direct-game interface remains pending. Separately configured RetroArch PSP games can use an installed PPSSPP core.

## Genesis Plus GX PS5 and XPSemu per-game settings

Square opens the shared per-game panel for these standalone emulator builds.
Changes are applied by the emulator at the next game start.

| Emulator | Profile path and identity | Available settings |
| --- | --- | --- |
| Genesis Plus GX PS5 | `/data/genplus/games/<system>/<ROM stem>.ini` | Scaling, aspect ratio, analogue filter, overscan, smoothing, scanlines, volume, FM chip, low-pass filter, region, sprite limit, pad type and multitap |
| XPSemu | `/data/xpsemu/game-settings/<8-digit Xbox title ID>.txt` | Resolution, shape, fit, upscaling, antialiasing, anisotropic filtering, MSAA, CRT filter, frame cap, performance overlay, volume, DSP, trigger feedback and gyro aim |

Genesis inherits missing keys from `/data/genplus/genplus-ps5.ini`. ORION
reports a profile conflict if two detected Genesis Plus GX games produce the
same emulator profile path. For XPSemu, ORION verifies the title ID from
the XBE certificate in an uncompressed ISO. Compressed disc identities are
pending. The XPSemu **Emulator default** option removes the override so the
standalone emulator can use its own settings. Both paths keep unrelated
profile entries and leave global settings untouched.

The source-backed keys and permitted options are in
`kGenesisFields` and `kXpsFields` in `src/orion/emulator_game_settings.cpp`.
See the [Genesis settings implementation](https://github.com/MisterTemaki/genplusgxPS5/blob/4565dac/ps5/frontend/fe_settings.cpp)
and [XPSemu profile implementation](https://github.com/ZiZc3/XPSemu/blob/eb2704be/ps5/ui/game-profile.cc).
The host tests cover profile isolation and file writes. Launch-time
application still needs a physical PS5 test.

## Native CheatRunner downloads

R2 opens a full page for the selected PS4 or PS5 title. Cheats are on the
left and patches on the right. Choose a collection download in either column
to add it to the queue. Progress follows CheatRunner's repository status.
A PS5 notification reports saved, unchanged and failed files when a
collection completes successfully. Each collection refreshes the selected
title's matching entries when available. Toggling an entry edits the
autoload profile while the game is closed, or applies it immediately when
CheatRunner reports a compatible live game.

## Standalone launch for PS5SX3 and PSP5

PS5SX2 reads a disc launch note at startup from
`/data/PCSX2/logs/disc-launch.txt`. ORION stages that note before the
PS5 starts PS5SX2. A similar handoff requires a startup reader in each
target emulator.

Stock PSP5 at `d7e15a0` clears its pending game at startup and opens
its shelf. The [PSP5 startup patch](../patches/psp5/orion-direct-boot.patch)
is for upstream revision `d7e15a035563ba32f2f0691e4111b56c86724f44`.
At that revision, apply it with `git apply --unidiff-zero PATH_TO_PATCH`.
It accepts `--orion-game` followed by one argument containing the absolute
game path and routes it through PSP5's existing game launch loop. When
that game ends, PSP5 exits so a launcher can restore its selection.
Normal startup still opens the PSP5 shelf.

The patch needs a PSP5 build with the upstream payload SDK fork and
PS5_Vulkan RADV archive. Its command-line handoff and game exit need
physical PS5 validation. The patch supplies the runtime startup path for
future packaging. ORION currently still opens the installed PSP5 shelf.
ORION also opens the PS5SX3 or Trinity 360 shelf for discovered games
without a direct route.
With return-on-close enabled, closing the emulator restores ORION’s selection.

## Separate RetroArch libraries

[dmzebro's PS5 RPCS3 fork](https://github.com/dmzebro/PS5_RPCS3) implements
libretro's full-path `retro_load_game` and starts the selected game through its
Vulkan frontend. ORION can route a separately configured RetroArch PS3 game through its existing
RetroArch launch request when an installed RetroArch exposes an RPCS3 core
with matching file support and the core file is present. This uses the
user's separately built emulator and firmware. The ORION ZIP contains no
RPCS3 binary. The companion build repository linked by the fork returned
HTTP 404 during investigation, so that specific PS5 build could not be tested.

ORION launches an installed PS5SX3 home-screen tile by its title ID when
the tile descriptor, RPCS3 root, PS3 serial and game path match. The tile
uses the emulator runtime and shared RPCS3 data.

Static inspection of the supplied PS5SX3 executable identified a startup
reader for `boot.txt` under its resolved RPCS3 root. The parser accepts
`game <path>` for game folders, ISOs and EBOOT.BIN files. The startup code
also reads a `Game Seconds` setting and skips the elapsed-time stop when
that value is zero. The standalone root, game lifetime and return to ORION
still need verification on a console before ORION writes that file.

PS4 and PS5 titles are passed by title ID
to the system launcher. The PS5 owns the application transition, including
any dashboard frame shown between apps. Direct boot and the return path
still require a physical-console check.

## Integration notes

The detection table lists the support available for each supplied ID.
RetroArch, PSwanStation, ProsperoEden and PS5X360 also retain their existing
integrations. In particular, PS5SX3 has its own
PS3 game/firmware/helper requirements and must not be launched using the PS2
or generic emulator argument format.

The current XPSemu source identifies its release as `PPSA97358`, documents the
internal and USB game directories, and consumes `/data/xpsemu/launch.txt` once
on launch. ORION uses that handoff for single-file images. Split images,
extracted folders and emulator-specific game settings still use XPSemu's own
dashboard. ORION's handoff is source-verified and needs an on-console check.
XPSemu documents Touchpad as its Quick Menu control. ORION currently uses its
existing return-on-close helper and does not intercept another title's input.

The catalogue intentionally lists related forks separately: users may have
one installed instead of another, and a fork can have different compatibility,
save formats, game paths or launch requirements. The library should deduplicate
games by system and title while preserving the selected emulator as the launch
target once an integration has been verified.

Use only game dumps, firmware, BIOS and keys that you are legally entitled to
use. Never bundle copyrighted games, console firmware, BIOS files or encryption
keys with ORION.

## Launches and controller options

- [SwanStationPS5](https://github.com/darkxex/SwanStationPS5/blob/HEAD/src/main.c)
  and [MegaStation](https://github.com/JJBurtenshaw/MegaStation-PS5/blob/HEAD/src/main.c)
  accept `--rom` and `--exit-after-game`. ORION scans known file formats in
  their default game folders and in folders added through Settings.
- [EglantinePS5](https://github.com/heydemoura/EglantinePS5/blob/HEAD/docs/FORWARDER.md)
  accepts the same arguments. ORION scans NSP and XCI titles. Put a NUP in a
  folder assigned to the appropriate Switch generation in emulator settings.
  Extracted folder layouts still need scanning support.
- [Genesis Plus GX PS5](https://github.com/MisterTemaki/genplusgxPS5/blob/HEAD/ps5/coreorbis/main-boot.cpp)
  accepts the ROM as its first argument. ORION lists unambiguous extensions
  for the systems supported by the port.
- [PSP5](https://github.com/tsuramatsu1/psp5/blob/HEAD/src/PS5Main.cpp)
  currently opens its own library. Its PS5 entry point does not consume
  a ROM argument. For a PBP or uncompressed ISO with a valid DISC_ID and an existing compatible
  CWCheat file, ORION can edit PSP5's per-disc cheat switch.
- In Settings → System, **RetroArch controller shortcuts** adds L3 + R3
  for the menu and L1 + R1 + Start + Select to quit to the options for that
  launch. **Return to ORION after a game** controls the return. Where ORION
  finds a sibling IPS, BPS or UPS patch for a RetroArch title, Details offers
  a per-game switch. Off passes RetroArch's `--no-patch` argument.

These launch and configuration interfaces were checked against upstream source.
Console execution and library formats beyond the listed ones still need testing.
PS5SX3 still needs a verified standalone handoff for games without installed
tiles. Trinity 360 still needs a verified direct-game handoff. Default
game storage paths for both apps still need verification. Trinity 360 still needs a verified settings interface. In ORION, open **Game Settings → Emulators** and add
the game folder for each installed app, on internal storage or a mounted drive.
The PS5SX3 scanner reads standard extracted PS3 game folders with
`PARAM.SFO` and `USRDIR/EBOOT.BIN`. The Trinity scanner recognises
`default.xex` by its XEX2 signature and validates Xbox 360 STFS game packages.
This identifies local game files independently of compatibility with each
emulator build. The scans never pass arguments to those titles.

ORION's standalone integrations hand selected games to a separate PS5 app.
RetroArch runs its own libretro cores. No standalone emulator runs embedded in
ORION. When the PS5 launch helper returns to ORION, ORION restores the last
launched game's platform and row if the game is still available.

### Title options in ORION

Highlight a title and press **Square** to open its per-game controls.
PS5SX2, PS5SX3, PSP5, Porpoise and SwanStationPS5 use the Game Settings panel where ORION can identify
the relevant per-game profile. Other platforms open Game Options with an
**Emulator settings** entry for the associated installed emulator. **Triangle**
opens Game Options for the highlighted emulator game, and **R3** opens the
platform's emulator page. Suitable cheats and patches that ORION can
read show their current state under the preview.

- **PS5SX3:** Square opens a dedicated Game Settings panel. In the PS3
  library, Triangle opens Game Options and L2 opens search. Game Settings
  shows the selected title ID and edits its
  `game_configs/config_<TITLE_ID>.yml` beside the installed emulator. The file
  in `game_configs_wiki` is a title-specific recommendation source. Custom
  values take precedence. ORION creates the custom file on the first save
  and preserves existing keys and comments when editing supported scalars.
  [Custom configuration example](https://github.com/Lucidic15/ps5sx3-gta4-fix/tree/378994de0261a2071d81a48d532f652bd14870f0)
  [PS5SX3 Network configuration examples](https://github.com/Lucidic15/ps5sx3-rpcn-configs/tree/d37912f44ada270375018abc0ec79e6ba8d03f5e)

  The editable set covers SPU XFloat and RSX FIFO accuracy, resolution
  scale and output scaling, audio buffering, buffer duration and time
  stretching, and Internet connection, PSN status and UPnP. Some values
  overlap with ARMSX3. ORION uses PS5SX3 examples to identify fields.
  [ARMSX3 value definitions](https://github.com/ARMSX2/ARMSX3/blob/HEAD/rpcs3/Emu/system_config_types.cpp)

  Edits are staged until Save. The Advanced Settings page can stage known
  defaults or installed recommendations, exchange supported values through
  `/data/orion/ps5sx3-config-<TITLE_ID>.yml`, or save and restore the prior
  custom profile with a `.orion.bak` file next to it. Use Emulator Defaults
  backs up and disables the custom profile, so the emulator's recommendations
  and defaults take effect. The emulator must start the title again to read
  changes. Its launcher's frame-generation, texture and frame-rate settings,
  the remaining desktop-style options, executable-matched cheat and patch
  controls, save and cache management, direct-game handoff and embedded
  execution still lack verified PS5SX3 interfaces in ORION.
- **PS5SX2:** Square opens the same Game Settings panel. Triangle opens Game
  Options and L2 opens search. The renderer, internal resolution, output
  filtering, frame generation, EE/VU rounding, speedhacks, controller
  options, BIOS fast boot, memory card slot switches and texture replacement
  are backed by verified options from the PS5SX2 frontend. ORION shows the
  game serial and the emulator's last recorded CRC when available.
  [PS5SX2 settings implementation](https://github.com/Swordpdf/PS5SX2/blob/6ca7271e90ae0b7907d602fdd2543ba1796edfb6/ps5/frontend/fe_options.cpp)

  PS5SX2 reads `/data/PCSX2/gs.ini` first, then
  `/data/PCSX2/settings/<disc image stem>.ini`. The latter uses flat
  `key=value` and `section/key=value` lines. ORION preserves unknown lines
  and the global file. If two discovered images share a stem, the shared
  filename prevents independent settings, so ORION refuses to edit that
  profile. Advanced Settings provides backup and restore, custom profile
  activation, fallback to inherited values and configuration exchange through
  `/data/orion/ps5sx2-config-<disc image stem>.ini`. Triangle inside a
  settings category stages its known defaults. Save applies staged changes
  when PS5SX2 next starts the disc. Access to `/data/PCSX2` still requires
  verification on an installed PS5.
  [PS5SX2 boot reader](https://github.com/Swordpdf/PS5SX2/blob/6ca7271e90ae0b7907d602fdd2543ba1796edfb6/ps5/coreorbis/main-boot.cpp)

  ORION preserves existing cheat and patch lines. Individual PNACH toggles,
  compatibility matching, manual renderer fixes, memory card file operations,
  BIOS management, runtime settings and an embedded core are still pending.
- **PSP5 and RetroArch:** Existing CWCheat and soft-patch controls are available
  in the same options sheet when a compatible local file is present.

Emulator-specific cheat and patch catalogues, downloading and installation
still require validated interfaces and version matching. The supplied title
IDs identify separate apps. Replacing those apps requires buildable cores
or emulator source, a PS5 graphics/audio/input host, and hardware testing.
The strongest existing reference for embedding is the PS5 RetroArch port's
libretro host. Its core loader and run loop are separate from ORION's current
launch helper. [PS5 libretro loader](https://github.com/mihawk-99/PS5_RetroArch/blob/HEAD/src/core_loader_ps5.cpp)

In the PSP5 emulator page, ORION can read and change the texture replacement,
texture dumping, USB controller and frame generation switches that are present
in the installed version's `config/psp5.txt`. **Reset PSP5 options** restores
those switches to the upstream defaults and leaves other entries, including
per-game cheats, intact. [PSP5 configuration source](https://github.com/tsuramatsu1/psp5/blob/HEAD/src/ui/PS5Prefs.cpp)

| Emulator | In-game shortcut provided by the emulator |
| --- | --- |
| [PS5SX2](https://github.com/Swordpdf/PS5SX2#controls) | Hold L1 + R1 and click the touchpad to return to the emulator shelf. |
| [SwanStationPS5](https://github.com/darkxex/SwanStationPS5#controls) | Hold L3 + R3 for one second to open the game menu, using the default binding. |
| [Genesis Plus GX PS5](https://github.com/MisterTemaki/genplusgxPS5) | Press L3 + R3 to open the emulator menu. |
| [MegaStation](https://github.com/JJBurtenshaw/MegaStation-PS5) | Choose Touchpad + R3, L3 + R3, or Options + Touchpad in the emulator's controls settings to open the game menu. |
| [EglantinePS5](https://github.com/heydemoura/EglantinePS5/blob/HEAD/docs/FORWARDER.md) | Press Touchpad + L1 to leave the game. A forwarded session launched with `--exit-after-game` closes the emulator. |

The PS button's Close Game action can use ORION's return helper across titles
when the return setting is enabled.

## Gameplay previews

Copy a local clip into `/data/orion/media` using FTP or a file manager.
The original `/data/orion/videos` folder is also searched. Name it after the
displayed title or ID, such as `PPSA90101.mp4`. The PS5 app plays the
full MP4 with its audio on a loop after the selection settles. Playback stops when
you change selection. Reduced motion disables autoplay.

The PS5 build accepts local H.264, HEVC and MPEG-4 video in MP4 up to 1080p
and 2 GiB. The video is centre-cropped to fill the preview. ORION decodes
on a worker and downsamples previews to a maximum
of 320 pixels on the longest side and 10 frames per second. It keeps up
to eight decoded frames queued and releases frames after display. Animated
GIF and WebP still work. The `.url` option accepts an HTTPS address for a
GIF or WebP. Keep the animated-image input under 8 MiB and its decoded
frames within 24 MiB. You can convert an oversized recording on your PC.

```sh
python3 tools/import-gameplay.py recording.mp4 PPSA90101 media
```

## Native recompilations

The Recomp Games tile and global search include these native PS5 apps when
the scanner or registered-title cache finds them. They use the existing PS5
title launcher, artwork and metadata paths.

| App | Title ID | Source |
| --- | --- | --- |
| Def Jam: Fight for NY | `PPSA92046` | [Upstream installation guide](https://github.com/elripalda/defjam-ps5#installation) |
| Eternal Darkness | `PPSA99314` | [Upstream title metadata](https://github.com/griches/PS5_EternalDarkness/blob/HEAD/ps5/sce_sys/param.json) |
| Midnight Club: Los Angeles | `PPSA99779` | [Upstream PS5 instructions](https://github.com/holdmysocks/mcla-recomp) |

## Launch and lifecycle capabilities

A direct handoff passes the selected game to another PS5 process. The
launch helper can reopen ORION from its saved selection when that process
closes where the platform permits it. Returning to an emulator's shelf
does not close its process. The checkpoints for external launches restore
the title, platform, search, sort and storage filter. They do not preserve
an in-memory ORION session.

| Engine | Direct handoff implemented | Configuration in ORION | Return path |
| --- | --- | --- | --- |
| Native PS4 / PS5 | Selected title through the OS | CheatRunner integration for supported titles | OS closes the game, then helper can restore the checkpoint |
| PS5SX3 | Matching installed PS5SX3 game tile | Per-title YAML | Helper on tile process close, pending console verification |
| PS5SX2 | Disc-image launch file | Per-image INI | Helper on process close |
| PSP5 | No verified direct launch interface | Per-disc PPSSPP graphics, frame skipping and audio, plus CWCheat and supported PSP5 preferences | Pending |
| SwanStationPS5 / PSwanStation | Supported disc arguments | Per-disc frontend settings in SwanStationPS5, player and library settings in PSwanStation | Helper on process close |
| Porpoise | Supported Wii and GameCube arguments | Per-disc settings and library settings | Separate app exit after game where supported |
| Porpoise2 | Detection | Library settings | Pending |
| Genesis Plus GX PS5 / MegaStation | Supported file arguments | Per-ROM INI for Genesis Plus GX, player and library settings for MegaStation | Helper on process close |
| XPSemu | Single-file launch note | Per-title profile for identified ISO games | Helper on process close |
| Trinity 360 | Discovery | Game folders | Pending |
| PS5X360 | Supported game argument | Player and library settings | Helper on process close |
| EglantinePS5 / Eglantine2PS5 | Forwarder arguments for supported installed builds | Player and library settings | Separate app exit after game where supported |
| PS5-ECAM | Supported game arguments | Player and library settings | Separate app exit after game where supported |
| PS5-ECAM2 | Detection | Library settings | Pending |
| PSFlycast | Detection | Library settings | Pending |
| RetroArch cores including N64 where installed | Core and game arguments | Existing RetroArch options | Helper on process close |

The current build has no in-process emulator backend. Universal runtime
navigation, clean engine shutdown and crash recovery remain open. The
listed handoffs need physical PS5 verification, including whether the
installed builds suppress their menus and honour Launcher Lock Mode.

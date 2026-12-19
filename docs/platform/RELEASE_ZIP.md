# The app folder and the release ZIP

Every build creates and validates `dist/<TITLE_ID>/`, the complete title
folder. It is the only build output:

```bash
make app
```

On Windows, `./build.ps1` runs the same build through WSL.

Tagged GitHub Releases and every CI build attach a `.zip` containing that
folder and its `SHA256SUMS`, and nothing else. To install a release, extract
the ZIP and upload its `<TITLE_ID>/` folder to `/data/homebrew`; see
[Deployment](DEPLOYMENT.md).

No filesystem image is built. The `.ffpkg` (UFS2) and `.ffpfsc` (compressed)
images of earlier versions are gone, with `make ffpkg`, `make ffpfsc`,
`make packages` and the `DEPLOY_FORMAT` variable. If an old
`<TITLE_ID>.ffpkg` or `<TITLE_ID>.ffpfsc` is still in `/data/homebrew`, delete
it before installing the folder (`make undeploy` removes it together with
the folder): a folder and an image with the same title ID must not both be in
the loader's scan paths.

This project does not create a signed retail PKG/FPKG container.

## Bundled Xbox 360 runtime build

A build with a patched PS5X360 runtime can start Xbox 360 games inside the
Limitless title. The game runs in a fresh process, with Limitless restoring
the selected game after the emulator returns.

Apply `tools/ps5x360-limitless.patch` to PS5X360 revision
`0a178708ea2138413eea60eb7625496457455137`. Build the patched PS5 runtime
with the [upstream toolchain](https://github.com/BrinooTk/PS5X360/blob/0a178708ea2138413eea60eb7625496457455137/docs/BUILD.md).
Stage its signed `eboot.bin` as `ps5x360.bin` and put its runtime assets
and third-party notices in the stage's `assets/` directory. Pass the
absolute stage path as `LIMITLESS_PS5X360_STAGE` when running `make app`.
The ZIP will contain the runtime under the same title folder.

## Bundled PSP runtime build

Apply `tools/psp5-limitless.patch` to PSP5 revision
`d7e15a035563ba32f2f0691e4111b56c86724f44` and run the [upstream build](https://github.com/tsuramatsu1/psp5/blob/d7e15a035563ba32f2f0691e4111b56c86724f44/README.md#building).
Place the patched title folder and its license notices in the stage
directory, then pass its absolute path as `LIMITLESS_PSP5_STAGE` to
`make app`. This can be combined with `LIMITLESS_PS5X360_STAGE`.

The PSP runtime uses its own `psp5/memstick` and `psp5/config` directories
inside Limitless. The PSP game library also scans external `PSP/GAME`
directories. Exiting a game returns to Limitless and restores the selection.
The launcher reads PSP and PS2 disc metadata from CHD images when the target
libchdr archive is installed under `.deps/native/limitless-chd`. The build
uses that directory automatically. Set `LIMITLESS_CHD_PREFIX` to use another
repository-relative directory with the target archive and headers.

## Bundled PlayStation runtime build

Apply `tools/swanstation-limitless.patch` to SwanStationPS5 revision
`0a97ead8ad97d760d9c6f40f32f1fd74c5a3be80` and build its PS5 title
folder. Pass that folder's absolute path as `LIMITLESS_SWANSTATION_STAGE`
when running `make app`. The bundle retains SwanStationPS5's existing
`/data/SwanStationPS5` layout for games, BIOS files, saves, and profiles.
Update the bundled runtime by installing a newer Limitless build.

## Bundled GameCube and Wii runtime build

Apply `tools/porpoise-limitless.patch` to the
[Porpoise 5.0 release source](https://github.com/elripalda/Porpoise-Dolphin-Emulator-for-PS5/tree/v5.0).
Build its PS5 title folder. The patched build can use the verified Dolphin
core and Sys assets from the official 5.0 release via `PORPOISE_RELEASE_CORE_DIR`.
Pass the patched title folder as `LIMITLESS_PORPOISE_STAGE` when building
Limitless. The bundle reuses the existing Porpoise data directory and profiles.
Runtime updates ship with Limitless.

## Bundled PlayStation 2 runtime build

Use [PS5SX2 revision 6ca7271e90ae0b7907d602fdd2543ba1796edfb6](https://github.com/Swordpdf/PS5SX2/tree/6ca7271e90ae0b7907d602fdd2543ba1796edfb6).
Apply [the Limitless patch](../../tools/ps5sx2-limitless.patch), prepare the
dependencies described in PS5SX2's `ps5/docs/build-dependencies.md`, and
compile `ps5/coreorbis/Makefile.vk`. Set `LIMITLESS_BUNDLED=1` when running
`ps5/coreorbis/link-radv.sh`. Stage the signed `eboot.bin`, the upstream
`bin/resources` directory as `resources/`, and `COPYING.GPLv3`. Point
`LIMITLESS_PS5SX2_STAGE` at that directory when running `make app`.

The bundled executable runs under the Limitless title. It reads the selected
disc image from a consumed launch request, loads settings and save data from
`/data/PCSX2`, and returns to Limitless through the emulator's in-game back
action. With the upstream default mapping, hold L1 + R1 and click the touchpad to return.
The console needs access to the selected disc image and a usable PS2 BIOS.
Verify game boot, settings, memory-card persistence, and return on hardware.

## Bundled original Xbox runtime build

Use [XPSemu revision eb2704be22792747adee08779bb6fb3a65f69a0c](https://github.com/ZiZc3/XPSemu/tree/eb2704be22792747adee08779bb6fb3a65f69a0c)
and apply [the Limitless patch](../../tools/xpsemu-limitless.patch).
Use XPSemu's native-core build in `tools/build.sh` with
`LIMITLESS_BUNDLED=1 RELEASE=1`. Set `XPSEMU_DEPS` to the third-party
source directory laid out by XPSemu's `tools/deps.sh`, with the ImGui
revision from `subprojects/imgui.wrap` available as `imgui/`.
Provide the PS5 Vulkan tree with built RADV in `PS5_VULKAN`, the PS5
native packager in `PS5_NATIVE_TOOL`, and the PS5 curl dependencies
in `XPSEMU_CURL_PREFIX`. Build curl with mbedTLS and install the SDL3
headers under `ps5/deps/prefix/include`. The verified dependency revisions
are listed below.

Stage the resulting `eboot.bin` and `imports.txt` beside the upstream
`LICENSE`. Stage `core/mods` as `mods/` and
`ps5/framegen/network/network.fgw` as `framegen/network.fgw`.
Pass this directory as `LIMITLESS_XPSEMU_STAGE` to `make app`.

The runner loads the game's saved XPSemu profile and builds the same launch
options as XPSemu's dashboard. Settings, the Xbox hard drive, and saves use
`/data/xpsemu`. Click the touchpad during play, then choose **Back to home**
in the XPSemu quick menu to return to the selected game in Limitless.
Verify gameplay, saving, and return on a physical PS5.

| Dependency | Revision |
| --- | --- |
| volk | `0b17a763ba5643e32da1b2152f8140461b3b7345` |
| glslang | `b5782e52ee2f7b3e40bb9c80d15b47016e008bc9` |
| VulkanMemoryAllocator | `1d8f600fd424278486eade7ed3e877c99f0846b1` |
| libslirp | `3ad1710a96678fe79066b1469cead4058713a1d9` |
| SPIRV-Reflect | `add6af02277f4dbe88319e90612cdc1721bf9815` |
| libchdr | `72db197125ab29f1ef3bec4066884ec0e10851c8` |
| ImGui | `b911105fca3ca1b025706dd168e5798070f143a1` |
| nv2a_vsh_cpu | `1ae9f75548407cc4aa58f94f67c908fa6e917cc9` |

## Bundled Switch and Switch 2 runtime build

Use [EglantinePS5 revision 75a552ff945521eb31adf34f34ccb73a003809dc](https://github.com/heydemoura/EglantinePS5/tree/75a552ff945521eb31adf34f34ccb73a003809dc)
and apply [the Limitless patch](../../tools/eglantine-limitless.patch).
Prepare the upstream native SDK, FFmpeg with dav1d, and isolated RADV
dependencies as described in EglantinePS5's build guide. Build the runtime
with `LIMITLESS_BUNDLED=1 EDEN_PS5_VULKAN=ON EDEN_VULKAN_DRIVER=RADV
bash tools/build-headless-native.sh --graphics`. Use a fresh CMake build
directory if switching between bundled and standalone builds.

Run `LIMITLESS_BUNDLED=1 bash tools/package-headless-native.sh --integration`
to stage the signed executable, UI assets, and license. Pass the staged
directory as `LIMITLESS_EGLANTINE_STAGE` to `make app`.

Both libraries use the same runtime and preserve existing EglantinePS5
data in `/data/eglantineps5`. The bundled runtime uses the filesystem
access available to the Limitless title. Keep your own game files,
keys, and firmware in the game-files directory configured for EglantinePS5.
The bundle consumes one launch request and returns to Limitless when the
game exits through EglantinePS5's Touchpad + L1 shortcut. Verify boot,
settings, save persistence, and return for both systems on hardware.

If the pinned timezone archive is unavailable, set `EDEN_TZDB_PATH` to an
extracted Switch-format timezone database. The cloud build used the upstream
[221202 public-domain timezone archive](https://github.com/lat9nq/tzdb_to_nx/releases/tag/221202)
because the pinned 230326 host was blocked.

## Bundled Dreamcast runtime build

Use [PSFlyCast revision 31c6b596cd5e24e79c656b6eaa9b93d687a83bc5](https://github.com/Press5elect/PSFlycast/tree/31c6b596cd5e24e79c656b6eaa9b93d687a83bc5)
and apply [the Limitless patch](../../tools/psflycast-limitless.patch).
Prepare the pinned PS5 SDK and Vulkan driver and build FFmpeg following
the upstream build instructions. Run `LIMITLESS_BUNDLED=ON bash
shell/ps5/build.sh` in a fresh bundled CMake build tree. Pass
`build-ps5/dist/PPSA99247` as `LIMITLESS_PSFLYCAST_STAGE` to `make app`.

Limitless discovers CHD, GDI, CDI and CUE games in `/data/psflycast/games`
and supported PSFlyCast folders on attached storage. It also scans local
game folders configured in PSFlyCast’s `folders.cfg`. The bundled runtime
uses `/data/psflycast` for configuration and saves, or reuses the
standalone app's data directory when its `emu.cfg` is already present.
Once PSFlyCast has recorded the game's internal ID on its first boot,
Square opens the supported per-game settings. Click the touchpad
in-game and choose **Quit game** to return to the selected title in
Limitless. Verify gameplay, saving, settings, and return on a physical PS5.

## Bundled Wii U, Nintendo DS and Nintendo 3DS runtime build

Apply [the Limitless patch](../../tools/playtendoh-limitless.patch) to
[Playtendoh revision ab7537101937782cf100654b19ecdec0640b7759](https://github.com/premohq/PlayTendoh/tree/ab7537101937782cf100654b19ecdec0640b7759).
Follow upstream's pinned SDK and RADV build instructions, then run
`LIMITLESS_BUNDLED=ON PLAYTENDOH_REPORT_URL='' make package CORES=azahar,melonds`.
Cemu is part of the main executable. The package links Azahar and melonDS
and leaves the other Playtendoh runtimes out. Pass
`build/app/PPSA99360` as `LIMITLESS_PLAYTENDOH_STAGE` to Limitless's `make app`.

Limitless reads Playtendoh's library and settings in `/data/ps5cemu`
and scans the local folders configured there, along with the default
`/data/cemu/games`, `/data/melonds/games`, and `/data/azahar/games` folders.
Square edits supported settings for the selected title. Wii U titles and
archived games may need a successful first scan for their game ID.
Press Touchpad + Options during gameplay and hold Cross on **Quit to the
library** to restore the selection in Limitless. The bundled build uses Limitless's title identity
and access to local files. Verify direct launch, settings and return for
each system on a physical PS5.

Azahar reads supported encrypted cartridge images (NCSD, usually `.3ds` or
`.cci`) using keys supplied in `/data/azahar/sysdata/aes_keys.txt`. Seed-encrypted
cartridges also need their matching seed in Azahar's seed database. Cartridge
reads are decrypted in memory. The existing authorization requirements for
encrypted CIA installation still apply. Decrypted cartridges use the same
library entry and launch flow.

The Nintendo DS icon is from RetroArch's XMB Monochrome icon set.

## Bundled Genesis Plus GX and Snes9x builds

Apply [the Genesis Plus GX patch](../../tools/genplusgx-limitless.patch) to
[revision 4565dacefc5d2de04abea4ed378e7e73ddf71d34](https://github.com/MisterTemaki/genplusgxPS5/tree/4565dacefc5d2de04abea4ed378e7e73ddf71d34).
Apply [the Snes9x patch](../../tools/snes9x-limitless.patch) to
[revision 51350a8d34c3b4884516991c0944168c5290b782](https://github.com/MisterTemaki/snes9xPS5/tree/51350a8d34c3b4884516991c0944168c5290b782).
Build the patched sources using each project's PS5 `make app` target.
Stage each signed `eboot.bin` with its source license as `LICENSE.txt`
for Genesis Plus GX and `LICENSE` for Snes9x. Pass the directories as
`LIMITLESS_GENPLUSGX_STAGE` and `LIMITLESS_SNES9X_STAGE` to `make app`.

Genesis Plus GX keeps its saves and settings in `/data/genplus`. Snes9x reads
the user's defaults from `/data/snes9x/snes9x-ps5.ini` and applies overrides
from `/data/snes9x/game-settings`. The staged builds use the upstream
CPU renderer. The runtimes consume a launch request and return to Limitless
when the game exits. On-console playback, profile application and return
require verification on a physical PS5.

## Bundled Beetle PCE build

Apply [the Beetle PCE patch](../../tools/beetlepce-limitless.patch) to
[revision df83e9d1fc7983f79920c550f26264409dfcd9da](https://github.com/MisterTemaki/beetlepcePS5/tree/df83e9d1fc7983f79920c550f26264409dfcd9da).
Build the patched PS5 `make app` target and stage the signed executable
beside `COPYING`. Pass the stage as `LIMITLESS_BEETLEPCE_STAGE` to `make app`.
The CPU renderer uses the existing `/data/pce` layout, including
`/data/pce/bios` for optional CD System Cards and `/data/pce/game-settings`
for per-game overrides. Verify gameplay and return on a physical PS5.

## Bundled FBNeo for Neo Geo and Neo Geo Pocket

Apply [the FBNeo patch](../../tools/fbneo-limitless.patch) to
[revision eecf6bba7deafb011b1a3a08fd01459da59ac314](https://github.com/MisterTemaki/fbneo-ps5/tree/eecf6bba7deafb011b1a3a08fd01459da59ac314).
Build the PS5 `make app GPU=0` target. Stage the signed executable and
`LICENSE.md` alongside `neo-geo.txt`, one set name per line from the
upstream arcade DAT entries whose sourcefile is `neogeo/d_neogeo.cpp`.
Leave BIOS entries out of the list. Pass the stage as
`LIMITLESS_FBNEO_STAGE` to `make app`.

Place matching game sets and the existing BIOS beside one another in
`/data/fbneo/roms` or a supported external FBNeo folder. Settings and saves
stay in `/data/fbneo`. Stage a `neo-geo-pocket.txt` list from the Pocket
drivers compiled in `d_ngp.cpp`, with the `ngp_` driver prefix and without
the BIOS driver. Use the prefixed set name for each Pocket archive and place
the matching `ngp.zip` BIOS beside the games.

## Bundled PSGopher for Nintendo 64

Apply [the PSGopher patch](../../tools/psgopher-limitless.patch) at
[revision d122736b85c77158fb3113ba5afc90d735696ba7](https://github.com/Press5elect/PSGopher/tree/d122736b85c77158fb3113ba5afc90d735696ba7).
Build according to PSGopher's pinned Gopher64 and Crux2 instructions using
Rust nightly with `rust-src` and a working `libclang`. Pass its
`dist/PPSA99280` as `LIMITLESS_PSGOPHER_STAGE` to Limitless's `make app`.
The packaged runtime uses `/data/psgopher` and keeps the required
PSGopher by Press5elect attribution beside its assets. The Nintendo 64
library scans `/data/psgopher/roms` and corresponding removable-drive
folders. Verify direct launch, profile application and return on console.

## Bundled YmirStation for Sega Saturn

Apply [the YmirStation patch](../../tools/ymirstation-limitless.patch) to
[YmirStation revision 4ff4c1d71ead457b5dcf25800172735c04b36b77](https://github.com/JJBurtenshaw/YmirStation-PS5/tree/4ff4c1d71ead457b5dcf25800172735c04b36b77).
Build with `SYSTEM=saturn`, Ymir at `54e7e6ab`, and the source's pinned
submodules. Pass `dist/PPSA98642` as `LIMITLESS_YMIRSTATION_STAGE`.
Limitless discovers games under `/data/YmirStation/games`,
`/data/YmirPS5/games`, and their removable-drive counterparts. Saturn BIOS
files go under `/data/YmirStation/bios`. Limitless game overrides are stored
in `/data/YmirStation/game-settings`. Verify direct launch, per-game
settings and return on console.

## Bundled Stella PS5 for Atari 2600

Apply [the Stella patch](../../tools/stella-limitless.patch) to
[revision 4ffcaa53ac8060e361461fb1999e6b3aac196dd2](https://github.com/MisterTemaki/stellaPS5/tree/4ffcaa53ac8060e361461fb1999e6b3aac196dd2).
Run `make -C ps5 app` using the PS5 Payload SDK. Set
`LIMITLESS_STELLA_STAGE` to `ps5/build/app/PPSA99927` when building
Limitless. The Atari 2600 library is in the RetroArch submenu. Stella uses
`/data/stella` for ROMs, saves and game settings. Check launch and return on
physical hardware.

## Bundled Capy Mobile for Java ME

Apply [the Capy Mobile patch](../../tools/capymobile-limitless.patch) to
[revision d5cc740f74defcc552c00dadc83b4a42bc6805ca](https://github.com/khalifa007/CapyMobile/tree/d5cc740f74defcc552c00dadc83b4a42bc6805ca)
and run the upstream `build.sh` with its pinned native build tools. Include
Capy Mobile and noJMe license texts as `licenses/LICENSE-Capy-Mobile.txt`
and `licenses/LICENSE-noJMe.txt` in the output, then set
`LIMITLESS_CAPYMOBILE_STAGE` to that output directory. Add J2ME `.jar` files
to `/data/capy-mobile/games`. The scanner also recognizes games from an
older standalone installation. Square opens phone screen, picture, and
speed settings. In the game, Options opens a menu with an exit action.

## Additional bundled emulators

Each runtime consumes a one-time launch request from Limitless and returns
through the Limitless executable. The device still needs a compatible PS5
homebrew environment. Keep the full PPSA99062 directory together.

| Emulator | Source adapter | Build stage variable | Game folder |
| --- | --- | --- | --- |
| Arcade-PS5 | [Arcade adapter](../../tools/arcade-ps5-limitless.patch) | `LIMITLESS_ARCADE_STAGE` | `/data/arcade/roms` |
| PS5GBAX | [GBA adapter](../../tools/ps5gbax-limitless.patch) | `LIMITLESS_GBAX_STAGE` | `/data/PS5GBA/games` |
| PS5GBCX | [GB and GBC adapter](../../tools/ps5gbcx-limitless.patch) | `LIMITLESS_GBCX_STAGE` | `/data/PS5GBC/games` |
| Ruffle Flash PS5 | [Ruffle adapter](../../tools/ruffle-flash-limitless.patch) | `LIMITLESS_RUFFLE_STAGE` | `/data/ruffle/games` |
| Furry5ZX | [Furry5ZX adapter](../../tools/furry5zx-limitless.patch) | `LIMITLESS_FURRY5ZX_STAGE` | `/data/Furry5ZX/roms` |
| Supermodel PS5 | [Supermodel adapter](../../tools/supermodel-limitless.patch) and [StubStation adapter](../../tools/supermodel-station-limitless.patch) | `LIMITLESS_SUPERMODEL_STAGE` | `/data/supermodel/roms` |
| fceuxs5 | [fceuxs5 adapter](../../tools/fceuxs5-limitless.patch) | `LIMITLESS_FCEUXS5_STAGE` | `/data/fceuxs5/roms` |

Set each stage variable to its signed title directory. Arcade uses the complete
arcade driver catalog from its pinned MAME revision
`8f90a8135ef402e04042160537b76cf6b17bcfa5`. The handheld ports also need the
Porpoise frontend assets from the same upstream Porpoise tree used by Limitless.
For fceuxs5, Limitless provides the launch presentation and the build excludes
the upstream standalone intro and soundtrack. Test launch, settings changes
and return on physical hardware for each platform.

## Bundled Manage Games tools

Limitless launches these utilities as separate processes under its own title.
On normal exit, the utility reloads Limitless and the launcher restores the
highlighted Manage Games row. Each stage is optional in a source build.

| Utility source revision | Patch | Stage variable |
| --- | --- | --- |
| [Chiral FTP at d3630cc](https://github.com/Herbrax/Chiral-FTP/tree/d3630cc2c3243edd67d2b5e221122cbe3cbe3aa7) | `tools/chiral-ftp-limitless.patch` | `LIMITLESS_CHIRAL_STAGE` |
| [Art Swap at 326e1d8](https://github.com/griches/PS5_ArtSwap/tree/326e1d82d4af49116c0bc6b4ff1f0acbefd835b3) | `tools/artswap-limitless.patch` | `LIMITLESS_ARTSWAP_STAGE` |
| [Garlic Save Companion at 8eadbe8](https://github.com/earthonion/garlic-save-companion/tree/8eadbe82ff9a1bcb1e0f8efd9e3b327bf543de6a) | `tools/garlic-limitless.patch` | `LIMITLESS_GARLIC_STAGE` |

Apply the corresponding patch, run the upstream PS5 build, and pass the
absolute path to its staged title folder to `make app`. Chiral FTP uses the
storage access already available to Limitless and is updated through the
Limitless package. This build uses PacBrew's libmicrohttpd 1.0.1. Art Swap's
stage uses the Crux2 RADV archive and must have the same `libc.prx` as Limitless.
Art Swap and Garlic retain their upstream local helper and console permission
requirements. The bundle includes their assets and third-party notices.

[Torrent & DL at c21f8e8](https://github.com/MounirHero/Torrent-DL/tree/c21f8e89ae503eb6ea086cacefb76100984d1649)
requires native build dependencies absent from its source tree, including
Capstone and the streaming libraries. The executable and asset pack in the
repository are Git LFS pointers. This build has no bundled Torrent & DL runtime.

## PS Vita library and Vita3K port

The PS Vita tab reads installed Vita3K titles from `/data/Vita3K/ux0/app`.
The same `Vita3K/ux0/app` layout is scanned on mounted expansion and USB
storage. Each title directory must contain `eboot.bin` and
`sce_sys/param.sfo`. The library uses `sce_sys/icon0.png` when present.
For a custom Vita folder, select the storage root, its `ux0` directory, or
`ux0/app` directly.

The console port is being developed against
[Vita3K revision addc221](https://github.com/Vita3K/Vita3K/tree/addc221266846c64886d9eef4b3605a5af3a1d31)
and its pinned submodules. Apply `tools/vita3k-ps5-platform.patch` to the
fully populated source tree with `patch -p1`. The patch adds an SDL-only
frontend with a PS5 AudioOut driver and DualSense input, RADV display
integration, the Dynarmic executable allocator, and an installed-title
launch request. The cross-build uses the PS5 SDK's `prospero-clang` and
`prospero-clang++`, `SDL_UNIX_CONSOLE_BUILD=ON`, and the PS5 PacBrew sysroot
as `VITA3K_PS5_PORTS`. Set CMake's system name to `FreeBSD`, its system
processor to `x86_64`, and its try-compile target type to `STATIC_LIBRARY`.
Use the PS5 PacBrew OpenSSL and curl archives when configuring. Then run
`tools/link-vita3k-ps5.sh BUILD SDK SDK_SOURCE VULKAN RADV_ARCHIVE PS5_PORTS`.
This uses the selected RADV archive and SDK, checks console imports, and
writes the signed executable to `BUILD/ps5/eboot.bin`.

Start a title from the PS Vita tab. The DualSense touchpad supplies Vita touch
input, and clicking it switches between the front and rear touch surfaces.
Press L1 and Options together to pause or resume the game. In the per-game
System settings, choose a keyboard language or inherit Vita3K's language list.
Hold L1, R1, L2, R2, L3, and R3 for two seconds to exit and restore the library
selection.
Use an installed Vita3K filesystem with the usual firmware and font data.

The PS Vita library works without an emulator runtime. To package a signed
runtime, point `LIMITLESS_VITA3K_STAGE` at a folder containing `eboot.bin`,
`COPYING.txt`, `data/`, and `shaders-builtin/` when running `make app`.
Playback still requires a PS5 validation run covering game startup,
graphics, audio, controls, and return.

The current PS5 port supplies audio output. Microphone and camera input
and reverse DNS are still unavailable in the console frontend.

## Independent runtime update assets

After a compatible Limitless title folder has been built and verified, prepare
optional runtime-only release assets from that folder:

```bash
python3 tools/package-runtime-updates.py \
  --stage dist/PPSA99062 \
  --inspect-tool build/host/ps5-native-tool \
  --base-checksums dist/release/SHA256SUMS \
  --output dist/runtime-updates \
  ps5sx2 psp5 swanstation ps5x360
```

Use the actual path of the full release's checksum file. The output contains
one ZIP per selected runtime and a checksum file that preserves the current
release entries. Attach the ZIPs and the combined checksum file to the same
Limitless release tagged with the staging folder's `contentVersion`.
Limitless looks up the release for its installed version so a newer launcher
release does not hide compatible runtime packages. Each ZIP includes the title
identity and one runtime binary. The installer replaces only that binary. If a runtime
change requires new assets, libraries, or configuration shipped with the app,
include it in a full Limitless release.

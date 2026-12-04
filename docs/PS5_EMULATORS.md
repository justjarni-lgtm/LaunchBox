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
| SwanStationPS5 | PlayStation 1 | Catalogue | [RecompStore listing](https://www.recompstore.com/emulators) |
| PSwanStation | PlayStation 1 | Integrated | [RecompStore listing](https://www.recompstore.com/emulators) |
| PSP5 / PPSSPP | PlayStation Portable | Catalogue — check the current PS5 port/build | [RecompStore listing](https://www.recompstore.com/emulators) |

## Nintendo

| App | System | Status | Upstream |
| --- | --- | --- | --- |
| Porpoise | GameCube, Wii | Integrated | [elripalda/Porpoise](https://github.com/elripalda/Porpoise) |
| PS5-ECAM | Wii U, 3DS, DS, Switch | Integrated | [premohq/PS5-ECAM](https://github.com/premohq/PS5-ECAM) |
| ProsperoEden | Switch | Integrated | [Swordpdf/ProsperoEden](https://github.com/Swordpdf/ProsperoEden) |
| ForgeNX | Switch | Catalogue — experimental | [RecompStore listing](https://www.recompstore.com/emulators) |
| EglantinePS5 | Switch 2 | Catalogue — very experimental | [RecompStore listing](https://www.recompstore.com/emulators) |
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
| Genesis Plus GX PS5 | Mega Drive/Genesis and related Sega systems | Catalogue | [RecompStore listing](https://www.recompstore.com/emulators) |
| MegaStation | Multi-system Sega | Catalogue | [RecompStore listing](https://www.recompstore.com/emulators) |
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
| Trinity 360 | `PPSA83600` | Detection only |
| PSP5 | `PPSA99131` | Detection only |
| PS5SX2 | `PPSA99203` | Scanning and launch handoff |
| SwanStationPS5 | `PPSA98510` | Detection only |
| PS5SX3 | `PPSA99303` | Detection only |
| Porpoise | `PPSA99764` | Scanning and launch handoff |
| Genesis Plus GX PS5 | `PPSA99921` | Detection only |
| MegaStation | `PPSA98645` | Detection only |
| XPSemu | `PPSA97358` | Single-file scanning and launch handoff |
| EglantinePS5 | `PPSA98515` | Detection only |
| PS5-ECAM | `PPSA99360` | Scanning and launch handoff |

Existing integrations for PSwanStation and PS5X360 retain their separate release
IDs and launch paths.

## Integration notes

ORION's existing scanner and direct-launch code currently integrates RetroArch,
Porpoise, PS5SX2, PSwanStation, ProsperoEden, PS5-ECAM, PS5X360 and XPSemu. The other
entries above are included in the discovery catalogue, not falsely advertised
as already scanned or directly launchable. In particular, PS5SX3 has its own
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

## Native recompilations

The Recomp Games tile and global search include these native PS5 apps when
the scanner or registered-title cache finds them. They use the existing PS5
title launcher, artwork and metadata paths.

| App | Title ID | Source |
| --- | --- | --- |
| Def Jam: Fight for NY | `PPSA92046` | [Upstream installation guide](https://github.com/elripalda/defjam-ps5#installation) |
| Eternal Darkness | `PPSA99314` | [Upstream title metadata](https://github.com/griches/PS5_EternalDarkness/blob/HEAD/ps5/sce_sys/param.json) |
| Midnight Club: Los Angeles | `PPSA99779` | [Upstream PS5 instructions](https://github.com/holdmysocks/mcla-recomp) |

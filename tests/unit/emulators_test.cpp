// ORION Media Center - Tests: RetroArch's cores and content as library entries.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later
//
// tests/fixtures/retroarch is an invented RetroArch folder: three cores, two
// systems with games, one system with no core and one with only a file no
// core takes. Starfall Racer has RetroArch box art, Moon Garden an ES-DE
// cover, Comet Post none.

#include "core/save_file.hpp"
#include "core/sha256.hpp"
#include "core/zip.hpp"
#include "library/emulators.hpp"
#include "library/library.hpp"

#include <sys/stat.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

namespace hui
{
namespace
{

library::Title retroarch()
{
    library::ScanOptions options;
    options.roots = {std::string(HUI_SOURCE_DIR) + "/tests/fixtures/retroarch/homebrew"};
    const std::vector<library::Title> titles = library::scan(options);
    EXPECT_EQ(titles.size(), 1u);
    return titles.empty() ? library::Title() : titles.front();
}

TEST(Emulators, ResolvesBundledGamesBySystemWithinASharedTitle)
{
    library::Emulator emulator;
    emulator.apps.resize(2);
    emulator.apps[0].key = "ps5x360";
    emulator.apps[0].title_id = "PPSA99062";
    emulator.apps[0].systems = {"Microsoft - Xbox 360"};
    emulator.apps[1].key = "psp5";
    emulator.apps[1].title_id = "PPSA99062";
    emulator.apps[1].systems = {"Sony - PlayStation Portable"};
    library::Title game;
    game.launcher = "PPSA99062";
    game.system = "Sony - PlayStation Portable";
    EXPECT_EQ(emulator.app_of(game), &emulator.apps[1]);
    game.system = "Microsoft - Xbox 360";
    EXPECT_EQ(emulator.app_of(game), &emulator.apps[0]);
}

TEST(Emulators, ListsEachRealFolderOnce)
{
    // On an exFAT drive ps1 and PS1 are one folder; a link stands in for that
    // here, where the filesystem keeps case.
    const std::filesystem::path drive = std::filesystem::temp_directory_path() / "orion-one-folder";
    std::filesystem::remove_all(drive);
    std::filesystem::create_directories(drive / "ps1");
    std::filesystem::create_directories(drive / "psx");
    std::filesystem::create_directory_symlink(drive / "ps1", drive / "PS1");
    const std::vector<std::string> kept = library::distinct_folders(
        {(drive / "ps1").string(), (drive / "PS1").string(), (drive / "psx").string(),
         (drive / "missing").string(), (drive / "ps1").string()});
    ASSERT_EQ(kept.size(), 2u);
    EXPECT_EQ(kept[0], (drive / "ps1").string());
    EXPECT_EQ(kept[1], (drive / "psx").string());
    std::filesystem::remove_all(drive);
}

TEST(Emulators, FindsRetroArchByNameAndCores)
{
    const library::Title title = retroarch();
    EXPECT_EQ(title.id, "PPSA90120");
    EXPECT_TRUE(library::is_retroarch(title));
    library::Title other = title;
    other.name = "Starfall Arcade";
    EXPECT_FALSE(library::is_retroarch(other));
}

TEST(Emulators, TurnsContentFoldersIntoSystemsAndGames)
{
    std::vector<library::Title> roms;
    const library::Emulator emulator = library::scan_retroarch(retroarch(), &roms);
    ASSERT_EQ(emulator.apps.size(), 1u);
    EXPECT_EQ(emulator.apps.front().key, "retroarch");
    EXPECT_EQ(emulator.apps.front().title_id, "PPSA90120");
    EXPECT_EQ(emulator.cores.size(), 3u);
    ASSERT_EQ(emulator.systems.size(), 2u); // Saturn and Game Boy have no games
    const library::System &ds = emulator.systems[0];
    const library::System &gba = emulator.systems[1];
    EXPECT_EQ(ds.short_name, "DS");
    EXPECT_EQ(ds.games, 1);
    EXPECT_EQ(gba.short_name, "GBA");
    EXPECT_EQ(gba.games, 2);
    EXPECT_EQ(gba.cores.size(), 2u); // mGBA and VBA Next both play it

    ASSERT_EQ(roms.size(), 3u);
    const library::Title *starfall = nullptr;
    for (const library::Title &rom : roms)
    {
        EXPECT_TRUE(rom.is_rom());
        EXPECT_TRUE(library::is_item_id(rom.id)) << rom.id;
        EXPECT_EQ(rom.launcher, "PPSA90120");
        EXPECT_EQ(rom.rom.rfind("/app0/content/", 0), 0u) << rom.rom;
        if (rom.name == "Starfall Racer")
            starfall = &rom;
    }
    ASSERT_NE(starfall, nullptr);
    EXPECT_EQ(starfall->system, "Nintendo - Game Boy Advance");
    EXPECT_EQ(starfall->rom, "/app0/content/Nintendo - Game Boy Advance/Starfall Racer (USA).gba");
    // The same file always gets the same ID.
    EXPECT_EQ(starfall->id, library::rom_id(starfall->rom));
}

TEST(Emulators, RetroLaunchPrefersBundledRuntimeAndFallsBackToCompatibleCore)
{
    std::vector<library::Title> roms;
    auto emulator = library::scan_retroarch(retroarch(), &roms);
    const auto game = std::find_if(roms.begin(), roms.end(), [](const auto &rom)
                                   { return rom.system == "Nintendo - Game Boy Advance"; });
    ASSERT_NE(game, roms.end());
    library::EmulatorApp standalone;
    standalone.key = "gbax";
    standalone.title_id = "PPSA12345";
    standalone.root = "/data/homebrew/PPSA12345";
    standalone.systems = {game->system};
    emulator.apps.push_back(std::move(standalone));

    const auto core = library::retro_player(emulator, *game, "vba_libretro.so");
    ASSERT_NE(core.app, nullptr);
    EXPECT_EQ(core.app->key, "retroarch");
    EXPECT_EQ(core.core, "vba_libretro.so");
    EXPECT_EQ(core.rom, game->rom);

    emulator.apps.back().root = "/app0/gbax";
    emulator.apps.back().starts_games = true;
    const auto native = library::retro_player(emulator, *game, "vba_libretro.so");
    ASSERT_NE(native.app, nullptr);
    EXPECT_EQ(native.app->key, "gbax");
    EXPECT_EQ(native.rom, game->path);
}

TEST(Emulators, RetroLaunchRecognizesAllBundledPorts)
{
    struct Port
    {
        const char *key, *file, *system, *rom;
    };
    const Port ports[] = {
        {"genesisplusgx", "genplusgx", "Sega - Mega Drive - Genesis", "Demo.md"},
        {"snes9x", "snes9x", "Nintendo - Super Nintendo Entertainment System", "Demo.sfc"},
        {"beetlepce", "beetlepce", "NEC - PC Engine - TurboGrafx 16", "Demo.pce"},
        {"fbneo", "fbneo", "SNK - Neo Geo Pocket", "ngp_2048.zip"},
        {"psgopher", "psgopher", "Nintendo - Nintendo 64", "Demo.z64"},
        {"ymirstation", "ymirstation", "Sega - Saturn", "Demo.chd"},
        {"arcadeps5", "arcade", "MAME", "pacman.zip"},
        {"stella", "stella", "Atari - 2600", "Demo.a26"},
        {"gbax", "gbax", "Nintendo - Game Boy Advance", "Demo.gba"},
        {"gbcx", "gbcx", "Nintendo - Game Boy Color", "Demo.gbc"},
        {"ruffle", "ruffle", "Adobe - Flash", "Demo.swf"},
        {"capymobile", "capymobile", "Java ME", "Demo.jar"},
        {"furry5zx", "furry5zx", "Sinclair - ZX Spectrum", "Demo.tap"},
        {"supermodel", "supermodel", "Sega - Model 3", "daytona2.zip"},
        {"fceuxs5", "fceuxs5", "Nintendo - Nintendo Entertainment System", "Demo.nes"},
    };
    library::Emulator emulator;
    for (const auto &[key, file, system, leaf] : ports)
    {
        library::EmulatorApp app;
        app.key = key;
        app.title_id = "PPSA99062";
        app.root = std::string("/app0/") + file;
        app.systems = {system};
        app.starts_games = true;
        emulator.apps.push_back(std::move(app));
    }
    for (const auto &[key, file, system, leaf] : ports)
    {
        SCOPED_TRACE(key);
        library::EmulatorApp app;
        app.key = key;
        app.root = std::string("/app0/") + file;
        EXPECT_EQ(library::retro_runtime(&app), nullptr);
        app.starts_games = true;
        const auto *runtime = library::retro_runtime(&app);
        ASSERT_NE(runtime, nullptr);
        EXPECT_EQ(runtime, app.root + ".bin");
        const std::string rom = std::string("/mnt/usb0/ROMs/") + leaf;
        const auto id = library::rom_id(rom);
        library::Title game;
        game.path = rom;
        game.rom = rom;
        game.launcher = "PPSA99062";
        game.system = system;
        const auto selected = library::retro_player(emulator, game, {});
        ASSERT_NE(selected.app, nullptr);
        EXPECT_EQ(selected.key, key);
        EXPECT_EQ(selected.rom, rom);
        EXPECT_EQ(library::retro_launch_request(app, rom), rom + "\n" + id + "\n");
        EXPECT_TRUE(library::retro_launch_request(app, "relative.zip").empty());
        EXPECT_TRUE(library::retro_launch_request(app, "/roms/Demo\ninjected.zip").empty());
        EXPECT_TRUE(library::retro_launch_request(app, std::string("/roms/A\0B", 9)).empty());
        EXPECT_TRUE(library::retro_launch_request(app, "/" + std::string(4094, 'x')).empty());
        EXPECT_FALSE(library::retro_launch_request(app, "/" + std::string(4093, 'x')).empty());
        app.root = std::string("/data/homebrew/") + file;
        EXPECT_EQ(library::retro_runtime(&app), nullptr);
    }
}

// content/gba beside content/Nintendo - Game Boy Advance: one system, both
// folders' games on it.
TEST(Emulators, ShortContentFoldersJoinTheirSystem)
{
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "orion-short-folder";
    std::filesystem::remove_all(root);
    std::filesystem::copy(std::string(HUI_SOURCE_DIR) + "/tests/fixtures/retroarch/homebrew", root,
                          std::filesystem::copy_options::recursive);
    const std::filesystem::path gba = root / "PPSA90120" / "content" / "gba";
    std::filesystem::create_directories(gba);
    std::ofstream(gba / "Paper Kite (USA).gba") << "rom";
    library::ScanOptions options;
    options.roots = {root.string()};
    const std::vector<library::Title> titles = library::scan(options);
    ASSERT_EQ(titles.size(), 1u);
    std::vector<library::Title> roms;
    const library::Emulator emulator = library::scan_retroarch(titles.front(), &roms);
    ASSERT_EQ(emulator.systems.size(), 2u);
    EXPECT_EQ(emulator.systems[1].short_name, "GBA");
    EXPECT_EQ(emulator.systems[1].games, 3);
    const auto kite = std::find_if(roms.begin(), roms.end(), [](const library::Title &rom)
                                   { return rom.name == "Paper Kite"; });
    ASSERT_NE(kite, roms.end());
    EXPECT_EQ(kite->system, "Nintendo - Game Boy Advance");
    EXPECT_EQ(kite->rom, "/app0/content/gba/Paper Kite (USA).gba");
    std::filesystem::remove_all(root);
}

TEST(Emulators, ListsWhatRetroArchsPlaylistsList)
{
    std::vector<library::Title> roms;
    library::Emulator emulator = library::scan_retroarch(retroarch(), &roms);
    const std::size_t before = roms.size();
    // A manual scan of a drive's folder, as RetroArch writes one: the
    // playlist's name says the system.
    const std::string gba = R"json({
      "version": "1.5",
      "default_core_path": "/app0/cores/mgba_libretro.so",
      "scan_content_dir": "/mnt/usb0/roms/gba",
      "items": [
        {"path": "/mnt/usb0/roms/gba/Super Mario Bros. 3 (U) [!].gba", "label": "Super Mario Bros. 3 (U) [!]",
         "core_path": "DETECT", "core_name": "DETECT", "db_name": "gba.lpl"},
        {"path": "/mnt/usb0/roms/gba/Rune Song.zip#Rune Song.gba", "label": "",
         "core_path": "DETECT", "core_name": "DETECT", "db_name": "gba.lpl"},
        {"path": "/app0/content/Nintendo - Game Boy Advance/Starfall Racer (USA).gba",
         "label": "Starfall Racer (USA)", "db_name": "gba.lpl"}
      ]})json";
    EXPECT_EQ(library::read_retroarch_playlist(emulator, gba, "gba.lpl", &roms),
              2); // one was listed
    // A playlist named for nothing: the entry's database, else the default core.
    const std::string mixed = R"json({
      "default_core_path": "/app0/cores/mgba_libretro.so",
      "items": [
        {"path": "/data/roms/Paper Moon.nds", "label": "Paper Moon (E)",
         "db_name": "Nintendo - Nintendo DS.lpl"},
        {"path": "/data/roms/Lantern.gba", "label": "Lantern", "db_name": "Favourites.lpl"}
      ]})json";
    EXPECT_EQ(library::read_retroarch_playlist(emulator, mixed, "Favourites.lpl", &roms), 2);
    EXPECT_EQ(library::read_retroarch_playlist(emulator, "not json", "x.lpl", &roms), 0);
    // A file deleted from a folder that is there is left out; its neighbour,
    // still there, stays (the folder is listed once for both).
    const std::string here = std::string(HUI_SOURCE_DIR) + "/tests/fixtures/music";
    const std::string gone =
        R"json({"items": [{"path": ")json" + here +
        R"json(/no-such-game.gba", "label": "Gone", "db_name": "gba.lpl"},
        {"path": ")json" +
        here + R"json(/game_net.ogg", "label": "Still Here", "db_name": "gba.lpl"}]})json";
    EXPECT_EQ(library::read_retroarch_playlist(emulator, gone, "gba.lpl", &roms), 1);
    ASSERT_EQ(roms.size(), before + 5u);

    const auto find = [&](const std::string &name) -> const library::Title *
    {
        for (const library::Title &rom : roms)
        {
            if (rom.name == name)
                return &rom;
        }
        return nullptr;
    };
    const library::Title *mario = find("Super Mario Bros. 3");
    ASSERT_NE(mario, nullptr);
    EXPECT_EQ(mario->system, "Nintendo - Game Boy Advance");
    EXPECT_EQ(mario->rom, "/mnt/usb0/roms/gba/Super Mario Bros. 3 (U) [!].gba");
    EXPECT_EQ(mario->launcher, "PPSA90120");
    const library::Title *rune = find("Rune Song");
    ASSERT_NE(rune, nullptr);
    EXPECT_EQ(rune->rom, "/mnt/usb0/roms/gba/Rune Song.zip#Rune Song.gba");
    EXPECT_EQ(rune->path, "/mnt/usb0/roms/gba/Rune Song.zip");
    ASSERT_NE(find("Paper Moon"), nullptr);
    EXPECT_EQ(find("Paper Moon")->system, "Nintendo - Nintendo DS");
    ASSERT_NE(find("Lantern"), nullptr);
    EXPECT_EQ(find("Lantern")->system, "Nintendo - Game Boy Advance");
    EXPECT_EQ(emulator.apps.front().games, 5);
    EXPECT_EQ(emulator.apps.front().folders.back(), "/mnt/usb0/roms/gba");
}

// Every installed emulator that can play a game, each seeing the file where
// it does: /app0 is an app's own folder.
TEST(Emulators, ListsEveryWayToPlayAGame)
{
    library::Emulator emulator;
    library::EmulatorApp retroarch;
    retroarch.key = "retroarch";
    retroarch.name = "RetroArch";
    retroarch.title_id = "PPSA90120";
    retroarch.root = "/data/homebrew/PPSA90120";
    emulator.apps.push_back(retroarch);
    library::EmulatorApp porpoise;
    porpoise.key = "porpoise";
    porpoise.name = "Porpoise";
    porpoise.title_id = "PPSA90130";
    porpoise.root = "/data/homebrew/PPSA90130";
    emulator.apps.push_back(porpoise);
    library::Core dolphin;
    dolphin.file = "dolphin_libretro.so";
    dolphin.name = "Dolphin";
    dolphin.databases = {"Nintendo - GameCube", "Nintendo - Wii"};
    library::Core snes9x;
    snes9x.file = "snes9x_libretro.so";
    snes9x.name = "Snes9x";
    snes9x.databases = {"Nintendo - Super Nintendo Entertainment System"};
    emulator.cores = {dolphin, snes9x};

    library::Title disc;
    disc.id = "rom-000000000001";
    disc.system = "Nintendo - GameCube";
    disc.path = "/data/homebrew/PPSA90130/porpoise/games/Quiet Bay.rvz";
    disc.rom = "/app0/porpoise/games/Quiet Bay.rvz";
    disc.launcher = "PPSA90130";
    const std::vector<library::Player> players = library::players_for(emulator, disc);
    ASSERT_EQ(players.size(), 2u);
    EXPECT_EQ(players[0].key, "retroarch:dolphin_libretro.so");
    EXPECT_EQ(players[0].label, "RetroArch · Dolphin");
    EXPECT_EQ(players[0].core, "dolphin_libretro.so");
    // Porpoise's folder is not RetroArch's: RetroArch sees the full path.
    EXPECT_EQ(players[0].rom, disc.path);
    EXPECT_EQ(players[1].key, "porpoise");
    EXPECT_EQ(players[1].rom, disc.rom); // as Porpoise found it

    library::Title cart;
    cart.id = "rom-000000000002";
    cart.system = "Nintendo - Super Nintendo Entertainment System";
    cart.path = "/mnt/usb0/roms/snes/Lantern.sfc";
    cart.rom = cart.path;
    cart.launcher = "PPSA90120";
    ASSERT_EQ(library::players_for(emulator, cart).size(), 1u);
    EXPECT_EQ(library::players_for(emulator, cart)[0].key, "retroarch:snes9x_libretro.so");
    // A console title has none.
    library::Title console;
    console.id = "PPSA90101";
    EXPECT_TRUE(library::players_for(emulator, console).empty());
}

// PS5SX2 is handed a game through its disc helper's note, which it reads
// after its jailbreak: the full path even for a game in its own folder.
TEST(Emulators, PS5SX2IsHandedTheGameByItsFullPath)
{
    library::Emulator emulator;
    library::EmulatorApp sx2;
    sx2.key = "ps5sx2";
    sx2.name = "PS5SX2";
    sx2.title_id = "PPSA90131";
    sx2.root = "/data/homebrew/PPSA90131";
    emulator.apps.push_back(sx2);

    library::Title disc;
    disc.id = "rom-000000000003";
    disc.system = "Sony - PlayStation 2";
    disc.path = "/data/homebrew/PPSA90131/games/Paper Tiger (USA).iso";
    disc.rom = "/app0/games/Paper Tiger (USA).iso";
    disc.launcher = "PPSA90131";
    const std::vector<library::Player> players = library::players_for(emulator, disc);
    ASSERT_EQ(players.size(), 1u);
    EXPECT_EQ(players[0].label, "PS5SX2");
    EXPECT_EQ(players[0].rom, disc.path);
    EXPECT_EQ(library::ps5sx2_launch_note(players[0].rom), disc.path + "\n");
    EXPECT_STREQ(library::kPs5sx2LaunchNote, "/data/PCSX2/logs/disc-launch.txt");
}

TEST(Emulators, ReadsCoreInfo)
{
    library::Core core;
    ASSERT_TRUE(
        library::read_core_info("display_name = \"Nintendo - Game Boy Advance (mGBA)\"\n"
                                "supported_extensions = \"gb|GBC|gba\"\n"
                                "corename = \"mGBA\"\n"
                                "database = \"Nintendo - Game Boy|Nintendo - Game Boy Advance\"\n",
                                "mgba_libretro.so", &core));
    EXPECT_EQ(core.name, "mGBA");
    EXPECT_EQ(core.file, "mgba_libretro.so");
    ASSERT_EQ(core.databases.size(), 2u);
    EXPECT_EQ(core.databases[1], "Nintendo - Game Boy Advance");
    EXPECT_EQ(core.extensions, (std::vector<std::string>{"gb", "gbc", "gba"}));
    EXPECT_FALSE(library::read_core_info("corename = \"Nothing\"\n", "x.so", &core));
}

TEST(Emulators, FindsBoxArtWhereRetroArchAndEsDeKeepIt)
{
    const library::Title title = retroarch();
    std::vector<library::Title> roms;
    library::scan_retroarch(title, &roms);
    ASSERT_EQ(roms.size(), 3u);
    const auto icon_of = [&](const std::string &name)
    {
        for (const library::Title &rom : roms)
        {
            if (rom.name == name)
                return rom.icon;
        }
        return std::string("missing");
    };
    // No ORION art folder: RetroArch's thumbnails, its PS5 library folder,
    // then ES-DE's covers.
    EXPECT_EQ(library::attach_rom_art(roms, title.path, ""), 3);
    EXPECT_EQ(icon_of("Starfall Racer"),
              title.path +
                  "/thumbnails/Nintendo - Game Boy Advance/Named_Boxarts/Starfall Racer (USA).png");
    EXPECT_EQ(icon_of("Moon Garden"),
              title.path + "/es-de/ES-DE/downloaded_media/nds/covers/Moon Garden (Japan).png");
    EXPECT_EQ(icon_of("Comet Post"),
              title.path +
                  "/library/Nintendo - Game Boy Advance/Comet Post (Europe) (En,Fr,De) [!].png");

    // ORION's own folder comes first, named after the ROM file itself.
    const std::filesystem::path art = std::filesystem::temp_directory_path() / "hui-emulators-art";
    std::filesystem::remove_all(art);
    const std::filesystem::path mine =
        art / "Nintendo - Game Boy Advance" / "Comet Post (Europe) (En,Fr,De) [!].png";
    std::filesystem::create_directories(mine.parent_path());
    std::filesystem::copy_file(
        title.path +
            "/thumbnails/Nintendo - Game Boy Advance/Named_Boxarts/Starfall Racer (USA).png",
        mine);
    for (library::Title &rom : roms)
        rom.icon.clear();
    EXPECT_EQ(library::attach_rom_art(roms, title.path, art.string()), 3);
    EXPECT_EQ(icon_of("Comet Post"), mine.string());
    std::filesystem::remove_all(art);
}

TEST(Emulators, TellsRetroArchsLauncherWhichGame)
{
    // One argument per line, spaces and all: the launcher splits on lines.
    EXPECT_EQ(library::retroarch_args(
                  "mgba_libretro.so",
                  "/app0/content/Nintendo - Game Boy Advance/007 - Nightfire (UE) (M3) [!].gba",
                  "1792457611-42"),
              "# ORION 1792457611-42: this start only\n-L\n"
              "/app0/cores/mgba_libretro.so\n"
              "/app0/content/Nintendo - Game Boy Advance/007 - Nightfire (UE) (M3) [!].gba\n");
    // Continue: a config of its own for this start, before the game.
    EXPECT_EQ(library::retroarch_args("mgba_libretro.so", "/mnt/usb0/gba/a.gba", "1-2",
                                      "/app0/orion-continue.cfg"),
              "# ORION 1-2: this start only\n-L\n/app0/cores/mgba_libretro.so\n"
              "--appendconfig\n/app0/orion-continue.cfg\n/mnt/usb0/gba/a.gba\n");
    EXPECT_EQ(library::retroarch_args("mgba_libretro.so", "/mnt/usb0/gba/a.gba", "1-2", "", true),
              "# ORION 1-2: this start only\n-L\n/app0/cores/mgba_libretro.so\n"
              "--no-patch\n/mnt/usb0/gba/a.gba\n");
}

// A network drive's files are games only where a core of their system takes
// them, as in a local folder: notes and pictures beside the games stay out.
TEST(Emulators, ListsOnlyTheFilesACoreTakesFromANetworkDrive)
{
    const library::Title title = retroarch();
    std::vector<library::Title> roms;
    library::Emulator emulator = library::scan_retroarch(title, &roms);
    const std::size_t before = roms.size();
    std::vector<library::RemoteGame> games(3);
    for (library::RemoteGame &game : games)
    {
        game.system_folder = "gba";
        game.filtered = true;
    }
    games[0].name = "Moon Garden";
    games[0].path = "/data/orion/shares/s1/gba/Moon Garden.gba";
    games[1].name = "Read me";
    games[1].path = "/data/orion/shares/s1/gba/Read me.txt";
    games[2].name = "Zipped";
    games[2].path = "/data/orion/shares/s1/gba/Zipped.zip";
    EXPECT_EQ(library::add_remote_games(emulator, games, &roms, false), 2);
    ASSERT_EQ(roms.size(), before + 2);
    for (std::size_t i = before; i < roms.size(); ++i)
        EXPECT_NE(roms[i].name, "Read me");
}

// A game just downloaded joins a library already scanned as the console's
// own; one listed already (a RomM game in its list) is not added twice.
TEST(Emulators, AddsDownloadedGamesWithoutAScan)
{
    library::Library lib;
    lib.titles.push_back(retroarch());
    std::vector<library::Title> roms;
    lib.emulator = library::scan_retroarch(lib.titles.front(), &roms);
    for (library::Title &rom : roms)
        lib.titles.push_back(rom);
    const std::size_t before = lib.titles.size();
    const int games_before = lib.emulator.app("retroarch")->games;
    std::vector<library::RemoteGame> games(2);
    games[0].system_folder = "gba";
    games[0].name = "Moon Garden";
    games[0].path = "/data/orion/romm/games/gba/Moon Garden (USA).gba";
    games[1].system_folder = "gba";
    games[1].name = "Listed";
    games[1].path = roms.front().rom; // the library has it
    EXPECT_EQ(library::add_downloaded_games(lib, games, ""), 1);
    ASSERT_EQ(lib.titles.size(), before + 1);
    const library::Title &moon = lib.titles.back();
    EXPECT_EQ(moon.system, "Nintendo - Game Boy Advance");
    EXPECT_EQ(moon.name, "Moon Garden");
    EXPECT_TRUE(moon.remote.empty()); // the console's own now
    EXPECT_EQ(lib.emulator.app("retroarch")->games, games_before + 1);
    EXPECT_EQ(library::add_downloaded_games(lib, games, ""), 0); // listed now
}

// Games kept on a server join their systems' tabs before they are on the
// console, play in RetroArch, and a file listed already is not listed twice.
TEST(Emulators, ListsServerGamesOnTheirSystems)
{
    const library::Title title = retroarch();
    std::vector<library::Title> roms;
    library::Emulator emulator = library::scan_retroarch(title, &roms);
    const std::size_t before = roms.size();
    std::vector<library::RemoteGame> games(3);
    games[0].system_folder = "gba";
    games[0].name = "Moon Garden";
    games[0].path = "/data/orion/romm/games/gba/Moon Garden (USA).gba";
    games[0].remote = "http://nas:3000/api/roms/10/content/Moon%20Garden%20%28USA%29.gba";
    games[0].icon = "/data/orion/romm/covers/10.png";
    games[0].cover = "http://nas:3000/assets/romm/resources/10.png";
    games[1].system_folder = "not-a-system";
    games[1].name = "Nowhere";
    games[1].path = "/data/orion/romm/games/x/y.bin";
    games[2] = games[0]; // the same file again
    EXPECT_EQ(library::add_remote_games(emulator, games, &roms, false), 1);
    ASSERT_EQ(roms.size(), before + 1);
    const library::Title &moon = roms.back();
    EXPECT_EQ(moon.system, "Nintendo - Game Boy Advance");
    EXPECT_EQ(moon.name, "Moon Garden");
    EXPECT_EQ(moon.rom, games[0].path);
    EXPECT_EQ(moon.remote, games[0].remote);
    // No picture yet: an emulator's art is looked for first (attach_rom_art),
    // the server's cover is for the downloader when there is none.
    EXPECT_EQ(moon.icon, "");
    EXPECT_EQ(moon.remote_cover, games[0].cover);
    EXPECT_EQ(moon.launcher, title.id);
    EXPECT_TRUE(moon.is_rom());
    const std::vector<library::Player> players = library::players_for(emulator, moon);
    ASSERT_FALSE(players.empty());
    EXPECT_EQ(players[0].rom, games[0].path); // RetroArch reads it where it lands

    // Only the ones the console lacks: a game it has by the same file, or by
    // the same name on the same system, is left out.
    roms.resize(before);
    library::Emulator again = library::scan_retroarch(title, &roms);
    ASSERT_EQ(roms.size(), before);
    const library::Title &mine = roms.front(); // one of RetroArch's own games
    std::vector<library::RemoteGame> server(3);
    const std::string folder = mine.system == "Nintendo - Nintendo DS" ? "nds" : "gba";
    server[0].system_folder = folder; // the same file
    server[0].name = "Another Name";
    server[0].path =
        "/data/orion/romm/games/" + folder + "/" + mine.path.substr(mine.path.rfind('/') + 1);
    server[1].system_folder = folder; // the same name
    server[1].name = mine.name;
    server[1].path = "/data/orion/romm/games/" + folder + "/Other File.bin";
    server[2].system_folder = folder; // one it lacks
    server[2].name = "Brand New";
    server[2].path = "/data/orion/romm/games/" + folder + "/Brand New.bin";
    EXPECT_EQ(library::add_remote_games(again, server, &roms, true), 1);
    EXPECT_EQ(roms.back().name, "Brand New");
    EXPECT_EQ(library::add_remote_games(again, server, &roms, false), 2); // all: the other two

    // A file of the same name is the same game on any system: a playlist that
    // mixes systems may have put the console's copy under another one.
    std::vector<library::Title> mixed(1);
    mixed[0].system = "Nintendo - Game Boy Advance";
    mixed[0].path = "/mnt/usb0/psp/101-in-1 Megamix [NPEH00068] [PSP].zip";
    mixed[0].name = "101-in-1 Megamix [NPEH00068] [PSP]";
    const library::OwnedGames owned(mixed);
    EXPECT_TRUE(owned.has("Sony - PlayStation Portable",
                          "/data/orion/romm/games/psp/101-in-1 Megamix [NPEH00068] [PSP].zip",
                          "101 in 1 Megamix"));
    EXPECT_FALSE(owned.has("Sony - PlayStation Portable",
                           "/data/orion/romm/games/psp/101-in-1 Megamix [NPUH10088] [PSP].zip",
                           "101 in 1 Megamix"));

    // A server's copy never hides the console's own (one version per game).
    std::vector<library::Title> versions(2);
    for (library::Title &rom : versions)
    {
        rom.system = "Nintendo - Game Boy Advance";
        rom.name = "Moon Garden";
        rom.launcher = title.id;
    }
    versions[0].path = "/mnt/usb0/gba/Moon Garden (Europe) (Rev 1).gba"; // the console's
    versions[1].path = "/data/orion/romm/games/gba/Moon Garden (USA) [!].gba";
    versions[1].remote = "http://nas:3000/api/roms/1/content/x.gba";
    EXPECT_EQ(library::keep_best_versions(versions, title.id), 1);
    ASSERT_EQ(versions.size(), 1u);
    EXPECT_TRUE(versions[0].remote.empty());
}

// One drive mounted at another slot from one start to the next: a
// playlist made at each lists its games once per slot. One copy, the one
// whose folder is there now; and the folder RetroArch scanned is one of its own.
TEST(Emulators, ListsAGameOnceAcrossDriveSlots)
{
    const library::Title title = retroarch();
    std::vector<library::Title> roms;
    library::Emulator emulator = library::scan_retroarch(title, &roms);
    const std::size_t before = roms.size();
    for (const char *slot : {"usb7", "usb6"})
        library::read_retroarch_playlist(
            emulator,
            std::string(R"({"scan_content_dir": "/mnt/)") + slot +
                R"(", "items": [{"path": "/mnt/)" + slot +
                R"(/gba/Lunar Lift (USA).gba", "label": "Lunar Lift", "core_path": "DETECT"}]})",
            std::string(slot) + ".lpl", &roms);
    EXPECT_EQ(roms.size(), before + 1); // one copy
    const library::EmulatorApp *retroarch = emulator.app("retroarch");
    ASSERT_NE(retroarch, nullptr);
    for (const char *folder : {"/mnt/usb7", "/mnt/usb6"})
        EXPECT_NE(std::find(retroarch->folders.begin(), retroarch->folders.end(), folder),
                  retroarch->folders.end())
            << folder;
}

// A playlist of several systems ("usb0.lpl", cores left to "DETECT") names
// no system for its games: the game's folder does.
TEST(Emulators, TellsAPlaylistGamesSystemByItsFolder)
{
    const library::Title title = retroarch();
    std::vector<library::Title> roms;
    library::Emulator emulator = library::scan_retroarch(title, &roms);
    const std::size_t before = roms.size();
    library::read_retroarch_playlist(
        emulator,
        R"({"items": [{"path": "/mnt/usb0/gba/Lunar Lift (USA).zip", "label": "Lunar Lift",
                       "core_path": "DETECT", "core_name": "DETECT", "db_name": "usb0.lpl"}]})",
        "usb0.lpl", &roms);
    ASSERT_EQ(roms.size(), before + 1);
    EXPECT_EQ(roms.back().system, "Nintendo - Game Boy Advance");
}

TEST(Emulators, ReadsThePlayersOwnRomFolders)
{
    const library::Title title = retroarch();
    std::vector<library::Title> roms;
    library::Emulator emulator = library::scan_retroarch(title, &roms);
    const std::size_t content = roms.size(); // RetroArch's own: two GBA games, one DS game

    // An ES-DE style folder of system folders on a "drive".
    const std::filesystem::path drive = std::filesystem::temp_directory_path() / "hui-rom-drive";
    std::filesystem::remove_all(drive);
    const auto touch = [](const std::filesystem::path &file)
    {
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file) << "x";
    };
    touch(drive / "roms/gba/Lunar Lift (USA).gba");
    touch(drive / "roms/gba/notes.txt");             // no core takes .txt
    touch(drive / "roms/gba/Zipped Zone (USA).zip"); // RetroArch unpacks it for mGBA
    touch(drive / "roms/nds/Paper Moon (Europe).nds");
    touch(drive / "roms/unknown-system/whatever.bin"); // not a system: ignored
    EXPECT_EQ(library::scan_rom_folder(emulator, (drive / "roms").string(), "", &roms), 3);
    ASSERT_EQ(roms.size(), content + 3);
    const library::Title &lunar = roms[content];
    EXPECT_EQ(lunar.name, "Lunar Lift");
    EXPECT_EQ(lunar.system, "Nintendo - Game Boy Advance");
    // RetroArch reads it where it is: the same path, not one in its own folder.
    EXPECT_EQ(lunar.rom, (drive / "roms/gba/Lunar Lift (USA).gba").string());
    EXPECT_EQ(lunar.launcher, title.id);
    for (const library::System &system : emulator.systems)
    {
        if (system.short_name == "GBA")
            EXPECT_EQ(system.games, 4);
    }
    EXPECT_EQ(roms[content + 1].name, "Zipped Zone");

    // The same folder again adds nothing; a single system's folder by its
    // short name works too, and a system can be named outright.
    EXPECT_EQ(library::scan_rom_folder(emulator, (drive / "roms").string(), "", &roms), 0);
    library::Emulator without_retroarch;
    std::vector<library::Title> discovered;
    EXPECT_EQ(library::scan_game_folder(without_retroarch,
                                       {(drive / "roms/nds").string(), "", ""}, &discovered), 1);
    ASSERT_EQ(discovered.size(), 1u);
    EXPECT_EQ(discovered.front().name, "Paper Moon");
    EXPECT_TRUE(discovered.front().launcher.empty());
    touch(drive / "handhelds/Forest.gb");
    touch(drive / "handhelds/Ocean.gbc");
    touch(drive / "handhelds/Sky.gba");
    EXPECT_EQ(library::scan_game_folder(without_retroarch,
                                       {(drive / "handhelds").string(), "", ""}, &discovered), 3);
    EXPECT_EQ(discovered.size(), 4u);
    touch(drive / "more/Starfall 2 (USA).gba");
    EXPECT_EQ(library::scan_rom_folder(emulator, (drive / "more").string(),
                                       "Nintendo - Game Boy Advance", &roms),
              1);
    touch(drive / "more/Europe/Collection/Starfall 3.gba");
    touch(drive / "more/nds/Other System.nds");
    EXPECT_EQ(library::scan_rom_folder(emulator, (drive / "more").string(),
                                       "Nintendo - Game Boy Advance", &roms),
              1);
    EXPECT_EQ(roms.back().name, "Starfall 3");
    EXPECT_EQ(library::system_of_folder("GBA", emulator), "Nintendo - Game Boy Advance");
    EXPECT_EQ(library::system_of_folder("nds", emulator), "Nintendo - Nintendo DS");
    EXPECT_EQ(library::system_of_folder("Nintendo - Nintendo DS", emulator),
              "Nintendo - Nintendo DS");
    EXPECT_EQ(library::system_of_folder("photos", emulator), "");
    std::filesystem::remove_all(drive);
}

TEST(Emulators, BundledRetroScannersFindNestedGameFormats)
{
    namespace fs = std::filesystem;
    const auto root = fs::path(::testing::TempDir()) / "limitless-retro-formats";
    fs::remove_all(root);
    struct Format
    {
        const char *app;
        const char *asset_root;
        const char *extension;
        const char *system;
    };
    const Format formats[] = {
        {"supermodel", "supermodel", "zip", "Sega - Model 3"},
        {"fceuxs5", "fceuxs5", "nes", "Nintendo - Nintendo Entertainment System"},
        {"capymobile", "capymobile", "jar", "Java ME"},
        {"furry5zx", "furry5zx", "tap", "Sinclair - ZX Spectrum"},
        {"ruffle", "ruffle", "swf", "Adobe - Flash"},
        {"gbcx", "gbcx", "gb", "Nintendo - Game Boy"},
        {"gbcx", "gbcx", "gbc", "Nintendo - Game Boy Color"},
        {"gbax", "gbax", "gba", "Nintendo - Game Boy Advance"},
        {"stella", "stella", "a26", "Atari - 2600"},
        {"ymirstation", "ymirstation", "chd", "Sega - Saturn"},
        {"psgopher", "psgopher", "z64", "Nintendo - Nintendo 64"},
        {"beetlepce", "beetlepce", "pce", "NEC - PC Engine - TurboGrafx 16"},
        {"snes9x", "snes9x", "sfc", "Nintendo - Super Nintendo Entertainment System"},
        {"genesisplusgx", "genplusgx", "md", "Sega - Mega Drive - Genesis"},
    };
    for (const auto &format : formats)
    {
        SCOPED_TRACE(format.system);
        const auto folder = root / format.extension;
        const auto file = folder / "Region/Collection" / (std::string("Sample.") + format.extension);
        fs::create_directories(file.parent_path());
        std::ofstream(file) << "fixture";
        library::Emulator emulator;
        auto &app = emulator.apps.emplace_back();
        app.key = format.app;
        app.root = std::string("/app0/") + format.asset_root;
        app.title_id = "PPSA99062";
        app.starts_games = true;
        app.systems = {format.system};
        std::vector<library::Title> games;
        const library::GameFolder selection{folder.string(), format.system, format.app};
        EXPECT_EQ(library::scan_game_folder(emulator, selection, &games), 1);
        ASSERT_EQ(games.size(), 1u);
        EXPECT_EQ(games.front().path, file.string());
        EXPECT_EQ(games.front().system, format.system);
        EXPECT_EQ(app.games, 1);
        EXPECT_EQ(library::scan_game_folder(emulator, selection, &games), 0);
    }
    fs::remove_all(root);
}

TEST(Emulators, NamesThumbnailsAsRetroArchDoes)
{
    EXPECT_EQ(library::thumbnail_name("Ratchet & Clank: Going Commando (USA)"),
              "Ratchet _ Clank_ Going Commando (USA)");
    EXPECT_EQ(library::thumbnail_name("Plain (Europe)"), "Plain (Europe)");
    EXPECT_EQ(library::esde_system_name("Nintendo - Nintendo DS"), "nds");
    EXPECT_EQ(library::esde_system_name("Atari - Lynx"), "");
}

TEST(Emulators, CleansNamesAndShortensSystems)
{
    EXPECT_EQ(library::rom_display_name("007 - Nightfire (UE) (M3) [!].gba"), "007 - Nightfire");
    EXPECT_EQ(library::rom_display_name("Comet Post (Europe) (En,Fr,De).gba"), "Comet Post");
    EXPECT_EQ(library::rom_display_name("Plain.nds"), "Plain");
    EXPECT_EQ(library::rom_display_name("3055 - Chrono Trigger (U)(XenoPhobia).nds"),
              "Chrono Trigger");
    EXPECT_EQ(library::rom_display_name("1942 (Japan).nes"), "1942"); // a title, not a number
    EXPECT_EQ(library::rom_display_name("(Only Tags).iso"), "(Only Tags)");
    EXPECT_EQ(library::short_system_name("Nintendo - Game Boy Advance"), "GBA");
    EXPECT_EQ(library::short_system_name("Sony - PlayStation 2"), "PS2");
    EXPECT_EQ(library::short_system_name("Atari - Lynx"), "Lynx");
    EXPECT_EQ(library::short_system_name("ScummVM"), "ScummVM");
    EXPECT_TRUE(library::is_item_id("rom-0123456789ab"));
    EXPECT_FALSE(library::is_item_id("rom-0123456789aB"));
    EXPECT_FALSE(library::is_item_id("rom-123"));
}

// A GameCube or Wii disc header at `at` in a kilobyte of zeros.
std::string disc_head(std::size_t at, const std::string &id, const std::string &title, bool wii)
{
    std::string head(1024, '\0');
    head.replace(at, id.size(), id);
    const std::size_t magic = at + (wii ? 0x18 : 0x1c);
    const char gamecube_magic[] = {'\xC2', '\x33', '\x9F', '\x3D'};
    const char wii_magic[] = {'\x5D', '\x1C', '\x9E', '\xA3'};
    head.replace(magic, 4, wii ? wii_magic : gamecube_magic, 4);
    head.replace(at + 0x20, title.size(), title);
    return head;
}

TEST(Emulators, ReadsNintendoDiscHeaders)
{
    library::Disc disc;
    ASSERT_TRUE(library::read_nintendo_disc(disc_head(0, "GQBE01", "Quiet Bay", false), &disc));
    EXPECT_EQ(disc.id, "GQBE01");
    EXPECT_EQ(disc.title, "Quiet Bay");
    EXPECT_EQ(disc.system, "Nintendo - GameCube");

    // RVZ (and WIA) keep a copy of the header at 0x58.
    std::string rvz = disc_head(0x58, "RLNP01", "Lantern Night", true);
    rvz.replace(0, 4, std::string("RVZ\x01", 4));
    ASSERT_TRUE(library::read_nintendo_disc(rvz, &disc));
    EXPECT_EQ(disc.id, "RLNP01");
    EXPECT_EQ(disc.title, "Lantern Night");
    EXPECT_EQ(disc.system, "Nintendo - Wii");

    // GCZ says which console only; WBFS holds Wii discs.
    std::string gcz(64, '\0');
    gcz.replace(0, 4, std::string("\x01\xC0\x0B\xB1", 4));
    ASSERT_TRUE(library::read_nintendo_disc(gcz, &disc));
    EXPECT_EQ(disc.system, "Nintendo - GameCube");
    EXPECT_TRUE(disc.id.empty());
    gcz[4] = 1;
    ASSERT_TRUE(library::read_nintendo_disc(gcz, &disc));
    EXPECT_EQ(disc.system, "Nintendo - Wii");
    ASSERT_TRUE(library::read_nintendo_disc(std::string("WBFS") + std::string(64, '\0'), &disc));
    EXPECT_EQ(disc.system, "Nintendo - Wii");

    // A PS2 disc (ISO 9660) is none of them.
    EXPECT_FALSE(library::read_nintendo_disc(std::string(1024, '\0'), &disc));
    EXPECT_FALSE(library::read_nintendo_disc("", &disc));
}

TEST(Emulators, PorpoiseTakesItsGameAsItsTilesGiveIt)
{
    EXPECT_EQ(library::porpoise_arguments("PPSA90130", "/data/games/Quiet Bay.rvz", false),
              "PPSA90130\n--rom\n/data/games/Quiet Bay.rvz\n");
    EXPECT_EQ(library::porpoise_arguments("PPSA90130", "/app0/porpoise/games/a.iso", true),
              "PPSA90130\n--rom\n/app0/porpoise/games/a.iso\n--exit-after-game\n");
}

library::Title app_title(const std::string &id, const std::string &name, const std::string &path)
{
    library::Title title;
    title.id = id;
    title.name = name;
    title.path = path;
    title.source = library::Source::folder;
    return title;
}

void write_file(const std::filesystem::path &path, const std::string &bytes)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << bytes;
}

TEST(Emulators, CatalogScannersRecognizeArcadeNeoGeoAndPocketArchives)
{
    namespace fs = std::filesystem;
    const auto root = fs::path(::testing::TempDir()) / "limitless-retro-catalogs";
    fs::remove_all(root);
    write_file(root / "arcade/assets/mame-metadata.tsv", "pacman\tPac-Man\r\n");
    write_file(root / "fbneo/neo-geo.txt", "mslug\r\n");
    write_file(root / "fbneo/neo-geo-pocket.txt", "ngp_sonicpk\r\n");
    write_file(root / "mame-roms/PACMAN.zip", "fixture");
    write_file(root / "mame-roms/unknown.zip", "fixture");
    write_file(root / "neogeo-roms/mslug.zip", "fixture");
    write_file(root / "neogeo-roms/sonicpk.7z", "fixture");
    library::Emulator emulator;
    for (const auto &[key, folder] : {std::pair{"arcadeps5", "arcade"}, {"fbneo", "fbneo"}})
    {
        auto &app = emulator.apps.emplace_back();
        app.key = key;
        app.root = (root / folder).string();
        app.starts_games = true;
    }
    std::vector<library::Title> games;
    EXPECT_EQ(library::scan_game_folder(emulator, {(root / "mame-roms").string(), "", "arcadeps5"}, &games), 1);
    EXPECT_EQ(library::scan_game_folder(emulator, {(root / "neogeo-roms").string(), "", "fbneo"}, &games), 2);
    ASSERT_EQ(games.size(), 3u);
    EXPECT_EQ(games[0].name, "Pac-Man");
    EXPECT_EQ(games[1].system, "FBNeo - Arcade Games");
    EXPECT_EQ(games[2].system, "SNK - Neo Geo Pocket");
    for (const auto &game : games)
        EXPECT_FALSE(library::players_for(emulator, game).empty()) << game.path;
    fs::remove_all(root);
}


void put_big32(std::string &bytes, std::size_t at, std::uint32_t value)
{
    for (int i = 0; i < 4; ++i)
        bytes[at + i] = static_cast<char>((value >> (24 - 8 * i)) & 0xff);
}

void put_little(std::string &bytes, std::size_t at, std::uint32_t value, int size)
{
    for (int i = 0; i < size; ++i)
        bytes[at + i] = static_cast<char>((value >> (8 * i)) & 0xff);
}

TEST(Emulators, EglantineReadsVerifiedNupBaseTitleBeforeLaunch)
{
    namespace fs = std::filesystem;
    const auto root = fs::path(::testing::TempDir()) / "limitless-nup-test";
    const auto path = root / "Untitled.nup";
    std::string toc(0x30 + 2 * 0x40, '\0');
    toc.replace(0, 4, "TOC\x01");
    put_little(toc, 4, 2, 4);
    toc[0x30 + 0x18] = 1;
    put_little(toc, 0x70, 0x56789000, 4);
    put_little(toc, 0x74, 0x04001234, 4);
    std::string super(0x80, '\0');
    super.replace(0, 4, "NUP\x01");
    put_little(super, 4, 0x80, 2);
    put_little(super, 8, 0x80, 4);
    put_little(super, 16, toc.size(), 4);
    put_little(super, 56, super.size() + toc.size(), 4);
    put_little(super, 64, super.size() + toc.size(), 4);
    put_little(super, 72, 2, 4);
    const auto digest = sha256_hex(toc);
    for (std::size_t i = 0; i < 32; ++i)
        super[24 + i] = static_cast<char>(std::stoi(digest.substr(i * 2, 2), nullptr, 16));
    write_file(path, super + toc);
    EXPECT_EQ(library::eglantine_title_id(path.string()), "0400123456789000");
    toc[0x70] ^= 1;
    write_file(path, super + toc);
    EXPECT_TRUE(library::eglantine_title_id(path.string()).empty());
    fs::remove_all(root);
}


// The start of an Xbox 360 executable: its XEX2 header with two optional
// headers, the second the execution info (at 0x40) holding the title ID.
std::string xex(std::uint32_t title_id)
{
    std::string bytes(0x60, '\0');
    bytes.replace(0, 4, "XEX2");
    put_big32(bytes, 20, 2);
    put_big32(bytes, 24, 0x000183ffu);
    put_big32(bytes, 28, 0x1234);
    put_big32(bytes, 32, 0x00040006u);
    put_big32(bytes, 36, 0x40);
    put_big32(bytes, 0x40 + 12, title_id);
    return bytes;
}

// An Xbox disc's game partition (XDVDFS): the volume descriptor in sector
// 32, the root folder in sector 33 (an entry "media" whose right subtree is
// default.xex), the executable in sector 34.
std::string xbox_disc(std::uint32_t title_id)
{
    const std::string head = xex(title_id);
    std::string disc(34 * 2048 + head.size(), '\0');
    disc.replace(32 * 2048, 20, "MICROSOFT*XBOX*MEDIA");
    put_little(disc, 32 * 2048 + 20, 33, 4);
    put_little(disc, 32 * 2048 + 24, 2048, 4);
    const std::size_t folder = 33 * 2048;
    put_little(disc, folder + 2, 8, 2); // right: 8 steps of 4 bytes on
    disc[folder + 12] = 0x10;
    disc[folder + 13] = 5;
    disc.replace(folder + 14, 5, "media");
    put_little(disc, folder + 32 + 4, 34, 4);
    put_little(disc, folder + 32 + 8, static_cast<std::uint32_t>(head.size()), 4);
    disc[folder + 32 + 12] = 0x20;
    disc[folder + 32 + 13] = 11;
    disc.replace(folder + 32 + 14, 11, "DEFAULT.XEX");
    disc.replace(34 * 2048, head.size(), head);
    return disc;
}

TEST(Emulators, ReadsOriginalXboxTitleFromIsoBootCertificate)
{
    const auto path = std::filesystem::temp_directory_path() / "hui-original-xbox-test.iso";
    constexpr int exe = 34 * 2048;
    std::string disc = xbox_disc(1);
    disc.resize(exe + 0x200);
    disc.replace(33 * 2048 + 32 + 14, 11, "DEFAULT.XBE");
    put_little(disc, 33 * 2048 + 32 + 8, 0x200, 4);
    disc.replace(exe, 4, "XBEH");
    put_little(disc, exe + 0x104, 0x10000, 4);
    put_little(disc, exe + 0x108, 0x200, 4);
    put_little(disc, exe + 0x118, 0x10180, 4);
    put_little(disc, exe + 0x180, 0x80, 4);
    put_little(disc, exe + 0x188, 0x4D530001, 4);
    write_file(path, disc);
    EXPECT_EQ(library::xbox_title_id(path.string()), "4D530001");
    EXPECT_TRUE(library::xbox360_title_id(path.string()).empty());
    put_little(disc, exe + 0x118, 0x10004, 4);
    write_file(path, disc);
    EXPECT_TRUE(library::xbox_title_id(path.string()).empty());
    std::filesystem::remove(path);
}

TEST(Emulators, FindsPorpoiseAndPs5sx2AndTheirGames)
{
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "hui-emulators-test";
    fs::remove_all(root);
    const fs::path porpoise = root / "PPSA90130";
    const fs::path ps5sx2 = root / "PPSA90131";
    fs::create_directories(ps5sx2);
    write_file(porpoise / "porpoise/games/Quiet Bay (Europe).iso",
               disc_head(0, "GQBP01", "Quiet Bay", false));
    std::string rvz = disc_head(0x58, "RLNP01", "Lantern Night", true);
    rvz.replace(0, 4, std::string("RVZ\x01", 4));
    write_file(porpoise / "porpoise/games/wii/lantern.rvz", rvz);
    write_file(porpoise / "porpoise/games/notes.txt", "not a disc");
    write_file(porpoise / "porpoise/games/gba/Starfall.iso", disc_head(0, "GSFE01", "X", false));
    // The player's own folder for PS5SX2, beside a GameCube disc it must not take.
    write_file(root / "drive/PS2/Paper Tiger (USA).iso", std::string(1024, '\0'));
    write_file(root / "drive/PS2/Cube.iso", disc_head(0, "GCBE01", "Cube", false));
    write_file(root / "drive/PS2/Tower.chd", "chd");

    const std::vector<library::Title> titles = {
        app_title("PPSA90130", "Porpoise (DolphinPS5)", porpoise.string()),
        app_title("PPSA90131", "PS5SX2", ps5sx2.string()),
        app_title("PPSA90132", "Starfall Arcade", (root / "other").string()),
    };
    EXPECT_EQ(library::emulator_key(titles[0]), "porpoise");
    EXPECT_EQ(library::emulator_key(titles[1]), "ps5sx2");
    EXPECT_EQ(library::emulator_key(titles[2]), "");

    std::vector<library::Title> roms;
    const library::Emulator emulator =
        library::scan_emulators(titles, {{(root / "drive/PS2").string(), "", "ps5sx2"}}, &roms);
    ASSERT_EQ(emulator.apps.size(), 3u);
    const library::EmulatorApp *dolphin = emulator.app("porpoise");
    const library::EmulatorApp *sx2 = emulator.app("ps5sx2");
    ASSERT_NE(dolphin, nullptr);
    ASSERT_NE(sx2, nullptr);
    EXPECT_TRUE(dolphin->starts_games);
    EXPECT_TRUE(sx2->starts_games);
    EXPECT_EQ(dolphin->games, 2); // the gba folder is another system's
    EXPECT_EQ(sx2->games, 2);     // the GameCube disc is Porpoise's kind
    ASSERT_FALSE(dolphin->folders.empty());
    EXPECT_EQ(dolphin->folders.front(), (porpoise / "porpoise/games").string());

    std::vector<std::string> systems;
    for (const library::System &system : emulator.systems)
        systems.push_back(system.short_name);
    EXPECT_EQ(systems, (std::vector<std::string>{"NGC", "PS2", "Wii"}));

    const library::Title *quiet = nullptr;
    const library::Title *lantern = nullptr;
    const library::Title *paper = nullptr;
    for (const library::Title &rom : roms)
    {
        if (rom.name == "Quiet Bay")
            quiet = &rom;
        if (rom.name == "Lantern Night")
            lantern = &rom;
        if (rom.name == "Paper Tiger")
            paper = &rom;
    }
    ASSERT_NE(quiet, nullptr);
    ASSERT_NE(lantern, nullptr);
    ASSERT_NE(paper, nullptr);
    // Porpoise's own folder is /app0 to it; names come from the discs.
    EXPECT_EQ(quiet->rom, "/app0/porpoise/games/Quiet Bay (Europe).iso");
    EXPECT_EQ(quiet->system, "Nintendo - GameCube");
    EXPECT_EQ(quiet->launcher, "PPSA90130");
    EXPECT_EQ(lantern->system, "Nintendo - Wii");
    EXPECT_EQ(paper->system, "Sony - PlayStation 2");
    EXPECT_EQ(paper->launcher, "PPSA90131");
    EXPECT_EQ(paper->rom, (root / "drive/PS2/Paper Tiger (USA).iso").string());
    EXPECT_EQ(emulator.app_of(*paper), sx2);

    // Scanning again into a library replaces the games, never doubles them.
    library::Library library;
    library.titles = titles;
    EXPECT_EQ(library::add_emulator_games(library, {}, (root / "art").string()), 2);
    EXPECT_EQ(library::add_emulator_games(library, {}, (root / "art").string()), 2);
    EXPECT_EQ(library.titles.size(), titles.size() + 2u);
    fs::remove_all(root);
}

// PS5SX2's and Porpoise's own covers: a PS2 game by the serial PS5SX2 noted
// for its file, a GameCube disc by the ID in its header. A game that has a
// picture keeps it.
TEST(Emulators, UsesTheCoversTheEmulatorsDownloaded)
{
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "hui-emulator-covers";
    fs::remove_all(root);
    write_file(root / "PCSX2/covers/SLUS-21678.jpg", "jpeg");
    write_file(root / "porpoise/covers/GQBP01.png", "png");
    const fs::path ps2 = root / "roms/Budokai (USA).iso";
    const fs::path cube = root / "roms/Quiet Bay.iso";
    write_file(ps2, std::string(1024, '\0'));
    write_file(cube, disc_head(0, "GQBP01", "Quiet Bay", false));
    write_file(root / "PCSX2/chd-serials.txt",
               ps2.string() +
                   "\t3020816384\t1792304888\tSLUS-21678\n/elsewhere.iso\t1\t2\tSLES-00000\n");

    std::vector<library::Title> roms(3);
    roms[0].system = "Sony - PlayStation 2";
    roms[0].path = ps2.string();
    roms[1].system = "Nintendo - GameCube";
    roms[1].path = cube.string();
    roms[2].system = "Sony - PlayStation 2";
    roms[2].path = (root / "roms/Unknown.iso").string();
    roms[2].icon = "/kept.png";
    EXPECT_EQ(library::attach_emulator_covers(roms, (root / "PCSX2").string(),
                                              (root / "porpoise").string()),
              2);
    EXPECT_EQ(roms[0].icon, (root / "PCSX2/covers/SLUS-21678.jpg").string());
    EXPECT_EQ(roms[1].icon, (root / "porpoise/covers/GQBP01.png").string());
    EXPECT_EQ(roms[2].icon, "/kept.png");
    fs::remove_all(root);
}

// A full ROM set's many files of one game show as one, the best: a verified
// dump from the USA over bad dumps, hacks, trainers and translations; discs
// stay apart, and another emulator's games are left alone.
TEST(Emulators, KeepsTheBestVersionOfEachGame)
{
    EXPECT_GT(library::version_score("Lantern Night (U) [!].gb"),
              library::version_score("Lantern Night (U) [b1].gb"));
    EXPECT_GT(library::version_score("Lantern Night (U).gb"),
              library::version_score("Lantern Night (U) [h1].gb"));
    EXPECT_GT(library::version_score("Lantern Night (USA).gb"),
              library::version_score("Lantern Night (Japan).gb"));
    EXPECT_GT(library::version_score("Lantern Night (J) [T+Eng].gb"),
              library::version_score("Lantern Night (J) [b2].gb"));
    EXPECT_GT(library::version_score("Lantern Night (Europe) (Rev 1).gb"),
              library::version_score("Lantern Night (Europe) (Beta).gb"));

    const auto rom = [](const std::string &file, const std::string &name, const char *system,
                        const std::string &launcher)
    {
        library::Title title;
        title.path = "/mnt/usb1/gbc/" + file;
        title.rom = title.path;
        title.id = library::rom_id(title.path);
        title.name = name;
        title.system = system;
        title.launcher = launcher;
        title.source = library::Source::image;
        return title;
    };
    constexpr const char *kGb = "Nintendo - Game Boy";
    constexpr const char *kGbc = "Nintendo - Game Boy Color";
    constexpr const char *kPs1 = "Sony - PlayStation";
    std::vector<library::Title> roms = {
        rom("Comet Post (U) [C][b1].gbc", "Comet Post", kGbc, "RA"),
        rom("Comet Post (U) [C][!].gbc", "Comet Post", kGbc, "RA"),
        rom("Comet Post (U) [C][t1].gbc", "Comet Post", kGbc, "RA"),
        rom("Comet Post (J) [T+Eng].gb", "Comet Post", kGb, "RA"), // the same tab
        rom("Quiet Bay (USA) (Disc 1).chd", "Quiet Bay", kPs1, "RA"),
        rom("Quiet Bay (USA) (Disc 2).chd", "Quiet Bay", kPs1, "RA"),
        rom("Paper Moon (U) [b1].gb", "Paper Moon", kGb, "OTHER"),
        rom("Paper Moon (U) [!].gb", "Paper Moon", kGb, "OTHER"),
    };
    EXPECT_EQ(library::keep_best_versions(roms, "RA"), 3);
    ASSERT_EQ(roms.size(), 5u);
    EXPECT_EQ(roms[0].path, "/mnt/usb1/gbc/Comet Post (U) [C][!].gbc");
    EXPECT_EQ(roms[1].name, "Quiet Bay");
    EXPECT_EQ(roms[2].name, "Quiet Bay"); // two discs, both kept
    EXPECT_EQ(roms[3].launcher, "OTHER"); // not RetroArch's: both kept
    EXPECT_EQ(roms[4].launcher, "OTHER");
    EXPECT_EQ(library::keep_best_versions(roms, ""), 0);
}

// PSwanStation's PS1 discs (the first disc of a game on several, a .cue and
// not its .bin) with its covers by file name; ProsperoEden's Switch games and
// its covers by title. Both start games themselves; ProsperoEden is offered
// before PS5-ECAM for a Switch game.
TEST(Emulators, ListsPSwanStationAndProsperoEdenGames)
{
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "hui-swan-eden";
    fs::remove_all(root);
    const fs::path swan_root = root / "PPSA90170";
    const fs::path games = swan_root / "games";
    write_file(games / "Quiet Bay (USA) (Disc 1).chd", "chd");
    write_file(games / "Quiet Bay (USA) (Disc 2).chd", "chd");
    write_file(games / "Paper Tower (USA).cue", "cue");
    write_file(games / "Paper Tower (USA).bin", "bin");
    write_file(games / "notes.txt", "not a game");
    write_file(swan_root / "covers/Paper Tower (USA).png", "png");
    const fs::path switch_games = root / "switch";
    write_file(switch_games / "Moon Garden [0100AAAA00000000][v0][US].xci", "xci");
    write_file(switch_games / "readme.txt", "no");
    // Its update and add-ons are installed, not played (by ID, by tag, by folder).
    write_file(switch_games / "Moon Garden [0100AAAA00000800][v65536].nsp", "nsp");
    write_file(switch_games / "Moon Garden Seeds [0100AAAA00001001][v0].nsp", "nsp");
    write_file(switch_games / "Moon Garden [DLC] Night Pack.nsp", "nsp");
    write_file(switch_games / "dlc/Moon Garden Extra [0100AAAA00000000].nsp", "nsp");
    const fs::path eden_data = root / "prosperoeden";
    write_file(eden_data / "covers/0a1b2c3d.name", "Moon Garden");
    write_file(eden_data / "covers/0a1b2c3d.tga", "tga");
    write_file(eden_data / "covers/ffffffff.name", "No Picture Here");

    const std::vector<library::Title> titles = {
        app_title("PPSA90170", "PSSwanStation", swan_root.string()),
        app_title("PPSA90171", "ProsperoEden", (root / "PPSA90171").string()),
        app_title("PPSA90172", "PS5-ECAM", (root / "PPSA90172").string()),
    };
    EXPECT_EQ(library::emulator_key(titles[0]), "psswanstation");
    EXPECT_EQ(library::emulator_key(titles[1]), "eden");

    std::vector<library::Title> roms;
    library::Emulator emulator = library::scan_emulators(titles, {}, &roms);
    const library::EmulatorApp *swan = emulator.app("psswanstation");
    ASSERT_NE(swan, nullptr);
    EXPECT_TRUE(swan->starts_games);
    EXPECT_EQ(swan->games, 2);
    ASSERT_EQ(roms.size(), 2u);
    EXPECT_EQ(roms[0].name, "Paper Tower");
    EXPECT_EQ(roms[0].system, "Sony - PlayStation");
    EXPECT_EQ(roms[0].rom, "/app0/games/Paper Tower (USA).cue"); // its folder is /app0 to it
    EXPECT_EQ(roms[0].icon, (swan_root / "covers/Paper Tower (USA).png").string());
    EXPECT_EQ(roms[1].name, "Quiet Bay");
    EXPECT_EQ(roms[1].launcher, "PPSA90170");

    // ProsperoEden's games, from a folder of the player's, with its covers.
    const auto covers = library::eden_covers(eden_data.string());
    ASSERT_EQ(covers.size(), 1u);
    EXPECT_EQ(covers.begin()->second, (eden_data / "covers/0a1b2c3d.tga").string());
    EXPECT_EQ(library::scan_game_folder(emulator, {switch_games.string(), "", "eden"}, &roms), 1);
    ASSERT_EQ(roms.size(), 3u);
    EXPECT_EQ(roms[2].name, "Moon Garden");
    EXPECT_EQ(roms[2].system, "Nintendo - Switch");
    const std::vector<library::Player> players = library::players_for(emulator, roms[2]);
    EXPECT_TRUE(players.empty());
    auto with_eglantine = emulator;
    library::EmulatorApp eglantine;
    eglantine.key = "eglantineps5";
    eglantine.name = "EglantinePS5";
    with_eglantine.apps.push_back(eglantine);
    const auto exclusive = library::players_for(with_eglantine, roms[2]);
    ASSERT_EQ(exclusive.size(), 1u);
    EXPECT_EQ(exclusive[0].key, "eglantineps5");
    // A Switch folder is no PS1 folder.
    EXPECT_EQ(
        library::scan_game_folder(emulator, {switch_games.string(), "", "psswanstation"}, &roms),
        0);
    fs::remove_all(root);
}

TEST(Emulators, ReadsPlayStationDiscSerialFromRawCueTrack)
{
    namespace fs = std::filesystem;
    const fs::path root = fs::path(::testing::TempDir()) / "limitless-ps1-disc-serial";
    const auto games = root / "games";
    constexpr std::size_t sector = 2048;
    std::string iso(19 * sector, '\0');
    iso.replace(16 * sector, 7, std::string("\x01" "CD001" "\x01", 7));
    const auto entry = [&](std::size_t at, int block, int size, std::string_view name)
    {
        iso[at] = static_cast<char>(33 + name.size());
        put_little(iso, at + 2, block, 4);
        put_little(iso, at + 10, size, 4);
        iso[at + 32] = static_cast<char>(name.size());
        iso.replace(at + 33, name.size(), name);
    };
    const std::string system = "BOOT = cdrom:\\SLUS_123.45;1\r\n";
    entry(16 * sector + 156, 17, sector, std::string_view("\0", 1));
    entry(17 * sector, 18, system.size(), "SYSTEM.CNF;1");
    iso.replace(18 * sector, system.size(), system);
    std::string raw(21 * 2352, '\0');
    for (std::size_t block = 0; block < 19; ++block)
        raw.replace((block + 2) * 2352 + 24, sector, iso, block * sector, sector);
    write_file(games / "Racing Game.bin", raw);
    write_file(games / "Racing Game.cue",
               "FILE \"Racing Game.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:02\n");
    write_file(games / "Series.m3u", "\xef\xbb\xbf#EXTM3U\r\nRacing Game.cue\r\n");
    library::Library scanned;
    scanned.titles.push_back(app_title("PPSA98510", "SwanStationPS5", root.string()));
    ASSERT_GT(library::add_emulator_games(scanned, {{games.string(), "", "swanstationps5"}}, ""), 0);
    const auto title = std::find_if(scanned.titles.begin(), scanned.titles.end(),
                                    [](const library::Title &candidate)
                                    { return candidate.is_rom() && candidate.path.ends_with("Series.m3u"); });
    ASSERT_NE(title, scanned.titles.end());
    EXPECT_EQ(title->serial, "SLUS12345");
    EXPECT_TRUE(title->id.starts_with("rom-"));
    fs::remove_all(root);
}

TEST(Emulators, UsesSwanStationChdSerialOnlyWhileItsCacheMatchesTheImage)
{
    namespace fs = std::filesystem;
    const auto root = fs::path(::testing::TempDir()) / "limitless-swan-chd-serial";
    fs::remove_all(root);
    const auto folder = root / "games";
    const auto image = folder / "Harbor.chd";
    write_file(image, "synthetic CHD");
    struct stat info = {};
    ASSERT_EQ(::stat(image.c_str(), &info), 0);
    write_file(root / "cache/serials.tsv",
               image.string() + "\t" + std::to_string(info.st_size) + "\t" +
                   std::to_string(info.st_mtime) + "\tSLUS-12345\n");
    library::Library scanned;
    scanned.titles.push_back(app_title("PPSA98510", "SwanStationPS5", root.string()));
    const std::vector<library::GameFolder> folders{{folder.string(), "", "swanstationps5"}};
    ASSERT_EQ(library::add_emulator_games(scanned, folders, ""), 1);
    EXPECT_EQ(scanned.titles.back().serial, "SLUS12345");
    write_file(image, "replacement image");
    ASSERT_EQ(library::add_emulator_games(scanned, folders, ""), 1);
    EXPECT_TRUE(scanned.titles.back().serial.empty());
    fs::remove_all(root);
}

TEST(Emulators, DetectsSuppliedReleaseIdsAfterTheirTilesAreRenamed)
{
    struct Release
    {
        const char *id;
        const char *key;
        bool starts_games;
    };
    constexpr Release releases[] = {
        {"PPSA83600", "trinity360", false},   {"PPSA99131", "psp5", false},
        {"PPSA99203", "ps5sx2", true},        {"PPSA98510", "swanstationps5", true},
        {"PPSA99303", "ps5sx3", false},       {"PPSA99764", "porpoise", true},
        {"PPSA99921", "genesisplusgx", true}, {"PPSA98645", "megastation", true},
        {"PPSA97358", "xpsemu", true},        {"PPSA98515", "eglantineps5", true},
        {"PPSA99360", "ecam", true},          {"PPSA99765", "porpoise2", false},
        {"PPSA99361", "ecam2", false},        {"PPSA99247", "psflycast", true},
    };
    std::vector<library::Title> titles;
    for (const Release &release : releases)
    {
        library::Title title = app_title(release.id, "Renamed tile", "/missing");
        EXPECT_EQ(library::emulator_key(title), release.key);
        title.source = library::Source::installed;
        EXPECT_EQ(library::emulator_key(title), release.key);
        titles.push_back(std::move(title));
    }
    std::vector<library::Title> games;
    const library::Emulator found = library::scan_emulators(titles, {}, &games);
    ASSERT_EQ(found.apps.size(), std::size(releases) + 1);
    for (const Release &release : releases)
    {
        const auto *app = found.app(release.key);
        ASSERT_NE(app, nullptr);
        EXPECT_EQ(app->title_id, release.id);
        EXPECT_EQ(app->starts_games, release.starts_games) << release.id;
    }
}

TEST(Emulators, ScansSwanStationPlaylistsAndEglantineGameFolders)
{
    namespace fs = std::filesystem;
    const fs::path root = fs::path(::testing::TempDir()) / "orion-new-emulators";
    fs::remove_all(root);
    write_file(root / "ps1/Quiet Bay.m3u",
               "#EXTM3U\nQuiet Bay (Disc 1).chd\nQuiet Bay (Disc 2).chd\n");
    write_file(root / "ps1/Quiet Bay (Disc 1).chd", "first disc");
    write_file(root / "ps1/Quiet Bay (Disc 2).chd", "second disc");
    write_file(root / "switch/Harbor.nsp", "game");
    write_file(root / "switch/Harbor [UPD].nsp", "update");
    write_file(root / "switch/Peak [0400123456789000].nup", "switch 2 game");
    write_file(root / "switch2/Valley.nup", "game");
    const std::vector<library::Title> titles = {
        app_title("PPSA98510", "Renamed PS1 emulator", (root / "swan").string()),
        app_title("PPSA98515", "Renamed Switch emulator", (root / "eglantine").string()),
    };
    const std::vector<library::GameFolder> folders = {
        {(root / "ps1").string(), "", "swanstationps5"},
        {(root / "switch").string(), "", "eglantineps5"},
        {(root / "switch2").string(), "Nintendo - Switch 2", "eglantineps5"},
    };
    std::vector<library::Title> games;
    const auto emulator = library::scan_emulators(titles, folders, &games);
    ASSERT_EQ(games.size(), 4u);
    EXPECT_EQ(games[0].rom, (root / "ps1/Quiet Bay.m3u").string());
    EXPECT_EQ(games[1].system, "Nintendo - Switch");
    EXPECT_EQ(games[2].system, "Nintendo - Switch 2");
    EXPECT_EQ(games[3].system, "Nintendo - Switch 2");
    for (const auto &game : games)
    {
        const auto players = library::players_for(emulator, game);
        ASSERT_EQ(players.size(), 1u);
        EXPECT_EQ(players[0].app->title_id, game.launcher);
        EXPECT_EQ(players[0].rom, game.path);
    }
    fs::remove_all(root);
}

TEST(Emulators, MatchesInstalledPs5sx3TilesByFolderAndSerial)
{
    namespace fs = std::filesystem;
    const fs::path root = fs::path(::testing::TempDir()) / "orion-ps5sx3-tiles";
    const auto app_root = root / "PPSA99303";
    const auto emulator_data = app_root / "rpcs3";
    const auto tile_root = root / "PPSA99342";
    hui::library::Library library;
    hui::library::EmulatorApp app;
    app.key = "ps5sx3";
    app.title_id = "PPSA99303";
    app.root = app_root.string();
    library.emulator.apps.push_back(app);

    hui::library::Title tile;
    tile.id = "PPSA99342";
    tile.homebrew = true;
    tile.path = tile_root.string();
    library.titles.push_back(tile);
    write_file(tile_root / "sce_sys/param.json",
               R"({"titleId":"PPSA99342","contentId":"UP9000-PPSA99342_00-PS5SX3GAMETILE02"})");
    write_file(tile_root / "rpcs3-root.txt", emulator_data.string() + "\r\n");
    write_file(tile_root / "ps5sx3-game-tile.txt",
               "ps5sx3-game-tile 1\r\ntile=PPSA99342\r\n"
               "path=@root/games/Sample Disc\r\nkind=Game folder\r\ntitle_id=BLES00042\r\n");

    hui::library::Title game;
    game.id = "rom-exact";
    game.system = "Sony - PlayStation 3";
    game.serial = "BLES00042";
    game.launcher = app.title_id;
    game.path = (emulator_data / "games/Sample Disc/PS3_GAME/USRDIR/EBOOT.BIN").string();
    library.titles.push_back(game);
    game.id = "rom-other-serial";
    game.serial = "BLES12345";
    library.titles.push_back(game);
    game.id = "rom-other-folder";
    game.serial = "BLES00042";
    game.path = (emulator_data / "games/Duplicate/PS3_GAME/USRDIR/EBOOT.BIN").string();
    library.titles.push_back(game);

    const auto matches = hui::library::ps5sx3_game_tiles(library);
    ASSERT_EQ(matches.size(), 1u);
    EXPECT_EQ(matches.at("rom-exact"), tile.id);
    write_file(tile_root / "rpcs3-root.txt", "/data/homebrew/wrong-install/rpcs3\n");
    EXPECT_TRUE(hui::library::ps5sx3_game_tiles(library).empty());
}

TEST(Emulators, Reads3dsProgramIdAndEncryptionFlagFromRawImages)
{
    namespace fs = std::filesystem;
    const auto root = fs::path(::testing::TempDir()) / "limitless-3ds-image-header";
    fs::remove_all(root);
    std::string ncch(0x200, '\0');
    ncch.replace(0x100, 4, "NCCH");
    put_little(ncch, 0x118, 0x0012ab00, 4);
    put_little(ncch, 0x11c, 0x00040000, 4);
    ncch[0x18f] = 4;
    const auto decrypted = root / "decrypted.cxi";
    write_file(decrypted, ncch);
    const auto plain = library::inspect_3ds_image(decrypted.string());
    EXPECT_EQ(plain.program_id, "000400000012ab00");
    EXPECT_FALSE(plain.encrypted);

    std::string ncsd(0x400, '\0');
    ncsd.replace(0x100, 4, "NCSD");
    put_little(ncsd, 0x120, 2, 4);
    ncch[0x18f] = 0;
    ncsd += ncch;
    const auto encrypted = root / "encrypted.3ds";
    write_file(encrypted, ncsd);
    const auto wrapped = library::inspect_3ds_image(encrypted.string());
    EXPECT_EQ(wrapped.program_id, plain.program_id);
    EXPECT_TRUE(wrapped.encrypted);
    ncsd.resize(0x400);
    write_file(encrypted, ncsd);
    EXPECT_TRUE(library::inspect_3ds_image(encrypted.string()).program_id.empty());
    fs::remove_all(root);
}

TEST(Emulators, FolderScanningIsAvailableForTheBundledRuntimes)
{
    for (const std::string_view runtime :
         {"retroarch", "psp5", "swanstationps5", "ps5sx2", "ps5sx3", "ps5x360",
          "porpoise", "porpoise2", "ecam", "ecam2", "vita3k", "supermodel", "fceuxs5",
          "capymobile", "furry5zx", "ruffle", "arcadeps5", "gbcx", "gbax", "stella",
          "ymirstation", "psgopher", "fbneo", "beetlepce", "snes9x"})
        EXPECT_TRUE(library::supports_emulator_scan(runtime)) << runtime;
    EXPECT_FALSE(library::supports_emulator_scan("unknown-app"));
}

TEST(Emulators, DiscoversInstalledVitaTitlesWithoutAdvertisingPlayback)
{
    namespace fs = std::filesystem;
    const fs::path root = fs::path(::testing::TempDir()) / "limitless-vita-library";
    fs::remove_all(root);
    const fs::path app = root / "ux0/app";
    const fs::path game = app / "PCSA00001";

    std::string sfo(56, '\0');
    sfo.replace(0, 4, std::string("\0PSF", 4));
    put_little(sfo, 8, 36, 4);
    put_little(sfo, 12, 46, 4);
    put_little(sfo, 16, 1, 4);
    put_little(sfo, 20, 0x02040000, 4);
    put_little(sfo, 24, 10, 4);
    sfo.replace(36, 8, "TITLE_ID");
    sfo.replace(46, 9, "PCSA00001");
    write_file(game / "sce_sys/param.sfo", sfo);
    write_file(game / "sce_sys/icon0.png", "artwork");
    write_file(game / "eboot.bin", "vita executable");
    write_file(app / "PCSA00002/sce_sys/param.sfo", sfo);
    write_file(app / "PCSA00002/eboot.bin", "wrong serial");
    write_file(app / "PCSA00003/eboot.bin", "no metadata");

    const library::GameFolder folder{root.string() + "/", "", "vita3k"};
    std::vector<library::Title> found;
    const auto emulator = library::scan_emulators({}, {folder}, &found);
    const auto *vita = emulator.app("vita3k");
    ASSERT_NE(vita, nullptr);
    EXPECT_EQ(vita->games, 1);
    EXPECT_FALSE(vita->starts_games);
    std::vector<library::Title> direct;
    auto rescanned = emulator;
    const library::GameFolder direct_folder{app.string(), "", "vita3k"};
    EXPECT_EQ(library::scan_game_folder(rescanned, direct_folder, &direct), 1);
    EXPECT_EQ(library::scan_game_folder(rescanned, folder, &direct), 0);
    direct.clear();
    const library::GameFolder ux0_folder{(root / "ux0").string(), "", "vita3k"};
    EXPECT_EQ(library::scan_game_folder(rescanned, ux0_folder, &direct), 1);
    EXPECT_EQ(library::scan_game_folder(rescanned, direct_folder, &direct), 0);
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found[0].system, "Sony - PlayStation Vita");
    EXPECT_EQ(found[0].serial, "PCSA00001");
    EXPECT_EQ(found[0].path, (game / "eboot.bin").string());
    EXPECT_EQ(found[0].content_folder, game.string());
    EXPECT_EQ(found[0].icon, (game / "sce_sys/icon0.png").string());
    EXPECT_TRUE(library::players_for(emulator, found[0]).empty());
    const auto packages = root / "roms/psvita";
    write_file(packages / "duplicate.vpk", zip_files({{"sce_sys/param.sfo", sfo}}));
    sfo.replace(46, 9, "PCSA00004");
    write_file(packages / "nested/Vita Homebrew.VPK", zip_files({{"eboot.bin", "vita executable"},
                                                               {"sce_sys/param.sfo", sfo}}));
    write_file(packages / "invalid.vpk", "not a VPK");
    const library::GameFolder vpk_folder{packages.parent_path().string(), "", ""};
    found.clear();
    const auto rescanned_packages = library::scan_emulators({}, {folder, vpk_folder}, &found);
    ASSERT_EQ(found.size(), 2u);
    EXPECT_EQ(rescanned_packages.app("vita3k")->games, 2);
    EXPECT_EQ(found.back().serial, "PCSA00004");
    EXPECT_EQ(found.back().name, "Vita Homebrew");
    EXPECT_EQ(found.back().path, (packages / "nested/Vita Homebrew.VPK").string());
    EXPECT_TRUE(found.back().content_folder.empty());
    fs::remove_all(root);
}

TEST(Emulators, DiscoversPs3AndTrinityWithoutAddingUnverifiedPlayers)
{
    namespace fs = std::filesystem;
    const fs::path root = fs::path(::testing::TempDir()) / "orion-ps3-trinity-library";
    fs::remove_all(root);
    std::string sfo(56, '\0');
    sfo.replace(0, 4, std::string("\0PSF", 4));
    put_little(sfo, 8, 36, 4);
    put_little(sfo, 12, 46, 4);
    put_little(sfo, 16, 1, 4);
    put_little(sfo, 20, 0x02040000, 4);
    put_little(sfo, 24, 10, 4);
    sfo.replace(36, 8, "TITLE_ID");
    sfo.replace(46, 9, "BLUS12345");
    write_file(root / "ps3/Harbor/PS3_GAME/PARAM.SFO", sfo);
    write_file(root / "ps3/Harbor/PS3_GAME/USRDIR/EBOOT.BIN", "disc data");
    write_file(root / "ps3/Harbor/PS3_GAME/ICON0.PNG", "artwork");
    write_file(root / "trinity/Valley/default.xex", "XEX2");
    write_file(root / "trinity/Invalid/default.xex", "not an XEX");
    write_file(root / "trinity/Unknown.iso", "unverified image");
    write_file(root / "trinity/Orbital/Orbital.iso", xbox_disc(0x4d5307e6u));
    const std::vector<library::Title> titles = {
        app_title("PPSA99303", "PS5SX3", (root / "ps3-app").string()),
        app_title("PPSA83600", "Trinity 360", (root / "trinity-app").string()),
    };
    std::vector<library::Title> games;
    const auto emulator = library::scan_emulators(
        titles,
        {{(root / "ps3").string(), "", "ps5sx3"}, {(root / "trinity").string(), "", "trinity360"}},
        &games);
    ASSERT_EQ(games.size(), 3u);
    EXPECT_TRUE(std::any_of(
        games.begin(), games.end(), [](const library::Title &title)
        { return title.launcher == "PPSA83600" && title.path.ends_with("/Orbital/Orbital.iso"); }));
    for (const auto &game : games)
        EXPECT_TRUE(library::players_for(emulator, game).empty());
    EXPECT_TRUE(std::any_of(games.begin(), games.end(),
                            [&](const library::Title &title)
                            {
                                return title.serial == "BLUS12345" &&
                                       title.icon.ends_with("/ICON0.PNG") &&
                                       title.content_folder == (root / "ps3/Harbor").string();
                            }));
    fs::remove_all(root);
}

TEST(Emulators, ReadsPs2IsoSerialAndExecutableChecksumWithoutBooting)
{
    namespace fs = std::filesystem;
    const auto file = fs::path(::testing::TempDir()) / "orion-ps2-disc-identity.iso";
    constexpr std::size_t sector = 2048;
    std::string image(21 * sector, '\0');
    image.replace(16 * sector, 7,
                  std::string("\x01"
                              "CD001"
                              "\x01",
                              7));
    const auto entry =
        [&](std::size_t at, unsigned extent, std::size_t bytes, std::string_view name, bool dir)
    {
        image[at] = static_cast<char>(33 + name.size());
        put_little(image, at + 2, extent, 4);
        put_little(image, at + 10, bytes, 4);
        image[at + 25] = dir ? 2 : 0;
        image[at + 32] = static_cast<char>(name.size());
        image.replace(at + 33, name.size(), name);
    };
    entry(16 * sector + 156, 18, sector, ".", true);
    const std::string config = "BOOT2 = cdrom0:\\SLUS_203.12;1\r\n";
    entry(18 * sector, 19, config.size(), "SYSTEM.CNF;1", false);
    entry(18 * sector + 33 + std::string_view("SYSTEM.CNF;1").size(), 20, 8, "SLUS_203.12;1",
          false);
    image.replace(19 * sector, config.size(), config);
    image.replace(20 * sector, 8,
                  std::string("\x7f"
                              "ELF"
                              "\x01\x02\x03\x04",
                              8));
    write_file(file, image);
    const auto result = library::ps2_iso_identity(file.string());
    EXPECT_EQ(result.serial, "SLUS-20312");
    EXPECT_EQ(result.crc, "424F477E");
    auto raw_file = file;
    raw_file.replace_extension(".bin");
    for (const std::size_t payload : {16u, 24u})
    {
        std::string raw(21 * 2352, '\0');
        for (std::size_t i = 0; i < 21; ++i)
            raw.replace(i * 2352 + payload, sector, image, i * sector, sector);
        write_file(raw_file, raw);
        EXPECT_EQ(library::ps2_iso_identity(raw_file.string()).serial, result.serial);
        EXPECT_EQ(library::ps2_iso_identity(raw_file.string()).crc, result.crc);
    }
    fs::remove(raw_file);
    fs::remove(file);
}

TEST(Emulators, Ps3DirectLaunchRequiresAnInstalledCompatibleRpcs3Core)
{
    namespace fs = std::filesystem;
    const fs::path root = fs::path(::testing::TempDir()) / "orion-rpcs3-direct";
    fs::remove_all(root);
    library::Emulator emulator;
    library::EmulatorApp retroarch;
    retroarch.key = "retroarch";
    retroarch.root = root.string();
    retroarch.starts_games = true;
    emulator.apps.push_back(retroarch);
    emulator.cores.push_back({"rpcs3_libretro.so",
                              "Sony - PlayStation 3 (RPCS3)",
                              {"Sony - PlayStation 3"},
                              {"bin", "sfo"}});
    library::Title game;
    game.system = "Sony - PlayStation 3";
    game.source = library::Source::image;
    game.path = "/ps3/Harbor/PS3_GAME/USRDIR/EBOOT.BIN";
    EXPECT_TRUE(library::players_for(emulator, game).empty());
    write_file(root / "cores/rpcs3_libretro.so", "fixture");
    const auto players = library::players_for(emulator, game);
    ASSERT_EQ(players.size(), 1u);
    EXPECT_EQ(players[0].core, "rpcs3_libretro.so");
    EXPECT_EQ(players[0].rom, game.path);
    library::EmulatorApp standalone;
    standalone.key = "ps5sx3";
    standalone.title_id = "PPSA99303";
    emulator.apps.push_back(standalone);
    game.launcher = standalone.title_id;
    EXPECT_TRUE(library::players_for(emulator, game).empty());
    game.launcher.clear();
    game.path = "/ps3/unverified.zip";
    EXPECT_TRUE(library::players_for(emulator, game).empty());
    fs::remove_all(root);
}

TEST(Emulators, PspDirectPlayRequiresInstalledPpsspp)
{
    namespace fs = std::filesystem;
    const fs::path root = fs::path(::testing::TempDir()) / "orion-ppsspp-direct";
    fs::remove_all(root);
    library::Emulator emulator;
    library::EmulatorApp retroarch;
    retroarch.key = "retroarch";
    retroarch.root = root.string();
    retroarch.starts_games = true;
    emulator.apps.push_back(retroarch);
    emulator.cores.push_back({"ppsspp_libretro.so", "PPSSPP", {}, {"iso"}});
    library::Title game;
    game.system = "Sony - PlayStation Portable";
    game.source = library::Source::image;
    game.path = "/data/psp/test.iso";
    EXPECT_TRUE(library::players_for(emulator, game).empty());
    write_file(root / "cores/ppsspp_libretro.so", "fixture");
    const auto players = library::players_for(emulator, game);
    ASSERT_EQ(players.size(), 1u);
    EXPECT_EQ(players.front().rom, game.path);
    library::EmulatorApp standalone;
    standalone.key = "psp5";
    standalone.title_id = "PPSA99131";
    emulator.apps.push_back(standalone);
    game.launcher = standalone.title_id;
    EXPECT_TRUE(library::players_for(emulator, game).empty());
    game.launcher.clear();
    game.path = "/data/psp/test.chd";
    EXPECT_TRUE(library::players_for(emulator, game).empty());
    fs::remove_all(root);
}

TEST(Emulators, Psp5SettingsPreserveCheatsAndUnknownConfiguration)
{
    namespace fs = std::filesystem;
    const fs::path root = fs::path(::testing::TempDir()) / "orion-psp-options";
    const fs::path config = root / "config/psp5.txt";
    write_file(config, "framegen=0\r\ncheats=ULUS12345\nunknown=keep\n");
    auto options = library::psp5_options(root.string());
    EXPECT_FALSE(options[0].has_value());
    ASSERT_EQ(options[3], false);
    options[3] = true;
    ASSERT_TRUE(library::write_psp5_options(root.string(), options));
    EXPECT_EQ(library::psp5_options(root.string())[3], true);
    std::string text;
    ASSERT_TRUE(hui::save::read_file(config.string(), &text));
    EXPECT_EQ(text, "framegen=1\r\ncheats=ULUS12345\nunknown=keep\n");
    fs::remove_all(root);
}

TEST(Emulators, KeepsPsp5CheatsScopedToTheGameDiscId)
{
    namespace fs = std::filesystem;
    const fs::path root = fs::path(::testing::TempDir()) / "orion-psp-cheats";
    const fs::path game = root / "game.pbp";
    std::string pbp(40 + 54, '\0');
    pbp.replace(0, 4, std::string("\0PBP", 4));
    put_little(pbp, 8, 40, 4);
    put_little(pbp, 12, static_cast<std::uint32_t>(pbp.size()), 4);
    pbp.replace(40, 4, std::string("\0PSF", 4));
    put_little(pbp, 48, 36, 4);
    put_little(pbp, 52, 44, 4);
    put_little(pbp, 56, 1, 4);
    put_little(pbp, 60, 0x02040000, 4);
    put_little(pbp, 64, 10, 4);
    pbp.replace(76, 7, "DISC_ID");
    pbp.replace(84, 9, "ULUS12345");
    write_file(game, pbp);
    const std::string initial = "soundset=off\ncheats=ULUS54321\n";
    write_file(root / "config/psp5.txt", initial);
    EXPECT_TRUE(library::psp5_cheat_disc_id(game.string(), root.string()).empty());
    write_file(root / "memstick/PSP/Cheats/ULUS12345.ini",
               "_S ULUS-12345\n_C0 Test code\n_L 0x00000000 0x00000000\n");
    EXPECT_EQ(library::psp5_cheat_disc_id(game.string(), root.string()), "ULUS12345");
    constexpr std::size_t sector = 2048;
    std::string iso(20 * sector, '\0');
    iso.replace(16 * sector, 7,
                std::string("\x01"
                            "CD001"
                            "\x01",
                            7));
    const auto entry = [&](std::size_t at, std::uint32_t block, std::uint32_t size,
                           std::string_view name, bool directory)
    {
        iso[at] = static_cast<char>(33 + name.size());
        put_little(iso, at + 2, block, 4);
        put_little(iso, at + 10, size, 4);
        iso[at + 25] = directory ? 2 : 0;
        iso[at + 32] = static_cast<char>(name.size());
        iso.replace(at + 33, name.size(), name);
    };
    entry(16 * sector + 156, 17, sector, std::string_view("\0", 1), true);
    entry(17 * sector, 18, sector, "PSP_GAME", true);
    entry(18 * sector, 19, 54, "PARAM.SFO;1", false);
    iso.replace(19 * sector, 54, pbp.substr(40));
    const auto image = root / "game.iso";
    write_file(image, iso);
    EXPECT_EQ(library::psp5_cheat_disc_id(image.string(), root.string()), "ULUS12345");
    const auto umd = root / "umd-data.iso";
    const auto original = iso;
    iso.replace(17 * sector, sector, std::string(sector, '\0'));
    entry(17 * sector, 19, 11, "UMD_DATA.BIN;1", false);
    iso.replace(19 * sector, 11, "ULUS-12345|");
    write_file(umd, iso);
    EXPECT_EQ(library::psp5_disc_id(umd.string()), "ULUS12345");
    // A readable but invalid PARAM.SFO must not mask the UMD serial.
    iso.resize(21 * sector);
    entry(17 * sector + 33 + std::string_view("UMD_DATA.BIN;1").size(), 18, sector, "PSP_GAME",
          true);
    entry(18 * sector, 20, 54, "PARAM.SFO;1", false);
    write_file(umd, iso);
    EXPECT_EQ(library::psp5_disc_id(umd.string()), "ULUS12345");
    iso = original;
    // CISO v1 with stored directory blocks and a raw-deflated PARAM.SFO block.
    std::string cso(24 + 21 * 4, '\0');
    cso.replace(0, 4, "CISO");
    put_little(cso, 4, 24, 4);
    put_little(cso, 8, static_cast<std::uint32_t>(iso.size()), 4);
    put_little(cso, 16, sector, 4);
    cso[20] = 1;
    for (std::size_t i = 0; i < 19; ++i)
    {
        put_little(cso, 24 + i * 4, 0x80000000u | static_cast<std::uint32_t>(cso.size()), 4);
        cso.append(iso, i * sector, sector);
    }
    put_little(cso, 24 + 19 * 4, static_cast<std::uint32_t>(cso.size()), 4);
    constexpr char packed[] =
        "\x63\x08\x08\x76\x63\x00\x02\x15\x20\xd6\x01\x62\x46\x10\x87\x81\x85\x89\x8b\x01\x01\x5c"
        "\x3c\x83\x9d\xe3\x3d\x5d\x18\x42\x7d\x42\x83\x0d\x8d\x8c\x4d\x4c\x19\x46\xc1\x28\x18\x05"
        "\xa3\x60\x14\x8c\x82\x51\x30\x94\x01\x00";
    cso.append(packed, sizeof(packed) - 1);
    put_little(cso, 24 + 20 * 4, static_cast<std::uint32_t>(cso.size()), 4);
    const auto compressed = root / "game.cso";
    write_file(compressed, cso);
    EXPECT_EQ(library::psp5_disc_id(compressed.string()), "ULUS12345");
    EXPECT_EQ(library::psp5_disc_id((root / "Game [ulus-12345].chd").string()), "ULUS12345");
    EXPECT_TRUE(library::psp5_disc_id((root / "Game [ULUS12345][ULUS12346].chd").string()).empty());
    EXPECT_FALSE(library::psp5_cheats_enabled(root.string(), "ULUS12345"));
    ASSERT_TRUE(library::set_psp5_cheats(root.string(), "ULUS12345", true));
    EXPECT_TRUE(library::psp5_cheats_enabled(root.string(), "ULUS12345"));
    ASSERT_TRUE(library::set_psp5_cheats(root.string(), "ULUS12345", false));
    std::string config;
    ASSERT_TRUE(save::read_file((root / "config/psp5.txt").string(), &config));
    EXPECT_EQ(config, initial);
    fs::remove_all(root);
}

TEST(Emulators, DetectsXPSemuByReleaseIdAndScansItsGameFolder)
{
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "hui-xpsemu";
    fs::remove_all(root);
    const fs::path games = root / "games";
    write_file(games / "Quiet Bay.iso", "iso");
    write_file(games / "Night Relay.1.iso", "split");
    write_file(games / "Night Relay.2.iso", "split");
    write_file(games / "README.txt", "no");
    const std::vector<library::Title> titles = {
        app_title("PPSA97358", "Renamed emulator", (root / "app").string()),
    };
    const library::GameFolder folder{games.string(), "Microsoft - Xbox", "xpsemu"};
    std::vector<library::Title> found;
    const library::Emulator emulator = library::scan_emulators(titles, {folder, folder}, &found);
    const library::EmulatorApp *app = emulator.app("xpsemu");
    ASSERT_NE(app, nullptr);
    EXPECT_TRUE(app->starts_games);
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found[0].name, "Quiet Bay");
    EXPECT_EQ(found[0].system, "Microsoft - Xbox");
    EXPECT_EQ(found[0].launcher, "PPSA97358");
    EXPECT_EQ(found[0].rom, (games / "Quiet Bay.iso").string());
    fs::remove_all(root);
}

// PS5X360's Xbox 360 games: a folder per extracted game (default.xex, named
// for the folder, its cover.jpg) and disc images (a picture of the same name
// beside one). It is handed the game as its first argument.
TEST(Emulators, Xbox360ScanCollapsesCopiedImagesAndKeepsDistinctDiscs)
{
    namespace fs = std::filesystem;
    const auto root = fs::path(::testing::TempDir()) / "hui-x360-copies";
    fs::remove_all(root);
    const auto game = xbox_disc(0x4d5307e6u);
    write_file(root / "first/Original Disc.iso", game);
    write_file(root / "second/Game Copy.iso", game);
    auto other_disc = game;
    other_disc.back() ^= 1;
    write_file(root / "second/Other Disc.iso", other_disc);
    const auto title = app_title("PPSA50011", "PS5X360", (root / "app").string());
    const std::vector<library::GameFolder> folders = {
        {(root / "first").string(), "", "ps5x360"},
        {(root / "second").string(), "", "ps5x360"},
    };
    std::vector<library::Title> games;
    const auto emulator = library::scan_emulators({title}, folders, &games);
    const auto *app = emulator.app("ps5x360");
    ASSERT_NE(app, nullptr);
    EXPECT_EQ(app->games, 2);
    ASSERT_EQ(games.size(), 2u);
    EXPECT_EQ(games[0].name, "Original Disc");
    EXPECT_EQ(games[1].name, "Other Disc");
    fs::remove_all(root);
}

TEST(Emulators, ListsPS5X360Games)
{
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "hui-x360";
    fs::remove_all(root);
    const fs::path x360_root = root / "PPSA50011";
    const fs::path roms = x360_root / "assets/roms";
    write_file(roms / "Harbor Lights/default.xex", xex(0x454107d9u));
    write_file(roms / "Harbor Lights/cover.jpg", "jpg");
    write_file(roms / "Iron Valley/game.iso", "iso");
    write_file(roms / "Archive/Region/Shelf/Deep Library.iso", "iso");
    // An XGD2 disc: its game partition starts 0xFD90000 bytes in (a sparse
    // file, so the test writes a few kilobytes, not 265 MB).
    {
        const std::string partition = xbox_disc(0x4d5307e6u);
        const fs::path disc = roms / "Night Relay (USA).iso";
        write_file(disc, "");
        fs::resize_file(disc, 0xFD90000u + partition.size());
        std::fstream out(disc, std::ios::binary | std::ios::in | std::ios::out);
        out.seekp(0xFD90000);
        out << partition;
    }
    fs::create_directories(root / "scan-alias");
    fs::create_hard_link(roms / "Iron Valley/game.iso", root / "scan-alias/duplicate.iso");
    write_file(roms / "Night Relay (USA).png", "png");
    write_file(roms / "Empty Folder/readme.txt", "no");
    write_file(roms / "README.txt", "no");

    const std::vector<library::Title> titles = {
        app_title("PPSA50011", "PS5X360", x360_root.string()),
    };
    EXPECT_EQ(library::emulator_key(titles[0]), "ps5x360");

    std::vector<library::Title> found;
    library::Emulator emulator = library::scan_emulators(titles, {{(root / "scan-alias").string(), "", "ps5x360"}}, &found);
    const library::EmulatorApp *x360 = emulator.app("ps5x360");
    ASSERT_NE(x360, nullptr);
    EXPECT_TRUE(x360->starts_games);
    EXPECT_EQ(x360->games, 4);
    ASSERT_EQ(found.size(), 4u);
    const auto find_game = [&](const char *name)
    {
        return std::find_if(found.begin(), found.end(),
                            [name](const auto &title) { return title.name == name; });
    };
    const auto harbor = find_game("Harbor Lights");
    const auto night = find_game("Night Relay");
    const auto iron = find_game("Iron Valley");
    const auto deep = find_game("Deep Library");
    ASSERT_NE(harbor, found.end());
    ASSERT_NE(night, found.end());
    ASSERT_NE(iron, found.end());
    ASSERT_NE(deep, found.end());
    EXPECT_EQ(harbor->system, "Microsoft - Xbox 360");
    EXPECT_EQ(harbor->rom, "/app0/assets/roms/Harbor Lights/default.xex");
    EXPECT_EQ(harbor->icon, (roms / "Harbor Lights/cover.jpg").string());
    EXPECT_EQ(harbor->serial, "");
    EXPECT_EQ(library::cover_id(*harbor), "454107D9");
    EXPECT_EQ(night->icon, (roms / "Night Relay (USA).png").string());
    EXPECT_EQ(library::cover_id(*night), "4D5307E6");
    EXPECT_EQ(library::cover_id(*iron), "");
    EXPECT_EQ(deep->rom, "/app0/assets/roms/Archive/Region/Shelf/Deep Library.iso");
    // Box art is kept by the game's folder where every file is called alike.
    EXPECT_EQ(library::art_stem("/app0/assets/roms/Harbor Lights/default.xex"), "Harbor Lights");
    EXPECT_EQ(library::art_stem("/mnt/usb0/xbox360/Iron Valley/game.iso"), "Iron Valley");
    EXPECT_EQ(library::art_stem("/mnt/usb0/wiiu/Quiet Bay/title.tmd"), "Quiet Bay");
    EXPECT_EQ(library::art_stem("/mnt/usb0/xbox360/Night Relay (USA).iso"), "Night Relay (USA)");
    EXPECT_EQ(library::art_stem("/mnt/usb0/roms/snes/game.sfc"),
              "game"); // other systems keep theirs
    EXPECT_EQ(iron->launcher, "PPSA50011");

    const std::vector<library::Player> players = library::players_for(emulator, *harbor);
    ASSERT_EQ(players.size(), 1u);
    EXPECT_EQ(players[0].key, "ps5x360");
    // The game first: PS5X360 took a title ID there for the game to boot.
    EXPECT_EQ(library::game_arguments(players[0].rom),
              "/app0/assets/roms/Harbor Lights/default.xex\n");
    EXPECT_EQ(library::xex_title_id("XEX2"), "");
    EXPECT_EQ(library::xex_title_id(xex(0)), "");
    fs::remove_all(root);
}

// An invented Games on Demand (0x7000) or Arcade (0xD0000) package: the
// STFS header's magic, content type, title ID and English display name.
std::string stfs(std::uint32_t type, std::uint32_t title_id, const std::string &name)
{
    std::string head(library::kStfsHead + 64, '\0');
    head.replace(0, 4, "LIVE");
    const auto put32 = [&](std::size_t at, std::uint32_t value)
    {
        for (int i = 0; i < 4; ++i)
            head[at + static_cast<std::size_t>(i)] = static_cast<char>(value >> (24 - 8 * i));
    };
    put32(0x344, type);
    put32(0x360, title_id);
    for (std::size_t i = 0; i < name.size(); ++i)
        head[0x411 + 2 * i + 1] = name[i];
    return head;
}

// Digital games (issue #20): Xbox 360 Games on Demand and Arcade packages,
// in a folder of their title ID or one named for the game around it, and
// Wii downloads (.wad) for Porpoise, which have no disc header.
TEST(Emulators, ListsDigitalXbox360AndWiiGames)
{
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "hui-digital";
    fs::remove_all(root);
    const fs::path x360_root = root / "PPSA50011";
    const fs::path roms = x360_root / "assets/roms";
    write_file(roms / "Lantern Sea/545407E1/00007000/0123456789ABCDEF0123456789ABCDEF01234567",
               stfs(0x7000u, 0x545407e1u, "Lantern Sea"));
    write_file(roms / "Lantern Sea/cover.jpg", "jpg");
    write_file(roms / "584109AA/000D0000/FEDCBA9876543210FEDCBA9876543210FEDCBA98",
               stfs(0xD0000u, 0x584109aau, "Pocket Comet"));
    // A saved game's package (content type 1) is no game.
    write_file(roms / "4D530001/00000001/AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA",
               stfs(0x1u, 0x4d530001u, "Save"));
    const fs::path porpoise = root / "PPSA90130";
    write_file(porpoise / "porpoise/games/Garden Bells (Channel).wad", std::string(64, 'w'));

    const std::vector<library::Title> titles = {
        app_title("PPSA50011", "PS5X360", x360_root.string()),
        app_title("PPSA90130", "Porpoise (DolphinPS5)", porpoise.string()),
    };
    std::vector<library::Title> found;
    library::Emulator emulator = library::scan_emulators(titles, {}, &found);
    const library::Title *comet = nullptr;
    const library::Title *lantern = nullptr;
    const library::Title *bells = nullptr;
    for (const library::Title &rom : found)
    {
        if (rom.name == "Pocket Comet")
            comet = &rom;
        if (rom.name == "Lantern Sea")
            lantern = &rom;
        if (rom.name == "Garden Bells")
            bells = &rom;
    }
    ASSERT_EQ(found.size(), 3u);
    ASSERT_NE(comet, nullptr);
    ASSERT_NE(lantern, nullptr);
    ASSERT_NE(bells, nullptr);
    EXPECT_EQ(lantern->system, "Microsoft - Xbox 360");
    EXPECT_EQ(lantern->icon, (roms / "Lantern Sea/cover.jpg").string());
    EXPECT_EQ(library::cover_id(*lantern), "545407E1");
    EXPECT_EQ(library::cover_id(*comet), "584109AA");
    // PS5X360 is handed the package as it is handed a disc.
    const std::vector<library::Player> players = library::players_for(emulator, *comet);
    ASSERT_EQ(players.size(), 1u);
    EXPECT_EQ(players[0].key, "ps5x360");
    EXPECT_EQ(library::game_arguments(players[0].rom),
              "/app0/assets/roms/584109AA/000D0000/FEDCBA9876543210FEDCBA9876543210FEDCBA98\n");

    EXPECT_EQ(bells->system, "Nintendo - Wii");
    ASSERT_EQ(library::players_for(emulator, *bells).size(), 1u);
    EXPECT_EQ(library::players_for(emulator, *bells)[0].key, "porpoise");

    std::string id;
    std::string name;
    EXPECT_FALSE(library::stfs_package("LIVE", &id, &name));
    EXPECT_FALSE(library::stfs_package(std::string(library::kStfsHead, '\0'), &id, &name));
    fs::remove_all(root);
}

// ProsperoEden's Switch UI (PPSA99186) beside the original (PPSA99008): each
// is ProsperoEden by its title ID whatever its tile is called, installed as
// a package or kept as a folder; RetroArch still wants its folder.
TEST(Emulators, KnowsEmulatorsByTheirTitleIds)
{
    library::Title ui = app_title("PPSA99186", "Switch UI", "");
    ui.source = library::Source::installed;
    EXPECT_EQ(library::emulator_key(ui), "eden");
    library::Title original = app_title("PPSA99008", "My Switch", "/data/homebrew/PPSA99008");
    EXPECT_EQ(library::emulator_key(original), "eden");
    library::Title named = app_title("PPSA12345", "ProsperoEden Switch UI", "");
    named.source = library::Source::installed;
    EXPECT_EQ(library::emulator_key(named), "eden");
    library::Title game = app_title("PPSA01325", "Quiet Bay", "");
    game.source = library::Source::installed;
    EXPECT_EQ(library::emulator_key(game), "");
    library::Title image = app_title("PPSA99186", "ProsperoEden", "/mnt/usb0/eden.ffpkg");
    image.source = library::Source::image;
    EXPECT_EQ(library::emulator_key(image), "");
}

// Game Boy games share the Game Boy Color's tab, each keeping its own system
// (its box art is the Game Boy's).
TEST(Emulators, PutsGameBoyGamesOnTheColorsTab)
{
    std::vector<library::Title> roms;
    library::Emulator emulator = library::scan_retroarch(retroarch(), &roms);
    const std::size_t before = roms.size();
    const std::string playlist = R"json({"items": [
        {"path": "/mnt/usb9/gbc/Lantern Night (U).gb", "label": "Lantern Night",
         "db_name": "Nintendo - Game Boy.lpl"},
        {"path": "/mnt/usb9/gbc/Comet Post (U).gbc", "label": "Comet Post",
         "db_name": "Nintendo - Game Boy Color.lpl"}]})json";
    EXPECT_EQ(library::read_retroarch_playlist(emulator, playlist, "usb9.lpl", &roms), 2);
    ASSERT_EQ(roms.size(), before + 2u);
    // Sorted by name: Comet Post, then Lantern Night.
    EXPECT_EQ(roms[before].system, "Nintendo - Game Boy Color");
    EXPECT_EQ(roms[before + 1].system, "Nintendo - Game Boy");
    int shelves = 0;
    for (const library::System &system : emulator.systems)
    {
        EXPECT_NE(system.name, "Nintendo - Game Boy");
        if (system.name == "Nintendo - Game Boy Color")
        {
            ++shelves;
            EXPECT_EQ(system.short_name, "GBC");
            EXPECT_EQ(system.games, 2);
        }
    }
    EXPECT_EQ(shelves, 1);
    EXPECT_EQ(library::shelf_system("Nintendo - Game Boy"), "Nintendo - Game Boy Color");
    EXPECT_EQ(library::shelf_system("Nintendo - Game Boy Advance"), "Nintendo - Game Boy Advance");
    EXPECT_EQ(library::short_system_name("Nintendo - GameCube"), "NGC");
}

// PS5-ECAM's own list: its games with the covers it downloaded (the box by
// the GameTDB ID, else the icon by the title ID), a deleted game left out, a
// game RetroArch listed first given PS5-ECAM's cover. Then a folder of its
// with a game it has not listed yet.
TEST(Emulators, ListsPs5EcamsGamesWithItsCovers)
{
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "hui-ecam";
    fs::remove_all(root);
    const fs::path data = root / "ps5cemu";
    const fs::path drive = root / "drive";
    write_file(data / "covers/boxart/wiiu/AQBE01.tga", "tga");
    write_file(data / "covers/0005000010aaaa00.tga", "icon");
    write_file(data / "covers/0005000010bbbb00.tga", "icon");
    write_file(data / "covers/boxart/ds/AMGE.tga", "tga");
    const fs::path bay = drive / "wiiu/Quiet Bay [0005000010AAAA00]/title.tmd";
    const fs::path tower = drive / "wiiu/Paper Tower [0005000010BBBB00]/title.tmd";
    const fs::path moon = drive / "switch/Moon Garden [0100AAAA00000000][v0][US].xci";
    const fs::path lantern = drive / "switch/Lantern Night (USA).nsp";
    const fs::path comet = drive / "nds/Comet Post (USA).zip";
    write_file(bay, "tmd");
    write_file(tower, "tmd");
    write_file(moon, "xci");
    write_file(lantern, "nsp");
    write_file(comet, "zip");
    write_file(drive / "switch/notes.txt", "not a game");

    library::Emulator emulator;
    library::EmulatorApp ecam;
    ecam.key = "ecam";
    ecam.name = "PS5-ECAM";
    ecam.title_id = "PPSA90140";
    ecam.root = (root / "PPSA90140").string();
    ecam.starts_games = true;
    emulator.apps.push_back(ecam);
    EXPECT_EQ(library::emulator_key(app_title("PPSA90140", "PS5-ECAM", ecam.root)), "ecam");

    // RetroArch's DS game, listed first, with no picture.
    std::vector<library::Title> roms(1);
    roms[0].id = library::rom_id(comet.string());
    roms[0].rom = comet.string();
    roms[0].path = comet.string();
    roms[0].system = "Nintendo - Nintendo DS";
    const auto item = [](const std::string &title_id, const std::string &name, const fs::path &path,
                         const std::string &game_id)
    {
        return R"({"titleId": ")" + title_id + R"(", "name": ")" + name + R"(", "path": ")" +
               path.string() + R"(", "gameId": ")" + game_id + R"("})";
    };
    const std::string text =
        R"({"version": 1, "wiiu": [)" + item("0005000010aaaa00", "Quiet Bay", bay, "AQBE01") + "," +
        item("0005000010bbbb00", "Paper Tower", tower, "") + R"(], "3ds": [], "ds": [)" +
        item("d500aaaa45414141", "Comet Post", comet, "AMGE") + R"(], "switch": [)" +
        item("0100aaaa00000000", "Moon Garden", moon, "") + "," +
        item("0100bbbb00000000", "Gone", drive / "switch/Gone.xci", "") + "," +
        item("0100cccc00000000", "Far Away", "/mnt/usb7/switch/Far Away.xci", "") + "]}";
    EXPECT_EQ(library::read_ecam_library(emulator, text, data.string(), &roms), 4);
    EXPECT_EQ(library::read_ecam_library(emulator, "not json", data.string(), &roms), 0);
    EXPECT_EQ(emulator.apps.front().games, 4);

    const auto find = [&](const std::string &name) -> const library::Title *
    {
        for (const library::Title &rom : roms)
        {
            if (rom.name == name)
                return &rom;
        }
        return nullptr;
    };
    const library::Title *quiet = find("Quiet Bay");
    ASSERT_NE(quiet, nullptr);
    EXPECT_EQ(quiet->system, "Nintendo - Wii U");
    EXPECT_EQ(quiet->rom, bay.string());
    EXPECT_EQ(quiet->launcher, "PPSA90140");
    EXPECT_EQ(quiet->icon, (data / "covers/boxart/wiiu/AQBE01.tga").string());
    EXPECT_EQ(quiet->serial, "AQBE01"); // its box art can be fetched by it

    // The console's titles show the sharper picture ORION saved, never a game.
    {
        const fs::path icons = root / "icons";
        write_file(icons / "PPSA90150.png", "png");
        write_file(icons / "rom-000000000099.png", "png");
        library::Library shelf;
        shelf.titles.resize(3);
        shelf.titles[0].id = "PPSA90150";
        shelf.titles[0].icon = "/data/shadowmount/icon-cache/PPSA90150-128-1-1.png";
        shelf.titles[1].id = "PPSA90151"; // nothing saved
        shelf.titles[1].icon = "/kept.png";
        shelf.titles[2].id = "rom-000000000099";
        shelf.titles[2].system = "Nintendo - Wii U";
        EXPECT_EQ(library::prefer_saved_icons(shelf, icons.string()), 1);
        EXPECT_EQ(shelf.titles[0].icon, (icons / "PPSA90150.png").string());
        EXPECT_EQ(shelf.titles[1].icon, "/kept.png");
        EXPECT_EQ(shelf.titles[2].icon, "");
    }
    ASSERT_NE(find("Paper Tower"), nullptr);
    EXPECT_EQ(find("Paper Tower")->icon, (data / "covers/0005000010bbbb00.tga").string());
    ASSERT_NE(find("Moon Garden"), nullptr);
    EXPECT_EQ(find("Moon Garden")->system, "Nintendo - Switch");
    EXPECT_EQ(find("Moon Garden")->icon, "");
    EXPECT_EQ(find("Gone"), nullptr);     // its folder is there, the file is not
    ASSERT_NE(find("Far Away"), nullptr); // on a drive not plugged in
    EXPECT_EQ(roms[0].icon, (data / "covers/boxart/ds/AMGE.tga").string());
    EXPECT_EQ(library::short_system_name("Nintendo - Wii U"), "Wii U");

    // Its Switch folder: the game it has not listed yet joins, Moon Garden
    // is not listed twice and the text file is no game.
    EXPECT_EQ(library::scan_game_folder(emulator, {(drive / "switch").string(), "", "ecam"}, &roms),
              1);
    ASSERT_NE(find("Lantern Night"), nullptr);
    EXPECT_EQ(find("Lantern Night")->system, "Nintendo - Switch");
    // A Wii U game kept as NUS files is its folder, named for the folder.
    library::Emulator fresh;
    fresh.apps.push_back(ecam);
    std::vector<library::Title> found;
    EXPECT_EQ(library::scan_game_folder(fresh, {(drive / "wiiu").string(), "", "ecam"}, &found), 2);
    ASSERT_EQ(found.size(), 2u);
    EXPECT_EQ(found[0].name, "Paper Tower");
    EXPECT_EQ(found[0].rom, tower.string());
    EXPECT_EQ(found[0].system, "Nintendo - Wii U");

    // It starts them as Porpoise does, and plays RetroArch's DS game too.
    const std::vector<library::Player> players = library::players_for(emulator, *quiet);
    ASSERT_EQ(players.size(), 1u);
    EXPECT_EQ(players[0].key, "ecam");
    EXPECT_EQ(players[0].rom, bay.string());
    ASSERT_EQ(library::players_for(emulator, roms[0]).size(), 1u);
    EXPECT_EQ(library::players_for(emulator, roms[0])[0].key, "ecam");
    fs::remove_all(root);
}

} // namespace
} // namespace hui

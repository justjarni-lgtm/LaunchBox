// ORION Media Center - Tests: ORION's saved preferences and look.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/save_file.hpp"
#include "library/json.hpp"
#include "orion/look.hpp"
#include "orion/cheatrunner.hpp"
#include "orion/prefs.hpp"
#include "orion/emulator_game_settings.hpp"
#include "orion/game_description.hpp"
#include "orion/ps2_content.hpp"
#include "orion/theme_file.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>

namespace hui
{
namespace
{

std::string fresh_dir(const char *name)
{
    const std::string dir = ::testing::TempDir() + name;
    EXPECT_TRUE(save::ensure_directory(dir));
    std::remove((dir + "/library.json").c_str());
    std::remove((dir + "/theme.json").c_str());
    return dir;
}

TEST(OrionPs5sx3, UpdatesOnlyTheExistingVideoResolution)
{
    const std::string root = ::testing::TempDir() + "orion-ps5sx3-resolution";
    ASSERT_TRUE(hui::save::ensure_directory(root));
    ASSERT_TRUE(hui::save::ensure_directory(root + "/game_configs"));
    const std::string path = root + "/game_configs/config_BLUS30127.yml";
    const std::string config =
        "# Existing game config\r\nVideo:\r\n  Resolution Scale: 100 # preserve\r\n"
        "Audio:\r\n  Resolution Scale: 150\r\n";
    ASSERT_TRUE(hui::save::write_atomic(path, config).empty());
    EXPECT_EQ(hui::orion::ps5sx3_resolution_scale(root, "BLUS30127"), 100);
    EXPECT_FALSE(hui::orion::set_ps5sx3_resolution_scale(root, "../bad", 200));
    ASSERT_TRUE(hui::orion::set_ps5sx3_resolution_scale(root, "BLUS30127", 200));
    std::string actual;
    ASSERT_TRUE(hui::save::read_file(path, &actual));
    EXPECT_EQ(actual, std::string(config).replace(config.find("100"), 3, "200"));
    EXPECT_EQ(hui::orion::ps5sx3_resolution_scale(root, "BLUS30127"), 200);
}

TEST(OrionPs5sx3, CyclesExistingScalingAndAudioSettingsWithoutChangingOtherFields)
{
    const std::string root = fresh_dir("orion-ps5sx3-options");
    ASSERT_TRUE(save::ensure_directory(root + "/game_configs"));
    const std::string path = root + "/game_configs/config_BLUS30127.yml";
    const std::string config =
        "Video:\r\n  Output Scaling Mode: \"FidelityFX Super Resolution\" # keep\r\n"
        "Audio:\r\n  Enable Buffering: true\r\n  Enable Time Stretching: false\r\n";
    ASSERT_TRUE(save::write_atomic(path, config).empty());
    using orion::Ps5sx3Setting;
    EXPECT_EQ(orion::ps5sx3_setting(root, "BLUS30127", Ps5sx3Setting::audio_buffering), "true");
    EXPECT_EQ(orion::cycle_ps5sx3_setting(root, "BLUS30127", Ps5sx3Setting::scaling_mode),
              "Nearest");
    EXPECT_EQ(orion::cycle_ps5sx3_setting(root, "BLUS30127", Ps5sx3Setting::audio_time_stretching),
              "true");
    std::string saved;
    ASSERT_TRUE(save::read_file(path, &saved));
    EXPECT_EQ(saved, "Video:\r\n  Output Scaling Mode: \"Nearest\" # keep\r\n"
                     "Audio:\r\n  Enable Buffering: true\r\n  Enable Time Stretching: true\r\n");
    ASSERT_TRUE(
        save::write_atomic(path, config + "Audio:\r\n  Enable Time Stretching: true\r\n").empty());
    EXPECT_TRUE(orion::cycle_ps5sx3_setting(root, "BLUS30127", Ps5sx3Setting::audio_time_stretching)
                    .empty());
}

TEST(OrionPs5sx3, ProfileUsesWikiPrecedenceStagesWritesAndRestoresABackup)
{
    const auto root = fresh_dir("orion-ps5sx3-profile");
    ASSERT_TRUE(save::ensure_directory(root + "/game_configs"));
    ASSERT_TRUE(save::ensure_directory(root + "/game_configs_wiki"));
    const auto custom = root + "/game_configs/config_BLUS30127.yml";
    const auto wiki = root + "/game_configs_wiki/config_BLUS30127.yml";
    const auto other = root + "/game_configs/config_BLUS30682.yml";
    const auto exchange = root + "/ps5sx3-config-BLUS30127.yml";
    const std::string initial = "# user file\r\nVideo:\r\n  Resolution Scale: 125 # keep\r\n"
                                "  Unknown Key: text\r\n";
    const std::string recommendations = "Video:\n  Resolution Scale: 150\n"
                                        "  Output Scaling Mode: Bilinear\n";
    ASSERT_TRUE(save::write_atomic(custom, initial).empty());
    ASSERT_TRUE(save::write_atomic(wiki, recommendations).empty());
    ASSERT_TRUE(save::write_atomic(other, "Video:\n  Resolution Scale: 75\n").empty());
    std::remove(exchange.c_str());

    orion::Ps5sx3Profile profile;
    ASSERT_TRUE(profile.open(root, "BLUS30127", root));
    const auto value = [&](std::string_view label)
    {
        for (const auto &entry : profile.settings())
            if (entry.label == label)
                return entry.value;
        return std::string();
    };
    EXPECT_EQ(value("Resolution scale"), "125");
    EXPECT_EQ(value("Output scaling"), "Bilinear");
    profile.apply_recommended();
    EXPECT_TRUE(profile.dirty());
    std::string actual;
    ASSERT_TRUE(save::read_file(custom, &actual));
    EXPECT_EQ(actual, initial);
    ASSERT_TRUE(profile.save().empty());
    ASSERT_TRUE(save::read_file(custom, &actual));
    EXPECT_EQ(actual, "# user file\r\nVideo:\r\n  Resolution Scale: 150 # keep\r\n"
                      "  Unknown Key: text\r\n");
    ASSERT_TRUE(save::read_file(other, &actual));
    EXPECT_EQ(actual, "Video:\n  Resolution Scale: 75\n");
    ASSERT_TRUE(profile.export_config().empty());
    ASSERT_TRUE(profile.restore().empty());
    EXPECT_EQ(value("Resolution scale"), "125");
    ASSERT_TRUE(profile.use_emulator_defaults().empty());
    EXPECT_FALSE(profile.has_custom());
    EXPECT_EQ(value("Resolution scale"), "150");
    ASSERT_TRUE(save::write_atomic(exchange, "Audio:\n  Enable Time Stretching: true\n").empty());
    ASSERT_TRUE(profile.import_values().empty());
    ASSERT_TRUE(profile.save().empty());
    ASSERT_TRUE(save::read_file(custom, &actual));
    EXPECT_EQ(actual, "Audio:\n  Enable Time Stretching: true\n");
    EXPECT_EQ(value("Resolution scale"), "150");
    ASSERT_TRUE(save::read_file(wiki, &actual));
    EXPECT_EQ(actual, recommendations);
}

TEST(OrionPs5sx3, EditsExpandedOptionsInsideTheRpcs3DataDirectory)
{
    const auto root = fresh_dir("orion-ps5sx3-nested-profile");
    const auto dir = root + "/rpcs3/game_configs";
    ASSERT_TRUE(save::ensure_directory(root + "/rpcs3"));
    ASSERT_TRUE(save::ensure_directory(dir));
    const auto path = dir + "/config_BLUS30127.yml";
    ASSERT_TRUE(save::write_atomic(path,
                                   "Video:\n  VSync Mode: Adaptive # preserve\n  Vblank Rate: 50\n"
                                   "Audio:\n  Master Volume: 75\n  Unrelated Setting: keep\n")
                    .empty());
    orion::GameProfile profile;
    ASSERT_TRUE(profile.open(root, "BLUS30127", root));
    const auto change = [&](std::string_view label)
    {
        for (std::size_t i = 0; i < profile.settings().size(); ++i)
            if (profile.settings()[i].label == label)
                return profile.change(i, 1);
        return false;
    };
    EXPECT_TRUE(change("VSync mode"));
    EXPECT_TRUE(change("VBlank frequency"));
    EXPECT_TRUE(change("Master volume"));
    EXPECT_TRUE(change("Pad handler mode"));
    EXPECT_TRUE(change("PS3 confirm button"));
    EXPECT_TRUE(change("Savestate-compatible SPU mode"));
    ASSERT_TRUE(profile.save().empty());
    std::string actual;
    ASSERT_TRUE(save::read_file(path, &actual));
    EXPECT_TRUE(actual.starts_with("Video:\n  VSync Mode: Full # preserve\n  Vblank Rate: 60\n"
                                   "Audio:\n  Master Volume: 100\n  Unrelated Setting: keep\n"));
    EXPECT_NE(actual.find("Input/Output:\n  Pad handler mode: \"Single-threaded\""),
              std::string::npos);
    EXPECT_NE(actual.find("System:\n  Enter button assignment: \"Enter with cross\""),
              std::string::npos);
    EXPECT_NE(actual.find("Savestate:\n  Compatible Savestate Mode: false"), std::string::npos);
    EXPECT_FALSE(save::read_file(root + "/game_configs/config_BLUS30127.yml", &actual));
}

TEST(OrionPs5sx3, ProfileRejectsInvalidImportsAndEditsBasedOnAnOldFile)
{
    const auto root = fresh_dir("orion-ps5sx3-profile-conflict");
    ASSERT_TRUE(save::ensure_directory(root + "/game_configs"));
    const auto custom = root + "/game_configs/config_BLUS30127.yml";
    const auto exchange = root + "/ps5sx3-config-BLUS30127.yml";
    ASSERT_TRUE(save::write_atomic(custom, "Video:\n  Resolution Scale: 100\n").empty());
    ASSERT_TRUE(save::write_atomic(exchange, "Video:\n  Resolution Scale: 900\n").empty());

    orion::Ps5sx3Profile profile;
    ASSERT_TRUE(profile.open(root, "BLUS30127", root));
    EXPECT_FALSE(profile.import_values().empty());
    EXPECT_FALSE(profile.dirty());
    const auto &rows = profile.settings();
    const auto row = std::find_if(rows.begin(), rows.end(), [](const auto &r)
                                  { return std::string_view(r.label) == "Resolution scale"; });
    ASSERT_NE(row, rows.end());
    ASSERT_TRUE(profile.change(static_cast<std::size_t>(row - rows.begin()), 1));
    ASSERT_TRUE(save::write_atomic(custom, "Video:\n  Resolution Scale: 50\n").empty());
    EXPECT_FALSE(profile.save().empty());
    std::string actual;
    ASSERT_TRUE(save::read_file(custom, &actual));
    EXPECT_EQ(actual, "Video:\n  Resolution Scale: 50\n");
}

TEST(OrionTrinity360, EditsNativeOverrideAndPreservesUnrecognizedSettings)
{
    const auto root = fresh_dir("orion-trinity360-profile");
    ASSERT_TRUE(save::ensure_directory(root + "/game-settings"));
    const auto global = root + "/settings.txt";
    const auto title = root + "/game-settings/545107D1.txt";
    ASSERT_TRUE(save::write_atomic(global, "stretch=0\n").empty());
    ASSERT_TRUE(save::write_atomic(title, "stretch=1\nfuture_option=4\n").empty());

    orion::GameProfile profile;
    EXPECT_FALSE(profile.open_trinity360(root, "../ABCDE"));
    ASSERT_TRUE(profile.open_trinity360(root, "545107D1"));
    const auto &rows = profile.settings();
    const auto aspect = std::find_if(rows.begin(), rows.end(), [](const auto &row)
                                     { return std::string_view(row.label) == "Aspect ratio"; });
    ASSERT_NE(aspect, rows.end());
    const auto index = static_cast<std::size_t>(aspect - rows.begin());
    EXPECT_EQ(profile.display_value(index), "Stretch");
    ASSERT_TRUE(profile.change(index, -1));
    ASSERT_TRUE(profile.save().empty());

    std::string text;
    ASSERT_TRUE(save::read_file(title, &text));
    EXPECT_EQ(text, "stretch=0\nfuture_option=4\n");
    ASSERT_TRUE(profile.use_emulator_defaults().empty());
    ASSERT_TRUE(save::read_file(title, &text));
    EXPECT_EQ(text, "future_option=4\n");
    ASSERT_TRUE(save::read_file(global, &text));
    EXPECT_EQ(text, "stretch=0\n");
}

TEST(OrionPs5sx2, ProfileUsesTheBootReadersFlatKeysAndPreservesOtherGames)
{
    const auto root = fresh_dir("orion-ps5sx2-profile");
    ASSERT_TRUE(save::ensure_directory(root + "/settings"));
    ASSERT_TRUE(save::ensure_directory(root + "/cache"));
    const auto global = root + "/gs.ini";
    const auto path = root + "/settings/Harbor.ini";
    const auto other = root + "/settings/Valley.ini";
    const auto exchange = root + "/ps5sx2-config-Harbor.ini";
    const std::string initial =
        "# Own profile\r\nEmuCore/GS/upscale_multiplier = 3\r\nPatches/Enable=Example\r\n";
    const std::string defaults = "upscale_multiplier=2\nAspectRatio=16:9\n";
    ASSERT_TRUE(save::write_atomic(global, defaults).empty());
    ASSERT_TRUE(save::write_atomic(path, initial).empty());
    ASSERT_TRUE(save::write_atomic(other, "upscale_multiplier=6\n").empty());
    ASSERT_TRUE(save::write_atomic(root + "/cache/game-crcs.txt", "SLUS-20312 ab123456\n").empty());

    orion::GameProfile profile;
    ASSERT_TRUE(profile.open_ps5sx2(root, "/games/Harbor.CHD", root));
    ASSERT_TRUE(profile.is_ps5sx2());
    EXPECT_EQ(profile.ps5sx2_cached_crc(root, "SLUS20312"), "AB123456");
    const auto root_cache = root + "/game-crcs.txt";
    ASSERT_TRUE(save::write_atomic(root_cache, "SLUS-99999 12345678\n").empty());
    EXPECT_EQ(profile.ps5sx2_cached_crc(root, "SLUS-99999"), "12345678");
    ASSERT_TRUE(save::write_atomic(root_cache, "SLUS-20312 12345678\n").empty());
    EXPECT_TRUE(profile.ps5sx2_cached_crc(root, "SLUS-20312").empty());
    std::remove(root_cache.c_str());
    ASSERT_TRUE(save::write_atomic(root + "/cache/chd-serials.txt",
                                   "/games/Other.CHD\t100\t1\tSLUS-54321\n").empty());
    ASSERT_TRUE(save::write_atomic(root + "/chd-serials.txt",
                                   "/games/Harbor.CHD\t100\t1\tslus_203.12\n").empty());
    EXPECT_EQ(orion::ps2_content::canonical_serial(profile.ps5sx2_serial(root, "/games/Harbor.CHD")),
              "SLUS-20312");
    EXPECT_TRUE(orion::ps2_content::canonical_serial("SLUS-20312-anything").empty());
    const auto row = [&](std::string_view name)
    {
        const auto &fields = profile.settings();
        const auto it = std::find_if(fields.begin(), fields.end(),
                                     [name](const auto &field) { return field.label == name; });
        EXPECT_NE(it, fields.end());
        return static_cast<std::size_t>(it - fields.begin());
    };
    EXPECT_EQ(profile.display_value(row("Internal resolution")), "3× native");
    EXPECT_EQ(profile.display_value(row("Aspect ratio")), "16:9");
    ASSERT_TRUE(profile.change(row("Internal resolution"), 1));
    ASSERT_TRUE(profile.change(row("Renderer"), 1));
    ASSERT_TRUE(profile.save().empty());
    std::string text;
    ASSERT_TRUE(save::read_file(path, &text));
    EXPECT_EQ(text, "# Own profile\r\nEmuCore/GS/upscale_multiplier = 4\r\n"
                    "Patches/Enable=Example\r\nPS5SX2/Renderer=Software\r\n");
    ASSERT_TRUE(save::read_file(path + ".orion.bak", &text));
    EXPECT_EQ(text, initial);
    ASSERT_TRUE(save::read_file(global, &text));
    EXPECT_EQ(text, defaults);
    ASSERT_TRUE(save::read_file(other, &text));
    EXPECT_EQ(text, "upscale_multiplier=6\n");

    ASSERT_TRUE(save::write_atomic(exchange, "upscale_multiplier=7\n").empty());
    EXPECT_FALSE(profile.import_values().empty());
    ASSERT_TRUE(
        save::write_atomic(exchange, "upscale_multiplier=3\nEmuCore/GS/upscale_multiplier=5\n")
            .empty());
    EXPECT_FALSE(profile.import_values().empty());
    ASSERT_TRUE(profile.use_emulator_defaults().empty());
    EXPECT_EQ(profile.display_value(row("Internal resolution")), "2× native");
    ASSERT_TRUE(profile.enable_custom().empty());
    ASSERT_TRUE(save::read_file(path, &text));
    EXPECT_EQ(text, "upscale_multiplier=2\n");
    EXPECT_FALSE(profile.open_ps5sx2(root, "/games/Harbor.zip", root));
}

TEST(OrionPs5sx2, SavesTheStandaloneHardwareFixKeysForTheSelectedGame)
{
    const auto root = fresh_dir("limitless-ps5sx2-hardware-fixes");
    ASSERT_TRUE(save::ensure_directory(root + "/settings"));
    const auto path = root + "/settings/Harbor.ini";
    ASSERT_TRUE(save::write_atomic(path, "Patches/Enable=Keep\n").empty());
    orion::GameProfile profile;
    ASSERT_TRUE(profile.open_ps5sx2(root, "/games/Harbor.chd", root));
    for (const std::string_view label :
         {"Enable manual hardware fixes", "Half-pixel offset", "Native scaling",
          "Texture offset X", "Skip draws: start"})
    {
        const auto &fields = profile.settings();
        const auto field = std::find_if(fields.begin(), fields.end(),
                                        [label](const auto &item) { return item.label == label; });
        ASSERT_NE(field, fields.end()) << label;
        ASSERT_TRUE(profile.change(static_cast<std::size_t>(field - fields.begin()), 1)) << label;
    }
    ASSERT_TRUE(profile.save().empty());
    std::string saved;
    ASSERT_TRUE(save::read_file(path, &saved));
    EXPECT_NE(saved.find("Patches/Enable=Keep"), std::string::npos);
    EXPECT_NE(saved.find("UserHacks=true"), std::string::npos);
    EXPECT_NE(saved.find("UserHacks_HalfPixelOffset=1"), std::string::npos);
    EXPECT_NE(saved.find("UserHacks_native_scaling=1"), std::string::npos);
    EXPECT_NE(saved.find("UserHacks_TCOffsetX=100"), std::string::npos);
    EXPECT_NE(saved.find("UserHacks_SkipDraw_Start=1"), std::string::npos);
}

TEST(OrionPs5sx2, SelectsExistingMemoryCardsAndRestoresInheritance)
{
    const auto root = fresh_dir("orion-ps5sx2-cards");
    ASSERT_TRUE(save::ensure_directory(root + "/settings"));
    ASSERT_TRUE(save::ensure_directory(root + "/memcards"));
    ASSERT_TRUE(save::ensure_directory(root + "/cache"));
    ASSERT_TRUE(save::write_atomic(root + "/memcards/Backup.MC2", std::string(131072, 0)).empty());
    ASSERT_TRUE(save::write_atomic(root + "/memcards/TooSmall.ps2", "invalid").empty());
    ASSERT_TRUE(save::write_atomic(root + "/cache/chd-serials.txt",
                                   "/games/Harbor.CHD\t0\t0\tSLUS-20312\tHarbor\n")
                    .empty());
    const std::string original = "# Kept\r\nMemoryCards/Slot2_Enable=false\r\n";
    const auto path = root + "/settings/Harbor.ini";
    ASSERT_TRUE(save::write_atomic(path, original).empty());
    orion::GameProfile profile;
    ASSERT_TRUE(profile.open_ps5sx2(root, "/games/Harbor.CHD", root));
    EXPECT_EQ(profile.ps5sx2_serial(root, "/games/Harbor.CHD"), "SLUS-20312");
    const auto &fields = profile.settings();
    const auto card = std::find_if(fields.begin(), fields.end(), [](const auto &row)
                                   { return std::string_view(row.label) == "Slot 1 card file"; });
    ASSERT_NE(card, fields.end());
    const auto index = static_cast<std::size_t>(card - fields.begin());
    EXPECT_EQ(profile.display_value(index), "Emulator default");
    ASSERT_TRUE(profile.change(index, 1));
    EXPECT_EQ(profile.display_value(index), "Backup.MC2");
    ASSERT_TRUE(profile.save().empty());
    std::string text;
    ASSERT_TRUE(save::read_file(path, &text));
    EXPECT_EQ(text, original + "MemoryCards/Slot1_Filename=Backup.MC2\r\n");
    ASSERT_TRUE(profile.change(index, 1));
    ASSERT_TRUE(profile.save().empty());
    ASSERT_TRUE(save::read_file(path, &text));
    EXPECT_EQ(text, original);
}

TEST(OrionPs5sx2, DownloadedCodesRequireMatchingDiscAndExplicitActivation)
{
    using namespace orion::ps2_content;
    EXPECT_TRUE(valid_serial("SLUS-20312"));
    EXPECT_FALSE(valid_serial("../SLUS203"));
    EXPECT_TRUE(named_pnach("<html>not codes</html>", "").empty());
    EXPECT_EQ(named_pnach("gametitle=Example\r\npatch=1,EE,1234,word,0\r\n"
                          "[60 FPS]\r\npatch=1,EE,4321,word,0\r\n",
                          "Gabominated"),
              "gametitle=Example\n[Gabominated]\npatch=1,EE,1234,word,0\n"
              "[60 FPS (Gabominated)]\npatch=1,EE,4321,word,0\n");
}

TEST(OrionDescriptions, MatchesTheGameAndUsesPlatformToResolveIdenticalNames)
{
    using namespace orion::game_description;
    const auto reply = R"wiki({"query":{"pages":[
        {"pageid":22,"title":"Harbor","extract":"Harbor is a novel about sailors."},
        {"pageid":32,"title":"Harbor (1992 video game)","extract":"Harbor is a video game released for the Amiga."},
        {"pageid":42,"title":"Harbor (2001 video game)","extract":"Harbor is a video game for PlayStation 2."},
        {"pageid":52,"title":"Harbor II","extract":"Harbor II is a video game for PlayStation 2."}
    ]}})wiki";
    EXPECT_TRUE(match(reply, "Harbor", "PC").text.empty());
    const auto chosen = match(reply, "Harbor", platform_query("Sony - PlayStation 2"));
    EXPECT_EQ(chosen.text, "Harbor is a video game for PlayStation 2.");
    EXPECT_EQ(chosen.page, "42");
    EXPECT_TRUE(chosen.source().ends_with("curid=42"));
    EXPECT_TRUE(url("Harbor & Valley", "PlayStation 2")
                    .ends_with("Harbor%20%26%20Valley%20PlayStation%202%20video%20game"));
}

TEST(CheatRunner, RoutesNativeGamesToTheVerifiedCollections)
{
    using namespace orion::cheatrunner;
    library::Title game;
    game.category = library::Category::game;
    game.id = "CUSA01234";
    game.platform = library::Platform::ps4;
    EXPECT_TRUE(supports(game));
    EXPECT_EQ(download_path(Action::download_cheats, game),
              "/api/cheats/repo/download?source=goldhen&overwrite=0");
    game.id = "PPSA01234";
    game.platform = library::Platform::ps5;
    EXPECT_TRUE(supports(game));
    EXPECT_EQ(download_path(Action::download_cheats, game),
              "/api/cheats/repo/download?source=henppsa&overwrite=0");
    EXPECT_EQ(download_path(Action::download_patches, game),
              "/api/cheats/repo/download?source=psgamepatch&overwrite=0");
    game.id = "PPSA1234?";
    EXPECT_FALSE(supports(game));
    EXPECT_TRUE(download_path(Action::download_patches, game).empty());
    EXPECT_FALSE(service_ready(R"({"ok":true,"version":"0.18.1","httpPort":9999})"));
    EXPECT_TRUE(service_ready(
        R"({"ok":true,"version":"0.18.1","httpPort":9999,"cheatSource":"local","cheats":{}})"));
    EXPECT_TRUE(download_started(R"({"ok":true,"state":"running"})"));
}

TEST(CheatRunner, KeepsLiveStateSeparateFromSavedAutoload)
{
    using namespace orion::cheatrunner;
    constexpr auto id = "PPSA01234";
    constexpr auto on = R"({"ok":true,"titleId":"PPSA01234","mods":[{"state":"on"}]})";
    constexpr auto autoload = R"({"ok":true,"titleId":"PPSA01234","mods":["Infinite health"]})";
    constexpr auto off = R"({"ok":true,"titleId":"PPSA01234","mods":[]})";
    constexpr auto patch =
        R"({"ok":true,"titleId":"PPSA01234","gameRunning":true,"entries":[{"applied":true}]})";
    EXPECT_EQ(mod_state(on, autoload, id, false, true), ModState::enabled);
    EXPECT_EQ(mod_state(on, autoload, id, false, false), ModState::autoload);
    EXPECT_EQ(mod_state(on, off, id, false, false), ModState::disabled);
    EXPECT_EQ(mod_state(on, autoload, "PPSA01235", false, true), ModState::unknown);
    EXPECT_EQ(mod_state(patch, "", id, true, true), ModState::enabled);
    EXPECT_EQ(mod_state(patch, "", id, true, false), ModState::unknown);
}

TEST(CheatRunner, OnlyBuildsNativeActionsForVerifiedCompatibleLiveEntries)
{
    using namespace orion::cheatrunner;
    const auto cheats = read_entries(
        R"({"ok":true,"titleId":"PPSA01234","versionMatch":true,"mods":[{"index":0,"name":"Health","state":"off","canEnable":true},{"index":1,"name":"Unsafe","state":"crash_suspect","canEnable":true}]})",
        "PPSA01234", false, true);
    ASSERT_EQ(cheats.size(), 2u);
    EXPECT_EQ(entry_path("PPSA01234", false, cheats[0]),
              "/api/cheats/toggle?titleId=PPSA01234&index=0&on=1");
    EXPECT_TRUE(entry_path("PPSA01234", false, cheats[1]).empty());
    const auto patches = read_entries(
        R"({"ok":true,"titleId":"PPSA01234","gameRunning":true,"entries":[{"entryId":"entry-a","name":"Example","versionStatus":"match","applied":true},{"entryId":"entry-b","name":"Other version","versionStatus":"mismatch"}]})",
        "PPSA01234", true, true);
    ASSERT_EQ(patches.size(), 1u);
    EXPECT_EQ(active_profile(patches, true), R"(["entry-a"])");
}

TEST(CheatRunner, ShowsSavedEntriesAndReadsBackgroundProgress)
{
    using namespace orion::cheatrunner;
    const auto entries = saved_cheats(R"({"mods":[{"name":"Health"}]})", "CUSA01234");
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_FALSE(entries.front().available);
    EXPECT_TRUE(entry_path("CUSA01234", false, entries.front()).empty());
    const auto patches = read_entries(
        R"({"ok":true,"titleId":"CUSA01234","entries":[{"entryId":"example","name":"Patch","versionStatus":"unknown"}]})",
        "CUSA01234", true, false);
    ASSERT_EQ(patches.size(), 1u);
    EXPECT_FALSE(patches.front().available);
    const auto progress = read_download(
        R"({"state":"running","source":"goldhen","pct":34,"downloaded":3,"skipped":2,"unchanged":4,"failed":1})");
    EXPECT_EQ(progress.percent, 34);
    EXPECT_EQ(progress.saved, 3);
    EXPECT_EQ(progress.unchanged, 6);
    EXPECT_EQ(progress.failed, 1);
    EXPECT_EQ(read_download(R"({"state":"running","phase":"archive","pct":0})").percent, -1);
}

TEST(OrionPsp5, SavesOnlyTheSelectedDiscsVerifiedSettings)
{
    const auto root = fresh_dir("orion-psp5-profile");
    const auto system = root + "/memstick/PSP/SYSTEM";
    for (const auto *dir : {"/memstick", "/memstick/PSP", "/memstick/PSP/SYSTEM"})
        ASSERT_TRUE(save::ensure_directory(root + dir));
    const auto global = system + "/ppsspp.ini";
    const auto game = system + "/ULUS12345_ppsspp.ini";
    const auto another = system + "/ULUS54321_ppsspp.ini";
    const std::string global_text = "[Graphics]\nInternalResolution=2\n[Sound]\nEnable=True\n";
    const std::string other_text = "[Graphics]\nInternalResolution=6\n";
    ASSERT_TRUE(save::write_atomic(global, global_text).empty());
    ASSERT_TRUE(save::write_atomic(another, other_text).empty());
    ASSERT_TRUE(save::write_atomic(
                    game, "# Preserve\r\n[Graphics]\r\nUIOnlyFlag=1\r\n[Other]\r\nName=Kept\r\n")
                    .empty());

    orion::GameProfile profile;
    ASSERT_TRUE(profile.open_psp5(root, "ULUS12345", root));
    ASSERT_TRUE(profile.is_psp5());
    EXPECT_EQ(profile.display_value(0), "2×");
    ASSERT_TRUE(profile.change(0, 1));
    ASSERT_TRUE(profile.change(4, 1));
    EXPECT_TRUE(profile.save().empty());
    std::string text;
    ASSERT_TRUE(save::read_file(game, &text));
    EXPECT_EQ(text, "# Preserve\r\n[Graphics]\r\nUIOnlyFlag=1\r\nInternalResolution=3\r\n"
                    "[Other]\r\nName=Kept\r\n[Sound]\r\nEnable=False\r\n");
    ASSERT_TRUE(save::read_file(global, &text));
    EXPECT_EQ(text, global_text);
    ASSERT_TRUE(save::read_file(another, &text));
    EXPECT_EQ(text, other_text);
    EXPECT_FALSE(profile.open_psp5(root, "../escape", root));
}

TEST(OrionVita, SavesAndClearsOverridesWithoutChangingNativeSettings)
{
    const auto root = fresh_dir("limitless-vita-settings") + "/Vita3K";
    const auto overrides = root + "/config/limitless_PCSE01234.ini";
    std::remove(overrides.c_str());
    orion::GameProfile profile;
    EXPECT_FALSE(profile.open_vita3k(root, "../escape"));
    ASSERT_TRUE(profile.open_vita3k(root, "PCSE01234"));
    ASSERT_GT(profile.settings().size(), 20u);
    EXPECT_EQ(profile.settings()[0].value, "@global");
    ASSERT_TRUE(profile.change(0, 1));
    ASSERT_EQ(profile.save(), "");
    std::string text;
    ASSERT_TRUE(save::read_file(overrides, &text));
    EXPECT_EQ(text, "resolution-multiplier=1\n");

    const auto native = root + "/config/config_PCSE01234.xml";
    ASSERT_EQ(save::write_atomic(native, "<config><gpu resolution-multiplier=\"2\"/></config>"), "");
    ASSERT_TRUE(profile.open_vita3k(root, "PCSE01234"));
    EXPECT_EQ(profile.settings()[0].value, "1");
    ASSERT_TRUE(profile.change(0, -1));
    ASSERT_EQ(profile.save(), "");
    ASSERT_TRUE(save::read_file(overrides, &text));
    EXPECT_TRUE(text.empty());
    ASSERT_TRUE(save::read_file(native, &text));
    EXPECT_EQ(text, "<config><gpu resolution-multiplier=\"2\"/></config>");

    const auto keyboard = std::ranges::find_if(
        profile.settings(), [](const auto &setting)
        { return std::string_view(setting.label) == "Keyboard language"; });
    ASSERT_NE(keyboard, profile.settings().end());
    ASSERT_TRUE(profile.change(static_cast<std::size_t>(keyboard - profile.settings().begin()),
                               1));
    ASSERT_EQ(profile.save(), "");
    ASSERT_TRUE(save::read_file(overrides, &text));
    EXPECT_EQ(text, "ime-language=1\n");
}

TEST(OrionEglantine, BundledProfileSavesBeforeFirstLaunch)
{
    const auto root = fresh_dir("orion-eglantine-first-launch") + "/data";
    constexpr auto title = "0400123456789000";
    std::remove((root + "/config/eglantineps5.json").c_str());
    orion::GameProfile profile;
    EXPECT_FALSE(profile.open_eglantine(root, title));
    ASSERT_TRUE(profile.open_eglantine(root, title, true));
    ASSERT_TRUE(profile.change(2, 1));
    ASSERT_TRUE(profile.save().empty());
    ASSERT_TRUE(profile.open_eglantine(root, title, true));
    EXPECT_EQ(profile.settings()[2].value, "false");
}

TEST(OrionEglantine, SavesSettingsForUnlabelledNspAndXciBeforeLaunch)
{
    const auto root = fresh_dir("limitless-eglantine-path-profile") + "/eglantine";
    std::remove((root + "/config/eglantineps5.json").c_str());
    const std::string nsp = "/mnt/usb0/Switch/A game.nsp";
    const std::string xci = "/mnt/usb1/Switch/A game.XCI";
    orion::GameProfile profile;
    ASSERT_TRUE(profile.open_eglantine(root, "", true, nsp));
    ASSERT_TRUE(profile.change(2, 1));
    ASSERT_EQ(profile.save(), "");
    ASSERT_TRUE(profile.open_eglantine(root, "0100000000010000", true, nsp));
    EXPECT_EQ(profile.settings()[2].value, "false");
    ASSERT_TRUE(profile.open_eglantine(root, "", true, xci));
    EXPECT_EQ(profile.settings()[2].value, "@global");
    ASSERT_TRUE(profile.change(2, 1));
    ASSERT_TRUE(profile.change(2, 1));
    ASSERT_EQ(profile.save(), "");
    ASSERT_TRUE(profile.open_eglantine(root, "", true, xci));
    EXPECT_EQ(profile.settings()[2].value, "true");
    EXPECT_FALSE(profile.open_eglantine(root, "", false, xci));
    EXPECT_FALSE(profile.open_eglantine(root, "", true, "/mnt/usb0/other.zip"));
}

TEST(OrionEglantine, KeepsFirstLaunchSettingsInTheSelectedPlayerProfile)
{
    const auto root = fresh_dir("limitless-eglantine-active-profile");
    ASSERT_TRUE(save::ensure_directory(root + "/config"));
    const auto file = root + "/config/eglantineps5.json";
    const std::string rom = "/mnt/usb0/Switch/Unlabelled.xci";
    constexpr auto owner = "22222222222222222222222222222222";
    ASSERT_EQ(save::write_atomic(file,
        R"({"profiles":{"first":"11111111111111111111111111111111","current":"22222222222222222222222222222222"},"games":{"0100000000010000":{"performance":{"fast_gpu":true}}},"profile_settings":{"22222222222222222222222222222222":{"audio":{"volume":65}}}})"), "");
    orion::GameProfile profile;
    ASSERT_TRUE(profile.open_eglantine(root, "", true, rom));
    ASSERT_TRUE(profile.change(2, 1));
    ASSERT_EQ(profile.save(), "");
    std::string contents;
    ASSERT_TRUE(save::read_file(file, &contents));
    json::Value doc;
    ASSERT_TRUE(json::parse(contents, &doc));
    EXPECT_EQ(doc["games"]["0100000000010000"]["performance"]["fast_gpu"].source(contents), "true");
    const auto &active = doc["profile_settings"][owner];
    EXPECT_EQ(active["audio"]["volume"].source(contents), "65");
    EXPECT_EQ(active["games"]["file:" + rom]["performance"]["fast_gpu"].source(contents), "false");
    EXPECT_FALSE(doc["games"]["file:" + rom].is_object());
    ASSERT_TRUE(profile.open_eglantine(root, "", true, rom));
    EXPECT_EQ(profile.settings()[2].value, "false");
}

TEST(OrionEglantine, SavesRootAndNestedOverridesForTheSelectedTitle)
{
    const auto root = fresh_dir("orion-eglantine-profile");
    ASSERT_TRUE(save::ensure_directory(root + "/config"));
    const auto path = root + "/config/eglantineps5.json";
    ASSERT_TRUE(
        save::write_atomic(
            path,
            R"({"big":18446744073709551615,"performance":{"fast_gpu":true},"games":{"0100000000010000":{"video":{"renderer":"unknown"},"performance":{"other":24}},"0100000000020000":{"performance":{"fast_gpu":true}}}})")
            .empty());
    const auto title = orion::GameProfile::eglantine_title_id("/data/Game [0100000000010000].nsp");
    EXPECT_EQ(title, "0100000000010000");
    EXPECT_TRUE(
        orion::GameProfile::eglantine_title_id("Game [0100000000010000][0100000000020000].nsp")
            .empty());
    orion::GameProfile profile;
    ASSERT_TRUE(profile.open_eglantine(root, title));
    EXPECT_EQ(profile.settings()[2].value, "@global");
    ASSERT_TRUE(profile.change(2, 1));
    const auto renderer =
        std::find_if(profile.settings().begin(), profile.settings().end(), [](const auto &setting)
                     { return std::string_view(setting.label) == "Renderer"; });
    ASSERT_NE(renderer, profile.settings().end());
    const auto renderer_index = renderer - profile.settings().begin();
    ASSERT_TRUE(profile.change(renderer_index, 1));
    EXPECT_TRUE(profile.save().empty());
    std::string text;
    ASSERT_TRUE(save::read_file(path, &text));
    EXPECT_NE(text.find(R"("renderer":"opengl")"), std::string::npos);
    EXPECT_NE(text.find(R"("big":18446744073709551615)"), std::string::npos);
    EXPECT_NE(text.find(R"("performance":{"other":24,"fast_gpu":false})"), std::string::npos);
    EXPECT_NE(text.find(R"("0100000000020000":{"performance":{"fast_gpu":true}})"),
              std::string::npos);
    EXPECT_TRUE(profile.use_emulator_defaults().empty());
    ASSERT_TRUE(save::read_file(path, &text));
    EXPECT_NE(text.find(R"("video":{"renderer":"unknown"},"performance":{"other":24})"),
              std::string::npos);
}

TEST(OrionEcam, FindsTheExactCachedGameAndPreservesOtherSettings)
{
    const auto root = fresh_dir("orion-ecam-profile");
    ASSERT_TRUE(save::write_atomic(
                    root + "/library.json",
                    R"({"3ds":[{"path":"/app0/roms/Game.3ds","titleId":"000400000012AB00"}]})")
                    .empty());
    const auto path = root + "/ps5cemu.json";
    ASSERT_TRUE(
        save::write_atomic(
            path,
            R"({"games":{"3ds:000400000012ab00":{"layout":2},"wiiu:0005000010123400":{"volume":73}}})")
            .empty());
    orion::GameProfile profile;
    EXPECT_FALSE(profile.open_ecam(root, "/app", "/app/roms/Other.3ds", "Nintendo - Nintendo 3DS"));
    ASSERT_TRUE(profile.open_ecam(root, "/app", "/app/roms/Game.3ds", "Nintendo - Nintendo 3DS"));
    ASSERT_TRUE(profile.change(0, 1));
    EXPECT_TRUE(profile.save().empty());
    std::string text;
    ASSERT_TRUE(save::read_file(path, &text));
    EXPECT_NE(text.find(R"("3ds:000400000012ab00":{"layout":2,"resolution":1})"),
              std::string::npos);
    EXPECT_NE(text.find(R"("wiiu:0005000010123400":{"volume":73})"), std::string::npos);
}

TEST(OrionEcam, SavesDsOverridesUsingTheRomHeaderBeforeScanning)
{
    const auto root = fresh_dir("orion-playtendoh-ds-profile");
    const auto rom = root + "/Game.nds";
    std::string header(0x220, '\0');
    header.replace(0x0c, 4, "ABCD");
    header[0x21] = 2; // ARM9 data at 0x200
    header[0x2c] = 1;
    header[0x15e] = 0x34;
    header[0x15f] = 0x12;
    ASSERT_TRUE(save::write_atomic(rom, header).empty());
    ASSERT_TRUE(save::write_atomic(root + "/ps5cemu.json",
                                   R"({"games":{"wiiu:0005000010123400":{"volume":73}}})")
                    .empty());

    orion::GameProfile profile;
    ASSERT_TRUE(profile.open_ecam(root, "/app0/playtendoh", rom, "Nintendo - Nintendo DS"));
    EXPECT_EQ(profile.engine(), orion::ProfileEngine::ecam_ds);
    ASSERT_TRUE(profile.change(0, 1));
    EXPECT_TRUE(profile.save().empty());
    std::string text;
    ASSERT_TRUE(save::read_file(root + "/ps5cemu.json", &text));
    EXPECT_NE(text.find(R"("ds:d500123444434241":{"dsFilter":0})"), std::string::npos);
    EXPECT_NE(text.find(R"("wiiu:0005000010123400":{"volume":73})"), std::string::npos);
}

TEST(OrionPs5X360, WritesOnlySelectedGameOverridesAndKeepsUnknownKeys)
{
    const auto root = fresh_dir("orion-ps5x360-profile");
    ASSERT_TRUE(save::ensure_directory(root + "/game-settings"));
    ASSERT_TRUE(save::write_atomic(root + "/settings.txt", "image_filter=0\n").empty());
    const auto selected = root + "/game-settings/545407F2.txt";
    ASSERT_TRUE(save::write_atomic(selected, "# preserve\nunknown=72\n").empty());
    orion::GameProfile profile;
    ASSERT_TRUE(profile.open_ps5x360(root, "545407F2"));
    ASSERT_TRUE(profile.change(0, 1));
    ASSERT_TRUE(profile.change(0, 1));
    ASSERT_TRUE(profile.save().empty());
    std::string text;
    ASSERT_TRUE(save::read_file(selected, &text));
    EXPECT_EQ(text, "# preserve\nunknown=72\nimage_filter=1\n");
    EXPECT_TRUE(profile.use_emulator_defaults().empty());
    ASSERT_TRUE(save::read_file(selected, &text));
    EXPECT_EQ(text, "# preserve\nunknown=72\n");
}

TEST(OrionPs5X360, OpensAllControlsOfflineAndAppliesPendingValuesWhenAvailable)
{
    const auto state = fresh_dir("orion-ps5x360-pending");
    const auto data = state + "/native";
    const std::string id = "545407F2";
    ASSERT_TRUE(save::remove_tree(data));
    std::remove((state + "/pending-ps5x360/" + id + ".txt").c_str());
    orion::GameProfile profile;
    ASSERT_TRUE(profile.open_ps5x360(data, id, state));
    EXPECT_TRUE(profile.settings_pending());
    EXPECT_EQ(profile.settings().size(), 34u);
    ASSERT_TRUE(profile.change(0, 1));
    ASSERT_TRUE(profile.change(0, 1));
    EXPECT_TRUE(profile.save().empty());
    EXPECT_FALSE(orion::GameProfile::apply_pending_ps5x360(data, id, state));
    ASSERT_TRUE(save::ensure_directory(data));
    ASSERT_TRUE(save::write_atomic(data + "/settings.txt", "image_filter=0\n").empty());
    ASSERT_TRUE(orion::GameProfile::apply_pending_ps5x360(data, id, state));
    EXPECT_TRUE(orion::GameProfile::apply_pending_ps5x360(data, id, state));
    ASSERT_TRUE(profile.open_ps5x360(data, id, state));
    EXPECT_FALSE(profile.settings_pending());
    EXPECT_EQ(profile.settings()[0].value, "1");
}

TEST(OrionPorpoise, UsesSelectedStorageAndPreservesUnrelatedSettings)
{
    const auto root = fresh_dir("orion-porpoise-profiles");
    const auto data = root + "/data";
    const auto moved = root + "/moved";
    ASSERT_TRUE(save::ensure_directory(data));
    ASSERT_TRUE(save::ensure_directory(moved));
    ASSERT_TRUE(save::ensure_directory(moved + "/game-settings"));
    ASSERT_TRUE(save::write_atomic(data + "/location.txt", moved + "\n").empty());
    const std::string global = "resolution = 2\nvolume = 5\n";
    ASSERT_TRUE(save::write_atomic(moved + "/settings.ini", global).empty());
    const auto selected = moved + "/game-settings/GM8E01.ini";
    const auto other = moved + "/game-settings/GM8P01.ini";
    ASSERT_TRUE(save::write_atomic(selected, "# Kept\ndolphin.Video_Hacks.EFBAccessEnable = True\n")
                    .empty());
    ASSERT_TRUE(save::write_atomic(other, "resolution=6\n").empty());
    EXPECT_EQ(orion::GameProfile::porpoise_data(data, root), moved);
    orion::GameProfile profile;
    ASSERT_TRUE(profile.open_porpoise(moved, "GM8E01", root));
    EXPECT_EQ(profile.display_value(0), "2×");
    ASSERT_TRUE(profile.change(0, 1));
    ASSERT_TRUE(profile.save().empty());
    std::string content;
    ASSERT_TRUE(save::read_file(selected, &content));
    EXPECT_EQ(content, "# Kept\ndolphin.Video_Hacks.EFBAccessEnable = True\nresolution=3\n");
    ASSERT_TRUE(save::read_file(other, &content));
    EXPECT_EQ(content, "resolution=6\n");
    ASSERT_TRUE(save::read_file(moved + "/settings.ini", &content));
    EXPECT_EQ(content, global);
    EXPECT_EQ(profile.copy_sources(), std::vector<std::string>{"GM8P01.ini"});
    EXPECT_FALSE(profile.copy_from("../settings.ini").empty());
    ASSERT_TRUE(profile.copy_from("GM8P01.ini").empty());
    EXPECT_EQ(profile.display_value(0), "6×");
    ASSERT_TRUE(save::read_file(selected, &content));
    EXPECT_TRUE(content.ends_with("resolution=3\n"));
    EXPECT_FALSE(profile.open_porpoise(moved, "../bad", root));
}

TEST(OrionSwanStation, SelectsTheActiveProfileAndRejectsStaleDiscIdentity)
{
    const auto root = fresh_dir("orion-swan-profiles");
    ASSERT_TRUE(save::ensure_directory(root + "/cache"));
    ASSERT_TRUE(save::ensure_directory(root + "/profiles"));
    const auto user = root + "/profiles/Player Two";
    ASSERT_TRUE(save::ensure_directory(user));
    ASSERT_TRUE(save::ensure_directory(user + "/game-settings"));
    ASSERT_TRUE(save::write_atomic(user + "/game-settings/SLUS-01234.ini", "# Own\n").empty());
    ASSERT_TRUE(save::write_atomic(root + "/profile.txt", "Player Two\n").empty());
    ASSERT_TRUE(save::write_atomic(root + "/profiles.txt", "Player Two\n").empty());
    ASSERT_TRUE(save::write_atomic(user + "/SwanStationPS5.ini", "internal_scale=2\n").empty());
    const auto game = root + "/disc.chd";
    ASSERT_TRUE(save::write_atomic(game, "disc").empty());
    const auto cache = root + "/cache/serials.tsv";
    struct stat info
    {
    };
    ASSERT_EQ(::stat(game.c_str(), &info), 0);
    const auto record = [&](const std::string &size)
    { return game + "\t" + size + "\t" + std::to_string(info.st_mtime) + "\tSLUS-01234\n"; };
    ASSERT_TRUE(save::write_atomic(cache, record("5")).empty());
    EXPECT_TRUE(orion::GameProfile::swanstation_disc(root, game, "").empty());
    ASSERT_TRUE(save::write_atomic(cache, record("4")).empty());
    EXPECT_EQ(orion::GameProfile::swanstation_disc(root, game, ""), "SLUS-01234");
    EXPECT_EQ(orion::GameProfile::swanstation_user(root), user);
    orion::GameProfile profile;
    ASSERT_TRUE(profile.open_swanstation(user, "SLUS-01234", root));
    const auto change = [&](std::string_view label, int direction)
    {
        const auto &rows = profile.settings();
        const auto row = std::find_if(rows.begin(), rows.end(),
                                      [&](const auto &entry) { return entry.label == label; });
        return row != rows.end() && profile.change(row - rows.begin(), direction);
    };
    ASSERT_TRUE(change("Internal resolution", 1));
    ASSERT_TRUE(profile.save().empty());
    std::string content;
    ASSERT_TRUE(save::read_file(user + "/game-settings/SLUS-01234.ini", &content));
    EXPECT_EQ(content, "# Own\ninternal_scale=3\n");
    ASSERT_TRUE(save::read_file(user + "/SwanStationPS5.ini", &content));
    EXPECT_EQ(content, "internal_scale=2\n");
    const auto global = user + "/SwanStationPS5.ini";
    const auto account = user + "/retroachievements.ini";
    const auto game_profile = user + "/game-settings/SLUS-04321.ini";
    std::remove(game_profile.c_str());
    ASSERT_TRUE(save::write_atomic(global, "internal_scale=2\nswanstation_Display_AspectRatio=16:9\n").empty());
    ASSERT_TRUE(save::write_atomic(account, "user=PlayerTwo\ntoken=test-token\nhardcore=0\n").empty());
    ASSERT_TRUE(profile.open_swanstation(user, "SLUS-04321", root));
    ASSERT_TRUE(change("Shader", 1));
    ASSERT_TRUE(change("Load HD textures", 1));
    ASSERT_TRUE(change("Cross", 1));
    ASSERT_TRUE(change("Video output", 1));
    ASSERT_TRUE(change("Hardcore mode", 1));
    ASSERT_TRUE(profile.save().empty());
    ASSERT_TRUE(save::read_file(game_profile, &content));
    EXPECT_NE(content.find("shader=1\n"), std::string::npos);
    EXPECT_NE(content.find("button_map=1,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15\n"), std::string::npos);
    EXPECT_NE(content.find("swanstation_Display_AspectRatio=16:9\n"), std::string::npos);
    EXPECT_NE(content.find("swanstation_TextureReplacements_EnableVRAMWriteReplacements=true\n"),
              std::string::npos);
    EXPECT_NE(content.find("swanstation_TextureReplacements_PreloadTextures=true\n"),
              std::string::npos);
    EXPECT_EQ(content.find("video_out"), std::string::npos);
    ASSERT_TRUE(save::read_file(global, &content));
    EXPECT_NE(content.find("video_out=1\n"), std::string::npos);
    ASSERT_TRUE(save::read_file(account, &content));
    EXPECT_EQ(content, "user=PlayerTwo\ntoken=test-token\nhardcore=1\n");
    ASSERT_EQ(::stat(account.c_str(), &info), 0);
    EXPECT_EQ(info.st_mode & 0777, 0600u);
    ASSERT_TRUE(profile.open_swanstation(user, "", root));
    ASSERT_TRUE(change("Interface volume", 1));
    ASSERT_TRUE(change("Cross", -1));
    ASSERT_TRUE(profile.save().empty());
    ASSERT_TRUE(save::read_file(global, &content));
    EXPECT_NE(content.find("ui_volume=2\n"), std::string::npos);
    EXPECT_NE(content.find("button_map=-1,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15\n"), std::string::npos);
}

TEST(OrionRetroProfiles, CreatesAndReloadsProfilesBeforeAnyRuntimeHasStarted)
{
    using orion::ProfileEngine;
    auto root = ::testing::TempDir() + "limitless-retro-profile-create-XXXXXX";
    ASSERT_NE(::mkdtemp(root.data()), nullptr);
    const std::pair<ProfileEngine, const char *> profiles[] = {
        {ProfileEngine::snes9x, "game-settings"}, {ProfileEngine::beetlepce, "game-settings"},
        {ProfileEngine::fbneo, "game-settings"}, {ProfileEngine::psgopher, "config/games"},
        {ProfileEngine::ymirstation, "game-settings"}, {ProfileEngine::stella, "game-settings"},
        {ProfileEngine::arcadeps5, "limitless-profiles"}, {ProfileEngine::gbax, "game-settings"},
        {ProfileEngine::gbcx, "game-settings"}, {ProfileEngine::ruffle, "game-settings"},
        {ProfileEngine::capymobile, "game-settings"}, {ProfileEngine::supermodel, "game-settings"},
        {ProfileEngine::fceuxs5, "game-settings"}, {ProfileEngine::furry5zx, "game-settings"},
    };
    const std::string rom = "/roms/Demo";
    for (const auto &[engine, subdir] : profiles)
    {
        SCOPED_TRACE(static_cast<int>(engine));
        const auto data = root + "/" + std::to_string(static_cast<int>(engine));
        orion::GameProfile profile;
        ASSERT_TRUE(profile.open_retro_ini(engine, rom, data, root));
        ASSERT_FALSE(profile.settings().empty());
        ASSERT_TRUE(profile.change(0, 1));
        const auto value = profile.display_value(0);
        const bool has_state_slot = engine == ProfileEngine::snes9x ||
                                    engine == ProfileEngine::beetlepce ||
                                    engine == ProfileEngine::fbneo ||
                                    engine == ProfileEngine::stella ||
                                    engine == ProfileEngine::fceuxs5;
        if (has_state_slot)
        {
            const auto &settings = profile.settings();
            const auto slot = std::find_if(settings.begin(), settings.end(), [](const auto &setting) {
                return setting.category == orion::GameSettingsCategory::saves &&
                       std::string_view(setting.label) == "Save state slot";
            });
            ASSERT_NE(slot, settings.end());
            ASSERT_TRUE(profile.change(slot - settings.begin(), 1));
        }
        EXPECT_EQ(profile.save(), "");
        std::string text;
        EXPECT_TRUE(save::read_file(data + "/" + subdir + "/" + library::rom_id(rom) + ".ini",
                                   &text));
        if (has_state_slot)
            EXPECT_NE(text.find(engine == ProfileEngine::snes9x ? "state_slot=1" : "state_slot=2"),
                      std::string::npos);
        ASSERT_TRUE(profile.open_retro_ini(engine, rom, data, root));
        EXPECT_TRUE(profile.has_custom());
        EXPECT_EQ(profile.display_value(0), value);
        ASSERT_TRUE(profile.export_config().empty());
        ASSERT_TRUE(profile.use_emulator_defaults().empty());
        ASSERT_TRUE(profile.import_values().empty());
        ASSERT_TRUE(profile.save().empty());
        EXPECT_EQ(profile.display_value(0), value);
    }
}

TEST(OrionRetroProfiles, HandheldProfilesInheritTheStandaloneGameConfiguration)
{
    auto data = ::testing::TempDir() + "limitless-handheld-profile-inheritance-XXXXXX";
    ASSERT_NE(::mkdtemp(data.data()), nullptr);
    ASSERT_TRUE(save::ensure_directory(data + "/settings"));
    ASSERT_TRUE(save::write_atomic(data + "/gs.ini", "GBA/Resolution=1080p\nGBA/VSync=false\n").empty());
    ASSERT_TRUE(save::write_atomic(data + "/settings/Demo.ini", "GBA/Resolution=4K\n").empty());
    orion::GameProfile profile;
    const std::string rom = "/data/games/Demo.gba";
    ASSERT_TRUE(profile.open_retro_ini(orion::ProfileEngine::gbax, rom, data));
    EXPECT_EQ(profile.display_value(0), "4K");
    ASSERT_TRUE(profile.change(0, -1));
    ASSERT_TRUE(profile.save().empty());
    ASSERT_TRUE(profile.open_retro_ini(orion::ProfileEngine::gbax, rom, data));
    EXPECT_EQ(profile.display_value(0), "1080p");
    ASSERT_TRUE(profile.use_emulator_defaults().empty());
    EXPECT_EQ(profile.display_value(0), "4K");
}

TEST(OrionRetroProfiles, SpectrumReadsLegacyGlobalSettings)
{
    auto data = ::testing::TempDir() + "limitless-spectrum-profile-inheritance-XXXXXX";
    ASSERT_NE(::mkdtemp(data.data()), nullptr);
    ASSERT_TRUE(save::ensure_directory(data + "/config"));
    ASSERT_TRUE(save::write_atomic(data + "/config/settings.txt", "picture 2\njoystick=1\n").empty());
    orion::GameProfile profile;
    ASSERT_TRUE(profile.open_retro_ini(orion::ProfileEngine::furry5zx, "/roms/Demo.tap", data));
    EXPECT_EQ(profile.display_value(0), "Smooth");
}

TEST(OrionRetroProfiles, JavaProfilesKeepExistingPhoneSettings)
{
    auto data = ::testing::TempDir() + "limitless-java-profile-inheritance-XXXXXX";
    ASSERT_NE(::mkdtemp(data.data()), nullptr);
    ASSERT_TRUE(save::ensure_directory(data + "/saves"));
    ASSERT_TRUE(save::write_atomic(data + "/saves/Demo.jar.set",
                                   "screen=360x640\npicture=full\nspeed=turbo\n").empty());
    const std::string rom = "/data/j2me/Demo.jar";
    orion::GameProfile profile;
    ASSERT_TRUE(profile.open_retro_ini(orion::ProfileEngine::capymobile, rom, data));
    EXPECT_EQ(profile.display_value(0), "360×640");
    EXPECT_EQ(profile.display_value(1), "Full height");
    ASSERT_TRUE(profile.change(2, -1));
    ASSERT_TRUE(profile.save().empty());
    ASSERT_TRUE(profile.open_retro_ini(orion::ProfileEngine::capymobile, rom, data));
    EXPECT_EQ(profile.display_value(0), "360×640");
    EXPECT_EQ(profile.display_value(1), "Full height");
    EXPECT_EQ(profile.display_value(2), "Phone");
}

TEST(OrionGenesis, BundledProfilesSeparateIdenticallyNamedRoms)
{
    auto root = ::testing::TempDir() + "limitless-genesis-by-rom-XXXXXX";
    ASSERT_NE(::mkdtemp(root.data()), nullptr);
    ASSERT_TRUE(save::ensure_directory(root + "/games"));
    ASSERT_TRUE(save::ensure_directory(root + "/games/MegaDrive"));
    const auto native = root + "/games/MegaDrive/Demo.ini";
    ASSERT_TRUE(save::write_atomic(native, "scale=1\n").empty());
    const std::string first = "/data/roms/Demo.md";
    const std::string second = "/mnt/usb0/roms/Demo.md";
    orion::GameProfile profile;
    ASSERT_TRUE(profile.open_genesis(root, "Sega - Mega Drive - Genesis", first, root, true));
    EXPECT_EQ(profile.display_value(0), "Integer");
    ASSERT_TRUE(profile.change(0, 1));
    ASSERT_TRUE(profile.save().empty());
    ASSERT_TRUE(profile.open_genesis(root, "Sega - Mega Drive - Genesis", second, root, true));
    EXPECT_EQ(profile.display_value(0), "Integer");
    ASSERT_TRUE(profile.open_genesis(root, "Sega - Mega Drive - Genesis", first, root, true));
    EXPECT_EQ(profile.display_value(0), "Stretch");
    std::string original;
    ASSERT_TRUE(save::read_file(native, &original));
    EXPECT_EQ(original, "scale=1\n");
}

TEST(OrionGenesis, SavesUnderTheEmulatorsRomKeyAndKeepsGlobalSettings)
{
    auto root = ::testing::TempDir() + "orion-genesis-profiles-XXXXXX";
    ASSERT_NE(::mkdtemp(root.data()), nullptr);
    const std::string system = "Sega - Mega Drive - Genesis";
    const std::string global = "scale=1\nvolume=67\nrewind=1\n";
    ASSERT_TRUE(save::write_atomic(root + "/genplus-ps5.ini", global).empty());
    EXPECT_EQ(orion::GameProfile::genesis_profile_key(system, "/roms/Orbit (Europe).md"),
              "MegaDrive/Orbit (Europe)");
    EXPECT_NE(orion::GameProfile::genesis_profile_key("Sega - Game Gear", "/roms/Orbit.gg"),
              "MegaDrive/Orbit");
    orion::GameProfile profile;
    ASSERT_TRUE(profile.open_genesis(root, system, "/roms/Orbit (Europe).md", root));
    EXPECT_EQ(profile.display_value(0), "Integer");
    EXPECT_EQ(profile.display_value(6), "67%");
    ASSERT_TRUE(profile.change(0, 1));
    ASSERT_TRUE(profile.save().empty());
    std::string text;
    ASSERT_TRUE(save::read_file(root + "/games/MegaDrive/Orbit (Europe).ini", &text));
    EXPECT_EQ(text, "scale=2\n");
    ASSERT_TRUE(save::read_file(root + "/genplus-ps5.ini", &text));
    EXPECT_EQ(text, global);
    ASSERT_TRUE(profile.open_genesis(root, system, "/roms/Second.md", root));
    EXPECT_EQ(profile.display_value(0), "Integer");
    ASSERT_TRUE(profile.change(6, 1));
    EXPECT_EQ(profile.display_value(6), "70%");
    ASSERT_TRUE(profile.open_genesis(root, system, "/roms/Second.md", root));
    ASSERT_TRUE(profile.change(6, -1));
    EXPECT_EQ(profile.display_value(6), "60%");
}

TEST(OrionFlycast, SavesAndClearsOnlyTheSelectedGameOverrides)
{
    const auto root = fresh_dir("orion-flycast-profile");
    const std::string game = "/data/psflycast/games/Harbor.chd";
    const auto config = root + "/emu.cfg";
    ASSERT_TRUE(save::ensure_directory(root + "/data"));
    ASSERT_TRUE(save::write_atomic(root + "/data/game-ids.txt", game + "\tT1234\n").empty());
    ASSERT_TRUE(save::write_atomic(config, "[config]\nrend.Resolution=480\n[T1234]\nother=1\n["
                                           "T2222]\nconfig.rend.Resolution=1440\n")
                    .empty());
    orion::GameProfile profile;
    ASSERT_TRUE(profile.open_psflycast(root, game));
    ASSERT_TRUE(profile.change(0, 1));
    ASSERT_TRUE(profile.change(0, 1));
    ASSERT_TRUE(profile.save().empty());
    std::string result;
    ASSERT_TRUE(save::read_file(config, &result));
    EXPECT_NE(result.find("[T1234]\nother=1\nconfig.rend.Resolution=960"), std::string::npos);
    ASSERT_TRUE(profile.use_emulator_defaults().empty());
    ASSERT_TRUE(save::read_file(config, &result));
    EXPECT_EQ(
        result,
        "[config]\nrend.Resolution=480\n[T1234]\nother=1\n[T2222]\nconfig.rend.Resolution=1440\n");
}

TEST(OrionXps, BundledProfilesOpenBeforeFirstEmulatorLaunch)
{
    const auto root = fresh_dir("orion-xps-first-launch");
    orion::GameProfile profile;
    EXPECT_FALSE(profile.open_xpsemu(root, "4D530001", root));
    ASSERT_TRUE(profile.open_xpsemu(root, "4D530001", root, true));
    EXPECT_EQ(profile.display_value(0), "Emulator default");
}

TEST(OrionXps, RemovesAnOverrideWithoutChangingUnrelatedOptions)
{
    const auto root = fresh_dir("orion-xps-profiles");
    const auto path = root + "/game-settings/4D530001.txt";
    const std::string global = "scale=2\n";
    ASSERT_TRUE(save::write_atomic(root + "/settings.txt", global).empty());
    ASSERT_TRUE(save::ensure_directory(root + "/game-settings"));
    const std::string previous = "resolution=3\nbutton_mapping=custom\nnew_option=1\n";
    ASSERT_TRUE(save::write_atomic(path, previous).empty());
    orion::GameProfile profile;
    EXPECT_FALSE(profile.open_xpsemu(root, "BADKEY!!", root));
    ASSERT_TRUE(profile.open_xpsemu(root, "4D530001", root));
    EXPECT_EQ(profile.display_value(0), "3×");
    profile.reset_category(orion::GameSettingsCategory::graphics);
    ASSERT_TRUE(profile.save().empty());
    std::string text;
    ASSERT_TRUE(save::read_file(path, &text));
    EXPECT_EQ(text, "button_mapping=custom\nnew_option=1\n");
    EXPECT_EQ(profile.display_value(0), "Emulator default");
    ASSERT_TRUE(save::read_file(path + ".orion.bak", &text));
    EXPECT_EQ(text, previous);
    ASSERT_TRUE(save::read_file(root + "/settings.txt", &text));
    EXPECT_EQ(text, global);
}

TEST(OrionPs5sx2, CreatesRawCardsAndSavesSelectedPnachGroups)
{
    const auto root = fresh_dir("orion-ps2-cards-and-groups");
    ASSERT_TRUE(save::ensure_directory(root + "/settings"));
    ASSERT_TRUE(save::ensure_directory(root + "/memcards"));
    std::remove((root + "/memcards/Limitless Card 1.ps2").c_str());
    const auto profile_file = root + "/settings/Harbor.ini";
    ASSERT_TRUE(save::write_atomic(profile_file, "Patches/Enable=Keep\n").empty());
    orion::GameProfile profile;
    ASSERT_TRUE(profile.open_ps5sx2(root, "/games/Harbor.chd", root));
    EXPECT_TRUE(profile.create_memory_card().starts_with("Created Limitless Card 1.ps2"));
    std::string bytes;
    ASSERT_TRUE(save::read_file(root + "/memcards/Limitless Card 1.ps2", &bytes, 9u << 20));
    EXPECT_EQ(bytes.size(), 528u * 16384u);
    EXPECT_EQ(bytes.find_first_not_of(static_cast<char>(0xff)), std::string::npos);
    profile.toggle_mod(false, "Widescreen");
    profile.toggle_mod(true, "Health");
    ASSERT_TRUE(profile.save().empty());
    ASSERT_TRUE(save::read_file(profile_file, &bytes));
    EXPECT_TRUE(bytes.find("Patches/Enable=Keep") != std::string::npos);
    EXPECT_TRUE(bytes.find("Patches/Enable=Widescreen") != std::string::npos);
    EXPECT_TRUE(bytes.find("Cheats/Enable=Health") != std::string::npos);
    EXPECT_TRUE(bytes.find("EmuCore/EnableCheats=true") != std::string::npos);
    profile.toggle_mod(false, "Widescreen");
    EXPECT_TRUE(profile.save().empty());
    EXPECT_FALSE(profile.mod_enabled(false, "Widescreen"));
    EXPECT_TRUE(profile.mod_enabled(false, "Keep"));
}

TEST(OrionDescriptions, AcceptsGeminiCandidateText)
{
    using namespace orion::game_description;
    json::Value request;
    ASSERT_TRUE(json::parse(gemini_request("Harbor", "PlayStation 2"), &request));
    const auto reply = gemini_result(
        R"({"candidates":[{"content":{"parts":[{"text":"A nautical adventure."}]}}]})");
    EXPECT_EQ(reply.text, "A nautical adventure.");
    EXPECT_EQ(reply.page, "gemini");
    EXPECT_TRUE(gemini_result("{}").text.empty());
}

TEST(OrionPs5sx2, FindsInstalledContentByDisc)
{
    const auto root = fresh_dir("orion-ps5sx2-content");
    for (const auto *dir : {"/patches", "/cheats", "/textures", "/textures/SLUS-20312"})
        ASSERT_TRUE(save::ensure_directory(root + dir));
    ASSERT_TRUE(save::write_atomic(root + "/patches/SLUS-20312_AB123456.pnach",
                                   "\xef\xbb\xbf[Fix #1] // revision-specific fix\r\npatch=1,EE,00100000,word,00000000\r\n").empty());
    ASSERT_TRUE(save::write_atomic(root + "/patches/SLUS-99999_FFFFFFFF.pnach", "b").empty());
    ASSERT_TRUE(save::write_atomic(root + "/cheats/AB123456.pnach", "c").empty());
    ASSERT_TRUE(save::write_atomic(root + "/textures/SLUS-20312/replacements.pak", "d").empty());
    using C = orion::GameSettingsCategory;
    using orion::ps2_content::installed;
    EXPECT_EQ(orion::ps2_content::patch_revision("SLUS-20312", "slus-20312_ab123456.pnach"),
              "AB123456");
    EXPECT_EQ(orion::ps2_content::patch_revision("SLUS-20312", "ab123456.pnach"), "AB123456");
    EXPECT_TRUE(orion::ps2_content::patch_revision("SLUS-20312", "SLUS-20312.pnach").empty());
    EXPECT_EQ(installed(root, "SLUS-20312", "", C::patches),
              std::vector<std::string>{"SLUS-20312_AB123456.pnach"});
    EXPECT_EQ(installed(root, "SLUS-20312", "AB123456", C::cheats),
              std::vector<std::string>{"AB123456.pnach"});
    EXPECT_EQ(orion::ps2_content::groups(root, "SLUS-20312", "AB123456", C::patches,
                                        "SLUS-20312_AB123456.pnach"),
              std::vector<std::string>{"Fix #1"});
    EXPECT_TRUE(orion::ps2_content::groups(root, "SLUS-20312", "FFFFFFFF", C::patches,
                                          "SLUS-20312_AB123456.pnach").empty());
    EXPECT_EQ(installed(root, "SLUS-20312", "", C::textures),
              std::vector<std::string>{"replacements.pak"});
}

TEST(Json, QuotesWhatAWriterNeeds)
{
    EXPECT_EQ(json::quote("plain"), "\"plain\"");
    EXPECT_EQ(json::quote("a\"b\\c\nd\x01"), "\"a\\\"b\\\\c\\nd\\u0001\"");
    json::Value back;
    ASSERT_TRUE(json::parse(json::quote("RPGs \xe2\x98\x85 \"best\""), &back));
    EXPECT_EQ(back.string_or(""), "RPGs \xe2\x98\x85 \"best\"");
}

TEST(OrionPrefs, TabsAndPlacementsRoundTrip)
{
    const std::string dir = fresh_dir("orion-prefs");
    orion::LibraryPrefs prefs = orion::load_prefs(dir);
    EXPECT_TRUE(prefs.tabs.empty());
    EXPECT_EQ(prefs.last_tab, "all");
    EXPECT_TRUE(prefs.reopen_last_tab);
    EXPECT_TRUE(prefs.group_systems); // one Emulators tab unless asked otherwise
    prefs.group_systems = false;
    ASSERT_TRUE(orion::save_prefs(dir, prefs));
    EXPECT_FALSE(orion::load_prefs(dir).group_systems);
    prefs.group_systems = true;

    const std::string rpgs = prefs.add_tab("  RPGs \"2026\"  ").id;
    const std::string kids = prefs.add_tab("").id;
    EXPECT_NE(rpgs, kids);
    EXPECT_EQ(prefs.tab(kids)->name, "New tab");
    EXPECT_TRUE(prefs.place("PPSA01234", rpgs));
    EXPECT_TRUE(prefs.place("CUSA00001", kids));
    EXPECT_FALSE(prefs.place("PPSA01234", "nope"));
    EXPECT_FALSE(prefs.place("not an id", rpgs));
    // Moving a title takes it out of the tab it was in.
    EXPECT_TRUE(prefs.place("CUSA00001", rpgs));
    EXPECT_EQ(prefs.placement("CUSA00001")->id, rpgs);
    prefs.last_tab = "tab:" + rpgs;
    prefs.sort = "recent";
    prefs.moved_leave_shelf = false;
    ASSERT_TRUE(orion::save_prefs(dir, prefs));

    const orion::LibraryPrefs back = orion::load_prefs(dir);
    ASSERT_EQ(back.tabs.size(), 2u);
    EXPECT_EQ(back.tabs[0].name, "RPGs \"2026\"");
    EXPECT_EQ(back.placement("PPSA01234")->id, rpgs);
    EXPECT_EQ(back.placement("CUSA00001")->id, rpgs);
    EXPECT_EQ(back.last_tab, "tab:" + rpgs);
    EXPECT_EQ(back.sort, "recent");
    EXPECT_FALSE(back.moved_leave_shelf);
}

TEST(OrionPrefs, SystemsKeepTheirSwitchAndCore)
{
    const std::string dir = fresh_dir("orion-prefs-systems");
    orion::LibraryPrefs prefs;
    EXPECT_TRUE(prefs.system_enabled("Nintendo - Game Boy Advance")); // on until turned off
    prefs.set_system_enabled("Nintendo - Game Boy Advance", false);
    prefs.set_system_core("Nintendo - Nintendo DS", "desmume_libretro.so");
    ASSERT_TRUE(orion::save_prefs(dir, prefs));
    const orion::LibraryPrefs back = orion::load_prefs(dir);
    EXPECT_FALSE(back.system_enabled("Nintendo - Game Boy Advance"));
    EXPECT_TRUE(back.system_enabled("Nintendo - Nintendo DS"));
    EXPECT_EQ(back.system_core("Nintendo - Nintendo DS"), "desmume_libretro.so");
    EXPECT_EQ(back.system_core("Sega - Saturn"), "");
    // A core is a file name, never a path.
    ASSERT_TRUE(save::write_atomic(dir + "/library.json",
                                   R"({"systems": {"X": {"core": "../../evil.so"}}})")
                    .empty());
    EXPECT_EQ(orion::load_prefs(dir).system_core("X"), "");
}

TEST(OrionPrefs, TabsKeepTheirOwnThemes)
{
    const std::string dir = fresh_dir("orion-prefs-tab-themes");
    orion::LibraryPrefs prefs;
    EXPECT_EQ(prefs.tab_theme("games"), ""); // the main look until chosen
    prefs.set_tab_theme("games", "candy");
    prefs.set_tab_theme("sys:Nintendo - Game Boy Advance", "sunset-nebula");
    prefs.set_tab_theme("games", "paper"); // a second choice replaces the first
    ASSERT_TRUE(orion::save_prefs(dir, prefs));
    orion::LibraryPrefs back = orion::load_prefs(dir);
    EXPECT_EQ(back.tab_theme("games"), "paper");
    EXPECT_EQ(back.tab_theme("sys:Nintendo - Game Boy Advance"), "sunset-nebula");
    EXPECT_EQ(back.tab_theme("all"), "");
    back.set_tab_theme("games", ""); // back to the main look
    EXPECT_EQ(back.tab_theme("games"), "");
    EXPECT_EQ(back.tab_prefs.size(), 1u);
}

TEST(OrionPrefs, EachTabKeepsItsCoversSortAndPlace)
{
    const std::string dir = fresh_dir("orion-prefs-tab-settings");
    orion::LibraryPrefs prefs;
    EXPECT_EQ(prefs.tab_cover("games"), orion::CoverShape::automatic);
    prefs.set_tab_cover("sys:Sony - PlayStation 2", orion::CoverShape::portrait);
    prefs.set_tab_sort("sys:Sony - PlayStation 2", "recent");
    prefs.set_tab_hidden("media", true);
    prefs.set_tab_hidden("all", true); // any tab hides, All too
    prefs.set_tab_name("games", "  My \"Games\"\n ");
    prefs.set_tab_name("emulators", std::string(orion::kMaxTitleName + 1, 'x')); // too long
    ASSERT_TRUE(orion::save_prefs(dir, prefs));
    orion::LibraryPrefs back = orion::load_prefs(dir);
    EXPECT_EQ(back.tab_cover("sys:Sony - PlayStation 2"), orion::CoverShape::portrait);
    EXPECT_EQ(back.tab_sort("sys:Sony - PlayStation 2"), "recent");
    EXPECT_EQ(back.tab_sort("games"), "");
    EXPECT_TRUE(back.tab_hidden("media"));
    EXPECT_TRUE(back.tab_hidden("all"));
    EXPECT_EQ(back.tab_name("games"), "My \"Games\""); // one line, trimmed
    EXPECT_EQ(back.tab_name("emulators"), "");
    EXPECT_EQ(back.tab_name("media"), "");
    // Back to every default: the entry goes.
    back.set_tab_hidden("media", false);
    back.set_tab_hidden("all", false);
    back.set_tab_name("games", "");
    back.set_tab_cover("sys:Sony - PlayStation 2", orion::CoverShape::automatic);
    back.set_tab_sort("sys:Sony - PlayStation 2", "");
    EXPECT_TRUE(back.tab_prefs.empty());

    // A file from before tab_settings: its themes still apply.
    ASSERT_TRUE(
        save::write_atomic(dir + "/library.json", R"({"tab_themes": {"games": "candy"}})").empty());
    EXPECT_EQ(orion::load_prefs(dir).tab_theme("games"), "candy");
}

// The Library's view and a tab's own; a key ORION does not know is no view.
TEST(OrionPrefs, EachTabKeepsItsView)
{
    const std::string dir = fresh_dir("orion-prefs-views");
    orion::LibraryPrefs prefs;
    EXPECT_EQ(prefs.view, "grid");
    prefs.view = "list";
    prefs.set_tab_view("favourites", "cases");
    prefs.set_tab_view("games", "carousel");
    ASSERT_TRUE(orion::save_prefs(dir, prefs));
    orion::LibraryPrefs back = orion::load_prefs(dir);
    EXPECT_EQ(back.view, "list");
    EXPECT_EQ(back.tab_view("favourites"), "cases");
    EXPECT_EQ(back.tab_view("games"), "");
    back.set_tab_view("favourites", "");
    EXPECT_TRUE(back.tab_prefs.empty());
    ASSERT_TRUE(save::write_atomic(dir + "/library.json", R"({"view": "shelf"})").empty());
    EXPECT_EQ(orion::load_prefs(dir).view, "grid");
}

TEST(OrionPrefs, BoxArtLivesWhereThePlayerSays)
{
    const std::string dir = fresh_dir("orion-prefs-art-dir");
    orion::LibraryPrefs prefs;
    EXPECT_EQ(orion::art_folder(prefs, "/data/orion"), "/data/orion/art");
    prefs.art_dir = "/mnt/usb0/ORION/art";
    ASSERT_TRUE(orion::save_prefs(dir, prefs));
    EXPECT_EQ(orion::art_folder(orion::load_prefs(dir), "/data/orion"), "/mnt/usb0/ORION/art");
    EXPECT_TRUE(orion::valid_art_dir("/data/my art"));
    EXPECT_FALSE(orion::valid_art_dir("/system/art"));     // not under /data or /mnt
    EXPECT_FALSE(orion::valid_art_dir("/data/../system")); // no way out
    EXPECT_FALSE(orion::valid_art_dir("/data/art/"));
    EXPECT_FALSE(orion::valid_art_dir("art"));
    // A hand-edited file with a bad folder falls back to ORION's own.
    ASSERT_TRUE(save::write_atomic(dir + "/library.json", R"({"art_dir": "/etc/x"})").empty());
    EXPECT_EQ(orion::load_prefs(dir).art_dir, "");
}

TEST(OrionPrefs, GamesBringOrionBackUnlessToldNot)
{
    const std::string dir = fresh_dir("orion-prefs-return");
    orion::LibraryPrefs prefs;
    EXPECT_TRUE(prefs.return_on_close);
    prefs.return_on_close = false;
    prefs.launcher_lock = true;
    prefs.retroarch_shortcuts = true;
    prefs.soft_patches_disabled = {"rom-0123456789ab"};
    ASSERT_TRUE(orion::save_prefs(dir, prefs));
    const orion::LibraryPrefs back = orion::load_prefs(dir);
    EXPECT_FALSE(back.return_on_close);
    EXPECT_TRUE(back.launcher_lock);
    EXPECT_TRUE(back.retroarch_shortcuts);
    EXPECT_EQ(back.soft_patches_disabled, prefs.soft_patches_disabled);
}

TEST(OrionPrefs, AGameKeepsTheEmulatorChosenForIt)
{
    const std::string dir = fresh_dir("orion-prefs-players");
    orion::LibraryPrefs prefs;
    prefs.set_game_player("rom-0123456789ab", "retroarch:snes9x_libretro.so");
    prefs.set_game_player("rom-00000000000c", "porpoise");
    prefs.set_game_player("not an id", "porpoise"); // refused
    ASSERT_TRUE(orion::save_prefs(dir, prefs));
    orion::LibraryPrefs back = orion::load_prefs(dir);
    EXPECT_EQ(back.game_player("rom-0123456789ab"), "retroarch:snes9x_libretro.so");
    EXPECT_EQ(back.game_player("rom-00000000000c"), "porpoise");
    EXPECT_EQ(back.game_players.size(), 2u);
    // Default again: the entry goes.
    back.set_game_player("rom-00000000000c", "");
    EXPECT_EQ(back.game_player("rom-00000000000c"), "");
    EXPECT_EQ(back.game_players.size(), 1u);
}

TEST(OrionPrefs, TitlesKeepThePlayersNames)
{
    const std::string dir = fresh_dir("orion-prefs-names");
    orion::LibraryPrefs prefs;
    prefs.set_title_name("PPSA90180", "Bay \"Deluxe\"");
    prefs.set_title_name("rom-0123456789ab", "Moon");
    prefs.set_title_name("not an id", "Nope");                                     // refused
    prefs.set_title_name("PPSA90181", std::string(orion::kMaxTitleName + 1, 'x')); // too long
    ASSERT_TRUE(orion::save_prefs(dir, prefs));
    orion::LibraryPrefs back = orion::load_prefs(dir);
    EXPECT_EQ(back.title_name("PPSA90180"), "Bay \"Deluxe\"");
    EXPECT_EQ(back.title_name("rom-0123456789ab"), "Moon");
    EXPECT_EQ(back.title_names.size(), 2u);
    back.set_title_name("PPSA90180", ""); // its own name again
    EXPECT_EQ(back.title_name("PPSA90180"), "");
    EXPECT_EQ(back.title_names.size(), 1u);
}

// The player's labels and their changes to ORION's come back from the file;
// a built-in label put back as it was is not kept, and a label deleted takes
// its titles and the tabs that default to it with it. A title can wear one
// of ORION's labels for another kind (a homebrew app wearing GAME).
TEST(OrionPrefs, LabelsKeepTheirTextColoursAndTitles)
{
    const std::string dir = fresh_dir("orion-prefs-labels");
    orion::LibraryPrefs prefs;
    orion::Label gba;
    gba.id = "gba";
    gba.fill = 0xff7aa8;
    prefs.set_label(gba);
    const std::string coop = prefs.add_label("  CO-OP  ", 0x3fe0c5, 0x08101c).id;
    EXPECT_EQ(coop, "l1");
    prefs.set_title_label("PPSA90180", coop);
    prefs.set_title_label("PPSA90181", "ps5");        // ORION's GAME on another kind
    prefs.set_title_label("PPSA90182", "Not an id!"); // not a label's id: not kept
    prefs.set_tab_label("homebrew", coop);
    prefs.set_tab_label("media", "Not an id!");
    ASSERT_TRUE(orion::save_prefs(dir, prefs));

    orion::LibraryPrefs back = orion::load_prefs(dir);
    ASSERT_NE(back.label("gba"), nullptr);
    EXPECT_EQ(back.label("gba")->fill, 0xff7aa8u);
    EXPECT_EQ(back.label("gba")->ink, orion::kOwnColour);
    EXPECT_TRUE(back.label("gba")->text.empty());
    ASSERT_NE(back.label(coop), nullptr);
    EXPECT_EQ(back.label(coop)->text, "CO-OP");
    EXPECT_TRUE(back.label(coop)->custom);
    EXPECT_EQ(back.label(coop)->ink, 0x08101cu);
    EXPECT_EQ(back.title_label("PPSA90180"), coop);
    EXPECT_EQ(back.title_label("PPSA90181"), "ps5");
    EXPECT_EQ(back.title_labels.size(), 2u);
    EXPECT_EQ(back.tab_label("homebrew"), coop);
    EXPECT_TRUE(back.tab_label("media").empty());

    gba.fill = orion::kOwnColour; // ORION's again: nothing to keep
    back.set_label(gba);
    EXPECT_EQ(back.label("gba"), nullptr);
    EXPECT_FALSE(back.remove_label("gba"));
    EXPECT_TRUE(back.remove_label(coop));
    EXPECT_EQ(back.title_labels.size(), 1u);
    EXPECT_TRUE(back.tab_label("homebrew").empty());
    EXPECT_TRUE(back.tab_prefs.empty()); // nothing else kept for it
    EXPECT_EQ(back.add_label("", 0, 0).text, "New label");
}

TEST(OrionPrefs, AutobootAndRestModeAreOffUntilTurnedOn)
{
    const std::string dir = fresh_dir("orion-prefs-wake");
    EXPECT_FALSE(orion::load_prefs(dir).autostart);
    EXPECT_FALSE(orion::load_prefs(dir).reopen_after_rest);
    orion::LibraryPrefs prefs;
    prefs.reopen_after_rest = true;
    ASSERT_TRUE(orion::save_prefs(dir, prefs));
    const orion::LibraryPrefs back = orion::load_prefs(dir);
    EXPECT_TRUE(back.reopen_after_rest);
    EXPECT_FALSE(back.autostart);
}

TEST(OrionPrefs, RomFoldersAreKept)
{
    const std::string dir = fresh_dir("orion-prefs-rom-folders");
    orion::LibraryPrefs prefs;
    prefs.rom_folders.push_back({"/mnt/usb0/roms", "", ""});
    prefs.rom_folders.push_back({"/data/games/psp", "Sony - PlayStation Portable", ""});
    prefs.rom_folders.push_back({"/mnt/usb0/games", "", "porpoise"});
    prefs.rom_folders.push_back({"/etc/nope", "", ""}); // not under /data or /mnt: dropped on load
    ASSERT_TRUE(orion::save_prefs(dir, prefs));
    const orion::LibraryPrefs back = orion::load_prefs(dir);
    ASSERT_EQ(back.rom_folders.size(), 3u);
    EXPECT_EQ(back.rom_folders[0].path, "/mnt/usb0/roms");
    EXPECT_EQ(back.rom_folders[1].system, "Sony - PlayStation Portable");
    EXPECT_EQ(back.rom_folders[1].emulator, ""); // RetroArch
    EXPECT_EQ(back.rom_folders[2].emulator, "porpoise");
    ASSERT_EQ(orion::game_folders(back).size(), 3u);
    EXPECT_EQ(orion::game_folders(back)[2].emulator, "porpoise");
}

TEST(OrionPrefs, BackgroundsCanBeToldApart)
{
    const std::string dir = fresh_dir("orion-prefs-backgrounds");
    orion::LibraryPrefs prefs;
    EXPECT_TRUE(prefs.game_backgrounds);
    EXPECT_FALSE(prefs.blurred_covers); // the sky, unless asked for
    EXPECT_TRUE(prefs.case_pictures);
    prefs.case_pictures = false;
    EXPECT_FALSE(prefs.square_covers); // SteamGridDB's portrait covers, unless asked for
    prefs.square_covers = true;
    EXPECT_FLOAT_EQ(prefs.background_strength, 1.0f);
    prefs.blurred_covers = true;
    prefs.background_strength = 0.5f;
    ASSERT_TRUE(orion::save_prefs(dir, prefs));
    orion::LibraryPrefs back = orion::load_prefs(dir);
    EXPECT_TRUE(back.blurred_covers);
    EXPECT_FALSE(back.case_pictures);
    EXPECT_TRUE(back.square_covers);
    EXPECT_NEAR(back.background_strength, 0.5f, 0.01f);
    // Out of range by hand: kept within it.
    ASSERT_TRUE(save::write_atomic(dir + "/library.json", R"({"background_strength": 7})").empty());
    EXPECT_FLOAT_EQ(orion::load_prefs(dir).background_strength, 1.0f);
}

TEST(OrionPrefs, PictureEffectIsKeptAndCheckedOnLoad)
{
    const std::string dir = fresh_dir("orion-prefs-picture-effect");
    orion::LibraryPrefs prefs;
    EXPECT_EQ(prefs.picture_effect, "none"); // the picture as it is, unless asked
    prefs.picture_effect = "snow";
    ASSERT_TRUE(orion::save_prefs(dir, prefs));
    EXPECT_EQ(orion::load_prefs(dir).picture_effect, "snow");
    // A key ORION does not know (by hand, or from a newer ORION) reads as none.
    ASSERT_TRUE(save::write_atomic(dir + "/library.json", R"({"picture_effect": "hail"})").empty());
    EXPECT_EQ(orion::load_prefs(dir).picture_effect, "none");
}

TEST(OrionPrefs, RemovingATabSendsItsTitlesHome)
{
    orion::LibraryPrefs prefs;
    const std::string a = prefs.add_tab("A").id;
    const std::string b = prefs.add_tab("B").id;
    prefs.place("PPSA01234", a);
    prefs.last_tab = "tab:" + a;
    EXPECT_TRUE(prefs.move_tab(b, -1));
    EXPECT_EQ(prefs.tabs[0].id, b);
    EXPECT_FALSE(prefs.move_tab(b, -1)); // already first
    EXPECT_TRUE(prefs.rename_tab(a, "Shooters"));
    EXPECT_TRUE(prefs.remove_tab(a));
    EXPECT_EQ(prefs.placement("PPSA01234"), nullptr);
    EXPECT_EQ(prefs.last_tab, "all");
    EXPECT_FALSE(prefs.remove_tab(a));
}

// Built-in tabs move like the player's own, and a title can move onto a
// built-in shelf (a homebrew app with the games).
TEST(OrionPrefs, BuiltInTabsMoveAndTakeTitles)
{
    const std::string dir = fresh_dir("orion-prefs-order");
    orion::LibraryPrefs prefs;
    const std::vector<std::string> tabs = {"all", "games", "homebrew", "media", "tab:t1"};
    EXPECT_EQ(prefs.ordered_tabs(tabs), tabs); // ORION's own order to begin with
    EXPECT_TRUE(prefs.move_tab_key("tab:t1", -1, tabs));
    EXPECT_TRUE(prefs.move_tab_key("tab:t1", -1, tabs));
    EXPECT_TRUE(prefs.move_tab_key("games", 1, tabs));
    EXPECT_FALSE(prefs.move_tab_key("all", -1, tabs)); // already first
    EXPECT_FALSE(prefs.move_tab_key("tab:gone", 1, tabs));
    const std::vector<std::string> moved = {"all", "tab:t1", "games", "homebrew", "media"};
    EXPECT_EQ(prefs.ordered_tabs(tabs), moved);
    // A tab the order has not seen goes after the tab before it.
    EXPECT_EQ(
        prefs.ordered_tabs({"all", "games", "favourites", "homebrew", "media", "tab:t1"}),
        (std::vector<std::string>{"all", "tab:t1", "games", "favourites", "homebrew", "media"}));

    EXPECT_TRUE(prefs.place("PPSA01234", "games"));
    EXPECT_FALSE(prefs.place("PPSA01235", "favourites")); // not a shelf
    EXPECT_EQ(prefs.placed_shelf("PPSA01234"), "games");
    EXPECT_EQ(prefs.placement("PPSA01234"), nullptr); // no tab of the player's
    ASSERT_TRUE(orion::save_prefs(dir, prefs));
    const orion::LibraryPrefs back = orion::load_prefs(dir);
    EXPECT_EQ(back.ordered_tabs(tabs), moved);
    EXPECT_EQ(back.placed_shelf("PPSA01234"), "games");
}

// Issue #19: with Games and Homebrew hidden, Emulators moved left goes past
// both to before All, as the bar shows it, not one hidden place.
TEST(OrionPrefs, MovingATabStepsOverHiddenOnes)
{
    orion::LibraryPrefs prefs;
    const std::vector<std::string> tabs = {"all", "games", "homebrew", "emulators", "media"};
    prefs.set_tab_hidden("games", true);
    prefs.set_tab_hidden("homebrew", true);
    EXPECT_TRUE(prefs.move_tab_key("emulators", -1, tabs));
    EXPECT_EQ(prefs.ordered_tabs(tabs),
              (std::vector<std::string>{"emulators", "all", "games", "homebrew", "media"}));
    EXPECT_FALSE(prefs.move_tab_key("emulators", -1, tabs)); // first of those shown
    // Right again: past All, the hidden ones staying where they were.
    EXPECT_TRUE(prefs.move_tab_key("emulators", 1, tabs));
    EXPECT_EQ(prefs.ordered_tabs(tabs),
              (std::vector<std::string>{"all", "emulators", "games", "homebrew", "media"}));
    EXPECT_TRUE(prefs.move_tab_key("emulators", 1, tabs));
    EXPECT_EQ(prefs.ordered_tabs(tabs),
              (std::vector<std::string>{"all", "games", "homebrew", "media", "emulators"}));
    EXPECT_FALSE(prefs.move_tab_key("emulators", 1, tabs));
}

// Issue #25: a tab moves past the next tab on its own row. Tabs on the bar
// step over sub-tabs; a sub-tab stays inside its tab and stops at the ends.
TEST(OrionPrefs, MovingATabStaysOnItsOwnRow)
{
    orion::LibraryPrefs prefs;
    const std::string ps4 = "tab:" + prefs.add_tab("PS4").id;
    const std::string ps5 = "tab:" + prefs.add_tab("PS5").id;
    const std::vector<std::string> tabs = {"all", "games", "homebrew", ps4, ps5};
    ASSERT_TRUE(prefs.set_tab_parent(ps4, "games"));
    ASSERT_TRUE(prefs.set_tab_parent(ps5, "games"));
    EXPECT_TRUE(prefs.move_tab_key("homebrew", -1, tabs));
    EXPECT_EQ(prefs.ordered_tabs(tabs),
              (std::vector<std::string>{"all", "homebrew", "games", ps4, ps5}));
    EXPECT_FALSE(prefs.move_tab_key(ps4, -1, tabs)); // first inside Games
    EXPECT_FALSE(prefs.move_tab_key(ps5, 1, tabs));  // last inside Games
    EXPECT_TRUE(prefs.move_tab_key(ps5, -1, tabs));
    EXPECT_EQ(prefs.ordered_tabs(tabs),
              (std::vector<std::string>{"all", "homebrew", "games", ps5, ps4}));
    EXPECT_TRUE(prefs.move_tab_key("games", -1, tabs));
    EXPECT_EQ(prefs.ordered_tabs(tabs),
              (std::vector<std::string>{"all", "games", "homebrew", ps5, ps4}));
}

// Issue #24: a title shows on more of the player's tabs than the one it was
// moved to; the copies are kept, and go with their tab.
TEST(OrionPrefs, ATitleShowsOnMoreThanOneTab)
{
    const std::string dir = fresh_dir("orion-prefs-copies");
    orion::LibraryPrefs prefs;
    const std::string exfat = prefs.add_tab("exFAT").id;
    const std::string series = prefs.add_tab("Series").id;
    const std::string spare = prefs.add_tab("Spare").id;
    ASSERT_TRUE(prefs.place("PPSA01234", exfat));
    EXPECT_FALSE(prefs.copy_to("PPSA01234", exfat)); // moved there already
    EXPECT_TRUE(prefs.copy_to("PPSA01234", series));
    EXPECT_FALSE(prefs.copy_to("PPSA01234", series)); // shown there already
    EXPECT_FALSE(prefs.copy_to("PPSA01234", "nope"));
    EXPECT_TRUE(prefs.copy_to("PPSA01234", spare));
    ASSERT_TRUE(orion::save_prefs(dir, prefs));
    orion::LibraryPrefs back = orion::load_prefs(dir);
    EXPECT_EQ(back.placement("PPSA01234")->id, exfat);
    EXPECT_TRUE(back.copied_to("PPSA01234", series));
    EXPECT_TRUE(back.copied_to("PPSA01234", spare));
    // Moved where it was shown: once is enough.
    ASSERT_TRUE(back.place("PPSA01234", series));
    EXPECT_FALSE(back.copied_to("PPSA01234", series));
    EXPECT_TRUE(back.remove_tab(spare));
    EXPECT_FALSE(back.copied_to("PPSA01234", spare));
    back.uncopy("PPSA01234", series);
    EXPECT_TRUE(back.copies.empty());
}

// Issue #16: a tab sits inside another, one level deep, and it is kept.
TEST(OrionPrefs, TabsGoInsideOtherTabsOneLevelDeep)
{
    const std::string dir = fresh_dir("orion-prefs-parents");
    orion::LibraryPrefs prefs;
    const std::string ps4 = "tab:" + prefs.add_tab("PS4").id;
    EXPECT_TRUE(prefs.set_tab_parent(ps4, "games"));
    EXPECT_EQ(prefs.tab_parent(ps4), "games");
    EXPECT_FALSE(prefs.set_tab_parent("games", "homebrew")); // it holds PS4
    EXPECT_FALSE(prefs.set_tab_parent("media", ps4));        // PS4 is inside Games
    EXPECT_FALSE(prefs.set_tab_parent("media", "media"));
    EXPECT_FALSE(prefs.set_tab_parent("media", "all"));
    EXPECT_FALSE(prefs.set_tab_parent("media", "emulators"));
    EXPECT_FALSE(prefs.set_tab_parent("all", "games"));
    EXPECT_FALSE(prefs.set_tab_parent("sys:Nintendo - Game Boy Advance", "games"));
    EXPECT_TRUE(prefs.set_tab_parent("media", "games"));
    ASSERT_TRUE(orion::save_prefs(dir, prefs));
    orion::LibraryPrefs back = orion::load_prefs(dir);
    EXPECT_EQ(back.tab_parent(ps4), "games");
    EXPECT_EQ(back.tab_parent("media"), "games");
    EXPECT_TRUE(back.set_tab_parent(ps4, "")); // back on the bar
    EXPECT_EQ(back.tab_parent(ps4), "");
}

TEST(OrionPrefs, BrokenOrHandEditedFilesAreForgiven)
{
    const std::string dir = fresh_dir("orion-prefs-edited");
    ASSERT_TRUE(save::write_atomic(dir + "/library.json",
                                   R"({"tabs": [{"id": "x1", "name": "Kept"}, {"id": "bad id!"},
                                        {"id": "x1", "name": "Duplicate"}],
                                       "placements": {"PPSA01234": "x1", "PPSA00002": "gone"},
                                       "extra": [1, 2, 3]})")
                    .empty());
    const orion::LibraryPrefs prefs = orion::load_prefs(dir);
    ASSERT_EQ(prefs.tabs.size(), 1u);
    EXPECT_EQ(prefs.tabs[0].name, "Kept");
    EXPECT_NE(prefs.placement("PPSA01234"), nullptr);
    EXPECT_EQ(prefs.placement("PPSA00002"), nullptr);

    ASSERT_TRUE(save::write_atomic(dir + "/library.json", "{nope").empty());
    EXPECT_TRUE(orion::load_prefs(dir).tabs.empty());
    EXPECT_FALSE(orion::save_prefs("", prefs));
}

// The kit's themes, as a library: what ORION falls back to with no files.
const orion::ThemeLibrary &kit()
{
    static const orion::ThemeLibrary themes = []
    {
        orion::ThemeLibrary library;
        library.load("", "");
        return library;
    }();
    return themes;
}

TEST(OrionLook, DefaultIsTheOrionTheme)
{
    const orion::Look look = orion::default_look(kit());
    EXPECT_EQ(look.base, "orion");
    EXPECT_EQ(look.background, gfx::BackdropMode::stars);
    const ui::Theme theme = orion::themed(look, kit());
    EXPECT_STREQ(theme.id, "orion");
    EXPECT_TRUE(orion::same_rgb(theme.accent, kit().find("orion")->theme.accent));
    // An unknown base falls back to ORION.
    orion::Look lost = look;
    lost.base = "no such theme";
    EXPECT_STREQ(orion::themed(lost, kit()).id, "orion");
}

TEST(OrionLook, ChoicesSurviveASaveAndShortFilesKeepTheBase)
{
    const std::string dir = fresh_dir("orion-look");
    orion::Look look = orion::default_look(kit());
    look.background = gfx::BackdropMode::aurora;
    look.accent = gfx::Color::rgb(0xffc94a);
    look.glass = gfx::Color::rgb(0xffffff, 0.25f);
    look.clouds = 1.5f;
    look.motion = false;
    look.corners = 30.0f;
    ASSERT_TRUE(orion::save_look(dir, look));

    const orion::Look back = orion::load_look(dir, kit());
    EXPECT_EQ(back.background, gfx::BackdropMode::aurora);
    EXPECT_TRUE(orion::same_rgb(back.accent, gfx::Color::rgb(0xffc94a)));
    EXPECT_NEAR(back.glass.a, 0.25f, 0.01f);
    EXPECT_NEAR(back.clouds, 1.5f, 0.01f);
    EXPECT_FALSE(back.motion);
    EXPECT_FLOAT_EQ(back.corners, 30.0f);

    // A file that names only a base takes everything else from that theme.
    ASSERT_TRUE(save::write_atomic(dir + "/theme.json", R"({"base": "acrylic"})").empty());
    const orion::Look acrylic = orion::load_look(dir, kit());
    EXPECT_EQ(acrylic.base, "acrylic");
    EXPECT_TRUE(orion::same_rgb(acrylic.accent, kit().find("acrylic")->theme.accent));
    // Junk values are clamped or ignored.
    ASSERT_TRUE(save::write_atomic(dir + "/theme.json",
                                   R"({"accent": "pink", "clouds": 900, "corners": -5})")
                    .empty());
    const orion::Look junk = orion::load_look(dir, kit());
    EXPECT_TRUE(orion::same_rgb(junk.accent, orion::default_look(kit()).accent));
    EXPECT_FLOAT_EQ(junk.clouds, 2.0f);
    EXPECT_FLOAT_EQ(junk.corners, 0.0f);
}

TEST(OrionThemeFile, EveryKitThemeSurvivesAWriteAndARead)
{
    for (const ui::Theme &theme : ui::themes())
    {
        const orion::ThemeFile file = orion::from_kit(theme);
        orion::ThemeFile back;
        std::string error;
        ASSERT_TRUE(orion::parse_theme(orion::write_theme(file), nullptr, &back, &error))
            << theme.id << ": " << error;
        EXPECT_EQ(back.id, file.id);
        EXPECT_STREQ(back.theme.id, theme.id);
        EXPECT_EQ(back.theme.style, theme.style) << theme.id;
        EXPECT_EQ(back.theme.corner, theme.corner) << theme.id;
        EXPECT_EQ(back.theme.backdrop.mode, theme.backdrop.mode) << theme.id;
        EXPECT_FLOAT_EQ(back.theme.radius, theme.radius) << theme.id;
        EXPECT_EQ(back.theme.heading, theme.heading) << theme.id;
        EXPECT_EQ(back.theme.sounds, theme.sounds) << theme.id;
        EXPECT_TRUE(orion::same_rgb(back.theme.accent, theme.accent)) << theme.id;
        EXPECT_NEAR(back.theme.surface.a, theme.surface.a, 0.01f) << theme.id;
        EXPECT_TRUE(orion::same_rgb(back.theme.backdrop.colors[2], theme.backdrop.colors[2]))
            << theme.id;
    }
}

TEST(OrionThemeFile, AShortFileExtendsAnotherTheme)
{
    const char *text = R"({
        "format": "orion-theme", "version": 1,
        "id": "nebula-noir", "name": "Nebula Noir", "author": "test",
        "extends": "acrylic",
        "page": {"background": "galaxy", "colors": ["#000000", "#010203"]},
        "palette": {"accent": "#ffc94a80"},
        "shape": {"radius": 999, "style": "no such style"},
        "orion": {"clouds": 50, "cover_corners": 30}
    })";
    orion::ThemeFile file;
    std::string error;
    ASSERT_TRUE(orion::parse_theme(text, nullptr, &file, &error)) << error;
    const ui::Theme &acrylic = kit().find("acrylic")->theme;
    EXPECT_STREQ(file.theme.id, "nebula-noir");
    EXPECT_EQ(file.author, "test");
    EXPECT_EQ(file.theme.backdrop.mode, gfx::BackdropMode::stars);
    EXPECT_TRUE(orion::same_rgb(file.theme.backdrop.colors[1], gfx::Color::rgb(0x010203)));
    // What the file leaves out is Acrylic's.
    EXPECT_TRUE(orion::same_rgb(file.theme.backdrop.colors[2], acrylic.backdrop.colors[2]));
    EXPECT_EQ(file.theme.style, acrylic.style);
    EXPECT_TRUE(orion::same_rgb(file.theme.accent, gfx::Color::rgb(0xffc94a)));
    EXPECT_NEAR(file.theme.accent.a, 128.0f / 255.0f, 0.01f);
    EXPECT_FLOAT_EQ(file.theme.radius, 200.0f); // clamped
    EXPECT_FLOAT_EQ(file.clouds, 0.5f);
    EXPECT_FLOAT_EQ(file.cover_corners, 30.0f);
}

TEST(OrionThemeFile, RefusesWhatIsNotATheme)
{
    const char *broken[] = {
        "{",
        R"([1, 2])",
        R"({"format": "something-else", "id": "a", "name": "A"})",
        R"({"version": 9, "id": "a", "name": "A"})",
        R"({"id": "Has Spaces", "name": "A"})",
        R"({"id": "ok"})",
    };
    for (const char *text : broken)
    {
        orion::ThemeFile file;
        std::string error;
        EXPECT_FALSE(orion::parse_theme(text, nullptr, &file, &error)) << text;
        EXPECT_FALSE(error.empty()) << text;
    }
    EXPECT_EQ(orion::theme_id_from_name("Nebula Noir!"), "nebula-noir");
    EXPECT_EQ(orion::theme_id_from_name("  --  "), "");
}

// A .theme file: sections for the JSON's objects, comments that never eat a
// colour, lists, an id made from the name, the later of two values.
TEST(OrionThemeFile, ReadsTheThemeTextFormat)
{
    const char *text = "# a comment\n"
                       "name    = Nebula Noir   # shown in Settings\n"
                       "author  = \"you # and me\"\n"
                       "extends = acrylic\n"
                       "\n"
                       "[page]\n"
                       "background = galaxy\n"
                       "colors     = #000000, #010203 #3a1f6a\n"
                       "[palette]\n"
                       "accent  = #ffc94a80 ; labels\n"
                       "accent  = #ffc94a\n"
                       "[orion]\n"
                       "clouds = 50\r\n"
                       "badges = false\n";
    std::string json;
    std::string error;
    ASSERT_TRUE(orion::theme_text_to_json(text, &json, &error)) << error;
    orion::ThemeFile file;
    ASSERT_TRUE(orion::parse_theme(json, nullptr, &file, &error)) << error << "\n" << json;
    EXPECT_EQ(file.id, "nebula-noir");
    EXPECT_EQ(file.name, "Nebula Noir");
    EXPECT_EQ(file.author, "you # and me");
    EXPECT_EQ(file.theme.style, kit().find("acrylic")->theme.style);
    EXPECT_EQ(file.theme.backdrop.mode, gfx::BackdropMode::stars);
    EXPECT_TRUE(orion::same_rgb(file.theme.backdrop.colors[2], gfx::Color::rgb(0x3a1f6a)));
    EXPECT_TRUE(orion::same_rgb(file.theme.accent, gfx::Color::rgb(0xffc94a)));
    EXPECT_NEAR(file.theme.accent.a, 1.0f, 0.01f); // the later value
    EXPECT_FLOAT_EQ(file.clouds, 0.5f);
    EXPECT_FALSE(file.chrome.badges);

    // A line it cannot read is named.
    for (const char *broken : {"name = A\n[page\n", "name = A\njust words\n", "Name = A\n"})
    {
        EXPECT_FALSE(orion::theme_text_to_json(broken, &json, &error)) << broken;
        EXPECT_EQ(error.rfind("line ", 0), 0u) << error;
    }

    // The template ORION's docs offer reads as a theme of every key.
    std::string template_text;
    ASSERT_TRUE(save::read_file(std::string(HUI_SOURCE_DIR) + "/docs/themes/template.theme",
                                &template_text, 1u << 20));
    ASSERT_TRUE(orion::theme_text_to_json(template_text, &json, &error)) << error;
    ASSERT_TRUE(orion::parse_theme(json, nullptr, &file, &error)) << error << "\n" << json;
    EXPECT_EQ(file.id, "template");
    EXPECT_FLOAT_EQ(file.cover_corners, 22.0f);
    EXPECT_TRUE(orion::same_rgb(file.theme.accent, gfx::Color::rgb(0x8fe3ff)));
}

TEST(OrionThemeFile, TheLibraryReadsBothFoldersAndSavesThePlayers)
{
    const std::string root = ::testing::TempDir() + "orion-themes";
    const std::string builtin = root + "/builtin";
    const std::string user = root + "/user";
    for (const std::string &dir : {root, builtin, user})
        ASSERT_TRUE(save::ensure_directory(dir));
    for (const char *name : {"/zeta.json", "/orion.json"})
        std::remove((builtin + name).c_str());
    for (const char *name :
         {"/mine.json", "/broken.json", "/clash.json", "/saved.json", "/fancy.theme"})
        std::remove((user + name).c_str());

    ASSERT_TRUE(save::write_atomic(builtin + "/zeta.json",
                                   R"({"id": "zeta", "name": "Zeta", "extends": "brutal"})")
                    .empty());
    ASSERT_TRUE(save::write_atomic(builtin + "/orion.json",
                                   orion::write_theme(orion::from_kit(kit().find("orion")->theme)))
                    .empty());
    ASSERT_TRUE(save::write_atomic(user + "/mine.json",
                                   R"({"id": "mine", "name": "Mine", "extends": "zeta"})")
                    .empty());
    ASSERT_TRUE(save::write_atomic(user + "/broken.json", "{nope").empty());
    ASSERT_TRUE(
        save::write_atomic(user + "/fancy.theme", "name = Fancy\nextends = zeta\n").empty());
    ASSERT_TRUE(
        save::write_atomic(user + "/clash.json", R"({"id": "zeta", "name": "Again"})").empty());

    orion::ThemeLibrary themes;
    themes.load(builtin, user);
    ASSERT_EQ(themes.size(), 4u);
    ASSERT_NE(themes.find("fancy"), nullptr);
    EXPECT_EQ(themes.find("fancy")->theme.style, kit().find("brutal")->theme.style);
    EXPECT_EQ(themes.at(0).id, "orion"); // ORION leads
    EXPECT_FALSE(themes.at(0).user);
    const orion::ThemeFile *mine = themes.find("mine");
    ASSERT_NE(mine, nullptr);
    EXPECT_TRUE(mine->user);
    // "mine" extends "zeta", which extends Brutal.
    EXPECT_EQ(mine->theme.style, kit().find("brutal")->theme.style);
    EXPECT_EQ(themes.problems().size(), 2u); // broken.json and the clashing id

    orion::ThemeFile saved = *mine;
    saved.id = "saved";
    saved.name = "Saved";
    std::string error;
    ASSERT_TRUE(themes.save_user_theme(saved, &error)) << error;
    EXPECT_NE(themes.find("saved"), nullptr);
    orion::ThemeFile builtin_clash = saved;
    builtin_clash.id = "orion";
    EXPECT_FALSE(themes.save_user_theme(builtin_clash, &error));

    // Read again from disk: the saved theme is there.
    orion::ThemeLibrary again;
    again.load(builtin, user);
    EXPECT_NE(again.find("saved"), nullptr);
}

TEST(OrionLook, HexRoundTrips)
{
    gfx::Color colour;
    ASSERT_TRUE(orion::from_hex("#1aa6d9", &colour));
    EXPECT_EQ(orion::to_hex(colour), "#1aa6d9");
    ASSERT_TRUE(orion::from_hex("FFC94A", &colour));
    EXPECT_EQ(orion::to_hex(colour), "#ffc94a");
    EXPECT_FALSE(orion::from_hex("#12345", &colour));
    EXPECT_FALSE(orion::from_hex("#12345g", &colour));
    for (const orion::Background &kind : orion::backgrounds())
        EXPECT_STREQ(orion::background_id(kind.mode), kind.id);
}

} // namespace
} // namespace hui

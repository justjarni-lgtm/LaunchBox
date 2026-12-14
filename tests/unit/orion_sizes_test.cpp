// ORION Media Center - Tests: titles' sizes as the play-time helper writes them.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "orion/sizes.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

namespace
{

TEST(OrionSizes, ReadsALineATitle)
{
    const auto sizes = hui::orion::parse_sizes("PPSA01325\t12345678901\r\n"
                                               "CUSA00495\t52000000000\n"
                                               "PPSA99062\t0\n"      // no size: left out
                                               "PPSA00001\tbroken\n" // not a number
                                               "\t42\n"              // no ID
                                               "PPSA00002 99\n"      // no tab
                                               "PPSA00003\t99999999999999999999999\n" // too big
                                               "CUSA00001\t7");
    EXPECT_EQ(sizes.size(), 3u);
    EXPECT_EQ(sizes.at("PPSA01325"), 12345678901u);
    EXPECT_EQ(sizes.at("CUSA00495"), 52000000000u);
    EXPECT_EQ(sizes.at("CUSA00001"), 7u);
    EXPECT_TRUE(hui::orion::read_sizes("").empty());
    EXPECT_TRUE(hui::orion::read_sizes(::testing::TempDir() + "no-such-folder").empty());
}

} // namespace

TEST(OrionSizes, CountsTheWholePs3DiscFolderWithoutFollowingLinks)
{
    namespace fs = std::filesystem;
    const auto root = fs::path(::testing::TempDir()) / "limitless-ps3-size";
    fs::remove_all(root);
    const auto boot = root / "Game/PS3_GAME/USRDIR/EBOOT.BIN";
    ASSERT_TRUE(fs::create_directories(boot.parent_path()));
    std::ofstream(boot) << "boot";
    std::ofstream(boot.parent_path() / "assets.dat") << "assets";
    std::ofstream(root / "Game/PS3_DISC.SFB") << "disc";
    std::ofstream(root / "Outside.dat") << "outside";
    fs::create_symlink(root / "Outside.dat", boot.parent_path() / "link.dat");
    const auto directory = hui::orion::ps3_game_directory(boot.string());
    EXPECT_EQ(directory, (root / "Game").string());
    EXPECT_EQ(hui::orion::game_directory_bytes(directory), 14u);
    fs::remove(root / "Game/PS3_DISC.SFB");
    EXPECT_EQ(hui::orion::ps3_game_directory(boot.string()), (root / "Game/PS3_GAME").string());
    EXPECT_TRUE(hui::orion::ps3_game_directory((root / "Game.iso").string()).empty());
    fs::remove_all(root);
}

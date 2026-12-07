// ORION Media Center - Per-game settings written to existing emulator configuration files.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace hui::orion
{

// Zero when this emulator build's existing file has no editable Video scale.
int ps5sx3_resolution_scale(const std::string &app_root, const std::string &serial);
// Updates only the existing Video setting and leaves other YAML byte-for-byte.
bool set_ps5sx3_resolution_scale(const std::string &app_root, const std::string &serial, int scale);

enum class Ps5sx3Setting
{
    scaling_mode,
    audio_buffering,
    audio_time_stretching,
    count
};

// An empty result means the existing config does not expose a supported value.
std::string ps5sx3_setting(const std::string &root, const std::string &serial, Ps5sx3Setting which);
std::string cycle_ps5sx3_setting(const std::string &root, const std::string &serial,
                                 Ps5sx3Setting which);

int ps5sx2_resolution_multiplier(const std::string &game_path);
bool set_ps5sx2_resolution_multiplier(const std::string &game_path, int multiplier);

enum class GameSettingsCategory
{
    cpu,
    graphics,
    audio,
    performance,
    controller,
    system,
    network,
    cheats,
    patches,
    saves,
    advanced,
    rendering,
    display,
    speedhacks,
    game_fixes,
    memory_cards,
    textures
};

struct GameSetting
{
    GameSettingsCategory category;
    const char *label;
    const char *description;
    std::string value;
    std::string original;
    std::string recommended;
    std::string_view options;
    bool locked;
    std::string_view unit;
    std::string_view labels;
};

// Stages changes to one installed title. An empty string returned by an action means success.
class GameProfile
{
  public:
    bool open(const std::string &root, const std::string &serial, const std::string &state_dir);
    bool open_ps5sx2(const std::string &data, const std::string &game,
                     const std::string &state_dir);
    bool open_psp5(const std::string &root, const std::string &disc, const std::string &state_dir);
    bool is_psp5() const
    {
        return psp_;
    }
    bool is_ps5sx2() const
    {
        return ps2_;
    }
    static std::string ps5sx2_stem(const std::string &game);
    static std::string ps5sx2_serial(const std::string &data, const std::string &path);
    static std::string ps5sx2_cached_crc(const std::string &data, const std::string &serial);
    std::string display_value(std::size_t row) const;
    const std::vector<GameSetting> &settings() const
    {
        return settings_;
    }
    bool change(std::size_t row, int direction);
    bool dirty() const;
    bool has_recommended() const;
    bool has_custom() const
    {
        return custom_;
    }
    void apply_recommended();
    void reset_defaults();
    void reset_category(GameSettingsCategory category);
    std::string import_values();
    std::string export_config() const;
    std::string backup() const;
    std::string restore();
    std::string save();
    std::string use_emulator_defaults();
    std::string enable_custom();

  private:
    void build_settings();
    bool load_current(std::string &text, bool &exists) const;
    std::string write_profile(const std::string &text);
    std::string directory_, path_, wiki_, exchange_, baseline_, recommended_;
    bool custom_ = false;
    bool ps2_ = false;
    bool psp_ = false;
    std::string inherited_, card_choices_;
    std::vector<GameSetting> settings_;
};

using Ps5sx3Profile = GameProfile;

} // namespace hui::orion

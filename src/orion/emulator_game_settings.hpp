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
    textures,
    achievements,
    mapping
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
    bool hidden = false;
    bool profile_wide = false;
};

enum class ProfileEngine
{
    ps5sx3,
    ps5sx2,
    psp5,
    porpoise,
    swanstation,
    genesis,
    snes9x,
    beetlepce,
    fbneo,
    psgopher,
    ymirstation,
    stella,
    arcadeps5,
    gbax,
    gbcx,
    ruffle,
    capymobile,
    supermodel,
    fceuxs5,
    furry5zx,
    xpsemu,
    psflycast,
    eglantine,
    ecam_wiiu,
    ecam_3ds,
    ecam_ds,
    trinity360,
    ps5x360,
    vita3k
};

// Stages changes to one installed title. An empty string returned by an action means success.
class GameProfile
{
  public:
    bool open(const std::string &root, const std::string &serial, const std::string &state_dir);
    bool open_ps5sx2(const std::string &data, const std::string &game,
                     const std::string &state_dir);
    bool open_trinity360(const std::string &data, const std::string &id);
    bool open_ps5x360(const std::string &data, const std::string &id,
                      const std::string &state = {});
    static bool apply_pending_ps5x360(const std::string &data, const std::string &id,
                                      const std::string &state);
    bool settings_pending() const
    {
        return settings_pending_;
    }
    bool open_ecam(const std::string &data, const std::string &app, const std::string &path,
                   std::string_view system);
    bool uses_shared_json() const;
    bool open_vita3k(const std::string &data, const std::string &title_id);
    bool open_eglantine(const std::string &data, const std::string &title_id, bool bundled = false,
                         const std::string &rom = {});
    static std::string eglantine_title_id(std::string_view path);
    bool open_psp5(const std::string &root, const std::string &disc, const std::string &state_dir);
    bool open_porpoise(const std::string &data, const std::string &disc,
                       const std::string &state_dir);
    bool open_swanstation(const std::string &user, const std::string &disc,
                          const std::string &state_dir);
    bool open_retro_ini(ProfileEngine engine, const std::string &rom,
                        const std::string &data_root = {}, const std::string &state_dir = {});
    bool open_genesis(const std::string &data, std::string_view system, const std::string &rom,
                      const std::string &state_dir, bool bundled = false);
    static std::string genesis_profile_key(std::string_view system, std::string_view rom);
    bool open_psflycast(const std::string &root, const std::string &game);
    bool open_xpsemu(const std::string &data, const std::string &disc,
                     const std::string &state_dir, bool bundled = false);
    static std::string porpoise_data(const std::string &data, const std::string &app);
    static std::string swanstation_user(const std::string &data);
    static std::string swanstation_disc(const std::string &data, const std::string &game,
                                        const std::string &emulator_path);
    ProfileEngine engine() const
    {
        return engine_;
    }
    bool is_psp5() const
    {
        return engine_ == ProfileEngine::psp5;
    }
    bool is_ps5sx2() const
    {
        return engine_ == ProfileEngine::ps5sx2;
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
    std::string create_memory_card();
    bool mod_enabled(bool cheats, const std::string &name) const;
    void toggle_mod(bool cheats, const std::string &name);
    bool is_memory_card_row(std::size_t row) const;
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
    std::vector<std::string> copy_sources() const;
    std::string copy_from(const std::string &file);
    std::string export_config() const;
    std::string backup() const;
    std::string restore();
    std::string save();
    std::string use_emulator_defaults();
    std::string enable_custom();

  private:
    void build_settings();
    std::string save_shared_json();
    std::string save_swanstation();
    bool swan_global_editor_ = false;
    std::string swan_global_path_, swan_account_path_, swan_account_;
    std::string json_game_key_, json_profile_owner_;
    std::string stage_values(const std::string &text, bool copying);
    bool load_current(std::string &text, bool &exists) const;
    std::string write_profile(const std::string &text);
    std::string directory_, path_, wiki_, exchange_, baseline_, recommended_;
    bool custom_ = false;
    bool settings_pending_ = false;
    ProfileEngine engine_ = ProfileEngine::ps5sx3;
    bool open_flat(const std::string &data, const std::string &disc, const std::string &global,
                   const std::string &exchange, ProfileEngine engine);
    std::string inherited_, inherited_game_, card_choices_, profile_section_, retro_data_root_;
    struct ModChange
    {
        std::string name;
        bool cheats, enabled;
    };
    std::vector<ModChange> mod_changes_;
    std::vector<GameSetting> settings_;
};

using Ps5sx3Profile = GameProfile;

} // namespace hui::orion

// ORION Media Center - Per-game settings written to existing emulator configuration files.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "orion/emulator_game_settings.hpp"

#include "core/save_file.hpp"
#include "library/library.hpp"

#include <charconv>
#include <string_view>

namespace hui::orion
{
namespace
{

struct Scale
{
    std::size_t offset = 0;
    std::size_t length = 0;
    int value = 0;
};

bool supported_scale(int value)
{
    return value >= 50 && value <= 300;
}

std::string config_path(const std::string &root, const std::string &serial)
{
    return root.empty() || !library::is_title_id(serial)
               ? std::string()
               : root + "/game_configs/config_" + serial + ".yml";
}

Scale read_scale(std::string_view text)
{
    Scale result;
    bool video = false;
    bool seen_video = false;
    constexpr std::string_view key = "  Resolution Scale:";
    for (std::size_t start = 0; start < text.size();)
    {
        auto end = text.find('\n', start);
        if (end == std::string_view::npos)
            end = text.size();
        auto line = text.substr(start, end - start);
        const auto next = end + 1;
        const auto comment = line.find('#');
        line = line.substr(0, comment);
        const auto last = line.find_last_not_of(" \t\r");
        if (last != std::string_view::npos)
        {
            line = line.substr(0, last + 1);
            if (line.front() != ' ' && line.front() != '\t')
            {
                video = line == "Video:";
                if (video && seen_video)
                    return {};
                seen_video = seen_video || video;
            }
            else if (video && line.starts_with(key))
            {
                const auto value_start = line.find_first_not_of(" \t", key.size());
                if (value_start == std::string_view::npos || result.value != 0)
                    return {};
                const auto value = line.substr(value_start);
                int scale = 0;
                const auto parsed =
                    std::from_chars(value.data(), value.data() + value.size(), scale);
                if (parsed.ec != std::errc() || parsed.ptr != value.data() + value.size() ||
                    !supported_scale(scale))
                    return {};
                result = {start + value_start, value.size(), scale};
            }
        }
        start = next;
    }
    return result;
}

std::string ps5sx2_config_path(std::string_view game)
{
    if (const auto slash = game.rfind('/'); slash != std::string_view::npos)
        game.remove_prefix(slash + 1);
    const auto dot = game.rfind('.');
    if (dot == std::string_view::npos || dot == 0 ||
        game.find_first_of("\\\r\n") != std::string_view::npos)
        return {};
    auto extension = game.substr(dot + 1);
    if (extension != "iso" && extension != "chd" && extension != "cso" && extension != "zso" &&
        extension != "bin" && extension != "img")
        return {};
    return "/data/PCSX2/settings/" + std::string(game.substr(0, dot)) + ".ini";
}

Scale read_ps5sx2_multiplier(std::string_view text)
{
    Scale result;
    constexpr std::string_view key = "upscale_multiplier=";
    for (std::size_t start = 0; start < text.size();)
    {
        auto end = text.find('\n', start);
        if (end == std::string_view::npos)
            end = text.size();
        const auto line = text.substr(start, end - start);
        if (line.starts_with(key))
        {
            auto value = line.substr(key.size());
            value = value.substr(0, value.find_first_of(" \t\r#;"));
            int scale = 0;
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), scale);
            if (result.value != 0 || parsed.ec != std::errc() ||
                parsed.ptr != value.data() + value.size() || scale < 1 || scale > 10)
                return {};
            result = {start + key.size(), value.size(), scale};
        }
        start = end + 1;
    }
    return result;
}

} // namespace

int ps5sx3_resolution_scale(const std::string &app_root, const std::string &serial)
{
    const auto path = config_path(app_root, serial);
    std::string text;
    return !path.empty() && save::read_file(path, &text, 128u << 10) ? read_scale(text).value : 0;
}

bool set_ps5sx3_resolution_scale(const std::string &app_root, const std::string &serial, int scale)
{
    const auto path = config_path(app_root, serial);
    std::string text;
    if (!supported_scale(scale) || path.empty() || !save::read_file(path, &text, 128u << 10))
        return false;
    const auto old = read_scale(text);
    if (old.value == 0)
        return false;
    text.replace(old.offset, old.length, std::to_string(scale));
    return save::write_atomic(path, text).empty();
}

int ps5sx2_resolution_multiplier(const std::string &game_path)
{
    const auto path = ps5sx2_config_path(game_path);
    std::string text;
    return !path.empty() && save::read_file(path, &text, 128u << 10)
               ? read_ps5sx2_multiplier(text).value
               : 0;
}

bool set_ps5sx2_resolution_multiplier(const std::string &game_path, int multiplier)
{
    const auto path = ps5sx2_config_path(game_path);
    std::string text;
    if (path.empty() || multiplier < 1 || multiplier > 6 ||
        !save::read_file(path, &text, 128u << 10))
        return false;
    const auto old = read_ps5sx2_multiplier(text);
    if (old.value == 0)
        return false;
    text.replace(old.offset, old.length, std::to_string(multiplier));
    return save::write_atomic(path, text).empty();
}

} // namespace hui::orion

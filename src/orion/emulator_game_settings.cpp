// ORION Media Center - Per-game settings written to existing emulator configuration files.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "orion/emulator_game_settings.hpp"

#include "core/save_file.hpp"
#include "library/library.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cerrno>
#include <cstdio>
#include <sys/stat.h>
#include <span>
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

std::string_view read_scalar(std::string_view text, std::string_view section, std::string_view key)
{
    std::string_view result;
    bool in_section = false;
    bool seen_section = false;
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
                in_section = line == section;
                if (in_section && seen_section)
                    return {};
                seen_section = seen_section || in_section;
            }
            else if (in_section && line.starts_with(key))
            {
                const auto value_start = line.find_first_not_of(" \t", key.size());
                if (value_start == std::string_view::npos || !result.empty())
                    return {};
                result = line.substr(value_start);
            }
        }
        start = next;
    }
    return result;
}

Scale read_scale(std::string_view text)
{
    const auto value = read_scalar(text, "Video:", "  Resolution Scale:");
    if (value.empty())
        return {};
    int scale = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), scale);
    if (parsed.ec != std::errc() || parsed.ptr != value.data() + value.size() ||
        !supported_scale(scale))
        return {};
    return {static_cast<std::size_t>(value.data() - text.data()), value.size(), scale};
}

struct Ps5sx3Field
{
    std::string_view section;
    std::string_view key;
    std::span<const std::string_view> values;
};

constexpr std::string_view kScalingModes[] = {"Nearest", "Bilinear", "FidelityFX Super Resolution"};
constexpr std::string_view kToggles[] = {"false", "true"};
constexpr std::array<Ps5sx3Field, static_cast<std::size_t>(Ps5sx3Setting::count)> kPs5sx3Fields{{
    {"Video:", "  Output Scaling Mode:", kScalingModes},
    {"Audio:", "  Enable Buffering:", kToggles},
    {"Audio:", "  Enable Time Stretching:", kToggles},
}};

std::string_view unquote(std::string_view value)
{
    if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') &&
        value.back() == value.front())
        return value.substr(1, value.size() - 2);
    return value;
}

std::string edit_ps5sx3_setting(const std::string &root, const std::string &serial,
                                Ps5sx3Setting which, bool cycle)
{
    const auto index = static_cast<std::size_t>(which);
    const auto path = config_path(root, serial);
    std::string text;
    if (index >= kPs5sx3Fields.size() || path.empty() || !save::read_file(path, &text, 128u << 10))
        return {};
    const auto &field = kPs5sx3Fields[index];
    const auto scalar = read_scalar(text, field.section, field.key);
    const auto current = unquote(scalar);
    const auto it = std::find(field.values.begin(), field.values.end(), current);
    if (it == field.values.end())
        return {};
    if (!cycle)
        return std::string(current);
    const auto next = it + 1 == field.values.end() ? field.values.front() : *(it + 1);
    const auto offset = static_cast<std::size_t>(current.data() - text.data());
    text.replace(offset, current.size(), next);
    return save::write_atomic(path, text).empty() ? std::string(next) : std::string();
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

std::string ps5sx3_setting(const std::string &root, const std::string &serial, Ps5sx3Setting which)
{
    return edit_ps5sx3_setting(root, serial, which, false);
}

std::string cycle_ps5sx3_setting(const std::string &root, const std::string &serial,
                                 Ps5sx3Setting which)
{
    return edit_ps5sx3_setting(root, serial, which, true);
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

namespace
{

using Category = GameSettingsCategory;
struct ProfileField
{
    Category category;
    const char *label;
    const char *description;
    std::string_view section, key, options, default_value;
    std::string_view unit = {};
};

constexpr ProfileField kProfileFields[] = {
    {Category::cpu, "SPU XFloat accuracy",
     "Approximate can improve performance but may cause errors in games that rely on accurate SPU "
     "maths.",
     "Core:", "  SPU XFloat Accuracy:", "Accurate|Approximate", ""},
    {Category::graphics, "Resolution scale",
     "Internal render resolution as a percentage. Higher settings sharpen the image and increase "
     "GPU load.",
     "Video:", "  Resolution Scale:", "50|75|100|125|150|175|200|225|250|275|300", "100", "%"},
    {Category::graphics, "Output scaling",
     "Chooses how the rendered image is enlarged. FSR can sharpen low-resolution output.",
     "Video:", "  Output Scaling Mode:", "Nearest|Bilinear|FidelityFX Super Resolution", ""},
    {Category::audio, "Audio buffering",
     "Buffers sound to avoid dropouts at the cost of some latency.",
     "Audio:", "  Enable Buffering:", "false|true", "true"},
    {Category::audio, "Audio buffer duration",
     "Buffer length in milliseconds. A longer buffer can reduce crackle but adds latency.",
     "Audio:", "  Desired Audio Buffer Duration:", "34|50|75|100|125|150", "34", " ms"},
    {Category::audio, "Audio time stretching",
     "Adjusts sound playback when emulation cannot maintain speed. Requires audio buffering.",
     "Audio:", "  Enable Time Stretching:", "false|true", "false"},
    {Category::performance, "RSX FIFO fetch accuracy",
     "Fast reduces graphics synchronisation overhead. More precise modes can avoid rendering "
     "errors.",
     "Core:", "  RSX FIFO Fetch Accuracy:", "Fast|Atomic|Ordered & Atomic|PS3", ""},
    {Category::network, "Internet connection", "Allows the emulated console to use the network.",
     "Net:", "  Internet enabled:", "Disconnected|Connected", ""},
    {Category::network, "PSN status",
     "Chooses offline, simulated sign-in or RPCN. RPCN requires an account configured in PS5SX3.",
     "Net:", "  PSN status:", "Disconnected|Simulated|RPCN", ""},
    {Category::network, "UPnP",
     "Lets the emulator ask a compatible router to open multiplayer ports automatically.",
     "Net:", "  UPNP Enabled:", "false|true", ""},
};

std::vector<std::string_view> choices(std::string_view text)
{
    std::vector<std::string_view> out;
    while (!text.empty())
    {
        const auto separator = text.find('|');
        out.push_back(text.substr(0, separator));
        if (separator == std::string_view::npos)
            break;
        text.remove_prefix(separator + 1);
    }
    return out;
}

bool editable_value(const ProfileField &field, std::string_view value)
{
    const auto options = choices(field.options);
    if (std::find(options.begin(), options.end(), value) != options.end())
        return true;
    if (value.empty() ||
        (field.key != "  Resolution Scale:" && field.key != "  Desired Audio Buffer Duration:"))
        return false;
    int number = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), number);
    return parsed.ec == std::errc() && parsed.ptr == value.data() + value.size() &&
           (field.key == "  Resolution Scale:" ? supported_scale(number)
                                               : number >= 4 && number <= 250);
}

struct ScalarLocation
{
    std::size_t section_end = std::string_view::npos;
    std::string_view value;
    bool valid = true;
};

// Edit only the two-level block mappings emitted by PS5SX3. Unknown keys and
// comments remain byte-for-byte. Ambiguous YAML is left to the emulator.
ScalarLocation locate_field(std::string_view text, const ProfileField &field)
{
    ScalarLocation out;
    const auto key_name = [](std::string_view line)
    {
        auto key = line.substr(0, line.find(':'));
        const auto last = key.find_last_not_of(" \t");
        return last == std::string_view::npos ? std::string_view() : key.substr(0, last + 1);
    };
    bool active = false;
    for (std::size_t pos = 0; pos < text.size();)
    {
        auto end = text.find('\n', pos);
        if (end == std::string_view::npos)
            end = text.size();
        auto line = text.substr(pos, end - pos);
        if (pos == 0 && line.starts_with("\xef\xbb\xbf"))
            line.remove_prefix(3);
        const auto last = line.substr(0, line.find('#')).find_last_not_of(" \t\r");
        if (last != std::string_view::npos)
        {
            line = line.substr(0, last + 1);
            if (line.front() != ' ' && line.front() != '\t')
            {
                if (line.front() == '"' || line.front() == '\'' || line.front() == '{' ||
                    line.front() == '[' || line.front() == '%' || line.starts_with("---") ||
                    line.starts_with("..."))
                    return {std::string_view::npos, {}, false};
                active = line == field.section;
                if (key_name(line) == key_name(field.section))
                {
                    if (!active || out.section_end != std::string_view::npos)
                        return {std::string_view::npos, {}, false};
                    out.section_end = std::min(end + 1, text.size());
                }
            }
            else if (active)
            {
                const auto indent = line.find_first_not_of(" \t");
                if (indent < 2 || line.substr(0, indent).find('\t') != std::string_view::npos ||
                    (indent == 2 && line.substr(indent).starts_with("<<:")))
                    return {std::string_view::npos, {}, false};
                if (indent == 2 && (line[indent] == '"' || line[indent] == '\''))
                    return {std::string_view::npos, {}, false};
                if (indent == 2 && key_name(line.substr(indent)) == key_name(field.key.substr(2)))
                {
                    const auto colon = line.find(':');
                    const auto begin = colon == std::string_view::npos
                                           ? std::string_view::npos
                                           : line.find_first_not_of(" \t", colon + 1);
                    if (begin == std::string_view::npos || !out.value.empty())
                        return {std::string_view::npos, {}, false};
                    out.value = line.substr(begin);
                }
            }
        }
        pos = end + 1;
    }
    return out;
}

std::string yaml_value(const ProfileField &field, const std::string &value)
{
    return field.options.front() == 'f' ||
                   (field.options.front() >= '0' && field.options.front() <= '9')
               ? value
               : "\"" + value + "\"";
}

bool change_field(std::string &text, const ProfileField &field, const std::string &value)
{
    const auto location = locate_field(text, field);
    if (!location.valid || !editable_value(field, value))
        return false;
    if (!location.value.empty())
    {
        const auto old = unquote(location.value);
        text.replace(static_cast<std::size_t>(old.data() - text.data()), old.size(), value);
        return true;
    }
    const bool crlf = text.find("\r\n") != std::string::npos;
    const std::string newline = crlf ? "\r\n" : "\n";
    if (!text.empty() && text.back() != '\n')
        text += newline;
    const auto line = std::string(field.key) + " " + yaml_value(field, value) + newline;
    if (location.section_end == std::string_view::npos)
        text += std::string(field.section) + newline + line;
    else
    {
        // A section on the last line may have had no terminating newline.
        const auto at = location.section_end < text.size() && location.section_end != 0 &&
                                text[location.section_end - 1] != '\n'
                            ? text.size()
                            : location.section_end;
        text.insert(at, line);
    }
    return true;
}

constexpr std::size_t kProfileLimit = 128u << 10;

} // namespace

bool Ps5sx3Profile::open(const std::string &root, const std::string &serial,
                         const std::string &state_dir)
{
    *this = Ps5sx3Profile{};
    path_ = config_path(root, serial);
    if (path_.empty())
        return false;
    directory_ = root + "/game_configs";
    wiki_ = root + "/game_configs_wiki/config_" + serial + ".yml";
    if (!state_dir.empty())
        exchange_ = state_dir + "/ps5sx3-config-" + serial + ".yml";
    if (!load_current(baseline_, custom_))
        return false;
    save::read_file(wiki_, &recommended_, kProfileLimit);
    build_settings();
    return true;
}

bool Ps5sx3Profile::load_current(std::string &text, bool &exists) const
{
    struct stat info
    {
    };
    exists = ::stat(path_.c_str(), &info) == 0;
    if (!exists)
    {
        text.clear();
        return errno == ENOENT;
    }
    return S_ISREG(info.st_mode) && save::read_file(path_, &text, kProfileLimit);
}

void Ps5sx3Profile::build_settings()
{
    settings_.clear();
    for (const auto &f : kProfileFields)
    {
        const auto custom = locate_field(baseline_, f);
        const auto wiki = locate_field(recommended_, f);
        const auto actual = !custom.value.empty() ? unquote(custom.value) : unquote(wiki.value);
        const auto value = actual.empty() ? f.default_value : actual;
        settings_.push_back(
            {f.category, f.label, f.description, std::string(value), std::string(value),
             wiki.valid ? std::string(unquote(wiki.value)) : "", f.options,
             !custom.valid || (!actual.empty() && !editable_value(f, actual)), f.unit});
    }
}

bool Ps5sx3Profile::change(std::size_t row, int direction)
{
    if (row >= settings_.size() || (direction != -1 && direction != 1))
        return false;
    auto &entry = settings_[row];
    if (entry.locked)
        return false;
    const auto options = choices(entry.options);
    const auto it = std::find(options.begin(), options.end(), entry.value);
    const int count = static_cast<int>(options.size());
    const int next = it == options.end()
                         ? (direction > 0 ? 0 : count - 1)
                         : (static_cast<int>(it - options.begin()) + direction + count) % count;
    entry.value = options[next];
    return true;
}

bool Ps5sx3Profile::dirty() const
{
    return std::any_of(settings_.begin(), settings_.end(),
                       [](const auto &row) { return row.original != row.value; });
}

bool Ps5sx3Profile::has_recommended() const
{
    for (std::size_t i = 0; i < settings_.size(); ++i)
        if (!settings_[i].locked && editable_value(kProfileFields[i], settings_[i].recommended))
            return true;
    return false;
}

void Ps5sx3Profile::apply_recommended()
{
    for (std::size_t i = 0; i < settings_.size(); ++i)
        if (!settings_[i].locked && editable_value(kProfileFields[i], settings_[i].recommended))
            settings_[i].value = settings_[i].recommended;
}

void Ps5sx3Profile::reset_defaults()
{
    for (std::size_t i = 0; i < settings_.size(); ++i)
        if (!settings_[i].locked && !kProfileFields[i].default_value.empty())
            settings_[i].value = kProfileFields[i].default_value;
}

std::string Ps5sx3Profile::import_values()
{
    std::string text;
    if (exchange_.empty() || !save::read_file(exchange_, &text, kProfileLimit))
        return "No readable import file for this title";
    auto staged = settings_;
    bool loaded = false;
    for (std::size_t i = 0; i < staged.size(); ++i)
    {
        const auto location = locate_field(text, kProfileFields[i]);
        const auto value = unquote(location.value);
        if (!location.valid || (!value.empty() && !editable_value(kProfileFields[i], value)))
            return "Import contains an invalid or ambiguous setting";
        if (!value.empty() && !staged[i].locked)
        {
            staged[i].value = value;
            loaded = true;
        }
    }
    if (!loaded)
        return "Import contains no editable settings";
    settings_ = std::move(staged);
    return {};
}

std::string Ps5sx3Profile::export_config() const
{
    if (exchange_.empty() || !custom_)
        return "Save a custom profile before exporting";
    struct stat info
    {
    };
    if (::lstat(exchange_.c_str(), &info) == 0 || ::stat(exchange_.c_str(), &info) == 0)
        return "An exchange file already exists";
    return save::write_atomic(exchange_, baseline_);
}

std::string Ps5sx3Profile::backup() const
{
    std::string text;
    bool exists = false;
    if (!load_current(text, exists) || !exists)
        return "There is no readable custom profile to back up";
    return save::write_atomic(path_ + ".orion.bak", text);
}

std::string Ps5sx3Profile::write_profile(const std::string &text)
{
    std::string current;
    bool exists = false;
    if (!load_current(current, exists) || exists != custom_ || current != baseline_)
        return "Settings changed on disk. Reopen this screen to reload them";
    if (text.size() > kProfileLimit || !save::ensure_directory(directory_))
        return "Cannot write this profile";
    if (exists && !save::write_atomic(path_ + ".orion.bak", current).empty())
        return "Could not back up the current profile";
    const auto staged = path_ + ".orion-new";
    if (const auto error = save::write_atomic(staged, text); !error.empty())
        return "Could not stage the profile";
    if (std::rename(staged.c_str(), path_.c_str()) != 0)
    {
        std::remove(staged.c_str());
        return "Could not replace the profile safely";
    }
    baseline_ = text;
    custom_ = true;
    build_settings();
    return {};
}

std::string Ps5sx3Profile::save()
{
    if (!dirty())
        return {};
    auto next = baseline_;
    for (std::size_t i = 0; i < settings_.size(); ++i)
        if (settings_[i].original != settings_[i].value &&
            !change_field(next, kProfileFields[i], settings_[i].value))
            return "A changed field cannot be saved safely";
    return write_profile(next);
}

std::string Ps5sx3Profile::restore()
{
    std::string text;
    if (!save::read_file(path_ + ".orion.bak", &text, kProfileLimit))
        return "No local backup for this title";
    return write_profile(text);
}

std::string Ps5sx3Profile::enable_custom()
{
    if (custom_)
        return "A custom profile is already enabled";
    if (dirty())
        return save();
    // Pin the current effective scale without changing other inherited settings.
    for (std::size_t i = 0; i < settings_.size(); ++i)
    {
        if (kProfileFields[i].key != "  Resolution Scale:")
            continue;
        std::string next;
        if (change_field(next, kProfileFields[i], settings_[i].value))
            return write_profile(next);
    }
    return "The current resolution scale could not be saved safely";
}

std::string Ps5sx3Profile::use_emulator_defaults()
{
    std::string current;
    bool exists = false;
    if (!load_current(current, exists) || exists != custom_ || current != baseline_)
        return "Settings changed on disk. Reopen this screen to reload them";
    if (exists && (!save::write_atomic(path_ + ".orion.bak", current).empty() ||
                   std::remove(path_.c_str()) != 0))
        return "Could not safely disable this custom profile";
    baseline_.clear();
    custom_ = false;
    build_settings();
    return {};
}

} // namespace hui::orion

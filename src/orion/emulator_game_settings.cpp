// ORION Media Center - Per-game settings written to existing emulator configuration files.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "orion/emulator_game_settings.hpp"

#include "library/json.hpp"

#include "core/save_file.hpp"
#include "library/library.hpp"
#include "library/emulators.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <utility>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>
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
    if (root.empty() || !library::is_title_id(serial))
        return {};
    const std::string name = "/game_configs/config_" + serial + ".yml";
    const std::string nested = root + "/rpcs3";
    struct stat info = {};
    if (::stat((nested + name).c_str(), &info) == 0 && S_ISREG(info.st_mode))
        return nested + name;
    if (::stat((root + name).c_str(), &info) == 0 && S_ISREG(info.st_mode))
        return root + name;
    return (::stat((nested + "/game_configs").c_str(), &info) == 0 && S_ISDIR(info.st_mode)
                ? nested
                : root) +
           name;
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

std::string image_stem(std::string_view game)
{
    if (const auto slash = game.rfind('/'); slash != std::string_view::npos)
        game.remove_prefix(slash + 1);
    const auto dot = game.rfind('.');
    if (dot == std::string_view::npos || dot == 0 ||
        game.find_first_of("\\\r\n") != std::string_view::npos)
        return {};
    std::string extension(game.substr(dot + 1));
    for (char &c : extension)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c + ('a' - 'A'));
    if (extension != "iso" && extension != "chd" && extension != "cso" && extension != "zso" &&
        extension != "bin" && extension != "img")
        return {};
    const auto stem = game.substr(0, dot);
    if (stem == "." || stem == ".." || stem.size() > 235 ||
        std::any_of(stem.begin(), stem.end(), [](unsigned char c) { return c < 32; }))
        return {};
    return std::string(stem);
}

std::string ps5sx2_config_path(std::string_view game)
{
    const auto stem = image_stem(game);
    return stem.empty() ? std::string() : "/data/PCSX2/settings/" + stem + ".ini";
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
enum class SwanScope { game, global, account, account_info, info };

struct ProfileField
{
    Category category;
    const char *label;
    const char *description;
    std::string_view section, key, options, default_value;
    std::string_view unit = {};
    std::string_view labels = {};
    bool require_existing = false;
    SwanScope swan_scope = SwanScope::game;
    int swan_button = -1;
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
     "Video:", "  Output Scaling Mode:", "Nearest|Bilinear|FidelityFX Super Resolution|SGSR", ""},
    // Configuration names checked against the PS5SX3 executable. Enum
    // spellings and ranges match RPCS3's shared system configuration.
    {Category::graphics, "Base resolution", "Sets the emulated PS3 video mode.", "Video:",
     "  Resolution:", "1280x720|1920x1080|1920x1080i|720x480|720x480i|720x576|720x576i", ""},
    {Category::graphics, "Aspect ratio", "Sets the aspect ratio reported to the game.",
     "Video:", "  Aspect ratio:", "16:9|4:3", ""},
    {Category::graphics, "Frame limit", "Limits the game's rendered frame rate.",
     "Video:", "  Frame limit:", "Auto|PS3 Native|Off|30|50|60|120|Display|Infinite", ""},
    {Category::graphics, "VSync mode",
     "Controls how frame presentation synchronises with the display.",
     "Video:", "  VSync Mode:", "Disabled|Adaptive|Full", ""},
    {Category::graphics, "Anti-aliasing", "Controls multisample anti-aliasing.",
     "Video:", "  MSAA:", "Auto|Disabled", ""},
    {Category::graphics, "Shader mode", "Chooses how the emulator compiles and runs shaders.",
     "Video:", "  Shader Mode:",
     "Async Recompiler with Shader Interpreter|Async Recompiler (multi-threaded)|"
     "Legacy Recompiler (single-threaded)|Shader Interpreter only",
     ""},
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
    {Category::cpu,
     "Preferred SPU threads",
     "Limits the number of host threads used for heavy SPU work. Auto lets the emulator decide.",
     "Core:",
     "  Preferred SPU Threads:",
     "0|1|2|3|4|5|6",
     "0",
     {},
     "Auto|1|2|3|4|5|6",
     true},
    {Category::cpu,
     "SPU block size",
     "Larger translated blocks can improve speed. Safe is the conservative compatibility setting.",
     "Core:",
     "  SPU Block Size:",
     "Safe|Mega|Giga",
     "Safe",
     {},
     {},
     true},
    {Category::performance,
     "SPU loop detection",
     "Yields host CPU time when an SPU is waiting. It can affect timing in sensitive games.",
     "Core:",
     "  SPU loop detection:",
     "false|true",
     "false",
     {},
     {},
     true},
    {Category::graphics,
     "Anisotropic filtering",
     "Sharpens textures seen at an oblique angle. Higher levels cost more GPU time.",
     "Video:",
     "  Anisotropic Filter Override:",
     "0|2|4|8|16",
     "0",
     {},
     "Game default|2×|4×|8×|16×",
     true},
    {Category::graphics,
     "Write colour buffers",
     "Lets games read back colour buffer data. Some effects need it and it can reduce performance.",
     "Video:",
     "  Write Color Buffers:",
     "false|true",
     "false",
     {},
     {},
     true},
    {Category::performance,
     "Multithreaded RSX",
     "Spreads RSX work across host threads. Disable it if a game becomes unstable.",
     "Video:",
     "  Multithreaded RSX:",
     "false|true",
     "false",
     {},
     {},
     true},
    {Category::performance,
     "Disable disk shader cache",
     "Recompiles shaders instead of reusing saved results, which may increase startup stutter.",
     "Video:",
     "  Disable On-Disk Shader Cache:",
     "false|true",
     "false",
     {},
     {},
     true},
    {Category::network, "Internet connection", "Allows the emulated console to use the network.",
     "Net:", "  Internet enabled:", "Disconnected|Connected", ""},
    {Category::network, "PSN status",
     "Chooses offline, simulated sign-in or RPCN. RPCN requires an account configured in PS5SX3.",
     "Net:", "  PSN status:", "Disconnected|Simulated|RPCN", ""},
    {Category::network, "UPnP",
     "Lets the emulator ask a compatible router to open multiplayer ports automatically.",
     "Net:", "  UPNP Enabled:", "false|true", ""},
    {Category::graphics, "Stretch to display",
     "Fills the display even if its aspect ratio differs.",
     "Video:", "  Stretch To Display Area:", "false|true", ""},
    {Category::graphics, "Strict rendering", "Uses stricter rendering rules for compatibility.",
     "Video:", "  Strict Rendering Mode:", "false|true", ""},
    {Category::graphics, "Write depth buffer", "Writes depth data back for games that read it.",
     "Video:", "  Write Depth Buffer:", "false|true", ""},
    {Category::graphics, "Read colour buffers", "Reads colour buffer data from guest memory.",
     "Video:", "  Read Color Buffers:", "false|true", ""},
    {Category::graphics, "Read depth buffer", "Reads depth buffer data from guest memory.",
     "Video:", "  Read Depth Buffer:", "false|true", ""},
    {Category::graphics, "VBlank frequency",
     "Changes emulated display interrupts and can affect game speed.",
     "Video:", "  Vblank Rate:", "30|50|60|75|90|100|120|144|240", "", " Hz"},
    {Category::graphics, "VBlank NTSC fixup", "Uses NTSC timing for the emulated display.",
     "Video:", "  Vblank NTSC Fixup:", "false|true", ""},
    {Category::performance, "Disable vertex cache",
     "Bypasses the vertex cache for troubleshooting.",
     "Video:", "  Disable Vertex Cache:", "false|true", ""},
    {Category::performance, "Force CPU blit", "Runs supported graphics copies on the CPU.",
     "Video:", "  Force CPU Blit:", "false|true", ""},
    {Category::performance, "Strict texture flushing",
     "Tightens synchronisation of texture writes.",
     "Video:", "  Strict Texture Flushing:", "false|true", ""},
    {Category::performance, "Allow host GPU labels",
     "Lets the renderer synchronise GPU label updates on the host.",
     "Video:", "  Allow Host GPU Labels:", "false|true", ""},
    {Category::performance, "Accurate ZCULL statistics",
     "Uses more accurate occlusion query statistics.",
     "Video:", "  Accurate ZCULL stats:", "false|true", ""},
    {Category::cpu, "Accurate SPU DMA", "Uses more accurate SPU data transfers.",
     "Core:", "  Accurate SPU DMA:", "false|true", ""},
    {Category::cpu, "Accurate SPU reservations",
     "Uses more accurate SPU memory reservation behaviour.",
     "Core:", "  Accurate SPU Reservations:", "false|true", ""},
    {Category::audio, "Master volume", "Sets the emulated audio volume.",
     "Audio:", "  Master Volume:", "0|25|50|75|100|125|150|175|200", "", "%"},
    {Category::audio, "Time stretching threshold", "Sets when audio time stretching starts.",
     "Audio:", "  Time Stretching Threshold:", "25|50|60|70|75|80|90|100", "", "%"},
    {Category::system, "Emulate HDD read speed", "Applies emulated hard drive read timing.",
     "VFS:", "  Emulate HDD Read Speed:", "false|true", ""},
    {Category::system, "Emulate Blu-ray read speed", "Applies emulated disc drive read timing.",
     "VFS:", "  Emulate BD-ROM Read Speed:", "false|true", ""},
    {Category::controller, "Pad handler mode", "Chooses how the emulator polls controller input.",
     "Input/Output:", "  Pad handler mode:", "Single-threaded|Multi-threaded", ""},
    {Category::controller, "Background input",
     "Allows the game to receive input in the background.",
     "Input/Output:", "  Background input enabled:", "false|true", ""},
    {Category::controller, "Overlay input for player one",
     "Restricts overlay input to the first controller.",
     "Input/Output:", "  Lock overlay input to player one:", "false|true", ""},
    {Category::system, "PS3 confirm button", "Changes the confirm button in the emulated PS3.",
     "System:", "  Enter button assignment:", "Enter with cross|Enter with circle", ""},
    {Category::system, "PS3 date format", "Controls the date format reported to the game.",
     "System:", "  Date Format:", "yyyymmdd|ddmmyyyy|mmddyyyy", ""},
    {Category::saves, "Savestate-compatible SPU mode",
     "Trades performance for improved SPU savestate compatibility.",
     "Savestate:", "  Compatible Savestate Mode:", "false|true", ""},
    {Category::saves, "Start paused", "Pauses emulation at the first frame.",
     "Savestate:", "  Start Paused:", "false|true", ""},

};

// PS5SX2's on-console options and boot reader, Swordpdf/PS5SX2 at
// 6ca7271e90ae0b7907d602fdd2543ba1796edfb6.
constexpr ProfileField kPs2Fields[] = {
    {Category::cheats,
     "Enable Cheats",
     "Enables selected PS5SX2 cheat groups for this game.",
     {},
     "EmuCore/EnableCheats",
     "false|true",
     "false"},
    {Category::cpu,
     "EE rounding",
     "Changes Emotion Engine floating-point rounding. Use the game's verified recommendation if "
     "one exists.",
     {},
     "EmuCore/CPU/FPU.Roundmode",
     "0|1|2|3",
     "3",
     {},
     "Nearest|Negative|Positive|Chop"},
    {Category::cpu,
     "VU0 rounding",
     "Changes vector-unit rounding and may affect geometry, animation or physics.",
     {},
     "EmuCore/CPU/VU0.Roundmode",
     "0|1|2|3",
     "3",
     {},
     "Nearest|Negative|Positive|Chop"},
    {Category::cpu,
     "VU1 rounding",
     "Changes VU1 rounding for geometry calculations. Game database fixes may take precedence.",
     {},
     "EmuCore/CPU/VU1.Roundmode",
     "0|1|2|3",
     "3",
     {},
     "Nearest|Negative|Positive|Chop"},
    {Category::graphics,
     "Renderer",
     "Software uses the CPU and can fix graphics errors at a performance cost. The game must "
     "restart.",
     {},
     "PS5SX2/Renderer",
     "Hardware|Software",
     "Hardware"},
    {Category::graphics,
     "Internal resolution",
     "Higher multipliers sharpen geometry and increase GPU load.",
     {},
     "upscale_multiplier",
     "1|2|3|4|5|6|8|10",
     "1",
     "× native"},
    {Category::graphics,
     "Texture filtering",
     "PS2 respects the game's filtering. Forced bilinear can affect sprites and full-screen "
     "effects.",
     {},
     "filter",
     "0|2|1|3",
     "2",
     {},
     "Nearest|PS2|Forced bilinear|Exclude sprites"},
    {Category::graphics,
     "Anisotropic filtering",
     "Sharpens textures at an angle. Higher values may cost GPU time.",
     {},
     "MaxAnisotropy",
     "0|2|4|8|16",
     "0",
     {},
     "Off|2×|4×|8×|16×"},
    {Category::graphics,
     "Mipmapping",
     "Uses smaller textures at a distance to reduce flicker.",
     {},
     "hw_mipmap",
     "false|true",
     "true"},
    {Category::rendering,
     "Blending accuracy",
     "Higher settings can correct effects but increase GPU load.",
     {},
     "accurate_blending_unit",
     "0|1|2|3",
     "1",
     {},
     "Minimum|Basic|Medium|High"},
    {Category::rendering,
     "Dithering",
     "Unscaled reproduces the PS2 pattern. Forced 32-bit can reduce visible banding.",
     {},
     "dithering_ps2",
     "0|1|2|3",
     "2",
     {},
     "Off|Scaled|Unscaled|Force 32-bit"},
    {Category::rendering,
     "GPU readbacks",
     "Relaxing GPU readbacks can improve speed but can remove or break effects.",
     {},
     "HWDownloadMode",
     "0|1|3|4",
     "0",
     {},
     "Accurate|Whole area|Don't wait|Skip"},
    {Category::display,
     "Aspect ratio",
     "Controls how the game image fits the display.",
     {},
     "AspectRatio",
     "Auto 4:3/3:2|4:3|16:9|Stretch",
     "Auto 4:3/3:2"},
    {Category::display,
     "Display filter",
     "Applies the selected output filter. FSR sharpens the presentation.",
     {},
     "TVShader",
     "0|6|7|5|1|2|3",
     "0",
     {},
     "Classic|FSR|FSR soft|CRT|Scanlines|VHS soft|VHS"},
    {Category::display,
     "CRT shape",
     "Changes the CRT filter between a curved tube and a flat screen.",
     {},
     "PS5SX2/CrtFlat",
     "false|true",
     "false",
     {},
     "Curved|Flat"},
    {Category::display,
     "Widescreen patches",
     "Allows PS5SX2 to use a widescreen patch when it has one for this game.",
     {},
     "EmuCore/EnableWideScreenPatches",
     "false|true",
     "false"},
    {Category::performance,
     "Game speed",
     "Changes emulation speed, including timing and audio. It is a speed multiplier.",
     {},
     "Framerate/NominalScalar",
     "0.5|0.75|1|1.2|1.5|2",
     "1",
     {},
     "50%|75%|100%|120%|150%|200%"},
    {Category::performance,
     "Frame generation",
     "Experimental interpolation. The game must restart, and output depends on the TV and game "
     "speed.",
     {},
     "PS5SX2/FrameGeneration",
     "false|true",
     "false"},
    {Category::performance,
     "120 Hz output",
     "Allows 120 Hz output with frame generation and a compatible TV.",
     {},
     "PS5SX2/Game120Hz",
     "false|true",
     "true"},
    {Category::performance,
     "Performance overlay",
     "Shows the current game frame rate and optionally emulated processor load.",
     {},
     "PS5SX2/Overlay",
     "0|1|2",
     "2",
     {},
     "Off|FPS|FPS and load"},
    {Category::performance,
     "FPS graph",
     "Displays recent frame-rate history.",
     {},
     "PS5SX2/FpsGraph",
     "false|true",
     "false"},
    {Category::speedhacks,
     "EE cycle rate",
     "Changes the emulated CPU clock. Non-default settings can cause timing problems.",
     {},
     "EmuCore/Speedhacks/EECycleRate",
     "-3|-2|-1|0|1|2|3",
     "0",
     {},
     "50%|60%|75%|100%|130%|180%|300%"},
    {Category::speedhacks,
     "EE cycle skip",
     "Skips emulated CPU work. Higher settings may make motion or audio uneven.",
     {},
     "EmuCore/Speedhacks/EECycleSkip",
     "0|1|2|3",
     "0",
     {},
     "Off|Mild|Moderate|Maximum"},
    {Category::speedhacks,
     "Multi-threaded VU1",
     "Uses a separate CPU thread for VU1. Timing-sensitive games may behave differently.",
     {},
     "EmuCore/Speedhacks/vuThread",
     "false|true",
     "false"},
    {Category::controller,
     "Vibration",
     "Enables the game's controller rumble.",
     {},
     "PS5SX2/Rumble",
     "false|true",
     "true"},
    {Category::controller,
     "Vibration strength",
     "Scales rumble. Strength is limited by the physical controller.",
     {},
     "PS5SX2/RumbleStrength",
     "0.25|0.5|0.75|1|1.25|1.5|2",
     "1",
     {},
     "25%|50%|75%|100%|125%|150%|200%"},
    {Category::controller,
     "Swap analogue sticks",
     "Exchanges the left and right analogue inputs presented to the game.",
     {},
     "PS5SX2/SwapSticks",
     "false|true",
     "false"},
    {Category::controller,
     "Multitap",
     "Assigns the virtual adapter to a controller port. Changes take effect at game start.",
     {},
     "PS5SX2/Multitap",
     "0|1|2",
     "0",
     {},
     "Off|Port 1|Port 2"},
    {Category::system,
     "Fast boot",
     "Skips the PS2 startup sequence. Disable it for games that need the full BIOS boot.",
     {},
     "EmuCore/EnableFastBoot",
     "false|true",
     "true"},
    {Category::system,
     "Game language",
     "Sets the system language reported to games that support more than one language.",
     {},
     "PS5SX2/GameLanguage",
     "-1|0|1|2|3|4|5|6|7",
     "-1",
     {},
     "PS5 language|Japanese|English|French|Spanish|German|Italian|Dutch|Portuguese"},
    {Category::system,
     "Network adapter",
     "Exposes the virtual network adapter. Its connection settings are configured inside the game.",
     {},
     "DEV9/Eth/EthEnable",
     "false|true",
     "true"},
    {Category::system,
     "PS2 hard drive",
     "Allows games to use a compatible hard-drive image already configured in PS5SX2.",
     {},
     "DEV9/Hdd/HddEnable",
     "false|true",
     "false"},
    {Category::memory_cards,
     "Memory card slot 1",
     "Connects the selected card to slot 1.",
     {},
     "MemoryCards/Slot1_Enable",
     "false|true",
     "true"},
    {Category::memory_cards,
     "Memory card slot 2",
     "Connects the selected card to slot 2.",
     {},
     "MemoryCards/Slot2_Enable",
     "false|true",
     "true"},
    {Category::memory_cards,
     "Slot 1 card file",
     "Select a card from PS5SX2’s memcards folder or follow the emulator defaults.",
     {},
     "MemoryCards/Slot1_Filename",
     "@global",
     "@global"},
    {Category::memory_cards,
     "Slot 2 card file",
     "Select a card from PS5SX2’s memcards folder or follow the emulator defaults.",
     {},
     "MemoryCards/Slot2_Filename",
     "@global",
     "@global"},
    {Category::textures,
     "Texture replacements",
     "Loads a compatible PNG or DDS pack installed for the game's serial in PS5SX2's textures "
     "folder.",
     {},
     "LoadTextureReplacements",
     "false|true",
     "false"},
    {Category::audio,
     "Game volume",
     "",
     {},
     "SPU2/Output/StandardVolume",
     "0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15|16|17|18|19|20|21|22|23|24|25|26|27|28|29|30|31|32|33|"
     "34|35|36|37|38|39|40|41|42|43|44|45|46|47|48|49|50|51|52|53|54|55|56|57|58|59|60|61|62|63|64|"
     "65|66|67|68|69|70|71|72|73|74|75|76|77|78|79|80|81|82|83|84|85|86|87|88|89|90|91|92|93|94|95|"
     "96|97|98|99|100",
     "100"},
    {Category::audio,
     "Fast-forward volume",
     "",
     {},
     "SPU2/Output/FastForwardVolume",
     "0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15|16|17|18|19|20|21|22|23|24|25|26|27|28|29|30|31|32|33|"
     "34|35|36|37|38|39|40|41|42|43|44|45|46|47|48|49|50|51|52|53|54|55|56|57|58|59|60|61|62|63|64|"
     "65|66|67|68|69|70|71|72|73|74|75|76|77|78|79|80|81|82|83|84|85|86|87|88|89|90|91|92|93|94|95|"
     "96|97|98|99|100",
     "100"},
    {Category::audio, "Mute", "", {}, "SPU2/Output/OutputMuted", "false|true", "false"},
    {Category::audio,
     "Synchronization",
     "",
     {},
     "SPU2/Output/SyncMode",
     "Disabled|TimeStretch",
     "TimeStretch"},
    {Category::game_fixes,
     "Enable manual hardware fixes",
     "Use per-game renderer fixes.",
     {},
     "UserHacks",
     "false|true",
     "false"},
    {Category::game_fixes,
     "CPU framebuffer conversion",
     "Applies when manual hardware fixes are enabled.",
     {},
     "UserHacks_CPU_FB_Conversion",
     "false|true",
     "false"},
    {Category::game_fixes,
     "Read texture cache on close",
     "Applies when manual hardware fixes are enabled.",
     {},
     "UserHacks_ReadTCOnClose",
     "false|true",
     "false"},
    {Category::game_fixes,
     "Disable depth support",
     "Applies when manual hardware fixes are enabled.",
     {},
     "UserHacks_DisableDepthSupport",
     "false|true",
     "false"},
    {Category::game_fixes,
     "Disable partial invalidation",
     "Applies when manual hardware fixes are enabled.",
     {},
     "UserHacks_DisablePartialInvalidation",
     "false|true",
     "false"},
    {Category::game_fixes,
     "Align sprites",
     "Applies when manual hardware fixes are enabled.",
     {},
     "UserHacks_align_sprite_X",
     "false|true",
     "false"},
    {Category::game_fixes,
     "Merge sprites",
     "Applies when manual hardware fixes are enabled.",
     {},
     "UserHacks_merge_pp_sprite",
     "false|true",
     "false"},
    {Category::game_fixes,
     "Force even sprite positions",
     "Applies when manual hardware fixes are enabled.",
     {},
     "UserHacks_ForceEvenSpritePosition",
     "false|true",
     "false"},
    {Category::game_fixes,
     "Native palette drawing",
     "Applies when manual hardware fixes are enabled.",
     {},
     "UserHacks_NativePaletteDraw",
     "false|true",
     "false"},
    {Category::game_fixes,
     "Estimate texture region",
     "Applies when manual hardware fixes are enabled.",
     {},
     "UserHacks_EstimateTextureRegion",
     "false|true",
     "false"},
    {Category::game_fixes,
     "Draw buffering",
     "Applies when manual hardware fixes are enabled.",
     {},
     "UserHacks_DrawBuffering",
     "false|true",
     "false"},
    {Category::game_fixes,
     "Rewrite large texture coordinates",
     "Applies when manual hardware fixes are enabled.",
     {},
     "UserHacks_RewriteLargeST",
     "false|true",
     "false"},
    {Category::game_fixes, "Half-pixel offset",
     "Aligns effects that shift when upscaled.", {}, "UserHacks_HalfPixelOffset",
     "0|1|2|3|4|5", "0", {},
     "Off|Normal (vertex)|Special (texture)|Special (aggressive)|Align to native|Native + texture offset"},
    {Category::game_fixes, "Native scaling",
     "Draws affected effects at native resolution before upscaling.", {}, "UserHacks_native_scaling",
     "0|1|2|3|4", "0", {}, "Off|Normal|Aggressive|Normal (keep upscale)|Aggressive (keep upscale)"},
    {Category::game_fixes, "Round sprite",
     "Rounds 2D sprite texture coordinates to reduce seams.", {}, "UserHacks_round_sprite_offset",
     "0|1|2", "0", {}, "Off|Half|Full"},
    {Category::game_fixes, "Bilinear upscale",
     "Controls how the renderer samples bilinear textures when upscaling.", {}, "UserHacks_BilinearHack",
     "0|1|2", "0", {}, "Auto|Bilinear|Nearest"},
    {Category::game_fixes, "Texture offset X",
     "Offsets texture sampling horizontally in thousandths of a texel.", {}, "UserHacks_TCOffsetX",
     "0|100|200|250|300|400|500|525|550|600|700|750|800|900|1000", "0"},
    {Category::game_fixes, "Texture offset Y",
     "Offsets texture sampling vertically in thousandths of a texel.", {}, "UserHacks_TCOffsetY",
     "0|100|200|250|300|400|500|525|550|600|700|750|800|900|1000", "0"},
    {Category::game_fixes, "Auto flush",
     "Finishes a draw before it reads the target it is drawing to.", {}, "UserHacks_AutoFlushLevel",
     "0|1|2", "0", {}, "Off|Sprites|All"},
    {Category::game_fixes, "Texture inside target",
     "Allows textures to be read from inside an existing render target.", {}, "UserHacks_TextureInsideRt",
     "0|1|2", "0", {}, "Off|Inside|Merge"},
    {Category::game_fixes, "Skip draws: start",
     "First draw to skip when an incompatible effect covers the picture.", {}, "UserHacks_SkipDraw_Start",
     "0|1|2|3|4|5|6|7|8|9|10|15|20|30|50|100", "0"},
    {Category::game_fixes, "Skip draws: end",
     "Last draw to skip. PS5SX2 raises this to the start when it is lower.", {}, "UserHacks_SkipDraw_End",
     "0|1|2|3|4|5|6|7|8|9|10|15|20|30|50|100", "0"},
};

// PPSSPP 1.20.4 fields marked PER_GAME and exposed by PSP5's settings.
constexpr ProfileField kPspFields[] = {
    {Category::graphics,
     "Internal resolution",
     "Renders at a multiple of the PSP resolution. Higher values increase GPU load.",
     "[Graphics]",
     "InternalResolution",
     "0|1|2|3|4|5",
     "0",
     {},
     "Auto|1×|2×|3×|4×|5×"},
    {Category::graphics, "Vertical sync",
     "Synchronises presentation to reduce tearing. This can increase latency.", "[Graphics]",
     "VerticalSync", "False|True", "True"},
    {Category::performance, "Frame skip",
     "Skips rendered frames to reduce GPU load. Higher values reduce motion smoothness.",
     "[Graphics]", "FrameSkip", "0|1|2|3|4", "0"},
    {Category::performance, "Automatic frame skip",
     "Lets the emulator skip frames when rendering cannot keep up.", "[Graphics]", "AutoFrameSkip",
     "False|True", "False"},
    {Category::audio, "Sound", "Controls whether this game outputs audio.", "[Sound]", "Enable",
     "False|True", "True"},
    {Category::graphics,
     "Texture filtering",
     "Controls how textures are sampled.",
     "[Graphics]",
     "TextureFiltering",
     "1|2|3|4",
     "1",
     {},
     "Auto|Nearest|Linear|Auto, max quality"},
    {Category::graphics,
     "Anisotropic filtering",
     "Sharpens textures viewed at an angle.",
     "[Graphics]",
     "AnisotropyLevel",
     "0|1|2|3|4",
     "4",
     {},
     "Off|2×|4×|8×|16×"},
    {Category::graphics,
     "Texture upscaling",
     "Scales the game's textures before rendering.",
     "[Graphics]",
     "TexScalingLevel",
     "1|2|3|4|5",
     "1",
     {},
     "Off|2×|3×|4×|5×"},
    {Category::graphics,
     "Texture scaling type",
     "Chooses the upscaling algorithm.",
     "[Graphics]",
     "TexScalingType",
     "0|1|2|3",
     "0",
     {},
     "xBRZ|Hybrid|Bicubic|Hybrid + Bicubic"},
    {Category::graphics, "Texture deposterize", "Smooths colour steps before texture upscaling.",
     "[Graphics]", "TexDeposterize", "False|True", "False"},
    {Category::performance, "Skip buffer effects", "Speeds up rendering at the cost of effects.",
     "[Graphics]", "SkipBufferEffects", "False|True", "False"},
    {Category::performance, "Hardware transform", "Moves vertex transformation to the GPU.",
     "[Graphics]", "HardwareTransform", "False|True", "True"},
    {Category::performance, "Software skinning", "Computes skeletal animation on the CPU.",
     "[Graphics]", "SoftwareSkinning", "False|True", "True"},
    {Category::graphics, "MSAA", "Smooths geometry edges when buffer effects are enabled.",
     "[Graphics]", "MultiSampleLevel", "0|1|2|3|4", "0", {}, "Off|2×|4×|8×|16×"},
    {Category::graphics, "Smart 2D filtering", "Keeps flat interfaces and text sharp.",
     "[Graphics]", "Smart2DTexFiltering", "False|True", "False"},
    {Category::graphics, "Crop to 16:9", "Trims the top and bottom to fill a 16:9 display.",
     "[Graphics]", "DisplayCropTo16x9", "False|True", "True"},
    {Category::performance, "Lazy texture caching",
     "Checks textures less often. This can cause rendering problems in some games.",
     "[Graphics]", "TextureBackoffCache", "False|True", "False"},
    {Category::audio, "Game volume", "Controls the volume of this game.",
     "[Sound]", "GameVolume", "0|5|10|15|20|25|30|35|40|45|50|55|60|65|70|75|80|85|90|95|100",
     "100", "%"},
    {Category::graphics, "Show frame rate", "Shows PSP5’s frame-rate counter.",
     "[Graphics]", "iShowStatusFlags", "0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15", "0"},
    {Category::performance, "Fast-forward speed", "Limits fast-forward speed as a percentage.",
     "[Graphics]", "AnalogFrameRate",
     "0|100|150|200|240|250|300|350|400|450|500|550|600|650|700|750|800|850|900|950|1000", "240", "%"},
    {Category::system, "Game language", "Language reported to the game by the emulated PSP.",
     "[SystemParam]", "GameLanguage", "-1|0|1|2|3|4|5|6|7|8|9|10|11", "-1", {},
     "Automatic|Japanese|English|French|Spanish|German|Italian|Dutch|Portuguese|Russian|Korean|Traditional Chinese|Simplified Chinese"},

};

// Porpoise's frontend directly overlays these values before booting Dolphin.
constexpr ProfileField kPorpoiseFields[] = {
    {Category::graphics,
     "Internal resolution",
     "Higher resolutions sharpen edges and increase GPU load.",
     {},
     "resolution",
     "1|2|3|4|5|6",
     "3",
     "×"},
    {Category::graphics,
     "Anisotropic filtering",
     "Sharpens textures at oblique angles.",
     {},
     "anisotropy",
     "0|1|2|3|4",
     "2",
     {},
     "1×|2×|4×|8×|16×"},
    {Category::graphics,
     "VSync",
     "Synchronises frames to the TV refresh to reduce tearing.",
     {},
     "vsync",
     "0|1",
     "1",
     {},
     "Off|On"},
    {Category::performance,
     "Dual core",
     "Runs CPU and GPU emulation separately. Some games need this disabled.",
     {},
     "dual_core",
     "0|1",
     "1",
     {},
     "Off|On"},
    {Category::performance,
     "Wait for shaders",
     "Builds known shaders at startup to reduce interruptions in play.",
     {},
     "wait_shaders",
     "0|1",
     "1",
     {},
     "Off|On"},
    {Category::audio,
     "Volume",
     "Adjusts the game's audio output.",
     {},
     "volume",
     "0|1|2|3|4|5|6|7|8|9|10",
     "10",
     {},
     "0%|10%|20%|30%|40%|50%|60%|70%|80%|90%|100%"},
    {Category::controller,
     "Vibration",
     "Enables vibration for compatible controllers.",
     {},
     "rumble",
     "0|1",
     "1",
     {},
     "Off|On"},
    {Category::textures,
     "Custom textures",
     "Loads installed texture replacements for this disc.",
     {},
     "custom_textures",
     "0|1",
     "0",
     {},
     "Off|On"},
    {Category::cheats,
     "Cheats",
     "Allows Dolphin to load enabled cheat codes for this game.",
     {},
     "cheats",
     "0|1",
     "0",
     {},
     "Off|On"},
    {Category::graphics, "Aspect ratio", {}, {}, "aspect", "0|1|2|3", "3", {}, "Automatic|16:9|4:3|Stretch"},
    {Category::graphics, "Crop overscan", {}, {}, "crop_overscan", "0|1", "0", {}, "Off|On"},
    {Category::graphics, "Pixel lighting", {}, {}, "pixel_lighting", "0|1", "0", {}, "Off|On"},
    {Category::graphics, "Disable fog", {}, {}, "disable_fog", "0|1", "0", {}, "Off|On"},
    {Category::graphics, "Texture cache accuracy", {}, {}, "texture_cache", "0|1|2", "0", {}, "Fast|Middle|Safe"},
    {Category::performance, "Skip duplicate frames", {}, {}, "skip_dupes", "0|1", "1", {}, "Off|On"},
    {Category::audio, "Accurate DSP", {}, {}, "dsp_accurate", "0|1", "0", {}, "Off|On"},
    {Category::audio, "Audio buffer", {}, {}, "audio_buffer", "0|1|2", "1", {}, "Low|Normal|Safe"},
    {Category::audio, "Stretch audio", {}, {}, "audio_stretch", "0|1", "0", {}, "Off|On"},
    {Category::audio, "Pull audio from mixer", {}, {}, "audio_pull", "0|1", "1", {}, "Off|On"},
    {Category::audio, "Fill audio gaps", {}, {}, "audio_fill", "0|1", "1", {}, "Off|On"},
    {Category::audio, "Wii Remote speaker", {}, {}, "wiimote_speaker", "0|1|2", "0", {}, "Off|TV|Controller"},
    {Category::audio, "Microphone", {}, {}, "microphone", "0|1", "0", {}, "Off|On"},
    {Category::controller, "Adaptive trigger strength", {}, {}, "trigger_feel", "0|1|2|3", "2", {}, "Off|Light|Firm|Extra firm"},
    {Category::controller, "Wii controller", {}, {}, "wii_controller", "0|1|2|3|4|5", "0", {}, "Remote and Nunchuk|Remote|Sideways Remote|Classic|Two controllers|GameCube"},
    {Category::controller, "Invert Wii pointer X", {}, {}, "wii_invert_x", "0|1", "0", {}, "Off|On"},
    {Category::controller, "Invert Wii pointer Y", {}, {}, "wii_invert_y", "0|1", "0", {}, "Off|On"},
    {Category::saves, "Fast save states", {}, {}, "fast_states", "0|1", "1", {}, "Off|On"},
    {Category::saves, "Quick resume", {}, {}, "quick_resume", "0|1", "0", {}, "Off|On"},
    {Category::saves, "Quick save slot", {}, {}, "quick_slot", "0|1|2|3", "0", {}, "Slot 1|Slot 2|Slot 3|Slot 4"},
    {Category::saves, "Screenshot button shortcut", {}, {}, "shot_buttons", "0|1", "1", {}, "Off|On"},
    {Category::system, "Console type", {}, {}, "console", "0|1|2", "0", {}, "Automatic|GameCube|Wii"},
    {Category::system, "Wii widescreen setting", {}, {}, "wii_widescreen", "0|1", "1", {}, "Off|On"},
    {Category::system, "PAL 60 Hz", {}, {}, "pal60", "0|1", "1", {}, "Off|On"},
    {Category::system, "Boot Wii Menu", {}, {}, "wii_menu_boot", "0|1", "0", {}, "Off|On"},
    {Category::system, "Use GameCube BIOS", {}, {}, "gc_bios", "0|1", "0", {}, "Off|On"},
    {Category::system, "Wii online services", {}, {}, "wii_online", "0|1", "0", {}, "Off|On"},
};

// These are frontend keys. SwanStation core options have separate inheritance rules.
#include "orion/swanstation_fields.inc"

// Genesis Plus GX PS5 applies these keys from its per-ROM INI (4565dac).
constexpr ProfileField kCapyFields[] = {
    {Category::graphics, "Phone screen", {}, {}, "screen",
     "auto|240x320|176x220|176x208|128x160|320x240|640x360|360x640|480x800|800x480", "auto", {},
     "Auto|240×320|176×220|176×208|128×160|320×240|640×360|360×640|480×800|800×480"},
    {Category::graphics, "Picture", {}, {}, "picture", "sharp|full", "sharp", {}, "Sharp|Full height"},
    {Category::performance, "Emulation speed", {}, {}, "speed", "phone|turbo", "phone", {}, "Phone|Turbo"},
};
constexpr ProfileField k_supermodelFields[] = {
    {Category::graphics, "Widescreen", {}, {}, "WideScreen", "0|1", "1", {}, "Off|On"},
    {Category::graphics, "Supersampling", {}, {}, "Supersampling", "1|2|3|4", "1", {}, "1×|2×|3×|4×"},
    {Category::graphics, "Wide background", {}, {}, "WideBackground", "0|1", "1", {}, "Off|On"},
    {Category::graphics, "Stretch", {}, {}, "Stretch", "0|1", "0", {}, "Off|On"},
    {Category::graphics, "2D layer upscaling", {}, {}, "UpscaleMode", "0|1|2|3", "2", {},
     "Sharp|Biquintic|Bilinear|Bicubic"},
    {Category::graphics, "CRT colour correction", {}, {}, "CRTcolors", "0|1|2|3|4|5", "0", {}},
    {Category::graphics, "Vertical sync", {}, {}, "VSync", "0|1", "1", {}, "Off|On"},
    {Category::graphics, "Show frame rate", {}, {}, "ShowFrameRate", "0|1", "0", {}, "Off|On"},
    {Category::audio, "Sound emulation", {}, {}, "EmulateSound", "0|1", "1", {}, "Off|On"},
    {Category::audio, "Digital sound board", {}, {}, "EmulateDSB", "0|1", "1", {}, "Off|On"},
    {Category::performance, "Frame limiter", {}, {}, "Throttle", "0|1", "1", {}, "Off|On"},
    {Category::audio, "Music volume", {}, {}, "MusicVolume", "0|25|50|75|100", "100", {}, ""},
    {Category::audio, "Sound volume", {}, {}, "SoundVolume", "0|25|50|75|100", "100", {}, ""},
};
constexpr auto kRetroCrtChoices =
    "Off|CRT Easymode style|crt-lottes|crt-lottes-fast|crt-1tap|crt-2tap|crt-hyllian-fast|crt-nobody|"
    "newpixie-mini|crt-blurPi-sharp|crt-blurPi-soft|monoCRT";
constexpr auto kRetroPadChoices = "Cross|Circle|Square|Triangle|L1|R1|Options|Touchpad|None";

constexpr ProfileField k_fceuxs5Fields[] = {
    {Category::graphics, "CRT shader", {}, {}, "shader", "0|1|2|3|4|5|6|7|8|9|10|11", "1", {},
     kRetroCrtChoices},
    {Category::graphics, "Scaling", {}, {}, "scale", "0|1|2", "0", {}, "Fit|Integer|Stretch"},
    {Category::graphics, "Aspect ratio", {}, {}, "aspect", "0|1|2|3", "0", {},
     "TV (8:7 pixels)|4:3|Square pixels|16:9"},
    {Category::graphics, "Palette", {}, {}, "palette", "0|1|2|3|4|5|6|7|8", "0", {},
     "Mesen|Nestopia RGB|Original Hardware|PVM Style|Unsaturated v6|Nostalgia|Hybrid|NTSC|FCEUX"},
    {Category::graphics, "Upscaler", {}, {}, "upscaler", "0|1|2|3|4|5|6|7|8|9|10|11|12", "0", {},
     "Off|hq2x|hq3x|Scale2x|Scale3x|NTSC composite|NTSC S-Video|NTSC RGB|NTSC monochrome|Prescale 2×|Prescale 3×|Prescale 4×|PAL blend"},
    {Category::graphics, "Overscan", {}, {}, "borders", "0|1|2", "0", {},
     "Hide top and bottom|Show everything|Hide all edges"},
    {Category::graphics, "Show FPS", {}, {}, "show_fps", "0|1", "0", {}, "Off|On"},
    {Category::audio, "Sound quality", {}, {}, "sound_quality", "0|1|2", "2", {},
     "Low|High|Very high"},
    {Category::performance, "Fast-forward speed", {}, {}, "ff_speed",
     "150|200|250|300|350|400|450|500|550|600|650|700|750|800|850|900|950|1000|0", "300", {},
     "150%|200%|250%|300%|350%|400%|450%|500%|550%|600%|650%|700%|750%|800%|850%|900%|950%|1000%|Unlimited"},
    {Category::system, "Console region", {}, {}, "region", "0|1|2|3", "0", {},
     "Auto|NTSC|PAL|Dendy"},
    {Category::system, "RAM at power-on", {}, {}, "ram_state", "0|1|2", "0", {},
     "FCEUX pattern|All FF|All 00"},
    {Category::system, "Correct ROM headers", {}, {}, "header_db", "0|1", "1", {}, "Off|On"},
    {Category::controller, "Four-player adapter", {}, {}, "four_player", "0|1|2|3", "0", {},
     "Auto|Off|NES Four Score|Famicom adapter"},
    {Category::controller, "Turbo speed", {}, {}, "turbo", "0|1|2|3|4|5|6|7", "2", {},
     "30 presses/s|20 presses/s|15 presses/s|10 presses/s|6 presses/s|4 presses/s|2 presses/s|1 press/s"},
    {Category::graphics, "Smooth picture", {}, {}, "smooth", "0|1", "0", {}, "Off|On"},
    {Category::graphics, "Scanlines", {}, {}, "scanlines", "0|1", "0", {}, "Off|On"},
    {Category::graphics, "Remove sprite limit", {}, {}, "no_sprite_limit", "0|1", "1", {}, "Off|On"},
    {Category::graphics, "Blend frames", {}, {}, "frame_blend", "0|1", "0", {}, "Off|On"},
    {Category::system, "Apply matching patch", {}, {}, "auto_patch", "0|1", "1", {}, "Off|On"},
    {Category::performance, "Rewind", {}, {}, "rewind", "0|1", "1", {}, "Off|On"},
    {Category::audio, "Audio output", {}, {}, "audio", "0|1", "1", {}, "Off|On"},
    {Category::audio, "Volume", {}, {}, "volume", "0|10|20|30|40|50|60|70|80|90|100", "100", "%"},
    {Category::audio, "Low-pass filter", {}, {}, "lowpass", "0|1", "0", {}, "Off|On"},
    {Category::controller, "A mapping", {}, {}, "btn_a", "0|1|2|3|4|5|6|7|8", "1", {},
     kRetroPadChoices},
    {Category::controller, "B mapping", {}, {}, "btn_b", "0|1|2|3|4|5|6|7|8", "0", {},
     kRetroPadChoices},
    {Category::controller, "Turbo A mapping", {}, {}, "btn_turbo_a", "0|1|2|3|4|5|6|7|8", "3", {},
     kRetroPadChoices},
    {Category::controller, "Turbo B mapping", {}, {}, "btn_turbo_b", "0|1|2|3|4|5|6|7|8", "2", {},
     kRetroPadChoices},
    {Category::controller, "Start mapping", {}, {}, "btn_start", "0|1|2|3|4|5|6|7|8", "6", {},
     kRetroPadChoices},
    {Category::controller, "Select mapping", {}, {}, "btn_select", "0|1|2|3|4|5|6|7|8", "4", {},
     kRetroPadChoices},
    {Category::controller, "Disk side mapping", {}, {}, "btn_disk_side", "0|1|2|3|4|5|6|7|8", "5", {},
     kRetroPadChoices},
    {Category::controller, "Insert / eject disk mapping", {}, {}, "btn_disk_insert", "0|1|2|3|4|5|6|7|8", "8", {},
     kRetroPadChoices},
    {Category::controller, "Coin mapping", {}, {}, "btn_coin", "0|1|2|3|4|5|6|7|8", "5", {},
     kRetroPadChoices},
    {Category::saves, "Save state slot", {}, {}, "state_slot", "1|2|3|4|5|6|7|8|9|10", "1"},
    {Category::controller, "Touchpad opens Settings", "Turn off to use the touchpad in game mappings.",
     {}, "touch_menu", "0|1", "1", {}, "Off|On"},
};
constexpr ProfileField kFurryFields[] = {
    {Category::graphics, "Picture", {}, {}, "picture", "0|1|2|3", "0", {},
     "Sharp pixels|TV scanlines|Smooth|Curved television"},
    {Category::graphics, "Picture size", {}, {}, "size", "0|1", "0", {}, "Full height|Exact pixels"},
    {Category::system, "Machine", {}, {}, "machine", "0|48|128|200|300", "0", {}, "Auto|48K|128K|+2|+3"},
    {Category::performance, "Tape loading", {}, {}, "classic", "0|1", "0", {}, "Instant|Real time"},
    {Category::controller, "Joystick type", {}, {}, "joystick", "0|1|2|3", "0", {},
     "Kempston|Sinclair|Cursor|Q A O P M"},
    {Category::controller, "Arrow keys", {}, {}, "arrows", "0|1|2", "0", {},
     "Automatic|Cursor keys|Joystick"},
};
constexpr ProfileField kRuffleFields[] = {
    {Category::graphics, "Scaling", {}, {},
     "scale_mode", "0|1|2|3", "1", {}, "Unscaled|Zoom to fit|Stretch to fit|Crop to fit"},
    {Category::graphics, "Force scaling", {}, {},
     "force_scale", "0|1", "0", {}, "Off|On"},
    {Category::graphics, "Letterboxing", {}, {},
     "letterbox", "0|1|2", "0", {}, "On|Fullscreen only|Off"},
    {Category::graphics, "Alignment", {}, {},
     "align", "0|1|2|3|4|5|6|7|8", "0", {}, "Center|Top|Bottom|Left|Right|Top-left|Top-right|Bottom-left|Bottom-right"},
    {Category::graphics, "Force alignment", {}, {},
     "force_align", "0|1", "0", {}, "Off|On"},
    {Category::graphics, "Quality", {}, {},
     "quality", "0|1|2|3|4|5|6|7", "2", {}, "Low|Medium|High|Best|High 8×8|High 8×8 Linear|High 16×16|High 16×16 Linear"},
    {Category::performance, "Frame rate", {}, {},
     "frame_rate", "0|1|2|3|4|5|6|7", "0", {}, "Game default|15 FPS|24 FPS|30 FPS|40 FPS|50 FPS|60 FPS|120 FPS"},
    {Category::performance, "Show FPS", {}, {},
     "fps_counter", "0|1", "0", {}, "Off|On"},
    {Category::audio, "Volume", {}, {},
     "volume", "0|1|2|3|4|5|6|7|8|9|10", "10", {},
     "0%|10%|20%|30%|40%|50%|60%|70%|80%|90%|100%"},
    {Category::system, "Runtime", {}, {},
     "runtime", "0|1", "0", {}, "Flash Player|Adobe AIR"},
    {Category::system, "Load behavior", {}, {},
     "load_behavior", "0|1|2", "0", {}, "Streaming|Delayed|Blocking"},
    {Category::controller, "Cursor speed", {}, {},
     "cursor_speed", "0|1|2", "1", {}, "Slow|Normal|Fast"},
    {Category::controller, "On-screen keyboard", {}, {},
     "auto_keyboard", "0|1", "1", {}, "Off|On"},
    {Category::system, "Flash Player version", {}, {}, "player_version",
     "0|1|2|3|4|5|6|7|8|9|10|11|12", "0", {}, "Game default|6|7|8|9|10|11|15|20|25|32|40|51"},
    {Category::system, "Script execution limit", {}, {}, "max_execution",
     "0|1|2|3|4|5", "2", {}, "5 seconds|10 seconds|15 seconds|20 seconds|30 seconds|60 seconds"},
    {Category::system, "Stub external interface", {}, {}, "dummy_external_interface",
     "0|1", "0", {}, "Off|On"},
    {Category::system, "Movie site URL", {}, {}, "spoof_site",
     "0|1|2|3|4|5|6", "0", {}, "Off|Newgrounds|Kongregate|Armor Games|Miniclip|Addicting Games|Y8"},
    {Category::controller, "USB mouse speed", {}, {}, "mouse_speed",
     "0|1|2|3|4", "2", {}, "Slowest|Slow|Normal|Fast|Fastest"},
    {Category::graphics, "Loading animation", {}, {}, "waves", "0|1", "1", {}, "Off|On"},
    {Category::graphics, "Capture cover from gameplay", {}, {}, "auto_covers", "0|1", "1", {},
     "Off|On"},
};
constexpr ProfileField kArcadeFields[] = {
    {Category::graphics, "Renderer", {}, {}, "renderer", "0|1", "0", {}, "OpenGL|Vulkan"},
    {Category::graphics, "Scaling", {}, {},
     "scaling", "0|1|2", "0", {}, "Fit|Integer|Stretch"},
    {Category::graphics, "Rotation", {}, {},
     "rotation", "0|1|2|3", "0", {}, "Auto|90°|180°|270°"},
    {Category::graphics, "Bilinear smoothing", {}, {},
     "smooth", "0|1", "0", {}, "Off|On"},
    {Category::graphics, "Screen filter", {}, {},
     "post_processing", "0|1|2|3|4|5", "0", {}, "Off|Scanlines|CRT|Bloom (Vulkan)|Phosphor (Vulkan)|LCD (Vulkan)"},
    {Category::performance, "Emulation speed", {}, {},
     "speed", "0|1|2|3|4|5|6|7", "2", {}, "50%|75%|100%|125%|150%|200%|300%|400%"},
    {Category::audio, "Volume", {}, {},
     "volume", "0|25|50|75|100", "100", {}, "0%|25%|50%|75%|100%"},
    {Category::audio, "Mute", {}, {},
     "mute", "0|1", "0", {}, "Off|On"},
    {Category::controller, "Vibration", {}, {},
     "vibration", "0|1", "1", {}, "Off|On"},
    {Category::controller, "Insert coin", {}, {}, "coin_button", "0|1|2|3", "0", {},
     "L3 or Create|L3|Create|L1"},
    {Category::controller, "Start game", {}, {}, "start_button", "0|1|2", "0", {},
     "Options or R3|Options|R3"},
    {Category::controller, "Vibration strength", {}, {}, "vibration_strength", "25|50|75|100", "50", "%"},
    {Category::graphics, "Performance overlay", {}, {}, "overlay", "0|1", "0", {}, "Off|On"},
    {Category::graphics, "Reduce menu motion", {}, {}, "reduce_motion", "0|1", "0", {}, "Off|On"},
    {Category::audio, "Menu volume", {}, {}, "menu_volume", "0|10|20|30|40|50|60|70|80|90|100", "30", "%"},
    {Category::controller, "Cross mapping", {}, {}, "action_0", "0|1|2|3|4|5|6|7", "0", {},
     "B|A|Y|X|L1|R1|L2|R2"},
    {Category::controller, "Circle mapping", {}, {}, "action_1", "0|1|2|3|4|5|6|7", "1", {},
     "B|A|Y|X|L1|R1|L2|R2"},
    {Category::controller, "Square mapping", {}, {}, "action_2", "0|1|2|3|4|5|6|7", "2", {},
     "B|A|Y|X|L1|R1|L2|R2"},
    {Category::controller, "Triangle mapping", {}, {}, "action_3", "0|1|2|3|4|5|6|7", "3", {},
     "B|A|Y|X|L1|R1|L2|R2"},
};
constexpr auto kHandheldButtons = "None|Cross|Circle|Square|Triangle|Options|Touchpad|Create|Touchpad/Create|L1|R1|L2|R2|L3|R3|Up|Down|Left|Right|L3R3|L1R1";
constexpr ProfileField kGbaxFields[] = {
    {Category::graphics, "Output resolution", {}, {},
     "GBA/Resolution", "Auto|1080p|4K", "4K", {}, ""},
    {Category::graphics, "Graphics mode", {}, {},
     "GBA/Graphics", "Original|Smooth|Enhanced", "Enhanced", {}, ""},
    {Category::graphics, "Scaling", {}, {},
     "GBA/Aspect", "Original|Stretch", "Stretch", {}, "Original 3:2|Stretch"},
    {Category::graphics, "Integer scaling", {}, {},
     "GBA/Integer", "false|true", "true", {}, "Off|On"},
    {Category::graphics, "Color boost", {}, {},
     "GBA/ColorBoost", "0|15|30", "15", {}, "0%|15%|30%"},
    {Category::graphics, "Color correction", {}, {},
     "GBA/ColorCorrection", "false|true", "false", {}, "Off|On"},
    {Category::performance, "FPS counter", {}, {},
     "GBA/FPS", "false|true", "false", {}, "Off|On"},
    {Category::performance, "Vertical sync", {}, {},
     "GBA/VSync", "false|true", "false", {}, "Off|On"},
    {Category::graphics, "Adaptive sharpness", {}, {},
     "GBA/Sharpness", "0|25|50|75", "25", "%"},
    {Category::graphics, "Contrast", {}, {},
     "GBA/Contrast", "100|105|110", "105", "%"},
    {Category::audio, "Game sound", {}, {},
     "GBA/Sound", "false|true", "true", {}, "Off|On"},
    {Category::controller, "A", {}, {},
     "GBA/ButtonA", kHandheldButtons, "Cross"},
    {Category::controller, "B", {}, {},
     "GBA/ButtonB", kHandheldButtons, "Circle"},
    {Category::controller, "L", {}, {},
     "GBA/ButtonL", kHandheldButtons, "L1"},
    {Category::controller, "R", {}, {},
     "GBA/ButtonR", kHandheldButtons, "R1"},
    {Category::controller, "Start", {}, {},
     "GBA/ButtonStart", kHandheldButtons, "Options"},
    {Category::controller, "Select", {}, {},
     "GBA/ButtonSelect", kHandheldButtons, "Create"},
    {Category::controller, "D-pad Up", {}, {},
     "GBA/ButtonUp", kHandheldButtons, "Up"},
    {Category::controller, "D-pad Down", {}, {},
     "GBA/ButtonDown", kHandheldButtons, "Down"},
    {Category::controller, "D-pad Left", {}, {},
     "GBA/ButtonLeft", kHandheldButtons, "Left"},
    {Category::controller, "D-pad Right", {}, {},
     "GBA/ButtonRight", kHandheldButtons, "Right"},
    {Category::controller, "Fast forward", {}, {},
     "GBA/FastForwardButton", kHandheldButtons, "L2"},
    {Category::controller, "Save shortcut button 1", {}, {},
     "GBA/SaveButton1", kHandheldButtons, "L3R3"},
    {Category::controller, "Save shortcut button 2", {}, {},
     "GBA/SaveButton2", kHandheldButtons, "Up"},
    {Category::controller, "Save shortcut button 3", {}, {},
     "GBA/SaveButton3", kHandheldButtons, "None"},
    {Category::controller, "Load shortcut button 1", {}, {},
     "GBA/LoadButton1", kHandheldButtons, "L3R3"},
    {Category::controller, "Load shortcut button 2", {}, {},
     "GBA/LoadButton2", kHandheldButtons, "Down"},
    {Category::controller, "Load shortcut button 3", {}, {},
     "GBA/LoadButton3", kHandheldButtons, "None"},
    {Category::controller, "Menu shortcut button 1", {}, {},
     "GBA/MenuButton1", kHandheldButtons, "Touchpad"},
    {Category::controller, "Menu shortcut button 2", {}, {},
     "GBA/MenuButton2", kHandheldButtons, "None"},
    {Category::controller, "Menu shortcut button 3", {}, {},
     "GBA/MenuButton3", kHandheldButtons, "None"},
    {Category::controller, "Left stick as D-pad", {}, {},
     "GBA/LeftStickDpad", "false|true", "true", {}, "Off|On"},
};
constexpr ProfileField kGbcxFields[] = {
    {Category::graphics, "Output resolution", {}, {},
     "GBC/Resolution", "Auto|1080p|4K", "4K", {}, ""},
    {Category::graphics, "Graphics mode", {}, {},
     "GBC/Graphics", "Original|Smooth|Enhanced", "Enhanced", {}, ""},
    {Category::graphics, "Scaling", {}, {},
     "GBC/Aspect", "Original|Stretch", "Stretch", {}, "Original 10:9|Stretch"},
    {Category::graphics, "Integer scaling", {}, {},
     "GBC/Integer", "false|true", "true", {}, "Off|On"},
    {Category::graphics, "Color boost", {}, {},
     "GBC/ColorBoost", "0|15|30", "15", {}, "0%|15%|30%"},
    {Category::graphics, "Color correction", {}, {},
     "GBC/ColorCorrection", "false|true", "false", {}, "Off|On"},
    {Category::performance, "FPS counter", {}, {},
     "GBC/FPS", "false|true", "false", {}, "Off|On"},
    {Category::performance, "Vertical sync", {}, {},
     "GBC/VSync", "false|true", "false", {}, "Off|On"},
    {Category::graphics, "Adaptive sharpness", {}, {},
     "GBC/Sharpness", "0|25|50|75", "25", "%"},
    {Category::graphics, "Contrast", {}, {},
     "GBC/Contrast", "100|105|110", "105", "%"},
    {Category::audio, "Game sound", {}, {},
     "GBC/Sound", "false|true", "true", {}, "Off|On"},
    {Category::controller, "A", {}, {},
     "GBC/ButtonA", kHandheldButtons, "Cross"},
    {Category::controller, "B", {}, {},
     "GBC/ButtonB", kHandheldButtons, "Circle"},
    {Category::controller, "Start", {}, {},
     "GBC/ButtonStart", kHandheldButtons, "Options"},
    {Category::controller, "Select", {}, {},
     "GBC/ButtonSelect", kHandheldButtons, "Create"},
    {Category::controller, "D-pad Up", {}, {},
     "GBC/ButtonUp", kHandheldButtons, "Up"},
    {Category::controller, "D-pad Down", {}, {},
     "GBC/ButtonDown", kHandheldButtons, "Down"},
    {Category::controller, "D-pad Left", {}, {},
     "GBC/ButtonLeft", kHandheldButtons, "Left"},
    {Category::controller, "D-pad Right", {}, {},
     "GBC/ButtonRight", kHandheldButtons, "Right"},
    {Category::controller, "Fast forward", {}, {},
     "GBC/FastForwardButton", kHandheldButtons, "L2"},
    {Category::controller, "Save shortcut button 1", {}, {},
     "GBC/SaveButton1", kHandheldButtons, "L3R3"},
    {Category::controller, "Save shortcut button 2", {}, {},
     "GBC/SaveButton2", kHandheldButtons, "Up"},
    {Category::controller, "Save shortcut button 3", {}, {},
     "GBC/SaveButton3", kHandheldButtons, "None"},
    {Category::controller, "Load shortcut button 1", {}, {},
     "GBC/LoadButton1", kHandheldButtons, "L3R3"},
    {Category::controller, "Load shortcut button 2", {}, {},
     "GBC/LoadButton2", kHandheldButtons, "Down"},
    {Category::controller, "Load shortcut button 3", {}, {},
     "GBC/LoadButton3", kHandheldButtons, "None"},
    {Category::controller, "Menu shortcut button 1", {}, {},
     "GBC/MenuButton1", kHandheldButtons, "Touchpad"},
    {Category::controller, "Menu shortcut button 2", {}, {},
     "GBC/MenuButton2", kHandheldButtons, "None"},
    {Category::controller, "Menu shortcut button 3", {}, {},
     "GBC/MenuButton3", kHandheldButtons, "None"},
    {Category::controller, "Left stick as D-pad", {}, {},
     "GBC/LeftStickDpad", "false|true", "true", {}, "Off|On"},
};
constexpr ProfileField kStellaFields[] = {
    {Category::graphics, "CRT shader", {}, {}, "shader", "0|1|2|3|4|5|6|7|8|9|10|11", "1", {},
     kRetroCrtChoices},
    {Category::graphics, "Scaling", {}, {},
     "scale", "0|1|2", "0", {}, "Fit|Integer|Stretch"},
    {Category::graphics, "Aspect ratio", {}, {},
     "aspect", "0|1|2", "0", {}, "Native|4:3|16:9"},
    {Category::graphics, "Palette", {}, {},
     "palette", "0|1|2", "0", {}, "Standard|z26|Custom"},
    {Category::graphics, "TV filter", {}, {},
     "tv_effects", "0|1|2|3|4", "0", {}, "Off|Composite|S-Video|RGB|Poor signal"},
    {Category::graphics, "Phosphor", {}, {},
     "phosphor", "0|1|2", "0", {}, "By game|Off|On"},
    {Category::graphics, "Crop HMOVE bars", {}, {},
     "crop_hmove", "0|1", "0", {}, "Off|On"},
    {Category::graphics, "Smooth picture", {}, {},
     "smooth", "0|1", "0", {}, "Off|On"},
    {Category::graphics, "Scanlines", {}, {},
     "scanlines", "0|1", "0", {}, "Off|On"},
    {Category::graphics, "TV format", {}, {},
     "tv_format", "0|1|2|3|4|5|6", "0", {}, "Auto|NTSC|PAL|SECAM|NTSC50|PAL60|SECAM60"},
    {Category::performance, "Rewind", {}, {},
     "rewind", "0|1", "1", {}, "Off|On"},
    {Category::audio, "Stereo", {}, {},
     "stereo", "0|1|2", "0", {}, "By game|Off|On"},
    {Category::audio, "Audio output", {}, {},
     "audio", "0|1", "1", {}, "Off|On"},
    {Category::audio, "Volume", {}, {},
     "volume", "0|10|20|30|40|50|60|70|80|90|100", "100", "%"},
    {Category::graphics, "Show FPS", {}, {}, "show_fps",
     "0|1", "0", {}, "Off|On"},
    {Category::graphics, "Phosphor blend", {}, {}, "phosphor_blend",
     "0|10|20|30|40|50|60|70|80|90|100", "60", {}, "0%|10%|20%|30%|40%|50%|60%|70%|80%|90%|100%"},
    {Category::performance, "Fast-forward speed", {}, {}, "ff_speed",
     "150|200|250|300|350|400|450|500|550|600|650|700|750|800|850|900|950|1000|0", "300", {}, "150%|200%|250%|300%|350%|400%|450%|500%|550%|600%|650%|700%|750%|800%|850%|900%|950%|1000%|Unlimited"},
    {Category::saves, "Save state slot", {}, {}, "state_slot", "1|2|3|4|5|6|7|8|9|10", "1"},
};
constexpr ProfileField kYmirFields[] = {
    {Category::system, "Region", {}, {},
     "saturn_region", "0|1|2|3|4", "0", {}, "Auto|North America|Japan|Europe|Asia"},
    {Category::performance, "CD read speed", {}, {},
     "saturn_cd_speed", "0|1|2|3", "0", {}, "2×|4×|8×|16×"},
    {Category::system, "Cartridge", {}, {},
     "saturn_cart", "0|1|2|3", "0", {}, "Auto|None|1 MB RAM|4 MB RAM"},
    {Category::system, "Backup memory", {}, {},
     "saturn_bup_shared", "0|1", "0", {}, "Per game|Shared"},
    {Category::performance, "SH-2 cache", {}, {},
     "saturn_sh2_cache", "0|1", "0", {}, "Off|On"},
    {Category::graphics, "Deinterlacing", {}, {},
     "saturn_deinterlacing", "0|1|2", "0", {}, "Auto|Off|On"},
    {Category::graphics, "Transparent meshes", {}, {},
     "saturn_meshes", "0|1", "0", {}, "Off|On"},
    {Category::audio, "Sound interpolation", {}, {},
     "saturn_audio_interp", "0|1", "0", {}, "Linear|Nearest"},
    {Category::controller, "Player 1 controller", {}, {},
     "saturn_controller1", "0|1|2|3|4", "0", {}, "Auto|Control Pad|3D Control Pad|Virtua Gun|Arcade Racer"},
    {Category::controller, "Player 2 controller", {}, {},
     "saturn_controller2", "0|1|2|3", "0", {}, "Auto|Control Pad|3D Control Pad|Arcade Racer"},
    {Category::controller, "Virtua Gun crosshair", {}, {}, "saturn_crosshair", "0|1", "1", {}, "Off|On"},
    {Category::controller, "Adaptive triggers", {}, {}, "trigger_effects", "0|1", "1", {}, "Off|On"},
    {Category::controller, "Left stick as D-pad", {}, {}, "stick_dpad", "2|0", "0", {}, "Off|On"},
};
constexpr ProfileField kPsgopherFields[] = {
    {Category::graphics, "Internal resolution", "Set the N64 render scale.", {},
     "video.upscale", "@global|1|2|4|8", "@global", "×"},
    {Category::graphics, "Widescreen", "Enable the widescreen display mode.", {},
     "video.widescreen", "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::graphics, "Vertical sync", "Synchronize presentation to the display.", {},
     "video.vsync", "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::system, "Expansion Pak", "Choose the emulated memory expansion.", {},
     "expansion_pak", "@global|0|1|2", "@global", {}, "Default|Auto|On|Off"},
    {Category::graphics, "Supersampled downscaling", {}, {}, "video.ssaa",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::graphics, "Downsampling", {}, {}, "downsample",
     "@global|0|1|2|3", "@global", {}, "Default|Off|1/2|1/4|1/8"},
    {Category::graphics, "Final filter", {}, {}, "final_filter",
     "@global|0|1|2|3|4", "@global", {}, "Default|Sharp bilinear|Bilinear|Nearest|Bicubic|Lanczos"},
    {Category::graphics, "Post anti-aliasing", {}, {}, "post_aa",
     "@global|0|1", "@global", {}, "Default|Off|FXAA"},
    {Category::graphics, "Sharpening", {}, {}, "sharpening",
     "@global|0|1|2|3", "@global", {}, "Default|Off|Low|Medium|High"},
    {Category::graphics, "VI bilinear", {}, {}, "vi_bilinear",
     "@global|0|1|2", "@global", {}, "Default|Auto|On|Off"},
    {Category::graphics, "VI anti-aliasing", {}, {}, "vi_aa",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::graphics, "Dither filter", {}, {}, "dither_filter",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::graphics, "Divot filter", {}, {}, "divot_filter",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::graphics, "Gamma dither", {}, {}, "gamma_dither",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::graphics, "Deinterlacing", {}, {}, "deinterlace",
     "@global|0|1", "@global", {}, "Default|Bob|Blend"},
    {Category::graphics, "Native texture rectangles", {}, {}, "native_texrect",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::graphics, "Overscan crop", {}, {}, "crop_overscan",
     "@global|0|8|16", "@global", {}, "Default|None|8 pixels|16 pixels"},
    {Category::performance, "Rewind", {}, {}, "emulation.rewind",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::graphics, "Frame generation", {}, {}, "frame_generation",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::graphics, "Frame generation method", {}, {}, "frame_generation_method",
     "@global|0|1", "@global", {}, "Default|MihawkGen|Optical Flow"},
    {Category::graphics, "Frame generation quality", {}, {}, "frame_generation_quality",
     "@global|0|1|2", "@global", {}, "Default|Performance|Balanced|Best"},
    {Category::graphics, "CRT shader", {}, {}, "video.crt",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::graphics, "Integer scaling", {}, {}, "video.integer_scaling",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::performance, "Shader threads", {}, {}, "shader_compile",
     "@global|1|4", "@global", {}, "Default|1 thread|4 threads"},
    {Category::performance, "Graphics driver thread", {}, {}, "driver_thread",
     "@global|0|1", "@global", {}, "Default|Same thread|Separate thread"},
    {Category::performance, "Compute wave width", {}, {}, "wave32",
     "@global|0|1", "@global", {}, "Default|64 wide|32 wide"},
    {Category::performance, "8/16-bit shader math", {}, {}, "small_types",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::performance, "Upscaled memory layout", {}, {}, "rdp_layout",
     "@global|2|0", "@global", {}, "Default|Per pixel|Original"},
    {Category::performance, "Keep GPU memory", {}, {}, "keep_gpu_memory",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::performance, "Overclock N64 CPU", {}, {}, "emulation.overclock",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::performance, "Overclock speed", {}, {}, "overclock_speed",
     "@global|0|1|2|3|4|5|6", "@global", {}, "Default|125 MHz|150 MHz|187.5 MHz|250 MHz|281.25 MHz|375 MHz|468.75 MHz"},
    {Category::performance, "RDP timing", {}, {}, "rdp_timing",
     "@global|0|1|2", "@global", {}, "Default|Accurate|Instant|Detailed"},
    {Category::performance, "CPU timing", {}, {}, "cpu_timing",
     "@global|0|1", "@global", {}, "Default|Accurate|Fast"},
    {Category::performance, "VI timing", {}, {}, "vi_timing",
     "@global|0|1", "@global", {}, "Default|Accurate|Compatible"},
    {Category::performance, "RSP execution", {}, {}, "rsp_parallel",
     "@global|0|1|2", "@global", {}, "Default|Original|Parallel|Recompiler"},
    {Category::performance, "CPU execution", {}, {}, "cpu_recompiler",
     "@global|0|1|2", "@global", {}, "Default|Original|Recompiler|Fast recompiler"},
    {Category::performance, "Idle thread", {}, {}, "idle_thread",
     "@global|0|1", "@global", {}, "Default|Run|Skip"},
    {Category::audio, "Audio buffer", {}, {}, "audio_buffer",
     "@global|2|4|6|8", "@global", {}, "Default|33 ms|67 ms|100 ms|133 ms"},
    {Category::system, "Save type database", {}, {}, "save_types",
     "@global|0|1", "@global", {}, "Default|Gopher64|MiSTer database"},
    {Category::system, "Ignore TLB exceptions", {}, {}, "ignore_tlb",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::controller, "Automatic Pak selection", {}, {}, "auto_pak",
     "@global|0|1", "@global", {}, "Default|Gopher64|MiSTer database"},
    {Category::controller, "Voice Recognition Unit", {}, {}, "input.emulate_vru",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::controller, "Port 1 controller", {}, {}, "input.controller_enabled.0",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::controller, "Port 1 Pak", {}, {}, "pak_1",
     "@global|0|1|2|3", "@global", {}, "Default|Auto|Controller Pak|Rumble Pak|None"},
    {Category::controller, "Port 1 Transfer Pak", {}, {}, "input.transfer_pak.0",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::controller, "Port 2 controller", {}, {}, "input.controller_enabled.1",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::controller, "Port 2 Pak", {}, {}, "pak_2",
     "@global|0|1|2|3", "@global", {}, "Default|Auto|Controller Pak|Rumble Pak|None"},
    {Category::controller, "Port 2 Transfer Pak", {}, {}, "input.transfer_pak.1",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::controller, "Port 3 controller", {}, {}, "input.controller_enabled.2",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::controller, "Port 3 Pak", {}, {}, "pak_3",
     "@global|0|1|2|3", "@global", {}, "Default|Auto|Controller Pak|Rumble Pak|None"},
    {Category::controller, "Port 3 Transfer Pak", {}, {}, "input.transfer_pak.2",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::controller, "Port 4 controller", {}, {}, "input.controller_enabled.3",
     "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::controller, "Port 4 Pak", {}, {}, "pak_4",
     "@global|0|1|2|3", "@global", {}, "Default|Auto|Controller Pak|Rumble Pak|None"},
    {Category::controller, "Port 4 Transfer Pak", {}, {}, "input.transfer_pak.3",
     "@global|0|1", "@global", {}, "Default|Off|On"},
};
constexpr ProfileField kFbneoFields[] = {
    {Category::graphics, "CRT shader", {}, {}, "shader", "0|1|2|3|4|5|6|7|8|9|10|11|12", "1", {},
     "Off|CRT Easymode style|crt-lottes|crt-lottes-fast|crt-1tap|crt-2tap|crt-hyllian-fast|crt-nobody|"
     "newpixie-mini|crt-blurPi-sharp|crt-blurPi-soft|monoCRT|ScaleFX + RAA"},
    {Category::graphics, "Scaling", {}, {}, "scale", "0|1|2", "0", {}, "Fit|Integer|Stretch"},
    {Category::graphics, "Aspect ratio", {}, {}, "aspect", "0|1|2", "0", {},
     "Game monitor|Square pixels|16:9"},
    {Category::graphics, "Show FPS", {}, {}, "show_fps", "0|1", "0", {}, "Off|On"},
    {Category::audio, "Audio output", {}, {}, "audio", "0|1", "1", {}, "Off|On"},
    {Category::graphics, "Scanlines", "Draw scanlines with the shader off.", {},
     "scanlines", "0|1", "0", {}, "Off|On"},
    {Category::graphics, "Smooth picture", "Use bilinear filtering with the shader off.", {},
     "smooth", "0|1", "0", {}, "Off|On"},
    {Category::system, "High scores", "Save scores for supported games.", {},
     "hiscores", "0|1", "1", {}, "Off|On"},
    {Category::audio, "Volume", "Adjust game output volume.", {},
     "volume", "0|10|20|30|40|50|60|70|80|90|100", "100", "%"},
    {Category::controller, "Controller layout", {}, {}, "layout", "0|1|2|3|4|5", "0", {},
     "Auto|Classic|Fighting (6 buttons)|Custom|Fighting (R1 R2)|Driving"},
    {Category::controller, "Button 1 mapping", "Used with the Custom controller layout.", {}, "btn_1",
     "0|1|2|3|4|5|6|7|8|9|10", "0", {}, "Cross|Circle|Square|Triangle|L1|R1|Options|Touchpad|None|L2|R2"},
    {Category::controller, "Button 2 mapping", "Used with the Custom controller layout.", {}, "btn_2",
     "0|1|2|3|4|5|6|7|8|9|10", "1", {}, "Cross|Circle|Square|Triangle|L1|R1|Options|Touchpad|None|L2|R2"},
    {Category::controller, "Button 3 mapping", "Used with the Custom controller layout.", {}, "btn_3",
     "0|1|2|3|4|5|6|7|8|9|10", "2", {}, "Cross|Circle|Square|Triangle|L1|R1|Options|Touchpad|None|L2|R2"},
    {Category::controller, "Button 4 mapping", "Used with the Custom controller layout.", {}, "btn_4",
     "0|1|2|3|4|5|6|7|8|9|10", "3", {}, "Cross|Circle|Square|Triangle|L1|R1|Options|Touchpad|None|L2|R2"},
    {Category::controller, "Button 5 mapping", "Used with the Custom controller layout.", {}, "btn_5",
     "0|1|2|3|4|5|6|7|8|9|10", "4", {}, "Cross|Circle|Square|Triangle|L1|R1|Options|Touchpad|None|L2|R2"},
    {Category::controller, "Button 6 mapping", "Used with the Custom controller layout.", {}, "btn_6",
     "0|1|2|3|4|5|6|7|8|9|10", "5", {}, "Cross|Circle|Square|Triangle|L1|R1|Options|Touchpad|None|L2|R2"},
    {Category::controller, "Coin mapping", "Used with the Custom controller layout.", {}, "btn_coin",
     "0|1|2|3|4|5|6|7|8|9|10", "7", {}, "Cross|Circle|Square|Triangle|L1|R1|Options|Touchpad|None|L2|R2"},
    {Category::controller, "Start mapping", "Used with the Custom controller layout.", {}, "btn_start",
     "0|1|2|3|4|5|6|7|8|9|10", "6", {}, "Cross|Circle|Square|Triangle|L1|R1|Options|Touchpad|None|L2|R2"},
    {Category::controller, "Button 7 mapping", "Used with the Custom controller layout.", {}, "btn_7",
     "0|1|2|3|4|5|6|7|8|9|10", "8", {}, "Cross|Circle|Square|Triangle|L1|R1|Options|Touchpad|None|L2|R2"},
    {Category::controller, "Button 8 mapping", "Used with the Custom controller layout.", {}, "btn_8",
     "0|1|2|3|4|5|6|7|8|9|10", "8", {}, "Cross|Circle|Square|Triangle|L1|R1|Options|Touchpad|None|L2|R2"},
    {Category::saves, "Save state slot", {}, {}, "state_slot", "1|2|3|4|5|6|7|8|9|10", "1"},
};
constexpr ProfileField kBeetlePceFields[] = {
    {Category::graphics, "CRT shader", {}, {}, "shader", "0|1|2|3|4|5|6|7|8|9|10|11", "1", {},
     kRetroCrtChoices},
    {Category::graphics, "Aspect ratio", {}, {}, "aspect", "0|1|2|3|4", "0", {},
     "TV|Square pixels|4:3|6:5|16:9"},
    {Category::graphics, "Palette", {}, {}, "palette", "0|1", "0", {}, "RGB|Composite"},
    {Category::graphics, "Visible lines", {}, {}, "lines", "0|1|2", "0", {}, "240|232|224"},
    {Category::graphics, "Overscan", {}, {}, "overscan", "0|1|2", "0", {}, "Auto|Hidden|Shown"},
    {Category::graphics, "Show FPS", {}, {}, "show_fps", "0|1", "0", {}, "Off|On"},
    {Category::audio, "Audio output", {}, {}, "audio", "0|1", "1", {}, "Off|On"},
    {Category::audio, "Sound chip revision", {}, {}, "psg_revision", "0|1|2", "0", {},
     "Auto|HuC6280|HuC6280A"},
    {Category::performance, "CPU overclock", {}, {}, "overclock", "0|1|2|3", "0", {}, "Off|2×|3×|4×"},
    {Category::performance, "CD read speed", {}, {}, "cd_speed", "0|1|2|3", "0", {}, "1×|2×|4×|8×"},
    {Category::performance, "Rewind", {}, {}, "rewind", "0|1", "1", {}, "Off|On"},
    {Category::system, "CD BIOS", {}, {}, "cd_bios", "0|1|2|3|4|5", "0", {},
     "Auto|System Card 3.0|3.0 US|2.0|2.0 US|1.0"},
    {Category::system, "Arcade Card", {}, {}, "arcade_card", "0|1", "1", {}, "Off|On"},
    {Category::system, "Disable soft reset", {}, {}, "no_soft_reset", "0|1", "0", {}, "Off|On"},
    {Category::controller, "Controller type", {}, {}, "pad_type", "0|1", "0", {}, "2 buttons|6 buttons"},
    {Category::controller, "Multitap", {}, {}, "multitap", "0|1", "1", {}, "Off|On"},
    {Category::graphics, "Scanlines", "Draw scanlines with the shader off.", {},
     "scanlines", "0|1", "0", {}, "Off|On"},
    {Category::graphics, "Smooth picture", "Use bilinear filtering with the shader off.", {},
     "smooth", "0|1", "0", {}, "Off|On"},
    {Category::performance, "Sprite limit", "Keep the original per-line sprite limit.", {},
     "no_sprite_limit", "0|1", "0", {}, "On|Off"},
    {Category::audio, "Volume", "Adjust game output volume.", {},
     "volume", "0|10|20|30|40|50|60|70|80|90|100", "100", "%"},
    {Category::controller, "I mapping", {}, {}, "btn_1", "0|1|2|3|4|5|6|7|8", "1", {},
     kRetroPadChoices},
    {Category::controller, "II mapping", {}, {}, "btn_2", "0|1|2|3|4|5|6|7|8", "0", {},
     kRetroPadChoices},
    {Category::controller, "III mapping", {}, {}, "btn_3", "0|1|2|3|4|5|6|7|8", "2", {},
     kRetroPadChoices},
    {Category::controller, "IV mapping", {}, {}, "btn_4", "0|1|2|3|4|5|6|7|8", "3", {},
     kRetroPadChoices},
    {Category::controller, "V mapping", {}, {}, "btn_5", "0|1|2|3|4|5|6|7|8", "4", {},
     kRetroPadChoices},
    {Category::controller, "VI mapping", {}, {}, "btn_6", "0|1|2|3|4|5|6|7|8", "5", {},
     kRetroPadChoices},
    {Category::controller, "Select mapping", {}, {}, "btn_select", "0|1|2|3|4|5|6|7|8", "7", {},
     kRetroPadChoices},
    {Category::controller, "Run mapping", {}, {}, "btn_run", "0|1|2|3|4|5|6|7|8", "6", {},
     kRetroPadChoices},
    {Category::audio, "CD music volume", {}, {}, "cdda_volume",
     "0|10|20|30|40|50|60|70|80|90|100|110|120|130|140|150|160|170|180|190|200", "100", "%"},
    {Category::audio, "CD voice volume", {}, {}, "adpcm_volume",
     "0|10|20|30|40|50|60|70|80|90|100|110|120|130|140|150|160|170|180|190|200", "100", "%"},
    {Category::audio, "CD console sound volume", {}, {}, "cdpsg_volume",
     "0|10|20|30|40|50|60|70|80|90|100|110|120|130|140|150|160|170|180|190|200", "100", "%"},
    {Category::controller, "Turbo mode", {}, {}, "turbo_mode", "0|1|2", "0", {},
     "Off|III and IV switch turbo|III and IV act as turbo I and II"},
    {Category::controller, "Turbo speed", {}, {}, "turbo_speed", "0|1|2", "0", {},
     "Fast|Medium|Slow"},
    {Category::saves, "Save state slot", {}, {}, "state_slot", "1|2|3|4|5|6|7|8|9|10", "1"},
    {Category::graphics, "Scale", {}, {}, "scale", "0|1|2", "0", {}, "Fit|Integer|Stretch"},
    {Category::performance, "Fast forward speed", {}, {}, "ff_speed", "150|200|300|400|500|1000|0",
     "300", {}, "150%|200%|300%|400%|500%|1000%|Unlimited"},
};
constexpr ProfileField kSnes9xFields[] = {
    {Category::graphics, "CRT shader", {}, {}, "shader", "0|1|2|3|4|5|6|7|8|9|10|11|12", "1", {},
     "Off|CRT Easymode style|crt-lottes|crt-lottes-fast|crt-1tap|crt-2tap|crt-hyllian-fast|crt-nobody|"
     "newpixie-mini|crt-blurPi-sharp|crt-blurPi-soft|monoCRT|ScaleFX + RAA"},
    {Category::graphics, "Aspect ratio", {}, {}, "aspect", "0|1|2|3", "0", {},
     "4:3|Pixel perfect|Integer|Stretch"},
    {Category::graphics, "Decorative border", {}, {}, "border", "0|1|2", "0", {},
     "Off|Auto|Default frame"},
    {Category::graphics, "Download game borders", {}, {}, "border_download", "0|1", "1", {}, "Off|On"},
    {Category::graphics, "Show FPS", {}, {}, "show_fps", "0|1", "0", {}, "Off|On"},
    {Category::graphics, "Scanlines", "Draw scanlines with the shader off.", {},
     "scanlines", "0|1", "0", {}, "Off|On"},
    {Category::graphics, "Smooth picture", "Use bilinear filtering with the shader off.", {},
     "smooth", "0|1", "0", {}, "Off|On"},
    {Category::graphics, "Transparency", "Draw transparent SNES layers.", {},
     "transparency", "0|1", "1", {}, "Off|On"},
    {Category::performance, "Super FX clock", "Adjust the clock for Super FX games.", {},
     "superfx_clock", "50|75|100|125|150|200|300|400", "100", "%"},
    {Category::audio, "Audio", "Play game sound.", {}, "audio", "0|1", "1", {}, "Off|On"},
    {Category::saves, "Save state slot", {}, {}, "state_slot", "0|1|2|3|4|5|6|7|8|9", "0"},
    {Category::achievements, "Hardcore mode", {}, {}, "ra_hardcore", "0|1", "1", {}, "Off|On"},
    {Category::network, "Netplay players", {}, {}, "netplay_players", "1|2|3|4", "1"},
};
constexpr ProfileField kGenesisFields[] = {
    {Category::graphics,
     "Scale",
     "Fit, use integer scaling, or fill the screen.",
     {},
     "scale",
     "0|1|2",
     "0",
     {},
     "Fit|Integer|Stretch"},
    {Category::graphics,
     "Aspect ratio",
     "Shape of the game image.",
     {},
     "aspect",
     "0|1|2|3",
     "0",
     {},
     "TV|Square pixels|4:3|16:9"},
    {Category::graphics,
     "NTSC filter",
     "Simulates different analogue video connections.",
     {},
     "ntsc",
     "0|1|2|3|4",
     "0",
     {},
     "Off|Composite|S-Video|RGB|Monochrome"},
    {Category::graphics,
     "Overscan",
     "Draws the borders emitted by the emulated hardware.",
     {},
     "borders",
     "0|1|2|3",
     "0",
     {},
     "Off|Top and bottom|Left and right|All"},
    {Category::graphics,
     "Bilinear smoothing",
     "Smooths the picture at fractional scales.",
     {},
     "smooth",
     "0|1",
     "0",
     {},
     "Off|On"},
    {Category::graphics,
     "Scanlines",
     "Adds scanlines over the game image.",
     {},
     "scanlines",
     "0|1",
     "0",
     {},
     "Off|On"},
    {Category::audio,
     "Volume",
     "Output level for this game.",
     {},
     "volume",
     "0|10|20|30|40|50|60|70|80|90|100",
     "100",
     "%"},
    {Category::audio,
     "FM chip",
     "Chooses the emulated FM synthesis chip.",
     {},
     "fm_chip",
     "0|1|2|3",
     "0",
     {},
     "MAME YM2612|MAME YM3438|Nuked YM2612|Nuked YM3438"},
    {Category::audio,
     "Low-pass filter",
     "Softens high frequencies.",
     {},
     "lowpass",
     "0|1",
     "0",
     {},
     "Off|On"},
    {Category::system,
     "Region",
     "Sets the console region and video standard.",
     {},
     "region",
     "0|1|2|3",
     "0",
     {},
     "Auto|USA (NTSC)|Europe (PAL)|Japan (NTSC)"},
    {Category::system,
     "Remove sprite limit",
     "Draws sprites beyond the original hardware limit.",
     {},
     "no_sprite_limit",
     "0|1",
     "0",
     {},
     "Off|On"},
    {Category::controller,
     "Mega Drive pad type",
     "Selects the emulated controller.",
     {},
     "pad_type",
     "0|1|2",
     "0",
     {},
     "Auto|3 buttons|6 buttons"},
    {Category::controller,
     "Multitap",
     "Selects a multiplayer controller adapter.",
     {},
     "multitap",
     "0|1|2",
     "0",
     {},
     "Off|4 Way Play|Team Player"},
    {Category::graphics, "CRT shader", {}, {}, "shader", "0|1|2|3|4|5|6|7|8|9|10|11", "1", {},
     "Off|CRT Easymode style|crt-lottes|crt-lottes-fast|crt-1tap|crt-2tap|crt-hyllian-fast|crt-nobody|newpixie-mini|crt-blurPi-sharp|crt-blurPi-soft|monoCRT"},
    {Category::graphics, "Decorative border", {}, {}, "border", "0|1|2", "0", {},
     "Off|Auto|Default frame"},
    {Category::graphics, "Game Gear LCD ghosting", {}, {}, "gg_lcd", "0|1", "1", {}, "Off|On"},
    {Category::system, "Cartridge CD add-on", {}, {}, "add_on", "0|1|2|3", "0", {},
     "Auto|MegaSD (MD+)|Sega CD (MSU-MD)|None"},
    {Category::controller, "A mapping", {}, {}, "btn_a", "0|1|2|3|4|5|6|7|8", "2", {},
     "Cross|Circle|Square|Triangle|L1|R1|Options|Touchpad|None"},
    {Category::controller, "B mapping", {}, {}, "btn_b", "0|1|2|3|4|5|6|7|8", "0", {},
     "Cross|Circle|Square|Triangle|L1|R1|Options|Touchpad|None"},
    {Category::controller, "C mapping", {}, {}, "btn_c", "0|1|2|3|4|5|6|7|8", "1", {},
     "Cross|Circle|Square|Triangle|L1|R1|Options|Touchpad|None"},
    {Category::controller, "X mapping", {}, {}, "btn_x", "0|1|2|3|4|5|6|7|8", "4", {},
     "Cross|Circle|Square|Triangle|L1|R1|Options|Touchpad|None"},
    {Category::controller, "Y mapping", {}, {}, "btn_y", "0|1|2|3|4|5|6|7|8", "3", {},
     "Cross|Circle|Square|Triangle|L1|R1|Options|Touchpad|None"},
    {Category::controller, "Z mapping", {}, {}, "btn_z", "0|1|2|3|4|5|6|7|8", "5", {},
     "Cross|Circle|Square|Triangle|L1|R1|Options|Touchpad|None"},
    {Category::controller, "Start mapping", {}, {}, "btn_start", "0|1|2|3|4|5|6|7|8", "6", {},
     "Cross|Circle|Square|Triangle|L1|R1|Options|Touchpad|None"},
    {Category::controller, "Mode mapping", {}, {}, "btn_mode", "0|1|2|3|4|5|6|7|8", "7", {},
     "Cross|Circle|Square|Triangle|L1|R1|Options|Touchpad|None"},
};

// XPSemu's settings overlay uses integer options. Missing keys follow its global settings
// (eb2704be).
constexpr ProfileField kXpsFields[] = {
    {Category::graphics,
     "Internal resolution",
     "Higher scales require more GPU time.",
     {},
     "resolution",
     "@global|1|2|3|4|5|6|7|8|9|10",
     "@global",
     "×"},
    {Category::graphics,
     "Screen shape",
     "Auto follows the game and active widescreen patches.",
     {},
     "screen_shape",
     "@global|0|1|2",
     "@global",
     {},
     "Default|Auto|4:3|16:9"},
    {Category::graphics,
     "Picture fit",
     "Stretch fills the screen.",
     {},
     "picture_fit",
     "@global|0|1",
     "@global",
     {},
     "Default|Fit|Stretch"},
    {Category::graphics,
     "Upscaling",
     "Chooses how the game image is enlarged.",
     {},
     "smoothing",
     "@global|0|1|2",
     "@global",
     {},
     "Default|Smooth|Sharp|AMD CAS"},
    {Category::graphics,
     "Anti-aliasing",
     "Higher-quality modes require more GPU time.",
     {},
     "anti_aliasing",
     "@global|0|1|2|3|4",
     "@global",
     {},
     "Default|Off|FXAA|SMAA|SSAA|SSAA + SMAA"},
    {Category::graphics,
     "Anisotropic filtering",
     "Sharpens surfaces viewed at an angle.",
     {},
     "anisotropic_filtering",
     "@global|0|2|4|8|16",
     "@global",
     {},
     "Default|Off|2×|4×|8×|16×"},
    {Category::graphics,
     "MSAA",
     "Samples geometry multiple times. Applies at the next game start.",
     {},
     "msaa",
     "@global|2|4|8",
     "@global",
     "×"},
    {Category::graphics,
     "CRT filter",
     "Adds scanlines or a curved CRT effect.",
     {},
     "crt_filter",
     "@global|0|1|2",
     "@global",
     {},
     "Default|Off|Scanlines|CRT"},
    {Category::performance,
     "Frame rate cap",
     "May slow games whose timing follows the frame rate.",
     {},
     "fps_cap",
     "@global|0|30|60|90",
     "@global",
     {},
     "Default|Off|30 FPS|60 FPS|90 FPS"},
    {Category::performance,
     "Performance overlay",
     "Shows frame rate or detailed performance figures.",
     {},
     "overlay",
     "@global|0|1|2",
     "@global",
     {},
     "Default|Off|Frame rate|Full"},
    {Category::audio,
     "Volume",
     "Output level for this game.",
     {},
     "volume",
     "@global|0|1|2|3|4|5|6|7|8|9|10",
     "@global",
     {},
     "Default|0%|10%|20%|30%|40%|50%|60%|70%|80%|90%|100%"},
    {Category::audio,
     "Audio DSP",
     "Enable only when needed for sound. It can slow emulation.",
     {},
     "dsp",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::controller,
     "Adaptive triggers",
     "Sets the force feedback mode for the triggers.",
     {},
     "adaptive_triggers",
     "@global|0|1|2",
     "@global",
     {},
     "Default|Off|Heavy|Trigger"},
    {Category::controller,
     "Gyro aim",
     "Adds motion aiming to the right stick.",
     {},
     "gyro_aim",
     "@global|1|2|3",
     "@global",
     {},
     "Default|Low|Medium|High"},
};

constexpr ProfileField kEglantineFields[] = {
    {Category::performance,
     "Compile ahead",
     "Precompiles cached CPU blocks during startup.",
     {},
     "block_list",
     "@global|false|true",
     "@global"},
    {Category::performance,
     "Asynchronous shaders",
     "Compiles shaders in the background on Vulkan.",
     {},
     "async_shaders",
     "@global|false|true",
     "@global"},
    {Category::performance,
     "Faster GPU emulation",
     "Reduces GPU accuracy for speed.",
     {},
     "fast_gpu",
     "@global|false|true",
     "@global"},
    {Category::performance,
     "Faster CPU emulation",
     "Uses less exact floating-point arithmetic.",
     {},
     "unsafe_cpu",
     "@global|false|true",
     "@global"},
    {Category::performance,
     "Faster DMA",
     "Reduces GPU transfer checks.",
     {},
     "unsafe_dma",
     "@global|false|true",
     "@global"},
    {Category::performance,
     "Reactive flushing",
     "Keeps GPU memory readbacks accurate.",
     {},
     "reactive_flushing",
     "@global|false|true",
     "@global"},
    {Category::performance,
     "Skip CPU invalidation",
     "Skips some GPU memory invalidation checks.",
     {},
     "skip_invalidation",
     "@global|false|true",
     "@global"},
    {Category::performance,
     "Swap file",
     "Allows the emulator to use its disk swap store.",
     {},
     "swap_file",
     "@global|false|true",
     "@global"},
    {Category::performance,
     "GPU clock",
     "Changes the time reported to the emulated game.",
     {},
     "gpu_clock",
     "@global|normal|boost|overclock|fixed",
     "@global"},
    {Category::graphics,
     "Renderer",
     {},
     "string",
     "renderer",
     "@global|opengl|vulkan",
     "@global",
     "",
     "Default|OpenGL|Vulkan"},
    {Category::graphics,
     "Resolution",
     {},
     "string",
     "resolution",
     "@global|0.5x|0.75x|1x|1.5x|2x|3x|4x",
     "@global",
     "",
     ""},
    {Category::graphics,
     "Upscaling filter",
     {},
     "string",
     "upscaling_filter",
     "@global|bilinear|fsr|bicubic|nearest|fsr3",
     "@global",
     "",
     "Default|Bilinear|AMD FSR|Bicubic|Nearest|AMD FSR 3"},
    {Category::graphics,
     "Refresh rate",
     {},
     "string",
     "refresh_rate",
     "@global|60|120",
     "@global",
     " Hz",
     ""},
    {Category::graphics,
     "FPS overlay",
     {},
     "value",
     "fps_overlay",
     "@global|false|true",
     "@global",
     "",
     "Default|Off|On"},
    {Category::graphics,
     "Frame generation",
     {},
     "value",
     "frame_gen",
     "@global|false|true",
     "@global",
     "",
     "Default|Off|On"},
    {Category::graphics,
     "Frame generation target",
     {},
     "string",
     "frame_gen_target",
     "@global|auto|60|90|120|144|240",
     "@global",
     "",
     "Default|Auto|60 Hz|90 Hz|120 Hz|144 Hz|240 Hz"},
    {Category::graphics,
     "Frame generation multiplier",
     {},
     "string",
     "frame_gen_multiplier",
     "@global|2|3|4",
     "@global",
     "",
     "Default|2×|3×|4×"},
    {Category::graphics,
     "Frame generation type",
     {},
     "string",
     "frame_gen_type",
     "@global|fsr3|lsfg|mihawk",
     "@global",
     "",
     "Default|AMD FSR 3|Lossless Scaling|MihawkGen"},
    {Category::audio,
     "Game volume",
     {},
     "value",
     "volume",
     "@global|0|10|20|30|40|50|60|70|80|90|100",
     "@global",
     "%",
     ""},
    {Category::audio,
     "Mute",
     {},
     "value",
     "mute",
     "@global|false|true",
     "@global",
     "",
     "Default|Off|On"},
    {Category::controller,
     "Vibration",
     {},
     "value",
     "vibration",
     "@global|false|true",
     "@global",
     "",
     "Default|Off|On"},
    {Category::controller,
     "Controller type",
     {},
     "string",
     "controller",
     "@global|pro|handheld|dual_joycons|left_joycon|right_joycon",
     "@global",
     "",
     "Default|Pro Controller|Handheld|Dual Joy-Cons|Left Joy-Con|Right Joy-Con"},
    {Category::system,
     "Language",
     {},
     "string",
     "language",
     "@global|en-US|en-GB|fr|fr-CA|de|it|es|es-419|pt|pt-BR|nl|ru|pl|ja|ko|zh-Hans|zh-Hant|th",
     "@global",
     "",
     "Default|English (US)|English (UK)|French|French (Canada)|German|Italian|Spanish|Spanish "
     "(Latin America)|Portuguese|Portuguese (Brazil)|Dutch|Russian|Polish|Japanese|Korean|Chinese "
     "(Simplified)|Chinese (Traditional)|Thai"},
};

constexpr ProfileField kEcamWiiUFields[] = {
    {Category::graphics,
     "Performance overlay",
     {},
     "",
     "overlay",
     "@global|0|1",
     "@global",
     "",
     "Default|Off|On"},
    {Category::graphics,
     "Upscaling filter",
     "Scales the Wii U image to the display.",
     {},
     "upscaleFilter",
     "@global|0|1|2|3|4",
     "@global",
     {},
     "Default|Bilinear|Bicubic|Bicubic Hermite|Nearest|AMD FSR 1"},
    {Category::graphics,
     "ReShade",
     "Toggles the display shader.",
     {},
     "reshade",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::performance,
     "High frame rate",
     "Uses the emulator's higher frame-rate mode.",
     {},
     "highFrameRate",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::performance,
     "Frame pacing",
     "Controls how the emulator paces frame delivery.",
     {},
     "framePacing",
     "@global|1|2|3",
     "@global",
     {},
     "Default|Off|2 refreshes per frame|3 refreshes per frame"},
    {Category::performance,
     "Frame generation",
     "Toggles generated frames.",
     {},
     "frameGeneration",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::performance,
     "Asynchronous shaders",
     "Compiles shaders asynchronously.",
     {},
     "asyncShaders",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::audio,
     "Volume",
     "Sets this game's output volume.",
     {},
     "volume",
     "@global|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15|16|17|18|19|20|21|22|23|24|25|26|27|28|29|30|"
     "31|32|33|34|35|36|37|38|39|40|41|42|43|44|45|46|47|48|49|50|51|52|53|54|55|56|57|58|59|60|61|"
     "62|63|64|65|66|67|68|69|70|71|72|73|74|75|76|77|78|79|80|81|82|83|84|85|86|87|88|89|90|91|92|"
     "93|94|95|96|97|98|99|100",
     "@global",
     "%"},
};

constexpr ProfileField kEcamDsFields[] = {
    {Category::graphics,
     "Screen filter",
     "Controls how the DS screens are scaled.",
     {},
     "dsFilter",
     "@global|0|1|2",
     "@global",
     {},
     "Default|Sharp|Smooth|Square pixels"},
    {Category::graphics,
     "Screen rotation",
     "Rotates both DS screens.",
     {},
     "dsRotation",
     "@global|0|1|2|3",
     "@global",
     {},
     "Default|Upright|90° right|Upside down|90° left"},
    {Category::graphics,
     "Screen gap",
     "Adds a gap between the two screens.",
     {},
     "screenGap",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::performance,
     "CPU recompiler",
     "Uses melonDS’s CPU recompiler when executable memory is available.",
     {},
     "dsJit",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::system,
     "Use console BIOS",
     "Use BIOS files from the melonDS BIOS folder.",
     {},
     "dsOwnBios",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::graphics,
     "Screen layout",
     "Choose how the two DS screens fit on the display.",
     {},
     "layout",
     "@global|0|1|2|3",
     "@global",
     {},
     "Default|Top above bottom|Top screen only|Large top screen|Side by side"},
    {Category::audio,
     "Volume",
     "Set this game's output level.",
     {},
     "volume",
     "@global|0|10|20|30|40|50|60|70|80|90|100",
     "@global",
     "%"},
};

constexpr ProfileField kEcam3dsFields[] = {
    {Category::graphics,
     "Internal resolution",
     "Multiplies the game resolution.",
     {},
     "resolution",
     "@global|1|2|3|4|5|6|7|8|9|10",
     "@global",
     "×"},
    {Category::graphics,
     "Texture filter",
     "Controls how upscaled textures are sampled.",
     {},
     "textureFilter",
     "@global|0|2|3|4|5",
     "@global",
     {},
     "Default|None|Bicubic|ScaleForce|xBRZ|MMPX"},
    {Category::graphics,
     "Custom textures",
     "Loads replacements installed in the emulator.",
     {},
     "customTextures",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::performance,
     "Asynchronous shaders",
     "Compiles shaders asynchronously.",
     {},
     "asyncShaderCompilation",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::performance,
     "Hardware shaders",
     "Controls the emulator's hardware shader option.",
     {},
     "hwShaders",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::performance,
     "Frame generation",
     "Toggles generated frames.",
     {},
     "frameGeneration",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::audio,
     "Volume",
     "Sets this game's output volume.",
     {},
     "volume",
     "@global|0|10|20|30|40|50|60|70|80|90|100",
     "@global",
     "%"},
    {Category::graphics,
     "Outline fix",
     {},
     "",
     "invariantPosition",
     "@global|0|1",
     "@global",
     "",
     "Default|Off|On"},
    {Category::graphics,
     "Screen layout",
     {},
     "",
     "layout",
     "@global|0|1|2|3",
     "@global",
     "",
     "Default|Top above bottom|Top screen only|Large top screen|Side by side"},
    {Category::graphics,
     "Border",
     {},
     "",
     "border",
     "@global|0|1|2|3|4|5",
     "@global",
     "",
     "Default|None|Midnight|Waves|Aurora|Shell|Playtendoh"},
    {Category::graphics,
     "Screen rotation",
     {},
     "",
     "dsRotation",
     "@global|0|1|2|3",
     "@global",
     "",
     "Default|Upright|90° right|Upside down|90° left"},
    {Category::graphics,
     "Screen gap",
     {},
     "",
     "screenGap",
     "@global|0|1",
     "@global",
     "",
     "Default|Off|On"},
    {Category::graphics,
     "Hide touch screen",
     {},
     "",
     "hiddenTouch",
     "@global|0|1",
     "@global",
     "",
     "Default|Off|On"},
    {Category::graphics,
     "Red/cyan 3D",
     {},
     "",
     "anaglyph",
     "@global|0|1",
     "@global",
     "",
     "Default|Off|On"},
    {Category::system,
     "Region",
     {},
     "",
     "region",
     "@global|-1|0|1|2|3|4|5|6",
     "@global",
     "",
     "Default|Automatic|Japan|USA|Europe|Australia|China|Korea|Taiwan"},
    {Category::system,
     "Language",
     {},
     "",
     "language",
     "@global|-1|0|1|2|3|4|5|6|7|8|9|10|11",
     "@global",
     "",
     "Default|Automatic|Japanese|English|French|German|Italian|Spanish|Chinese "
     "(simplified)|Korean|Dutch|Portuguese|Russian|Chinese (traditional)"},
    {Category::performance,
     "CPU clock",
     {},
     "",
     "cpuClock",
     "@global|25|50|75|100|125|150|175|200|300|400",
     "@global",
     "%",
     ""},
};

// TrinityX360 1.0.8 uses sparse numeric overrides in game-settings/<title ID>.txt.
constexpr ProfileField kTrinity360Fields[] = {
    {Category::graphics, "Image filter", {}, {}, "image_filter", "@global|0|1|2", "@global"},
    {Category::graphics, "Anti-aliasing", {}, {}, "antialiasing", "@global|0|3", "@global"},
    {Category::graphics, "Anisotropic filtering", {}, {}, "anisotropic", "@global|0|4", "@global"},
    {Category::graphics, "Draw scale", {}, {}, "draw_scale", "@global|0|2", "@global"},
    {Category::graphics,
     "Aspect ratio",
     {},
     {},
     "stretch",
     "@global|0|1",
     "@global",
     {},
     "Default|Preserve|Stretch"},
    {Category::graphics,
     "Integer scaling",
     {},
     {},
     "integer_scaling",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::graphics,
     "Scanlines",
     {},
     {},
     "scanlines",
     "@global|0|1|2",
     "@global",
     {},
     "Default|Off|Subtle|Medium"},
    {Category::performance,
     "Frame rate limit (screen)",
     {},
     {},
     "present_limit",
     "@global|0|1",
     "@global"},
    {Category::system,
     "Save location",
     {},
     {},
     "save_drive",
     "@global|0|1",
     "@global",
     {},
     "Default|Ask every time|Internal storage"},
};

// PS5X360 stores the option indices used by its launcher table.
constexpr ProfileField kPs5X360Fields[] = {
    {Category::graphics,
     "Image filter",
     {},
     {},
     "image_filter",
     "@global|0|1|2",
     "@global",
     {},
     "Default|Simple|CAS|FSR"},
    {Category::graphics,
     "Sharpness",
     {},
     {},
     "sharpness",
     "@global|0|1|2",
     "@global",
     {},
     "Default|Soft|Standard|Strong"},
    {Category::graphics,
     "Aspect ratio",
     {},
     {},
     "stretch",
     "@global|0|1",
     "@global",
     {},
     "Default|Preserve|Stretch"},
    {Category::graphics,
     "Anisotropic filtering",
     {},
     {},
     "anisotropic",
     "@global|0|1|2|3|4",
     "@global",
     {},
     "Default|Game|2×|4×|8×|16×"},
    {Category::graphics,
     "Emulated resolution",
     {},
     {},
     "internal_resolution",
     "@global|0|1|2|3",
     "@global",
     {},
     "Default|720p|1080p|480p|540p"},
    {Category::graphics,
     "Emulated refresh rate",
     {},
     {},
     "video_clock",
     "@global|0|1",
     "@global",
     {},
     "Default|60 Hz|120 Hz"},
    {Category::graphics, "VSync", {}, {}, "vsync", "@global|0|1", "@global", {}, "Default|Off|On"},
    {Category::graphics,
     "Gamma",
     {},
     {},
     "gamma",
     "@global|0|1|2",
     "@global",
     {},
     "Default|HDTV|sRGB|Linear"},
    {Category::graphics,
     "Depth precision",
     {},
     {},
     "depth_precision",
     "@global|0|1|2",
     "@global",
     {},
     "Default|Fast|Accurate|Accurate and rounded"},
    {Category::graphics,
     "Decal correction",
     {},
     {},
     "decal_bias",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::graphics,
     "Geometry rounding",
     {},
     {},
     "mulsc",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::performance,
     "Fast locks",
     {},
     {},
     "fast_locks",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::performance,
     "Optimized graphics memory",
     {},
     {},
     "memory_boost",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::performance,
     "Dynamic buffer optimization",
     {},
     {},
     "dynamic_buffers",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::performance,
     "Memory update window",
     {},
     {},
     "memory_window",
     "@global|0|1|2",
     "@global",
     {},
     "Default|16 KiB|64 KiB|256 KiB"},
    {Category::performance,
     "Visibility queries",
     {},
     {},
     "occlusion",
     "@global|0|1|2|3",
     "@global",
     {},
     "Default|Fast|Approximate|Alternative fast|Accurate"},
    {Category::performance,
     "Graphics readback",
     {},
     {},
     "readback",
     "@global|0|1|2",
     "@global",
     {},
     "Default|Off|Fast|Full"},
    {Category::performance,
     "GPU memory export",
     {},
     {},
     "memexport",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::performance,
     "Asynchronous shaders",
     {},
     {},
     "async_shaders",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::performance,
     "Reload GPU-written memory",
     {},
     {},
     "clear_pages",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::performance,
     "Draw with released memory",
     {},
     {},
     "released_memory",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::performance,
     "Yield CPU while waiting",
     {},
     {},
     "guest_yield",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::performance,
     "Shader preparation threads",
     {},
     {},
     "pipeline_threads",
     "@global|0|1|2|3",
     "@global",
     {},
     "Default|Auto|2|4|6"},
    {Category::performance,
     "Fast dot product",
     {},
     {},
     "fast_dot",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::performance,
     "Conservative recompiler",
     {},
     {},
     "no_promotion",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::performance,
     "Allow null page access",
     {},
     {},
     "zero_page",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::audio,
     "Game volume",
     {},
     {},
     "volume",
     "@global|0|1|2|3",
     "@global",
     {},
     "Default|25%|50%|75%|100%"},
    {Category::audio,
     "XMA audio decoder",
     {},
     {},
     "xma_decoder",
     "@global|0|1|2",
     "@global",
     {},
     "Default|New|Old|Original Xenia"},
    {Category::audio,
     "Inline audio decoding",
     {},
     {},
     "xma_inline",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::controller,
     "Vibration",
     {},
     {},
     "vibration",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::controller,
     "Left stick dead zone",
     {},
     {},
     "deadzone_left",
     "@global|0|1|2|3|4|5",
     "@global",
     {},
     "Default|0%|5%|10%|15%|20%|25%"},
    {Category::controller,
     "Right stick dead zone",
     {},
     {},
     "deadzone_right",
     "@global|0|1|2|3|4|5",
     "@global",
     {},
     "Default|0%|5%|10%|15%|20%|25%"},
    {Category::controller,
     "Phone camera motion",
     "Receives motion diagnostics from the phone settings page.",
     {},
     "motion_phone",
     "@global|0|1",
     "@global",
     {},
     "Default|Off|On"},
    {Category::system,
     "Arcade game mode",
     "Chooses the Xbox Live Arcade trial or full-game mode.",
     {},
     "arcade_full",
     "@global|0|1",
     "@global",
     {},
     "Default|Trial|Full game"},
};

constexpr ProfileField kFlycastFields[] = {
    {Category::graphics,
     "Internal resolution",
     "Dreamcast render height.",
     {},
     "config.rend.Resolution",
     "@global|480|960|1440|1920|2160|2400|2880|3360|3840|4320|4800",
     "@global",
     "p"},
    {Category::graphics,
     "Widescreen",
     "Render beyond the original 4:3 frame.",
     {},
     "config.rend.WideScreen",
     "@global|no|yes",
     "@global",
     {},
     "Emulator default|Disabled|Enabled"},
    {Category::graphics,
     "Texture filtering",
     "Use the game's filtering or force a filter.",
     {},
     "config.rend.TextureFiltering",
     "@global|0|1|2",
     "@global",
     {},
     "Emulator default|Game default|Nearest|Linear"},
    {Category::system,
     "Region",
     "Dreamcast BIOS region.",
     {},
     "config.Dreamcast.Region",
     "@global|0|1|2|3",
     "@global",
     {},
     "Emulator default|Japan|USA|Europe|Follow the game"},
    {Category::system,
     "Video cable",
     "Dreamcast video cable.",
     {},
     "config.Dreamcast.Cable",
     "@global|0|2|3",
     "@global",
     {},
     "Emulator default|VGA|RGB|Composite"},
    {Category::system,
     "Fast disc loading",
     "Faster disc reads. Some games require accurate timing.",
     {},
     "config.FastGDRomLoad",
     "@global|no|yes",
     "@global",
     {},
     "Emulator default|Disabled|Enabled"},
    {Category::graphics,
     "Anisotropic filtering",
     "Sharpen mipmapped textures viewed at an angle.",
     {},
     "config.rend.AnisotropicFiltering",
     "@global|1|2|4|8|16",
     "@global",
     {},
     "Emulator default|Off|2×|4×|8×|16×"},
    {Category::graphics,
     "Texture upscaling",
     "Upscale textures with xBRZ. Best suited to 2D pixel art.",
     {},
     "config.rend.TextureUpscale2",
     "@global|1|2|3|4|5|6",
     "@global",
     {},
     "Emulator default|Off|2×|3×|4×|5×|6×"},
    {Category::graphics,
     "Custom textures",
     "Load high-resolution textures from the per-game textures folder.",
     {},
     "config.rend.CustomTextures",
     "@global|no|yes",
     "@global",
     {},
     "Emulator default|Disabled|Enabled"},
    {Category::graphics,
     "Frame generation",
     "Generate intermediate frames. This feature is experimental.",
     {},
     "ps5.FrameGeneration",
     "@global|0|1|2",
     "@global",
     {},
     "Emulator default|Off|Light|Full"},
    {Category::graphics,
     "Automatic frame skipping",
     "Skip frames when the emulator cannot maintain full speed.",
     {},
     "config.pvr.AutoSkipFrame",
     "@global|0|1|2",
     "@global",
     {},
     "Emulator default|Off|Normal|Maximum"},
    {Category::graphics,
     "Show frame rate",
     "Show the frame rate during gameplay.",
     {},
     "config.rend.ShowFPS",
     "@global|no|yes",
     "@global",
     {},
     "Emulator default|Disabled|Enabled"},
    {Category::audio,
     "DSP emulation",
     "Improve sound accuracy at the cost of extra processing.",
     {},
     "config.aica.DSPEnabled",
     "@global|no|yes",
     "@global",
     {},
     "Emulator default|Disabled|Enabled"},
    {Category::audio,
     "Audio buffer",
     "Increase the buffer to reduce crackling at the cost of higher latency.",
     {},
     "config.aica.BufferSize",
     "@global|1411|2822|4233|5644|8467|11289",
     "@global",
     {},
     "Emulator default|32 ms|64 ms|96 ms|128 ms|192 ms|256 ms"},
};

constexpr ProfileField kVitaFields[] = {
    {Category::graphics, "Internal resolution", "", "", "resolution-multiplier", "@global|1|1.5|2|3|4", "@global", "×", ""},
    {Category::graphics, "Screen filter", "", "", "screen-filter", "@global|Nearest|Bilinear|Bicubic|FXAA|SMAA|FSR", "@global", "", ""},
    {Category::graphics, "Anisotropic filtering", "", "", "anisotropic-filtering", "@global|1|2|4|8|16", "@global", "×", ""},
    {Category::graphics, "Vertical sync", "", "", "v-sync", "@global|0|1", "@global", "", "Default|Off|On"},
    {Category::graphics, "High accuracy", "", "", "high-accuracy", "@global|0|1", "@global", "", "Default|Off|On"},
    {Category::graphics, "Disable surface synchronization", "", "", "disable-surface-sync", "@global|0|1", "@global", "", "Default|Off|On"},
    {Category::graphics, "Display stretch", "", "", "stretch-the-display-area", "@global|0|1", "@global", "", "Default|Off|On"},
    {Category::graphics, "Pixel-perfect fullscreen", "", "", "fullscreen-hd-res-pixel-perfect", "@global|0|1", "@global", "", "Default|Off|On"},
    {Category::performance, "CPU optimizations", "", "", "cpu-opt", "@global|0|1", "@global", "", "Default|Off|On"},
    {Category::performance, "Async pipeline compilation", "", "", "async-pipeline-compilation", "@global|0|1", "@global", "", "Default|Off|On"},
    {Category::performance, "Shader cache", "", "", "shader-cache", "@global|0|1", "@global", "", "Default|Off|On"},
    {Category::performance, "SPIR-V shaders", "", "", "spirv-shader", "@global|0|1", "@global", "", "Default|Off|On"},
    {Category::performance, "Texture cache", "", "", "texture-cache", "@global|0|1", "@global", "", "Default|Off|On"},
    {Category::audio, "Audio volume", "", "", "audio-volume", "@global|0|10|20|30|40|50|60|70|80|90|100", "@global", "%", ""},
    {Category::audio, "NGS audio", "", "", "enable-ngs", "@global|0|1", "@global", "", "Default|Off|On"},
    {Category::textures, "Import textures", "", "", "import-textures", "@global|0|1", "@global", "", "Default|Off|On"},
    {Category::textures, "Export textures", "", "", "export-textures", "@global|0|1", "@global", "", "Default|Off|On"},
    {Category::textures, "Export textures as PNG", "", "", "export-as-png", "@global|0|1", "@global", "", "Default|Off|On"},
    {Category::system, "PlayStation TV mode", "", "", "pstv-mode", "@global|0|1", "@global", "", "Default|Off|On"},
    {Category::system, "Confirm button", "", "", "sys-button", "@global|0|1", "@global", "", "Default|Circle|Cross"},
    {Category::advanced, "Log active shaders", "", "", "log-active-shaders", "@global|0|1", "@global", "", "Default|Off|On"},
    {Category::advanced, "Log shader uniforms", "", "", "log-uniforms", "@global|0|1", "@global", "", "Default|Off|On"},
    {Category::advanced, "Debug color surfaces", "", "", "color-surface-debug", "@global|0|1", "@global", "", "Default|Off|On"},
    {Category::advanced, "Disable mask bit", "", "", "disable-mask-bit", "@global|0|1", "@global", "", "Default|Off|On"},
    {Category::performance, "File loading delay", "", "", "file-loading-delay", "@global|0|5|10|15|20|25|30", "@global", " ms", ""},
    {Category::system, "Time format", "", "", "sys-time-format", "@global|0|1", "@global", "", "Default|12-hour|24-hour"},
    {Category::system, "Date format", "", "", "sys-date-format", "@global|0|1|2", "@global", "", "Default|YYYY/MM/DD|DD/MM/YYYY|MM/DD/YYYY"},
    {Category::system, "System language", "", "", "sys-lang", "@global|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15|16|17|18|19", "@global", "", "Default|Japanese|English (US)|French|Spanish|German|Italian|Dutch|Portuguese (Portugal)|Russian|Korean|Chinese (Traditional)|Chinese (Simplified)|Finnish|Swedish|Danish|Norwegian|Polish|Portuguese (Brazil)|English (UK)|Turkish"},
    {Category::system, "Keyboard language", "Use one keyboard language for this game or inherit the emulator's list.",
     "", "ime-language",
     "@global|1|2|4|8|16|32|64|128|256|512|1024|2048|4096|8192|16384|32768|65536|131072|262144|524288",
     "@global", "",
     "Default|Danish|German|English (US)|Spanish|French|Italian|Dutch|Norwegian|Polish|Portuguese (Portugal)|Russian|Finnish|Swedish|Japanese|Korean|Chinese (Simplified)|Chinese (Traditional)|Portuguese (Brazil)|English (UK)|Turkish"},
    {Category::graphics, "VBlank rate", "", "", "vblank-rate", "@global|0|60|90|120|144|180|240", "@global", "", "Default|Match display|60 Hz|90 Hz|120 Hz|144 Hz|180 Hz|240 Hz"},
    {Category::performance, "Memory mapping", "", "", "memory-mapping",
     "@global|disabled|double-buffer|external-host|page-table", "@global", "",
     "Default|Disabled|Double buffer|External host|Page table"},
    {Category::system, "System modules", "", "", "modules-mode", "@global|0|1|2", "@global", "",
     "Default|Automatic|Automatic and manual|Manual"},
    {Category::system, "Offline PSN sign-in", "Reports a signed-in state to the game without connecting to PSN.",
     "", "psn-signed-in", "@global|0|1", "@global", "", "Default|Off|On"},
};

std::span<const ProfileField> profile_fields(ProfileEngine engine)
{
    switch (engine)
    {
    case ProfileEngine::vita3k:
        return kVitaFields;
    case ProfileEngine::ps5sx2:
        return kPs2Fields;
    case ProfileEngine::psp5:
        return kPspFields;
    case ProfileEngine::porpoise:
        return kPorpoiseFields;
    case ProfileEngine::swanstation:
        return kSwanFields;
    case ProfileEngine::capymobile:
        return kCapyFields;
    case ProfileEngine::supermodel:
        return k_supermodelFields;
    case ProfileEngine::fceuxs5:
        return k_fceuxs5Fields;
    case ProfileEngine::furry5zx:
        return kFurryFields;
    case ProfileEngine::ruffle:
        return kRuffleFields;
    case ProfileEngine::arcadeps5:
        return kArcadeFields;
    case ProfileEngine::gbcx:
        return kGbcxFields;
    case ProfileEngine::gbax:
        return kGbaxFields;
    case ProfileEngine::stella:
        return kStellaFields;
    case ProfileEngine::ymirstation:
        return kYmirFields;
    case ProfileEngine::psgopher:
        return kPsgopherFields;
    case ProfileEngine::fbneo:
        return kFbneoFields;
    case ProfileEngine::beetlepce:
        return kBeetlePceFields;
    case ProfileEngine::snes9x:
        return kSnes9xFields;
    case ProfileEngine::genesis:
        return kGenesisFields;
    case ProfileEngine::psflycast:
        return kFlycastFields;
    case ProfileEngine::xpsemu:
        return kXpsFields;
    case ProfileEngine::eglantine:
        return kEglantineFields;
    case ProfileEngine::ecam_wiiu:
        return kEcamWiiUFields;
    case ProfileEngine::ecam_ds:
        return kEcamDsFields;
    case ProfileEngine::ecam_3ds:
        return kEcam3dsFields;
    case ProfileEngine::trinity360:
        return kTrinity360Fields;
    case ProfileEngine::ps5x360:
        return kPs5X360Fields;
    case ProfileEngine::ps5sx3:
        return kProfileFields;
    }
    return {};
}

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
    if (field.key == "volume" && field.unit == "%")
    {
        int level = 0;
        const auto parsed = std::from_chars(value.data(), value.data() + value.size(), level);
        return parsed.ec == std::errc() && parsed.ptr == value.data() + value.size() &&
               level >= 0 && level <= 100;
    }
    if (value.empty())
        return false;
    int minimum = 0;
    int maximum = 0;
    if (field.key == "  Resolution Scale:")
    {
        minimum = 50;
        maximum = 300;
    }
    else if (field.key == "  Desired Audio Buffer Duration:")
    {
        minimum = 4;
        maximum = 250;
    }
    else if (field.key == "  Vblank Rate:")
    {
        minimum = 1;
        maximum = 6000;
    }
    else if (field.key == "  Master Volume:")
        maximum = 200;
    else if (field.key == "  Time Stretching Threshold:")
        maximum = 100;
    else
        return false;
    int number = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), number);
    return parsed.ec == std::errc() && parsed.ptr == value.data() + value.size() &&
           number >= minimum && number <= maximum;
}

struct ScalarLocation
{
    std::size_t section_end = std::string_view::npos;
    std::string_view value;
    bool valid = true;
};

std::string_view trim_ini(std::string_view value)
{
    const auto first = value.find_first_not_of(" \t\r");
    if (first == std::string_view::npos)
        return {};
    return value.substr(first, value.find_last_not_of(" \t\r") - first + 1);
}

ScalarLocation locate_ini_field(std::string_view text, std::string_view key,
                                std::string_view section = {})
{
    ScalarLocation out;
    bool active = section.empty(), seen = false;
    for (std::size_t pos = 0; pos < text.size();)
    {
        const auto end = text.find('\n', pos);
        const auto raw = text.substr(pos, end == std::string_view::npos ? end : end - pos);
        const auto line =
            trim_ini(pos == 0 && raw.starts_with("\xef\xbb\xbf") ? raw.substr(3) : raw);
        if (!section.empty() && line.starts_with('[') && line.ends_with(']'))
        {
            if (active)
                out.section_end = pos;
            active = line == section;
            if (active)
            {
                if (seen)
                    return {std::string_view::npos, {}, false};
                seen = true;
                out.section_end = text.size();
            }
        }
        else if (active && !line.empty() && line.front() != '#' && line.front() != ';')
        {
            const auto eq = line.find('=');
            if (eq != std::string_view::npos)
            {
                auto field = trim_ini(line.substr(0, eq));
                if (field.starts_with("EmuCore/GS/"))
                    field.remove_prefix(std::string_view("EmuCore/GS/").size());
                if (field == key)
                {
                    const auto value = trim_ini(line.substr(eq + 1));
                    if (!out.value.empty() || value.empty())
                        return {std::string_view::npos, {}, false};
                    out.value = value;
                }
            }
        }
        if (end == std::string_view::npos)
            break;
        pos = end + 1;
    }
    return out;
}

// Edit only the two-level block mappings emitted by PS5SX3. Unknown keys and
// comments remain byte-for-byte. Ambiguous YAML is left to the emulator.
ScalarLocation locate_field(std::string_view text, const ProfileField &field)
{
    if (field.section.empty() || field.section.starts_with('['))
        return locate_ini_field(text, field.key, field.section);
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
        const auto old = field.section.empty() || field.section.starts_with('[')
                             ? location.value
                             : unquote(location.value);
        text.replace(static_cast<std::size_t>(old.data() - text.data()), old.size(), value);
        return true;
    }
    const bool crlf = text.find("\r\n") != std::string::npos;
    const std::string newline = crlf ? "\r\n" : "\n";
    if (!text.empty() && text.back() != '\n')
        text += newline;
    if (field.section.empty())
    {
        text += std::string(field.key) + "=" + value + newline;
        return true;
    }
    const auto line =
        std::string(field.key) +
        (field.section.starts_with('[') ? "=" + value : " " + yaml_value(field, value)) + newline;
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

bool card_field(const ProfileField &field)
{
    return field.key == "MemoryCards/Slot1_Filename" || field.key == "MemoryCards/Slot2_Filename";
}

std::string card_choices(const std::string &directory)
{
    std::string result = "@global";
    std::vector<std::string> names;
    // The console runtime supplies getdents through list_directory.
    for (const auto &entry : save::list_directory(directory))
    {
        const auto &name = entry.name;
        if (entry.directory || name.empty() || name.front() == '.' || name.size() > 120 ||
            name.find_first_of("|#;=\r\n\t") != std::string::npos)
            continue;
        std::string lower = name;
        for (auto &c : lower)
            if (c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
        struct stat info
        {
        };
        if ((lower.ends_with(".ps2") || lower.ends_with(".mcr") || lower.ends_with(".mcd") ||
             lower.ends_with(".bin") || lower.ends_with(".mc2")) &&
            ::stat((directory + "/" + name).c_str(), &info) == 0 && S_ISREG(info.st_mode) &&
            info.st_size >= 131072)
            names.push_back(name);
    }
    std::sort(names.begin(), names.end());
    for (const auto &name : names)
        result += "|" + name;
    return result;
}

constexpr std::size_t kProfileLimit = 128u << 10;

} // namespace

bool GameProfile::open(const std::string &root, const std::string &serial,
                       const std::string &state_dir)
{
    *this = GameProfile{};
    path_ = config_path(root, serial);
    if (path_.empty())
        return false;
    directory_ = path_.substr(0, path_.rfind('/'));
    wiki_ = directory_ + "_wiki/config_" + serial + ".yml";
    if (!state_dir.empty())
        exchange_ = state_dir + "/ps5sx3-config-" + serial + ".yml";
    if (!load_current(baseline_, custom_))
        return false;
    save::read_file(wiki_, &recommended_, kProfileLimit);
    build_settings();
    return true;
}

std::string GameProfile::ps5sx2_stem(const std::string &game)
{
    return image_stem(game);
}

std::string GameProfile::ps5sx2_serial(const std::string &data, const std::string &path)
{
    for (const char *cache : {"/cache/chd-serials.txt", "/chd-serials.txt"})
    {
        std::string text;
        if (!save::read_file(data + cache, &text, 4u << 20))
            continue;
        for (std::string_view remaining(text); !remaining.empty();)
        {
            const auto end = remaining.find('\n');
            auto line = remaining.substr(0, end);
            remaining.remove_prefix(end == std::string_view::npos ? remaining.size() : end + 1);
            const auto tab = line.find('\t');
            if (tab == std::string_view::npos || line.substr(0, tab) != path)
                continue;
            for (int column = 0; column < 3; ++column)
            {
                const auto next = line.find('\t');
                line.remove_prefix(next == std::string_view::npos ? line.size() : next + 1);
            }
            const auto serial = trim_ini(line.substr(0, line.find('\t')));
            if (!serial.empty() && serial != "-")
                return std::string(serial);
        }
    }
    return {};
}

std::string GameProfile::ps5sx2_cached_crc(const std::string &data, const std::string &serial)
{
    const auto normalize = [](std::string_view input)
    {
        std::string out;
        for (char c : input)
        {
            if (c >= 'a' && c <= 'z')
                c = static_cast<char>(c + ('A' - 'a'));
            if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
                out += c;
        }
        return out;
    };
    const auto id = normalize(serial);
    if (id.empty())
        return {};
    std::string found;
    // OrbisDir("cache") returns the data root when the cache directory did
    // not yet exist. Both files can remain after an emulator update.
    for (const char *cache : {"/cache/game-crcs.txt", "/game-crcs.txt"})
    {
        std::string text;
        if (!save::read_file(data + cache, &text, kProfileLimit))
            continue;
        for (std::string_view remaining(text); !remaining.empty();)
        {
            const auto end = remaining.find('\n');
            const auto line = trim_ini(remaining.substr(0, end));
            remaining.remove_prefix(end == std::string_view::npos ? remaining.size() : end + 1);
            const auto separator = line.find_first_of(" \t");
            if (separator == std::string_view::npos || normalize(line.substr(0, separator)) != id)
                continue;
            const auto crc = trim_ini(line.substr(separator));
            if (crc.size() != 8 || crc == "00000000" ||
                crc.find_first_not_of("0123456789ABCDEFabcdef") != std::string_view::npos)
                return {};
            const auto normalized = normalize(crc);
            if (!found.empty() && found != normalized)
                return {};
            found = normalized;
        }
    }
    return found;
}

bool GameProfile::open_ps5sx2(const std::string &data, const std::string &game,
                              const std::string &state_dir)
{
    *this = GameProfile{};
    const auto stem = image_stem(game);
    if (stem.empty() || data.empty())
        return false;
    engine_ = ProfileEngine::ps5sx2;
    directory_ = data + "/settings";
    path_ = directory_ + "/" + stem + ".ini";
    if (!state_dir.empty())
        exchange_ = state_dir + "/ps5sx2-config-" + stem + ".ini";
    if (!load_current(baseline_, custom_))
        return false;
    const auto global = data + "/gs.ini";
    struct stat info
    {
    };
    if (::stat(global.c_str(), &info) == 0)
    {
        if (!S_ISREG(info.st_mode) || !save::read_file(global, &inherited_, kProfileLimit))
            return false;
    }
    else if (errno != ENOENT)
        return false;
    card_choices_ = card_choices(data + "/memcards");
    build_settings();
    return true;
}

std::string GameProfile::eglantine_title_id(std::string_view path)
{
    return library::eglantine_title_id(path);
}

bool GameProfile::uses_shared_json() const
{
    return engine_ == ProfileEngine::eglantine || engine_ == ProfileEngine::ecam_wiiu ||
           engine_ == ProfileEngine::ecam_3ds || engine_ == ProfileEngine::ecam_ds;
}

bool GameProfile::open_ecam(const std::string &data, const std::string &app,
                            const std::string &path, std::string_view system)
{
    *this = GameProfile{};
    const bool wiiu = system == "Nintendo - Wii U";
    const bool ds = system == "Nintendo - Nintendo DS";
    if (!wiiu && !ds && system != "Nintendo - Nintendo 3DS")
        return false;
    const std::string side = wiiu ? "wiiu" : ds ? "ds" : "3ds";
    json::Value catalogue;
    std::string bytes;
    if (save::read_file(data + "/library.json", &bytes, 8u << 20) &&
        !json::parse(bytes, &catalogue))
        return false;
    std::string id;
    for (const auto &entry : catalogue[side].elements())
    {
        auto saved_path = entry["path"].string_or("");
        if (saved_path.starts_with("/app0/"))
            saved_path = app + saved_path.substr(5);
        if (saved_path != path)
            continue;
        const auto value = entry["titleId"].string_or("");
        if (!id.empty() && id != value)
            return false;
        id = value;
    }
    if (!wiiu && !ds && (id.empty() || id == "0000000000000000"))
        id = library::inspect_3ds_image(path).program_id;
    if (ds && (id.empty() || id == "0000000000000000"))
    {
        struct stat info = {};
        if (::stat(path.c_str(), &info) != 0 || info.st_size < 0x200)
            return false;
        std::array<unsigned char, 0x200> header{};
        auto *file = std::fopen(path.c_str(), "rb");
        if (!file)
            return false;
        const auto size = std::fread(header.data(), 1, header.size(), file);
        std::fclose(file);
        const auto read32 = [&](std::size_t offset) -> std::uint32_t
        {
            return std::uint32_t(header[offset]) | (std::uint32_t(header[offset + 1]) << 8) |
                   (std::uint32_t(header[offset + 2]) << 16) |
                   (std::uint32_t(header[offset + 3]) << 24);
        };
        const auto arm9 = read32(0x20);
        if (size != header.size() || header[0x12] > 3 || arm9 < 0x200 ||
            arm9 >= static_cast<std::uint64_t>(info.st_size) || read32(0x2c) == 0)
            return false;
        const std::uint32_t tag = 0xd5000000 | header[0x15e] | (header[0x15f] << 8);
        char encoded[17];
        std::snprintf(encoded, sizeof(encoded), "%08x%08x", tag, read32(0x0c));
        id = encoded;
    }
    if (id.size() != 16 || id == "0000000000000000" ||
        id.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
        return false;
    for (char &ch : id)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    engine_ = wiiu ? ProfileEngine::ecam_wiiu : ds ? ProfileEngine::ecam_ds : ProfileEngine::ecam_3ds;
    directory_ = data;
    path_ = directory_ + "/ps5cemu.json";
    json_game_key_ = side + ":" + id;
    json::Value root;
    if (!load_current(baseline_, custom_) || (!custom_ && app != "/app0/playtendoh"))
        return false;
    if (!custom_)
        baseline_ = "{}";
    if (!json::parse(baseline_, &root) || !root.is_object())
        return false;
    build_settings();
    return true;
}

bool GameProfile::open_eglantine(const std::string &data, const std::string &title_id,
                                  bool bundled, const std::string &rom)
{
    *this = GameProfile{};
    const auto leaf = rom.substr(rom.find_last_of('/') + 1);
    const auto dot = leaf.rfind('.');
    auto ext = dot == std::string::npos ? std::string{} : leaf.substr(dot);
    for (auto &ch : ext)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    const bool path_profile = bundled && rom.starts_with('/') && rom.size() < 4095 &&
                              rom.find_first_of("\r\n") == std::string::npos &&
                              (ext == ".nsp" || ext == ".xci");
    if (data.empty() || data.front() != '/' ||
        (title_id.empty() ? !path_profile : eglantine_title_id(title_id) != title_id))
        return false;
    engine_ = ProfileEngine::eglantine;
    json_game_key_ = title_id;
    directory_ = data + "/config";
    path_ = directory_ + "/eglantineps5.json";
    if (!load_current(baseline_, custom_) || (!custom_ && !bundled))
        return false;
    if (!custom_)
        baseline_ = "{}";
    json::Value root;
    if (!json::parse(baseline_, &root) || !root.is_object())
        return false;
    const auto current = root["profiles"]["current"].string_or("");
    const auto first = root["profiles"]["first"].string_or("");
    // Match Eglantine's Settings::ProfileAt. Its first profile uses the
    // top-level document, while other profiles own independent settings.
    if (current.size() == 32 && current != first &&
        current.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos)
        json_profile_owner_ = current;
    const auto &owner = json_profile_owner_.empty()
        ? root : root["profile_settings"][json_profile_owner_];
    const auto &games = owner["games"];
    const std::string pending_key = "file:" + rom;
    if (path_profile && (title_id.empty() || games[pending_key].is_object()))
        json_game_key_ = pending_key;
    else
    {
        for (const auto &entry : games.members())
        {
            if (eglantine_title_id(entry.first) == title_id)
            {
                json_game_key_ = entry.first;
                break;
            }
        }
    }
    build_settings();
    return true;
}

bool GameProfile::open_psp5(const std::string &root, const std::string &disc,
                            const std::string &state_dir)
{
    *this = GameProfile{};
    if (root.empty() || root.front() != '/' || !library::is_title_id(disc))
        return false;
    engine_ = ProfileEngine::psp5;
    const auto stick = root + "/memstick";
    if (root == "/app0/psp5" &&
        (!save::ensure_directory(stick) || !save::ensure_directory(stick + "/PSP")))
        return false;
    directory_ = stick + "/PSP/SYSTEM";
    path_ = directory_ + "/" + disc + "_ppsspp.ini";
    if (!state_dir.empty())
        exchange_ = state_dir + "/psp5-config-" + disc + ".ini";
    if (!load_current(baseline_, custom_))
        return false;
    const auto global = directory_ + "/ppsspp.ini";
    struct stat info
    {
    };
    if (::stat(global.c_str(), &info) == 0)
    {
        if (!S_ISREG(info.st_mode) || !save::read_file(global, &inherited_, kProfileLimit))
            return false;
    }
    else if (errno != ENOENT)
        return false;
    build_settings();
    return true;
}

namespace
{
bool has_file(const std::string &path)
{
    struct stat info
    {
    };
    return ::stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode);
}

bool safe_root(std::string_view path)
{
    return path.starts_with('/') && path.size() < 512 &&
           path.find("..") == std::string_view::npos &&
           path.find_first_of("\r\n\t") == std::string_view::npos &&
           path.find('\0') == std::string_view::npos;
}

bool swan_serial(std::string_view disc)
{
    return disc.size() == 10 && disc[4] == '-' &&
           library::is_title_id(std::string(disc.substr(0, 4)) + std::string(disc.substr(5)));
}
} // namespace

std::string GameProfile::porpoise_data(const std::string &data, const std::string &app)
{
    const auto local = app + "/porpoise";
    if (has_file(local + "/stay-in-sandbox"))
        return has_file(local + "/settings.ini") ? local : std::string();
    std::string location;
    if (save::read_file(data + "/location.txt", &location, 512))
    {
        const auto target =
            std::string(trim_ini(std::string_view(location).substr(0, location.find('\n'))));
        if (safe_root(target) && has_file(target + "/settings.ini"))
            return target;
        return {};
    }
    // Porpoise migrates the app-folder config to /data and leaves the original.
    if (has_file(data + "/settings.ini"))
        return data;
    return has_file(local + "/settings.ini") ? local : std::string();
}

std::string GameProfile::swanstation_user(const std::string &data)
{
    std::string selected;
    if (save::read_file(data + "/profile.txt", &selected, 128))
    {
        const auto name = trim_ini(std::string_view(selected).substr(0, selected.find('\n')));
        if (!name.empty())
        {
            if (name.find_first_not_of(
                    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 _-") !=
                std::string_view::npos)
                return {};
            std::string profiles;
            if (!save::read_file(data + "/profiles.txt", &profiles, 16384))
                return {};
            bool found = false;
            for (std::string_view remaining(profiles); !remaining.empty();)
            {
                const auto end = remaining.find('\n');
                found |= trim_ini(remaining.substr(0, end)) == name;
                remaining.remove_prefix(end == std::string_view::npos ? remaining.size() : end + 1);
            }
            if (!found)
                return {};
            const auto profile = data + "/profiles/" + std::string(name);
            return has_file(profile + "/SwanStationPS5.ini") ? profile : std::string();
        }
    }
    return has_file(data + "/SwanStationPS5.ini") ? data : std::string();
}

std::string GameProfile::swanstation_disc(const std::string &data, const std::string &game,
                                          const std::string &emulator_path)
{
    struct stat info
    {
    };
    std::string records;
    if (::stat(game.c_str(), &info) != 0 || !S_ISREG(info.st_mode) ||
        !save::read_file(data + "/cache/serials.tsv", &records, 4u << 20))
        return {};
    const auto identity =
        "\t" + std::to_string(info.st_size) + "\t" + std::to_string(info.st_mtime) + "\t";
    const auto physical = game + identity;
    const auto virtual_path = emulator_path.empty() ? physical : emulator_path + identity;
    std::string result;
    for (std::string_view rest(records); !rest.empty();)
    {
        const auto end = rest.find('\n');
        const auto line = trim_ini(rest.substr(0, end));
        rest.remove_prefix(end == std::string_view::npos ? rest.size() : end + 1);
        if (!line.starts_with(physical) && !line.starts_with(virtual_path))
            continue;
        const auto candidate = line.substr(line.rfind('\t') + 1);
        if (!swan_serial(candidate) || (!result.empty() && result != candidate))
            return {};
        result = candidate;
    }
    return result;
}

bool GameProfile::open_flat(const std::string &data, const std::string &disc,
                            const std::string &global, const std::string &exchange,
                            ProfileEngine engine)
{
    *this = GameProfile{};
    if (!safe_root(data))
        return false;
    engine_ = engine;
    directory_ = data + "/game-settings";
    path_ = directory_ + "/" + disc + ".ini";
    exchange_ = exchange;
    if (!save::read_file(data + "/" + global, &inherited_, kProfileLimit) ||
        !load_current(baseline_, custom_))
        return false;
    build_settings();
    return true;
}

bool GameProfile::open_porpoise(const std::string &data, const std::string &disc,
                                const std::string &state_dir)
{
    if (disc.size() != 6 ||
        disc.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != std::string::npos)
        return false;
    return open_flat(data, disc, "settings.ini",
                     state_dir.empty() ? "" : state_dir + "/porpoise-config-" + disc + ".ini",
                     ProfileEngine::porpoise);
}

bool GameProfile::open_swanstation(const std::string &user, const std::string &disc,
                                   const std::string &state_dir)
{
    if (disc.empty())
    {
        *this = GameProfile{};
        if (!safe_root(user) ||
            !save::read_file(user + "/SwanStationPS5.ini", &inherited_, kProfileLimit))
            return false;
        engine_ = ProfileEngine::swanstation;
        swan_global_editor_ = true;
    }
    else if (!swan_serial(disc) ||
             !open_flat(user, disc, "SwanStationPS5.ini",
                        state_dir.empty() ? "" : state_dir + "/swanstation-config-" + disc + ".ini",
                        ProfileEngine::swanstation))
        return false;
    swan_global_path_ = user + "/SwanStationPS5.ini";
    swan_account_path_ = user + "/retroachievements.ini";
    save::read_file(swan_account_path_, &swan_account_, kProfileLimit);
    build_settings();
    return true;
}

std::string GameProfile::genesis_profile_key(std::string_view system, std::string_view rom)
{
    std::string_view folder;
    if (system == "Sega - Mega Drive - Genesis")
        folder = "MegaDrive";
    else if (system == "Sega - Mega-CD - Sega CD")
        folder = "SegaCD";
    else if (system == "Sega - Master System - Mark III")
        folder = "MasterSystem";
    else if (system == "Sega - Game Gear")
        folder = "GameGear";
    else if (system == "Sega - SG-1000")
        folder = "SG1000";
    const auto file = rom.substr(rom.rfind('/') + 1);
    const auto dot = file.rfind('.');
    const auto stem = file.substr(0, dot);
    if (folder.empty() || dot == std::string_view::npos || stem.empty() || stem.front() == '.' ||
        stem.size() > 220 || stem.find_first_of("\\\r\n\t") != std::string_view::npos ||
        stem.find('\0') != std::string_view::npos)
        return {};
    return std::string(folder) + "/" + std::string(stem);
}

bool GameProfile::open_vita3k(const std::string &data, const std::string &title_id)
{
    *this = GameProfile{};
    if (!safe_root(data) || !library::is_title_id(title_id))
        return false;
    engine_ = ProfileEngine::vita3k;
    retro_data_root_ = data;
    directory_ = data + "/config";
    path_ = directory_ + "/limitless_" + title_id + ".ini";
    if (!load_current(baseline_, custom_))
        return false;
    build_settings();
    return true;
}

bool GameProfile::open_retro_ini(ProfileEngine engine, const std::string &rom,
                                 const std::string &data_root, const std::string &state_dir)
{
    *this = GameProfile{};
    if (!safe_root(rom) || (!data_root.empty() && !safe_root(data_root)) ||
        (engine != ProfileEngine::snes9x && engine != ProfileEngine::beetlepce &&
                            engine != ProfileEngine::fbneo && engine != ProfileEngine::psgopher &&
                            engine != ProfileEngine::ymirstation && engine != ProfileEngine::stella &&
                            engine != ProfileEngine::arcadeps5 && engine != ProfileEngine::gbax && engine != ProfileEngine::gbcx &&
                            engine != ProfileEngine::ruffle && engine != ProfileEngine::capymobile &&
                            engine != ProfileEngine::supermodel && engine != ProfileEngine::fceuxs5 && engine != ProfileEngine::furry5zx))
        return false;
    engine_ = engine;
    const std::string data = !data_root.empty() ? data_root
                            : engine == ProfileEngine::snes9x ? "/data/snes9x"
                            : engine == ProfileEngine::beetlepce ? "/data/pce"
                            : engine == ProfileEngine::fbneo ? "/data/fbneo" : engine == ProfileEngine::ymirstation ? "/data/YmirStation"
                            : engine == ProfileEngine::stella ? "/data/stella" : engine == ProfileEngine::arcadeps5 ? "/data/arcade"
                            : engine == ProfileEngine::gbax ? "/data/PS5GBA"
                            : engine == ProfileEngine::gbcx ? "/data/PS5GBC"
                            : engine == ProfileEngine::ruffle ? "/data/ruffle"
                            : engine == ProfileEngine::capymobile ? "/data/capy-mobile"
                            : engine == ProfileEngine::furry5zx ? "/data/Furry5ZX" : engine == ProfileEngine::supermodel ? "/data/supermodel"
                            : engine == ProfileEngine::fceuxs5 ? "/data/fceuxs5"
                            : "/data/psgopher";
    retro_data_root_ = data;
    directory_ = data + (engine == ProfileEngine::psgopher ? "/config/games"
                         : engine == ProfileEngine::arcadeps5 ? "/limitless-profiles" : "/game-settings");
    path_ = directory_ + "/" + library::rom_id(rom) + ".ini";
    if (safe_root(state_dir))
        exchange_ = state_dir + "/retro-config-" + library::rom_id(data + "/" + rom) + ".ini";
    if (engine != ProfileEngine::psgopher && engine != ProfileEngine::ymirstation &&
        engine != ProfileEngine::arcadeps5 && engine != ProfileEngine::capymobile &&
        engine != ProfileEngine::furry5zx && engine != ProfileEngine::supermodel)
        save::read_file(data + (engine == ProfileEngine::snes9x ? "/snes9x-ps5.ini"
                    : engine == ProfileEngine::beetlepce ? "/pce-ps5.ini" : engine == ProfileEngine::stella ? "/stella-ps5.ini"
                    : (engine == ProfileEngine::gbax || engine == ProfileEngine::gbcx) ? "/gs.ini"
                    : engine == ProfileEngine::ruffle ? "/settings.txt" : engine == ProfileEngine::fceuxs5 ? "/fceuxs5.ini" : "/fbneo-ps5.ini"),
                    &inherited_, kProfileLimit);
    if (engine == ProfileEngine::gbax || engine == ProfileEngine::gbcx)
    {
        const auto filename = std::string_view(rom).substr(rom.rfind('/') + 1);
        const auto stem = filename.substr(0, filename.rfind('.'));
        if (!stem.empty())
            save::read_file(data + "/settings/" + std::string(stem) + ".ini",
                            &inherited_game_, kProfileLimit);
    }
    if (engine == ProfileEngine::capymobile)
    {
        const auto filename = std::string_view(rom).substr(rom.rfind('/') + 1, 159);
        if (!filename.empty())
            save::read_file(data + "/saves/" + std::string(filename) + ".set",
                            &inherited_game_, kProfileLimit);
    }
    if (engine == ProfileEngine::furry5zx)
    {
        std::string global;
        if (save::read_file(data + "/config/settings.txt", &global, kProfileLimit))
        {
            std::string_view lines(global);
            while (!lines.empty())
            {
                const auto end = lines.find('\n');
                const auto line = trim_ini(lines.substr(0, end));
                const auto separator = line.find_first_of("= \t");
                lines.remove_prefix(end == std::string_view::npos ? lines.size() : end + 1);
                if (separator == std::string_view::npos || line.front() == '#')
                    continue;
                auto value = trim_ini(line.substr(separator + 1));
                if (value.starts_with('='))
                    value = trim_ini(value.substr(1));
                const auto key = line.substr(0, separator);
                if (!value.empty() && value.find_first_not_of("-0123456789") == std::string_view::npos)
                {
                    inherited_ += key;
                    inherited_ += '=';
                    inherited_ += value;
                    inherited_ += '\n';
                }
            }
        }
    }
    if (!load_current(baseline_, custom_))
        return false;
    build_settings();
    return true;
}

bool GameProfile::open_genesis(const std::string &data, std::string_view system,
                               const std::string &rom, const std::string &state_dir, bool bundled)
{
    *this = GameProfile{};
    const auto key = genesis_profile_key(system, rom);
    if (!safe_root(data) || !safe_root(rom) || key.empty())
        return false;
    engine_ = ProfileEngine::genesis;
    const bool has_global = save::read_file(data + "/genplus-ps5.ini", &inherited_, kProfileLimit);
    const auto filename_profile = data + "/games/" + key + ".ini";
    if (bundled)
    {
        retro_data_root_ = data;
        directory_ = data + "/game-settings";
        const auto id = library::rom_id(rom);
        path_ = directory_ + "/" + id + ".ini";
        if (!state_dir.empty())
            exchange_ = state_dir + "/genplus-config-" + id + ".ini";
        save::read_file(filename_profile, &inherited_game_, kProfileLimit);
    }
    else
    {
        directory_ = filename_profile.substr(0, filename_profile.rfind('/'));
        path_ = filename_profile;
        if (!state_dir.empty())
        {
            std::string flat_key = key;
            flat_key[key.find('/')] = '-';
            exchange_ = state_dir + "/genplus-config-" + flat_key + ".ini";
        }
    }
    if ((!bundled && !has_global) || !load_current(baseline_, custom_))
        return false;
    build_settings();
    return true;
}

bool GameProfile::open_trinity360(const std::string &data, const std::string &id)
{
    *this = GameProfile{};
    if (!safe_root(data) || !has_file(data + "/settings.txt") || id.size() != 8 ||
        id == "00000000" || id.find_first_not_of("0123456789ABCDEF") != std::string::npos)
        return false;
    engine_ = ProfileEngine::trinity360;
    directory_ = data + "/game-settings";
    path_ = directory_ + "/" + id + ".txt";
    if (!load_current(baseline_, custom_))
        return false;
    build_settings();
    return true;
}

bool GameProfile::open_ps5x360(const std::string &data, const std::string &id,
                               const std::string &state)
{
    *this = GameProfile{};
    if (!safe_root(data) || id.size() != 8 || id == "00000000" ||
        id.find_first_not_of("0123456789ABCDEF") != std::string::npos)
        return false;
    engine_ = ProfileEngine::ps5x360;
    const bool has_state = safe_root(state);
    settings_pending_ = (data != "/download0/xbox360ps5" && !has_file(data + "/settings.txt")) ||
                        (has_state && has_file(state + "/pending-ps5x360/" + id + ".txt"));
    if (settings_pending_ && !has_state)
        return false;
    directory_ = settings_pending_ ? state + "/pending-ps5x360" : data + "/game-settings";
    path_ = directory_ + "/" + id + ".txt";
    if (!load_current(baseline_, custom_))
        return false;
    build_settings();
    return true;
}

bool GameProfile::apply_pending_ps5x360(const std::string &data, const std::string &id,
                                        const std::string &state)
{
    if (!safe_root(state) || id.size() != 8 ||
        id.find_first_not_of("0123456789ABCDEF") != std::string::npos)
        return true;
    const auto pending = state + "/pending-ps5x360/" + id + ".txt";
    struct stat info = {};
    if (::lstat(pending.c_str(), &info) != 0)
        return errno == ENOENT;
    std::string edits;
    GameProfile profile;
    if (!S_ISREG(info.st_mode) || !save::read_file(pending, &edits, kProfileLimit) ||
        !profile.open_ps5x360(data, id))
        return false;
    for (std::size_t i = 0; i < profile.settings_.size(); ++i)
    {
        const auto &field = kPs5X360Fields[i];
        const auto found = locate_field(edits, field);
        if (!found.valid || (!found.value.empty() && !editable_value(field, found.value)))
            return false;
        if (!found.value.empty())
            profile.settings_[i].value = found.value;
    }
    return profile.save().empty() && std::remove(pending.c_str()) == 0;
}

bool GameProfile::open_psflycast(const std::string &root, const std::string &game)
{
    *this = GameProfile{};
    if (!safe_root(root))
        return false;
    std::string cache;
    if (!save::read_file(root + "/data/game-ids.txt", &cache, kProfileLimit))
        return false;
    for (std::string_view lines(cache); !lines.empty();)
    {
        const auto newline = lines.find('\n');
        const auto line = lines.substr(0, newline);
        lines.remove_prefix(line.size() + (newline != std::string_view::npos));
        const auto tab = line.find('\t');
        if (tab == std::string_view::npos || line.substr(0, tab) != game)
            continue;
        const auto id = trim_ini(line.substr(tab + 1));
        if (id.empty() || id.find_first_of("[]\r\n\t") != std::string_view::npos)
            return false;
        profile_section_ = "[" + std::string(id) + "]";
        break;
    }
    if (profile_section_.empty())
        return false;
    engine_ = ProfileEngine::psflycast;
    directory_ = root;
    path_ = root + "/emu.cfg";
    if (!load_current(baseline_, custom_) || !custom_)
        return false;
    build_settings();
    return true;
}

bool GameProfile::open_xpsemu(const std::string &data, const std::string &disc,
                              const std::string &state_dir, bool bundled)
{
    *this = GameProfile{};
    if (!safe_root(data) || disc.size() != 8 || disc == "00000000" ||
        disc.find_first_not_of("0123456789ABCDEF") != std::string::npos ||
        (!bundled && !has_file(data + "/settings.txt")))
        return false;
    engine_ = ProfileEngine::xpsemu;
    directory_ = data + "/game-settings";
    path_ = directory_ + "/" + disc + ".txt";
    if (!state_dir.empty())
        exchange_ = state_dir + "/xpsemu-config-" + disc + ".txt";
    if (!load_current(baseline_, custom_))
        return false;
    build_settings();
    return true;
}

std::string GameProfile::display_value(std::size_t row) const
{
    const auto &entry = settings_[row];
    if (is_psp5() && profile_fields(engine_)[row].key == "iShowStatusFlags")
        return (std::atoi(entry.value.c_str()) & 2) != 0 ? "On" : "Off";
    if (entry.value == "@global")
        return "Emulator default";
    if (entry.value.empty())
        return "Inherited";
    if (!entry.labels.empty())
    {
        const auto values = choices(entry.options);
        const auto labels = choices(entry.labels);
        const auto it = std::find(values.begin(), values.end(), entry.value);
        if (it != values.end() && static_cast<std::size_t>(it - values.begin()) < labels.size())
            return std::string(labels[it - values.begin()]);
    }
    if (entry.value == "true" || entry.value == "false" || entry.value == "True" ||
        entry.value == "False")
        return entry.value == "true" || entry.value == "True" ? "Enabled" : "Disabled";
    return entry.value + std::string(entry.unit);
}

bool GameProfile::load_current(std::string &text, bool &exists) const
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

static std::array<std::string, 16> swan_button_map(std::string_view text)
{
    std::array<std::string, 16> buttons;
    for (std::size_t i = 0; i < buttons.size(); ++i)
    {
        const auto comma = text.find(',');
        const auto value = text.substr(0, comma);
        int id = -2;
        if (!value.empty())
        {
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), id);
            if (parsed.ec != std::errc() || parsed.ptr != value.data() + value.size() ||
                id < -1 || id >= 16)
                id = -2;
        }
        buttons[i] = std::to_string(id >= -1 ? id : static_cast<int>(i));
        text.remove_prefix(comma == std::string_view::npos ? text.size() : comma + 1);
    }
    return buttons;
}

void GameProfile::build_settings()
{
    settings_.clear();
    if (uses_shared_json())
    {
        json::Value root;
        if (!json::parse(baseline_, &root))
            return;
        const bool eglantine = engine_ == ProfileEngine::eglantine;
        const auto &owner = json_profile_owner_.empty()
            ? root : root["profile_settings"][json_profile_owner_];
        const auto &game = owner["games"][json_game_key_];
        for (const auto &field : profile_fields(engine_))
        {
            const auto &overrides = eglantine && field.section.empty() ? game["performance"] : game;
            const auto &entry = overrides[field.key];
            auto value = entry.string_or(entry.source(baseline_));
            if (value.empty())
                value = "@global";
            else if (!eglantine && (value == "true" || value == "false"))
                value = value == "true" ? "1" : "0";
            const auto labels = !eglantine || !field.section.empty() ? field.labels
                                : field.key == "gpu_clock" ? "Default|Normal|Boost|Overclock|Fixed"
                                                           : "Default|Off|On";
            settings_.push_back({field.category, field.label, field.description, value, value, "",
                                 field.options, !editable_value(field, value), field.unit, labels,
                                 false});
        }
        return;
    }

    for (auto f : profile_fields(engine_))
    {
        if (!profile_section_.empty())
            f.section = profile_section_;
        const bool card = card_field(f);
        if (card)
            f.options = card_choices_;
        if (engine_ == ProfileEngine::swanstation)
        {
            const bool account = f.swan_scope == SwanScope::account ||
                                 f.swan_scope == SwanScope::account_info;
            const bool game = f.swan_scope == SwanScope::game && !swan_global_editor_;
            const bool info = f.swan_scope == SwanScope::info ||
                              f.swan_scope == SwanScope::account_info;
            const auto source = locate_field(account ? swan_account_ : game ? baseline_ : inherited_, f);
            auto value = source.value;
            if (game && value.empty() && !(custom_ && f.key.starts_with("swanstation_")))
                value = locate_field(inherited_, f).value;
            std::string selected(value.empty() ? f.default_value : value);
            if (f.swan_button >= 0)
                selected = swan_button_map(value)[f.swan_button];
            if (info && selected.empty())
                selected = account ? "Signed out" : "In-game";
            settings_.push_back({f.category, f.label, f.description, selected, selected, "",
                                 f.options, info || !source.valid ||
                                     !editable_value(f, selected), f.unit, f.labels, false,
                                 f.swan_scope == SwanScope::global || account});
            continue;
        }
        const auto custom = locate_field(baseline_, f);
        const auto native_game = inherited_game_.empty() ? ScalarLocation{} : locate_field(inherited_game_, f);
        const auto lower = !native_game.value.empty() || !native_game.valid
            ? native_game
            : locate_field(engine_ != ProfileEngine::ps5sx3 ? inherited_ : recommended_, f);
        const auto effective = !custom.value.empty() || card ? custom.value : lower.value;
        const auto actual = engine_ != ProfileEngine::ps5sx3 ? effective : unquote(effective);
        const auto value = actual.empty()                   ? f.default_value
                           : is_psp5() && actual == "false" ? std::string_view("False")
                           : is_psp5() && actual == "true"  ? std::string_view("True")
                                                            : actual;
        const bool missing = f.require_existing && actual.empty();
        settings_.push_back(
            {f.category, f.label, f.description, std::string(value), std::string(value),
             engine_ == ProfileEngine::ps5sx3 && lower.valid ? std::string(unquote(lower.value))
                                                             : "",
             f.options,
             missing || !custom.valid || (custom.value.empty() && !lower.valid) ||
                 (!card && !actual.empty() && !editable_value(f, value)),
             f.unit, f.labels, missing});
    }
}

bool GameProfile::change(std::size_t row, int direction)
{
    if (row >= settings_.size() || (direction != -1 && direction != 1))
        return false;
    auto &entry = settings_[row];
    if (entry.locked)
        return false;
    if (is_psp5() && profile_fields(engine_)[row].key == "iShowStatusFlags")
    {
        entry.value = std::to_string(std::atoi(entry.value.c_str()) ^ 2);
        return true;
    }
    const auto options = choices(entry.options);
    const auto it = std::find(options.begin(), options.end(), entry.value);
    if (it == options.end() && profile_fields(engine_)[row].key == "volume" && entry.unit == "%")
    {
        const int volume = std::atoi(entry.value.c_str());
        const auto next = std::find_if(options.begin(), options.end(), [volume](const auto &option) {
            return std::atoi(std::string(option).c_str()) > volume;
        });
        if (direction > 0)
            entry.value = next == options.end() ? options.back() : *next;
        else
            entry.value = next == options.begin() ? options.front() : *std::prev(next);
        return true;
    }
    const int count = static_cast<int>(options.size());
    const int next = it == options.end()
                         ? (direction > 0 ? 0 : count - 1)
                         : (static_cast<int>(it - options.begin()) + direction + count) % count;
    entry.value = options[next];
    return true;
}

bool GameProfile::is_memory_card_row(std::size_t row) const
{
    return is_ps5sx2() && row < settings_.size() && card_field(profile_fields(engine_)[row]);
}

std::string GameProfile::create_memory_card()
{
    if (!is_ps5sx2())
        return "Memory card creation is available for PS5SX2.";
    const auto folder = directory_.substr(0, directory_.rfind('/')) + "/memcards";
    if (!save::ensure_directory(folder))
        return "Could not open PS5SX2's memory cards folder.";
    std::string staged = folder + "/.orion-card-XXXXXX";
    const int fd = ::mkstemp(staged.data());
    if (fd < 0)
        return "Could not create a temporary memory card.";
    auto *stream = ::fdopen(fd, "wb");
    if (stream == nullptr)
    {
        ::close(fd);
        std::remove(staged.c_str());
        return "Could not open the new card for writing.";
    }
    // 16,384 raw pages of 512 data bytes and 16 spare bytes. The PS2 formats
    // the erased card on first use, exactly as PS5SX2's own creator does.
    std::array<unsigned char, 528 * 32> block;
    block.fill(0xff);
    bool ok = true;
    for (int i = 0; i < 512 && ok; ++i)
        ok = std::fwrite(block.data(), 1, block.size(), stream) == block.size();
    ok = std::fclose(stream) == 0 && ok;
    std::string name;
    if (ok)
    {
        save::set_mode(staged, 0666, false);
        for (int i = 1; i <= 400; ++i)
        {
            name = "Limitless Card " + std::to_string(i) + ".ps2";
            if (::link(staged.c_str(), (folder + "/" + name).c_str()) == 0)
                break;
            name.clear();
            if (errno != EEXIST)
                break;
        }
    }
    std::remove(staged.c_str());
    if (name.empty())
        return "Could not save the new memory card in PS5SX2 storage.";
    // Refresh the choices while preserving changes staged elsewhere in the panel.
    const auto staged_settings = settings_;
    card_choices_ = card_choices(folder);
    build_settings();
    for (std::size_t i = 0; i < settings_.size(); ++i)
        settings_[i].value = staged_settings[i].value;
    return "Created " + name + ". Choose it with left or right and save.";
}

bool GameProfile::mod_enabled(bool cheats, const std::string &name) const
{
    for (const auto &change : mod_changes_)
        if (change.cheats == cheats && change.name == name)
            return change.enabled;
    const std::string_view key = cheats ? "Cheats/Enable" : "Patches/Enable";
    for (std::string_view lines(baseline_); !lines.empty();)
    {
        const auto end = lines.find('\n');
        const auto line = trim_ini(lines.substr(0, end));
        lines.remove_prefix(end == std::string_view::npos ? lines.size() : end + 1);
        const auto eq = line.find('=');
        if (eq != std::string_view::npos && trim_ini(line.substr(0, eq)) == key &&
            trim_ini(line.substr(eq + 1)) == name)
            return true;
    }
    return false;
}

void GameProfile::toggle_mod(bool cheats, const std::string &name)
{
    if (!is_ps5sx2() || name.empty() || name.size() > 100 ||
        name.find_first_of("\r\n#") != std::string::npos)
        return;
    for (auto &change : mod_changes_)
        if (change.cheats == cheats && change.name == name)
        {
            change.enabled = !change.enabled;
            return;
        }
    mod_changes_.push_back({name, cheats, !mod_enabled(cheats, name)});
}

bool GameProfile::dirty() const
{
    return !mod_changes_.empty() ||
           std::any_of(settings_.begin(), settings_.end(),
                       [](const auto &row) { return row.original != row.value; });
}

bool GameProfile::has_recommended() const
{
    for (std::size_t i = 0; i < settings_.size(); ++i)
        if (!settings_[i].locked &&
            editable_value(profile_fields(engine_)[i], settings_[i].recommended))
            return true;
    return false;
}

void GameProfile::apply_recommended()
{
    for (std::size_t i = 0; i < settings_.size(); ++i)
        if (!settings_[i].locked &&
            editable_value(profile_fields(engine_)[i], settings_[i].recommended))
            settings_[i].value = settings_[i].recommended;
}

void GameProfile::reset_defaults()
{
    const auto fields = profile_fields(engine_);
    for (std::size_t i = 0; i < settings_.size(); ++i)
        if (!settings_[i].locked && !fields[i].default_value.empty())
            settings_[i].value = fields[i].default_value;
}

void GameProfile::reset_category(GameSettingsCategory category)
{
    const auto fields = profile_fields(engine_);
    for (std::size_t i = 0; i < settings_.size(); ++i)
        if (settings_[i].category == category && !settings_[i].locked &&
            !fields[i].default_value.empty())
            settings_[i].value = fields[i].default_value;
}

std::string GameProfile::import_values()
{
    if (uses_shared_json())
        return "Import is unavailable for the emulator's shared configuration.";
    std::string text;
    if (exchange_.empty() || !save::read_file(exchange_, &text, kProfileLimit))
        return "No readable import file for this title";
    return stage_values(text, false);
}

std::vector<std::string> GameProfile::copy_sources() const
{
    if (uses_shared_json() || engine_ == ProfileEngine::psflycast)
        return {};
    const std::string_view suffix =
        engine_ == ProfileEngine::ps5sx3 ? ".yml"
        : (engine_ == ProfileEngine::xpsemu || engine_ == ProfileEngine::ps5x360 ||
           engine_ == ProfileEngine::trinity360)
            ? ".txt"
        : is_psp5() ? "_ppsspp.ini"
                    : ".ini";
    std::vector<std::string> sources;
    for (const auto &entry : save::list_directory(directory_))
    {
        if (entry.directory || entry.name.starts_with('.') || !entry.name.ends_with(suffix) ||
            entry.name.find_first_of("/\\\r\n") != std::string::npos)
            continue;
        if (engine_ == ProfileEngine::ps5sx3 &&
            !std::string_view(entry.name).starts_with("config_"))
            continue;
        const auto candidate = directory_ + "/" + entry.name;
        if (candidate != path_ && has_file(candidate))
            sources.push_back(entry.name);
    }
    std::sort(sources.begin(), sources.end());
    return sources;
}

std::string GameProfile::copy_from(const std::string &file)
{
    const auto sources = copy_sources();
    std::string text;
    if (std::find(sources.begin(), sources.end(), file) == sources.end() ||
        !save::read_file(directory_ + "/" + file, &text, kProfileLimit))
        return "The selected profile is unavailable";
    return stage_values(text, true);
}

std::string GameProfile::stage_values(const std::string &text, bool copying)
{
    auto staged = settings_;
    bool loaded = false;
    for (std::size_t i = 0; i < staged.size(); ++i)
    {
        auto field = profile_fields(engine_)[i];
        if (engine_ == ProfileEngine::swanstation &&
            (field.swan_scope != SwanScope::game || field.swan_button >= 0))
            continue;
        if (copying && card_field(field))
            continue;
        field.options = staged[i].options;
        const auto location = locate_field(text, field);
        auto value = engine_ != ProfileEngine::ps5sx3 ? location.value : unquote(location.value);
        if (is_psp5() && value == "true")
            value = "True";
        else if (is_psp5() && value == "false")
            value = "False";
        if (!location.valid || (!value.empty() && !editable_value(field, value)))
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

std::string GameProfile::export_config() const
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

std::string GameProfile::backup() const
{
    std::string text;
    bool exists = false;
    if (!load_current(text, exists) || !exists)
        return "There is no readable custom profile to back up";
    return save::write_atomic(path_ + ".orion.bak", text);
}

std::string GameProfile::write_profile(const std::string &text)
{
    std::string current;
    bool exists = false;
    if (!load_current(current, exists) || exists != custom_ || (exists && current != baseline_))
        return "Settings changed on disk. Reopen this screen to reload them";
    if (text.size() > kProfileLimit ||
        (!retro_data_root_.empty() && !save::ensure_directory(retro_data_root_)) ||
        ((engine_ == ProfileEngine::genesis || engine_ == ProfileEngine::psgopher ||
          (engine_ == ProfileEngine::eglantine && !exists)) &&
         !save::ensure_directory(directory_.substr(0, directory_.rfind('/')))) ||
        !save::ensure_directory(directory_))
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
    mod_changes_.clear();
    custom_ = true;
    build_settings();
    return {};
}

std::string GameProfile::save_shared_json()
{
    json::Value root;
    if (!json::parse(baseline_, &root) || !root.is_object())
        return "The emulator configuration is invalid.";
    const auto &profiles = root["profile_settings"];
    const auto &owner = json_profile_owner_.empty() ? root : profiles[json_profile_owner_];
    const auto &games = owner["games"];
    const auto &game = games[json_game_key_];
    const bool eglantine = engine_ == ProfileEngine::eglantine;
    const auto &performance = eglantine ? game["performance"] : game;
    const auto fields = profile_fields(engine_);
    const auto nested = [&](const ProfileField &field)
    { return eglantine && field.section.empty(); };
    for (const auto &field : fields)
    {
        const auto &object = nested(field) ? performance : game;
        if (std::count_if(object.members().begin(), object.members().end(),
                          [&](const auto &member) { return member.first == field.key; }) > 1)
            return "A per-game setting was listed twice.";
    }

    const auto replace = [&](const json::Value &object, std::string_view key, std::string_view raw)
    {
        std::string result = "{";
        bool found = false;
        for (const auto &[name, value] : object.members())
        {
            const auto item = name == key ? raw : value.source(baseline_);
            if (name == key && std::exchange(found, true))
                return std::string{};
            if (!item.empty())
            {
                if (result.size() > 1)
                    result += ",";
                result += json::quote(name) + ":" + std::string(item);
            }
        }
        if (!found && !raw.empty())
        {
            if (result.size() > 1)
                result += ",";
            result += json::quote(key) + ":" + std::string(raw);
        }
        return result + "}";
    };
    if (!json_profile_owner_.empty() &&
        ((!profiles.source(baseline_).empty() && !profiles.is_object()) ||
         (!owner.source(baseline_).empty() && !owner.is_object())))
        return "The emulator's active profile has an unexpected layout.";
    for (const auto *entry : {&games, &game, &performance})
        if (!entry->source(baseline_).empty() && !entry->is_object())
            return "The emulator's per-game settings have an unexpected layout.";
    const auto encode =
        [&](const json::Value &object, bool in_performance, std::string_view performance_text)
    {
        std::string profile = "{";
        const auto add = [&](std::string_view key, std::string_view raw)
        {
            if (profile.size() > 1)
                profile += ",";
            profile += json::quote(key) + ":" + std::string(raw);
        };
        for (const auto &[key, value] : object.members())
        {
            if (eglantine && !in_performance && key == "performance")
                continue;
            const auto field =
                std::find_if(fields.begin(), fields.end(), [&](const auto &entry)
                             { return nested(entry) == in_performance && entry.key == key; });
            if (field == fields.end() || settings_[field - fields.begin()].original ==
                                             settings_[field - fields.begin()].value)
                add(key, value.source(baseline_));
        }
        for (std::size_t i = 0; i < settings_.size(); ++i)
        {
            const auto &row = settings_[i];
            const auto &field = fields[i];
            if (nested(field) != in_performance || row.value == row.original ||
                row.value == "@global")
                continue;
            const bool quoted = field.section == "string" || field.key == "gpu_clock";
            add(field.key, quoted ? json::quote(row.value) : row.value);
        }
        if (eglantine && !in_performance && performance_text != "{}")
            add("performance", performance_text);
        return profile + "}";
    };
    const auto nested_text = eglantine ? encode(performance, true, {}) : std::string{};
    const auto game_text = encode(game, false, nested_text);
    const auto games_text = replace(games, json_game_key_, game_text);
    if (games_text.empty())
        return "More than one matching game profile was found.";
    auto text = replace(owner, "games", games_text);
    if (!json_profile_owner_.empty() && !text.empty())
    {
        const auto profiles_text = replace(profiles, json_profile_owner_, text);
        text = profiles_text.empty() ? "" : replace(root, "profile_settings", profiles_text);
    }
    return text.empty() ? "The settings profile contains a duplicate entry." : write_profile(text + "\n");
}

std::string GameProfile::save_swanstation()
{
    auto game = baseline_;
    auto global = inherited_;
    auto account = swan_account_;
    bool game_changed = false;
    bool mapping_changed = false;
    std::array<std::string, 16> mapping;
    const auto fields = profile_fields(engine_);
    for (std::size_t i = 0; i < fields.size(); ++i)
    {
        const auto &field = fields[i];
        const auto &row = settings_[i];
        if (field.swan_button >= 0)
            mapping[field.swan_button] = row.value;
        if (row.original == row.value)
            continue;
        if (field.swan_button >= 0)
        {
            mapping_changed = true;
            game_changed = !swan_global_editor_;
        }
        else if (swan_global_editor_ || field.swan_scope == SwanScope::global ||
                 field.swan_scope == SwanScope::account)
        {
            auto &contents = field.swan_scope == SwanScope::global ? global : account;
            if (!change_field(contents, field, row.value))
                return "Could not prepare the SwanStation profile setting.";
        }
        else if (!change_field(game, field, row.value))
            return "Could not prepare the SwanStation game setting.";
        else
            game_changed = true;
    }

    const auto edit = [&](std::string_view key)
    {
        const auto field = std::find_if(fields.begin(), fields.end(),
                                         [key](const auto &entry) { return entry.key == key; });
        return field != fields.end() ? &settings_[field - fields.begin()] : nullptr;
    };
    const auto *menu = edit("menu_combo");
    const auto *analog = edit("swanstation_Controller_AnalogCombo");
    if (menu && analog && menu->value == "1" && analog->value == "11" &&
        (menu->value != menu->original || analog->value != analog->original))
        return "Choose different shortcuts for the game menu and analog mode.";

    auto &scoped = swan_global_editor_ ? global : game;
    const auto *textures = edit("swanstation_TextureReplacements_EnableVRAMWriteReplacements");
    if (textures && textures->original != textures->value)
    {
        const ProfileField preload{Category::display, "", "", {},
                                   "swanstation_TextureReplacements_PreloadTextures",
                                   "false|true", "false"};
        if (!change_field(scoped, preload, textures->value))
            return "Could not set HD texture preloading.";
    }
    const auto *wide = edit("swanstation_GPU_WidescreenHack");
    const auto *aspect = edit("swanstation_Display_AspectRatio");
    if (wide && aspect && wide->original != wide->value && aspect->original == aspect->value)
    {
        constexpr std::string_view ratios = "Auto|Stretch|4:3|16:9|19:9|20:9|21:9|16:10|PAR 1:1|Custom";
        const ProfileField before{Category::display, "", "", {}, "aspect_before_widescreen", ratios, "4:3"};
        const ProfileField ratio{Category::display, "", "", {}, "swanstation_Display_AspectRatio", ratios, "4:3"};
        std::string target = "16:9";
        if (wide->value == "true")
        {
            if (!change_field(scoped, before, aspect->value))
                return "Could not remember the current SwanStation aspect ratio.";
        }
        else
        {
            const auto old = locate_field(scoped, before).value;
            target = editable_value(before, old) ? old : "4:3";
        }
        if (!change_field(scoped, ratio, target))
            return "Could not set the SwanStation widescreen aspect ratio.";
    }

    if (mapping_changed)
    {
        std::string encoded;
        for (const auto &button : mapping)
            encoded += (encoded.empty() ? "" : ",") + button;
        const ProfileField map{Category::mapping, "", "", {}, "button_map", encoded, {}};
        if (!change_field(swan_global_editor_ ? global : game, map, encoded))
            return "Could not prepare the button mapping.";
    }

    // An existing game file uses the core defaults for omitted core options.
    // Keep the effective global core values when creating that file.
    if (game_changed && !custom_)
    {
        const ProfileField preload{Category::display, "", "", {},
                                   "swanstation_TextureReplacements_PreloadTextures",
                                   "false|true", "false"};
        const auto initial_preload = locate_field(inherited_, preload).value;
        if (!initial_preload.empty() && locate_field(game, preload).value.empty() &&
            !change_field(game, preload, std::string(initial_preload)))
            return "Could not preserve inherited texture preloading.";
        for (const auto &field : fields)
        {
            if (!field.key.starts_with("swanstation_") || !locate_field(game, field).value.empty())
                continue;
            const auto inherited = locate_field(inherited_, field).value;
            if (!inherited.empty() && !change_field(game, field, std::string(inherited)))
                return "Could not preserve the inherited SwanStation core setting.";
        }
    }

    const auto unchanged = [](const std::string &path, const std::string &expected)
    {
        struct stat info{};
        if (::lstat(path.c_str(), &info) != 0)
            return errno == ENOENT && expected.empty();
        std::string current;
        return S_ISREG(info.st_mode) && save::read_file(path, &current, kProfileLimit) &&
               current == expected;
    };
    if ((global != inherited_ && !unchanged(swan_global_path_, inherited_)) ||
        (account != swan_account_ && !unchanged(swan_account_path_, swan_account_)) ||
        (game_changed && !unchanged(path_, baseline_)))
        return "SwanStation settings changed on disk. Reopen this screen to reload them.";

    if (global != inherited_)
    {
        if (!save::write_atomic(swan_global_path_, global).empty())
            return "Could not save SwanStation’s global settings.";
        inherited_ = std::move(global);
    }
    if (account != swan_account_)
    {
        if (!save::write_atomic(swan_account_path_, account, 0600).empty())
            return "Could not save the RetroAchievements preference.";
        swan_account_ = std::move(account);
    }
    if (game_changed)
        return write_profile(game);
    build_settings();
    return {};
}

std::string GameProfile::save()
{
    if (!dirty())
        return {};
    if (engine_ == ProfileEngine::swanstation)
        return save_swanstation();
    if (uses_shared_json())
        return save_shared_json();
    auto next = baseline_;
    for (std::size_t i = 0; i < settings_.size(); ++i)
    {
        if (settings_[i].original == settings_[i].value)
            continue;
        auto field = profile_fields(engine_)[i];
        if (!profile_section_.empty())
            field.section = profile_section_;
        field.options = settings_[i].options;
        if (settings_[i].value == "@global" && !settings_pending_)
        {
            const auto location = locate_field(next, field);
            if (!location.valid)
                return "An inherited setting is ambiguous";
            if (!location.value.empty())
            {
                const auto value_at = static_cast<std::size_t>(location.value.data() - next.data());
                const auto before =
                    value_at == 0 ? std::string::npos : next.rfind('\n', value_at - 1);
                const auto after = next.find('\n', value_at);
                const auto start = before == std::string::npos ? 0 : before + 1;
                next.erase(start, after == std::string::npos ? after : after + 1 - start);
            }
        }
        else if (!change_field(next, field, settings_[i].value))
            return "A changed field cannot be saved safely";
    }
    for (const auto &change : mod_changes_)
    {
        const std::string key = change.cheats ? "Cheats/Enable" : "Patches/Enable";
        std::string kept;
        for (std::string_view lines(next); !lines.empty();)
        {
            const auto end = lines.find('\n');
            const auto raw = lines.substr(0, end == std::string_view::npos ? end : end + 1);
            lines.remove_prefix(raw.size());
            auto line = trim_ini(raw.ends_with('\n') ? raw.substr(0, raw.size() - 1) : raw);
            const auto eq = line.find('=');
            if (eq == std::string_view::npos || trim_ini(line.substr(0, eq)) != key ||
                trim_ini(line.substr(eq + 1)) != change.name)
                kept.append(raw);
        }
        next = std::move(kept);
        if (change.enabled)
        {
            const auto newline = next.find("\r\n") == std::string::npos ? "\n" : "\r\n";
            if (!next.empty() && next.back() != '\n')
                next += newline;
            next += key + "=" + change.name + newline;
            if (change.cheats)
            {
                const ProfileField enable{Category::cheats,       "",           "",     {},
                                          "EmuCore/EnableCheats", "false|true", "false"};
                if (!change_field(next, enable, "true"))
                    return "The global cheat switch in this profile is ambiguous.";
            }
        }
    }
    return write_profile(next);
}

std::string GameProfile::restore()
{
    if (uses_shared_json() || engine_ == ProfileEngine::psflycast)
        return "This configuration is shared. Restore its backup while the emulator is closed.";
    std::string text;
    if (!save::read_file(path_ + ".orion.bak", &text, kProfileLimit))
        return "No local backup for this title";
    return write_profile(text);
}

std::string GameProfile::enable_custom()
{
    if (custom_)
        return "A custom profile is already enabled";
    if (dirty())
        return save();
    if (engine_ == ProfileEngine::genesis || engine_ == ProfileEngine::xpsemu ||
        engine_ == ProfileEngine::vita3k)
        return write_profile("");
    // Pin the current effective resolution without editing the global file.
    const auto fields = profile_fields(engine_);
    for (std::size_t i = 0; i < settings_.size(); ++i)
    {
        const auto key = fields[i].key;
        if (key != "upscale_multiplier" && key != "InternalResolution" &&
            key != "  Resolution Scale:" && key != "resolution" && key != "internal_scale")
            continue;
        std::string next;
        if (change_field(next, fields[i], settings_[i].value))
            return write_profile(next);
    }
    return "The current resolution scale could not be saved safely";
}

std::string GameProfile::use_emulator_defaults()
{
    if (uses_shared_json() || engine_ == ProfileEngine::psflycast ||
        engine_ == ProfileEngine::ps5x360 || engine_ == ProfileEngine::trinity360)
    {
        reset_defaults();
        return save();
    }
    std::string current;
    bool exists = false;
    if (!load_current(current, exists) || exists != custom_ || current != baseline_)
        return "Settings changed on disk. Reopen this screen to reload them";
    if (exists && (!save::write_atomic(path_ + ".orion.bak", current).empty() ||
                   std::remove(path_.c_str()) != 0))
        return "Could not safely disable this custom profile";
    baseline_.clear();
    mod_changes_.clear();
    custom_ = false;
    build_settings();
    return {};
}

} // namespace hui::orion

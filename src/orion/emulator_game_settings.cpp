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
struct ProfileField
{
    Category category;
    const char *label;
    const char *description;
    std::string_view section, key, options, default_value;
    std::string_view unit = {};
    std::string_view labels = {};
    bool require_existing = false;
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
};

// These are frontend keys. SwanStation core options have separate inheritance rules.
constexpr ProfileField kSwanFields[] = {
    {Category::graphics,
     "Internal resolution",
     "Higher resolutions sharpen 3D graphics and increase GPU load.",
     {},
     "internal_scale",
     "1|2|3|4|5|6|7|8|9|10|11|12|13|14|15|16",
     "9",
     "×"},
    {Category::graphics,
     "Dithering",
     "Uses the original console's dithering pattern.",
     {},
     "dithering",
     "0|1",
     "1",
     {},
     "Off|On"},
    {Category::graphics,
     "PGXP",
     "Reduces polygon wobble. Disable it if a game shows geometry errors.",
     {},
     "pgxp",
     "0|1",
     "1",
     {},
     "Off|On"},
    {Category::graphics,
     "Smooth final scaling",
     "Filters the final image as it is fitted to the display.",
     {},
     "smooth",
     "0|1",
     "0",
     {},
     "Off|On"},
    {Category::controller,
     "Vibration",
     "Adjusts DualShock vibration strength.",
     {},
     "vibration",
     "0|1|2|3|4",
     "4",
     {},
     "Off|Low|Medium|High|Full"},
};

// Genesis Plus GX PS5 applies these keys from its per-ROM INI (4565dac).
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

std::span<const ProfileField> profile_fields(ProfileEngine engine)
{
    switch (engine)
    {
    case ProfileEngine::ps5sx2:
        return kPs2Fields;
    case ProfileEngine::psp5:
        return kPspFields;
    case ProfileEngine::porpoise:
        return kPorpoiseFields;
    case ProfileEngine::swanstation:
        return kSwanFields;
    case ProfileEngine::genesis:
        return kGenesisFields;
    case ProfileEngine::xpsemu:
        return kXpsFields;
    case ProfileEngine::eglantine:
        return kEglantineFields;
    case ProfileEngine::ecam_wiiu:
        return kEcamWiiUFields;
    case ProfileEngine::ecam_3ds:
        return kEcam3dsFields;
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
    std::string text;
    if (!save::read_file(data + "/cache/chd-serials.txt", &text, 4u << 20) &&
        !save::read_file(data + "/chd-serials.txt", &text, 4u << 20))
        return {};
    for (std::string_view remaining(text); !remaining.empty();)
    {
        const auto end = remaining.find('\n');
        auto line = remaining.substr(0, end);
        remaining.remove_prefix(end == std::string_view::npos ? remaining.size() : end + 1);
        const auto tab = line.find('\t');
        if (tab == std::string_view::npos || line.substr(0, tab) != path)
            continue;
        line.remove_prefix(tab + 1);
        for (int column = 0; column < 2; ++column)
        {
            const auto next = line.find('\t');
            line.remove_prefix(next == std::string_view::npos ? line.size() : next + 1);
        }
        return std::string(trim_ini(line.substr(0, line.find('\t'))));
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
    std::string text;
    if (id.empty() || !save::read_file(data + "/cache/game-crcs.txt", &text, kProfileLimit))
        return {};
    std::string found;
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
    const auto slash = path.rfind('/');
    auto name = path.substr(slash == std::string_view::npos ? 0 : slash + 1);
    const auto valid = [](std::string_view text)
    {
        return text.size() == 16 && (text.starts_with("0100") || text.starts_with("0400")) &&
               text.find_first_not_of("0123456789abcdefABCDEF") == std::string_view::npos;
    };
    auto id = name.substr(0, name.rfind('.'));
    if (!valid(id))
    {
        id = {};
        for (std::size_t pos = 0; pos + 18 <= name.size(); ++pos)
        {
            if (name[pos] != '[' || name[pos + 17] != ']' || !valid(name.substr(pos + 1, 16)))
                continue;
            if (!id.empty())
                return {};
            id = name.substr(pos + 1, 16);
        }
    }
    if (!valid(id))
        return {};
    std::string upper(id);
    for (char &ch : upper)
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    return upper;
}

bool GameProfile::uses_shared_json() const
{
    return engine_ == ProfileEngine::eglantine || engine_ == ProfileEngine::ecam_wiiu ||
           engine_ == ProfileEngine::ecam_3ds;
}

bool GameProfile::open_ecam(const std::string &data, const std::string &app,
                            const std::string &path, std::string_view system)
{
    *this = GameProfile{};
    const bool wiiu = system == "Nintendo - Wii U";
    if (!wiiu && system != "Nintendo - Nintendo 3DS")
        return false;
    const std::string side = wiiu ? "wiiu" : "3ds";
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
    if (!wiiu && (id.empty() || id == "0000000000000000"))
        id = library::inspect_3ds_image(path).program_id;
    if (id.size() != 16 || id == "0000000000000000" ||
        id.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
        return false;
    for (char &ch : id)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    engine_ = wiiu ? ProfileEngine::ecam_wiiu : ProfileEngine::ecam_3ds;
    directory_ = data;
    path_ = directory_ + "/ps5cemu.json";
    json_game_key_ = side + ":" + id;
    json::Value root;
    if (!load_current(baseline_, custom_) || !custom_ || !json::parse(baseline_, &root) ||
        !root.is_object())
        return false;
    build_settings();
    return true;
}

bool GameProfile::open_eglantine(const std::string &data, const std::string &title_id)
{
    *this = GameProfile{};
    if (data.empty() || data.front() != '/' || title_id.empty() ||
        eglantine_title_id(title_id) != title_id)
        return false;
    engine_ = ProfileEngine::eglantine;
    json_game_key_ = title_id;
    directory_ = data + "/config";
    path_ = directory_ + "/eglantineps5.json";
    json::Value root;
    if (!load_current(baseline_, custom_) || !custom_ || !json::parse(baseline_, &root) ||
        !root.is_object())
        return false;
    for (const auto &entry : root["games"].members())
    {
        if (eglantine_title_id(entry.first) == title_id)
        {
            json_game_key_ = entry.first;
            break;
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
    directory_ = root + "/memstick/PSP/SYSTEM";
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
    if (!swan_serial(disc))
        return false;
    return open_flat(user, disc, "SwanStationPS5.ini",
                     state_dir.empty() ? "" : state_dir + "/swanstation-config-" + disc + ".ini",
                     ProfileEngine::swanstation);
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

bool GameProfile::open_genesis(const std::string &data, std::string_view system,
                               const std::string &rom, const std::string &state_dir)
{
    *this = GameProfile{};
    const auto key = genesis_profile_key(system, rom);
    if (!safe_root(data) || key.empty())
        return false;
    engine_ = ProfileEngine::genesis;
    const auto slash = key.find('/');
    directory_ = data + "/games/" + key.substr(0, slash);
    path_ = data + "/games/" + key + ".ini";
    if (!state_dir.empty())
        exchange_ = state_dir + "/genplus-config-" + key.substr(0, slash) + "-" +
                    key.substr(slash + 1) + ".ini";
    if (!save::read_file(data + "/genplus-ps5.ini", &inherited_, kProfileLimit) ||
        !load_current(baseline_, custom_))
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
    settings_pending_ = !has_file(data + "/settings.txt") ||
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

bool GameProfile::open_xpsemu(const std::string &data, const std::string &disc,
                              const std::string &state_dir)
{
    *this = GameProfile{};
    if (!safe_root(data) || disc.size() != 8 || disc == "00000000" ||
        disc.find_first_not_of("0123456789ABCDEF") != std::string::npos ||
        !has_file(data + "/settings.txt"))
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

void GameProfile::build_settings()
{
    settings_.clear();
    if (uses_shared_json())
    {
        json::Value root;
        if (!json::parse(baseline_, &root))
            return;
        const bool eglantine = engine_ == ProfileEngine::eglantine;
        const auto &game = root["games"][json_game_key_];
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
        const bool card = card_field(f);
        if (card)
            f.options = card_choices_;
        const auto custom = locate_field(baseline_, f);
        const auto lower =
            locate_field(engine_ != ProfileEngine::ps5sx3 ? inherited_ : recommended_, f);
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
    const auto options = choices(entry.options);
    const auto it = std::find(options.begin(), options.end(), entry.value);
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
            name = "ORION Card " + std::to_string(i) + ".ps2";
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
    if (uses_shared_json())
        return {};
    const std::string_view suffix =
        engine_ == ProfileEngine::ps5sx3                                          ? ".yml"
        : (engine_ == ProfileEngine::xpsemu || engine_ == ProfileEngine::ps5x360) ? ".txt"
        : is_psp5()                                                               ? "_ppsspp.ini"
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
    if (!load_current(current, exists) || exists != custom_ || current != baseline_)
        return "Settings changed on disk. Reopen this screen to reload them";
    if (text.size() > kProfileLimit ||
        (engine_ == ProfileEngine::genesis &&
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
    const auto &games = root["games"];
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
    const auto text = replace(root, "games", games_text);
    return text.empty() ? "More than one games object was found." : write_profile(text + "\n");
}

std::string GameProfile::save()
{
    if (!dirty())
        return {};
    if (uses_shared_json())
        return save_shared_json();
    auto next = baseline_;
    for (std::size_t i = 0; i < settings_.size(); ++i)
    {
        if (settings_[i].original == settings_[i].value)
            continue;
        auto field = profile_fields(engine_)[i];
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
    if (uses_shared_json())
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
    if (engine_ == ProfileEngine::genesis || engine_ == ProfileEngine::xpsemu)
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
    if (uses_shared_json() || engine_ == ProfileEngine::ps5x360)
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

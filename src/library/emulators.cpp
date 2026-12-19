// ORION Media Center - Emulated systems: the emulators' games as library entries.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "library/emulators.hpp"

#include "core/i18n.hpp"
#include "core/save_file.hpp"
#include "core/sha256.hpp"
#include "core/zip.hpp"
#include "library/art_match.hpp"
#include "library/json.hpp"
#include "third_party/stb/image.h"

#include <algorithm>
#include <array>
#include <fcntl.h>
#include <mutex>
#include <unistd.h>
#ifdef HUI_PS2_CHD
#include <libchdr/chd.h>
#endif

#include <memory>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <climits>
#include <unordered_map>
#include <unordered_set>

#include <sys/stat.h>
#include <sys/types.h>

namespace hui::library
{

namespace
{

constexpr std::size_t kMaxInfo = 64u << 10;
constexpr std::size_t kMaxRomsPerSystem = 10000; // a tab; Game Boy and Color share one
// Server games (RomM) the library lists at most: each one is a title in
// memory, and ORION's heap is 128 MB; past this the RomM Games screen lists
// them.
constexpr int kMaxRemoteListed = 6000;
constexpr std::size_t kMaxPlaylist = 16u << 20; // a few thousand entries is a few megabytes

constexpr const char *kVita = "Sony - PlayStation Vita";

struct ShortName
{
    const char *database;
    const char *name;
    const char *esde; // ES-DE's folder for it (downloaded_media/<esde>/covers)
};
constexpr ShortName kShortNames[] = {
    {"Nintendo - Game Boy Advance", "GBA", "gba"},
    {"Nintendo - Game Boy Color", "GBC", "gbc"},
    {"Nintendo - Game Boy", "Game Boy", "gb"},
    {"Nintendo - Nintendo DS", "DS", "nds"},
    {"Nintendo - Nintendo 3DS", "3DS", "n3ds"},
    {"Nintendo - Nintendo 64", "N64", "n64"},
    {"Nintendo - Nintendo Entertainment System", "NES", "nes"},
    {"Nintendo - Family Computer Disk System", "FDS", "fds"},
    {"Nintendo - Super Nintendo Entertainment System", "SNES", "snes"},
    {"Nintendo - GameCube", "NGC", "gc"},
    {"Nintendo - Wii", "Wii", "wii"},
    {"Nintendo - Wii U", "Wii U", "wiiu"},
    {"Nintendo - Switch", "Switch", "switch"},
    {"Nintendo - Switch 2", "Switch 2", "switch2"},
    {"Nintendo - Virtual Boy", "Virtual Boy", "virtualboy"},
    {"Nintendo - Pokemon Mini", "Pokemon Mini", "pokemini"},
    {"Sony - PlayStation", "PS1", "psx"},
    {"Sony - PlayStation 2", "PS2", "ps2"},
    {"Sony - PlayStation Portable", "PSP", "psp"},
    {"Sony - PlayStation 3", "PS3", "ps3"},
    {kVita, "PS Vita", "psvita"},
    {"Microsoft - Xbox", "Xbox", "xbox"},
    {"Microsoft - Xbox 360", "Xbox 360", "xbox360"},
    {"Sega - Mega Drive - Genesis", "Genesis", "genesis"},
    {"Sega - Master System - Mark III", "Master System", "mastersystem"},
    {"Sega - Mega-CD - Sega CD", "Sega CD", "segacd"},
    {"Sega - Dreamcast", "Dreamcast", "dreamcast"},
    {"Sega - Game Gear", "Game Gear", "gamegear"},
    {"Sega - Saturn", "Saturn", "saturn"},
    {"Sega - 32X", "32X", "sega32x"},
    {"Sega - Naomi", "Naomi", "naomi"},
    {"Sega - SG-1000", "SG-1000", "sg-1000"},
    {"NEC - PC Engine - TurboGrafx 16", "PC Engine", "pcengine"},
    {"NEC - PC Engine SuperGrafx", "SuperGrafx", "supergrafx"},
    {"NEC - PC-FX", "PC-FX", "pcfx"},
    {"SNK - Neo Geo Pocket Color", "NGPC", "ngpc"},
    {"SNK - Neo Geo Pocket", "NGP", "ngp"},
    {"SNK - Neo Geo CD", "Neo Geo CD", "neogeocd"},
    {"FBNeo - Arcade Games", "Arcade", "fbneo"},
    {"The 3DO Company - 3DO", "3DO", "3do"},
    {"Bandai - WonderSwan Color", "WonderSwan C", "wonderswancolor"},
    {"Bandai - WonderSwan", "WonderSwan", "wonderswan"},
    {"Commodore - 64", "C64", "c64"},
    {"Commodore - Amiga", "Amiga", "amiga"},
};

std::string trim(std::string_view text)
{
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0)
        text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0)
        text.remove_suffix(1);
    return std::string(text);
}

std::vector<std::string> split(std::string_view text, char separator, bool lower)
{
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= text.size())
    {
        std::size_t end = text.find(separator, start);
        if (end == std::string_view::npos)
            end = text.size();
        std::string part = trim(text.substr(start, end - start));
        if (lower)
        {
            for (char &c : part)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (!part.empty())
            parts.push_back(std::move(part));
        start = end + 1;
    }
    return parts;
}

std::string extension_of(std::string_view file)
{
    const std::size_t dot = file.rfind('.');
    const std::size_t slash = file.rfind('/');
    if (dot == std::string_view::npos || dot + 1 >= file.size() ||
        (slash != std::string_view::npos && dot < slash))
        return "";
    std::string ext(file.substr(dot + 1));
    for (char &c : ext)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext;
}

bool is_folder(const std::string &path)
{
    struct stat info = {};
    return ::stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

namespace
{

// The files of each folder asked about, listed once. A stat per game costs
// little on the console's own storage and a great deal on a USB drive: a
// playlist of 13,000 games there kept ORION from opening.
class FolderIndex
{
  public:
    // Whether the folder holding file exists, and whether file is in it.
    bool folder_of(const std::string &file)
    {
        return folder(parent(file)).exists;
    }
    bool has(const std::string &file)
    {
        const Folder &listed = folder(parent(file));
        return listed.exists && listed.files.count(file.substr(file.rfind('/') + 1)) != 0;
    }

  private:
    struct Folder
    {
        bool exists = false;
        std::unordered_set<std::string> files;
    };
    static std::string parent(const std::string &file)
    {
        const std::size_t slash = file.rfind('/');
        return slash == std::string::npos || slash == 0 ? std::string() : file.substr(0, slash);
    }
    const Folder &folder(const std::string &path)
    {
        const auto known = folders_.find(path);
        if (known != folders_.end())
            return known->second;
        Folder &made = folders_[path];
        made.exists = !path.empty() && is_folder(path);
        if (made.exists)
        {
            for (save::DirectoryEntry &entry : save::list_directory(path))
            {
                if (!entry.directory)
                    made.files.insert(std::move(entry.name));
            }
        }
        return made;
    }
    std::unordered_map<std::string, Folder> folders_;
};

} // namespace

std::string lower(std::string_view text)
{
    std::string out(text);
    for (char &c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool takes(const Core &core, const std::string &ext)
{
    return std::find(core.extensions.begin(), core.extensions.end(), ext) != core.extensions.end();
}

} // namespace

bool is_retroarch(const Title &title)
{
    std::string name = title.name;
    for (char &c : name)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (name.find("retroarch") == std::string::npos || title.source != Source::folder)
        return false;
    for (const save::DirectoryEntry &entry : save::list_directory(title.path))
    {
        if (entry.directory && entry.name == "cores")
            return true;
    }
    return false;
}

bool read_core_info(std::string_view text, const std::string &file, Core *core)
{
    Core out;
    out.file = file;
    std::size_t start = 0;
    while (start < text.size())
    {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos)
            end = text.size();
        const std::string_view line = text.substr(start, end - start);
        start = end + 1;
        const std::size_t equals = line.find('=');
        if (equals == std::string_view::npos || line.empty() || line.front() == '#')
            continue;
        const std::string key = trim(line.substr(0, equals));
        std::string value = trim(line.substr(equals + 1));
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
            value = value.substr(1, value.size() - 2);
        if (key == "corename")
            out.name = value;
        else if (key == "database")
            out.databases = split(value, '|', false);
        else if (key == "supported_extensions")
            out.extensions = split(value, '|', true);
    }
    if (out.databases.empty() || out.extensions.empty())
        return false;
    if (out.name.empty())
        out.name = file;
    *core = std::move(out);
    return true;
}

std::string rom_display_name(std::string_view file)
{
    const std::size_t dot = file.rfind('.');
    std::string name(dot == std::string_view::npos ? file : file.substr(0, dot));
    // Trailing tags of No-Intro and GoodTools names: "(USA)", "(En,Ja)", "[!]".
    for (;;)
    {
        while (!name.empty() && name.back() == ' ')
            name.pop_back();
        if (name.empty() || (name.back() != ')' && name.back() != ']'))
            break;
        const char open = name.back() == ')' ? '(' : '[';
        const std::size_t at = name.rfind(open);
        if (at == std::string::npos || at == 0)
            break;
        name.erase(at);
    }
    while (!name.empty() && name.back() == ' ')
        name.pop_back();
    // A release number in front, as scene sets name DS games: "3055 - ".
    if (name.size() > 7 && std::isdigit(static_cast<unsigned char>(name[0])) != 0 &&
        std::isdigit(static_cast<unsigned char>(name[1])) != 0 &&
        std::isdigit(static_cast<unsigned char>(name[2])) != 0 &&
        std::isdigit(static_cast<unsigned char>(name[3])) != 0 && name.compare(4, 3, " - ") == 0)
        name.erase(0, 7);
    return name.empty() ? std::string(file) : name;
}

std::string short_system_name(std::string_view database)
{
    for (const ShortName &entry : kShortNames)
    {
        if (database == entry.database)
            return entry.name;
    }
    const std::size_t dash = database.find(" - ");
    return std::string(dash == std::string_view::npos ? database : database.substr(dash + 3));
}

const std::string &shelf_of(const std::string &system)
{
    static const std::string color = "Nintendo - Game Boy Color";
    return system == "Nintendo - Game Boy" ? color : system;
}

std::string shelf_system(std::string_view system)
{
    if (system == "Nintendo - Game Boy")
        return "Nintendo - Game Boy Color";
    return std::string(system);
}

std::string esde_system_name(std::string_view database)
{
    for (const ShortName &entry : kShortNames)
    {
        if (database == entry.database)
            return entry.esde;
    }
    return "";
}

std::string thumbnail_name(std::string_view stem)
{
    std::string name(stem);
    for (char &c : name)
    {
        if (std::string_view("&*/:`<>?\\|\"").find(c) != std::string_view::npos)
            c = '_';
    }
    return name;
}

int attach_rom_art(std::vector<Title> &roms, const std::string &root, const std::string &art_dir)
{
    FolderIndex index;
    const auto is_file = [&index](const std::string &file) { return index.has(file); };
    int found = 0;
    for (Title &rom : roms)
    {
        if (!rom.is_rom() || !rom.icon.empty())
            continue;
        const std::string stem = art_stem(rom.rom);
        const std::string es = esde_system_name(rom.system);
        std::vector<std::string> candidates;
        if (!art_dir.empty())
            candidates.push_back(art_dir + "/" + rom.system + "/" + stem + ".png");
        candidates.push_back(root + "/thumbnails/" + rom.system + "/Named_Boxarts/" +
                             thumbnail_name(stem) + ".png");
        // The PS5 port's own library folder, a folder per system, with or
        // without RetroArch's Named_Boxarts inside.
        for (const std::string &inner : {std::string("/Named_Boxarts/"), std::string("/")})
        {
            candidates.push_back(root + "/library/" + rom.system + inner + thumbnail_name(stem) +
                                 ".png");
            candidates.push_back(root + "/library/" + rom.system + inner + stem + ".png");
        }
        if (!es.empty())
            candidates.push_back(root + "/es-de/ES-DE/downloaded_media/" + es + "/covers/" + stem +
                                 ".png");
        for (const std::string &candidate : candidates)
        {
            if (is_file(candidate))
            {
                rom.icon = candidate;
                ++found;
                break;
            }
        }
    }
    return found;
}

std::string retroarch_args(const std::string &core_file, const std::string &rom,
                           const std::string &token, const std::string &append_config,
                           bool disable_soft_patches)
{
    // --appendconfig: settings for this start over RetroArch's own (Continue
    // turns savestate_auto_load on).
    return "# ORION " + token + ": this start only\n-L\n/app0/cores/" + core_file + "\n" +
           (append_config.empty() ? std::string() : "--appendconfig\n" + append_config + "\n") +
           (disable_soft_patches ? "--no-patch\n" : "") + rom + "\n";
}

std::string rom_id(std::string_view path)
{
    std::uint64_t hash = 1469598103934665603ull;
    for (char c : path)
        hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    char text[24];
    std::snprintf(text, sizeof(text), "rom-%012llx",
                  static_cast<unsigned long long>(hash & 0xffffffffffffull));
    return text;
}

// The games in one folder of one system, added to its System (made when it
// has none yet). dir is the folder as ORION sees it, seen as RetroArch does
// (its own content is /app0/content/... to it; anything else is the same
// path). Games already listed (the same file) are skipped.
// The System of a shelf (shelf_system), made when there is none yet, with
// every core that plays a system on it.
static std::vector<System>::iterator system_for(Emulator &emulator, const std::string &game_system)
{
    const std::string shelf = shelf_system(game_system);
    auto at = std::find_if(emulator.systems.begin(), emulator.systems.end(),
                           [&](const System &s) { return s.name == shelf; });
    if (at != emulator.systems.end())
        return at;
    System system;
    system.name = shelf;
    system.short_name = short_system_name(shelf);
    for (const Core &core : emulator.cores)
    {
        if (std::any_of(core.databases.begin(), core.databases.end(),
                        [&](const std::string &database)
                        { return shelf_system(database) == shelf; }))
            system.cores.push_back(core.file);
    }
    emulator.systems.push_back(std::move(system));
    return emulator.systems.end() - 1;
}

static int add_system_folder(Emulator &emulator, const std::string &name, const std::string &dir,
                             const std::string &seen, std::vector<Title> *roms,
                             std::string_view extension = {})
{
    auto at = system_for(emulator, name);
    System &system = *at;
    std::vector<Title> found;
    for (const save::DirectoryEntry &entry : save::list_directory(dir))
    {
        if (entry.directory || entry.name.front() == '.' ||
            system.games + static_cast<int>(found.size()) >= static_cast<int>(kMaxRomsPerSystem))
            continue;
        // With a core for the system, only what a core takes is a game;
        // without one, every file is listed (the core may come later). A
        // zipped game is every core's: RetroArch unpacks it for a core that
        // does not open archives itself.
        const std::string ext = extension_of(entry.name);
        if (!extension.empty() && ext != extension)
            continue;
        const bool taken =
            system.cores.empty() || ext == "zip" || ext == "7z" ||
            std::any_of(emulator.cores.begin(), emulator.cores.end(),
                        [&](const Core &core)
                        {
                            return takes(core, ext) &&
                                   std::find(system.cores.begin(), system.cores.end(), core.file) !=
                                       system.cores.end();
                        });
        if (!taken || ext.empty())
            continue;
        Title rom;
        rom.rom = seen + "/" + entry.name;
        rom.id = rom_id(rom.rom);
        if (std::any_of(roms->begin(), roms->end(), [&](const Title &t) { return t.id == rom.id; }))
            continue;
        rom.name = rom_display_name(entry.name);
        rom.system = name;
        const EmulatorApp *retroarch = emulator.app("retroarch");
        rom.launcher = retroarch != nullptr ? retroarch->title_id : std::string();
        rom.category = Category::game;
        rom.platform = Platform::unknown;
        rom.source = Source::image;
        rom.path = dir + "/" + entry.name;
        found.push_back(std::move(rom));
    }
    std::sort(found.begin(), found.end(),
              [](const Title &a, const Title &b) { return a.name < b.name; });
    system.games += static_cast<int>(found.size());
    const int added = static_cast<int>(found.size());
    for (Title &rom : found)
        roms->push_back(std::move(rom));
    // A system with nothing to play has no tab.
    if (system.games == 0)
        emulator.systems.erase(at);
    return added;
}

static void sort_systems(Emulator &emulator)
{
    std::sort(emulator.systems.begin(), emulator.systems.end(),
              [](const System &a, const System &b) { return a.short_name < b.short_name; });
}

Emulator scan_retroarch(const Title &retroarch, std::vector<Title> *roms)
{
    Emulator emulator;
    EmulatorApp app;
    app.key = "retroarch";
    app.name = "RetroArch";
    app.title_id = retroarch.id;
    app.root = retroarch.path;
    app.starts_games = true;
    if (is_folder(retroarch.path + "/content"))
        app.folders.push_back(retroarch.path + "/content");
    emulator.apps.push_back(std::move(app));

    // The cores and what they take. .info files sit beside the cores here;
    // info/ is read too, for ports that keep them apart.
    for (const char *dir : {"/cores", "/info"})
    {
        for (const save::DirectoryEntry &entry : save::list_directory(retroarch.path + dir))
        {
            const std::string &name = entry.name;
            if (entry.directory || name.size() < 6 ||
                name.compare(name.size() - 5, 5, ".info") != 0)
                continue;
            const std::string core_file = name.substr(0, name.size() - 5) + ".so";
            if (std::any_of(emulator.cores.begin(), emulator.cores.end(),
                            [&](const Core &c) { return c.file == core_file; }))
                continue;
            std::string text;
            Core core;
            if (save::read_file(retroarch.path + dir + "/" + name, &text, kMaxInfo) &&
                read_core_info(text, core_file, &core))
                emulator.cores.push_back(std::move(core));
        }
    }

    for (const save::DirectoryEntry &folder : save::list_directory(retroarch.path + "/content"))
    {
        // A folder named as ES-DE names them (content/gba) joins the system
        // of its full name: one GBA tab, not a GBA and a gba.
        if (!folder.directory || folder.name.front() == '.')
            continue;
        const std::string known = system_of_folder(folder.name, emulator);
        add_system_folder(emulator, known.empty() ? folder.name : known,
                          retroarch.path + "/content/" + folder.name,
                          "/app0/content/" + folder.name, roms);
    }
    sort_systems(emulator);
    return emulator;
}

std::string system_of_folder(std::string_view name, const Emulator &emulator)
{
    std::string folded(name);
    for (char &c : folded)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (folded == "vita" || folded == "vita3k")
        return kVita;
    if (folded == "neogeo" || folded == "neo geo")
        return "FBNeo - Arcade Games";
    for (const ShortName &entry : kShortNames)
    {
        std::string database(entry.database);
        std::string short_name(entry.name);
        for (char &c : database)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        for (char &c : short_name)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (folded == database || folded == entry.esde || folded == short_name)
            return entry.database;
    }
    // A system a core plays that the table does not know, by its full name.
    for (const std::string &system : known_systems(emulator))
    {
        std::string database = system;
        for (char &c : database)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (folded == database)
            return system;
    }
    return "";
}

std::vector<std::string> known_systems(const Emulator &emulator)
{
    std::vector<std::string> systems;
    for (const Core &core : emulator.cores)
    {
        for (const std::string &database : core.databases)
        {
            if (std::find(systems.begin(), systems.end(), database) == systems.end())
                systems.push_back(database);
        }
    }
    std::sort(systems.begin(), systems.end(), [](const std::string &a, const std::string &b)
              { return short_system_name(a) < short_system_name(b); });
    return systems;
}

static int scan_vita_folder(Emulator &emulator, const std::string &folder,
                            std::vector<Title> *roms);

int scan_rom_folder(Emulator &emulator, const std::string &path, const std::string &system,
                    std::vector<Title> *roms)
{
    std::string folder = path;
    while (folder.size() > 1 && folder.back() == '/')
        folder.pop_back();
    const std::size_t slash = folder.rfind('/');
    const std::string name = slash == std::string::npos ? folder : folder.substr(slash + 1);
    const std::string own = !system.empty() ? system : system_of_folder(name, emulator);
    const auto scan_system = [&](const std::string &name, const std::string &directory)
    {
        if (name != kVita)
            return add_system_folder(emulator, name, directory, directory, roms);
        const int count = scan_vita_folder(emulator, directory, roms);
        for (auto &app : emulator.apps)
            if (app.key == "vita3k")
                app.games += count;
        return count;
    };
    // Bound the walk to keep scanning responsive on a large shared drive.
    const auto scan = [&](const auto &visit, const std::string &directory,
                          const std::string &platform, int depth) -> int
    {
        int added = 0;
        if (!platform.empty())
            added = scan_system(platform, directory);
        else
            for (const auto &[extension, game_system] : {
                     std::pair{"gb", "Nintendo - Game Boy"},
                     std::pair{"gbc", "Nintendo - Game Boy Color"},
                     std::pair{"gba", "Nintendo - Game Boy Advance"}})
                added += add_system_folder(emulator, game_system, directory, directory, roms,
                                           extension);
        if (depth == 0 || platform == kVita)
            return added;
        for (const auto &entry : save::list_directory(directory, nullptr, false))
        {
            if (!entry.directory || entry.name.empty() || entry.name.front() == '.')
                continue;
            const auto named = system_of_folder(entry.name, emulator);
            if (!platform.empty() && !named.empty() && platform != named)
                continue;
            added += visit(visit, directory + "/" + entry.name, named.empty() ? platform : named,
                           depth - 1);
        }
        return added;
    };
    const int added = scan(scan, folder, own, 4);
    sort_systems(emulator);
    return added;
}

namespace
{

constexpr KnownEmulator kKnownEmulators[] = {
    {"retroarch", "RetroArch", i18n::marked("Every system its cores play")},
    {"porpoise", "Porpoise", i18n::marked("GameCube, Wii")},
    {"porpoise2", "Porpoise2", "GameCube"},
    {"ps5sx2", "PS5SX2", i18n::marked("PS2")},
    {"psswanstation", "PSwanStation", i18n::marked("PS1")},
    {"eden", "ProsperoEden", i18n::marked("Switch")},
    {"ecam", "PS5-ECAM", i18n::marked("Wii U, 3DS, DS, Switch")},
    {"ecam2", "PS5-ECAM2", "3DS"},
    {"ps5x360", "PS5X360", i18n::marked("Xbox 360")},
    {"xpsemu", "XPSemu", i18n::marked("Xbox")},
    {"trinity360", "Trinity 360", i18n::marked("Xbox 360")},
    {"psp5", "PSP5", "PSP"},
    {"swanstationps5", "SwanStationPS5", i18n::marked("PS1")},
    {"ps5sx3", "PS5SX3", "PS3"},
    {"genesisplusgx", "Genesis Plus GX PS5", "Mega Drive / Genesis"},
    {"megastation", "MegaStation", "Sega"},
    {"psflycast", "PSFlyCast", "Dreamcast"},
    {"eglantineps5", "EglantinePS5", "Switch, Switch 2"},
};
// These integrations have a scanner and a gameplay handoff. The other
// recognised IDs count as installed apps without claiming those capabilities.
bool starts_games(std::string_view key)
{
    return key == "retroarch" || key == "porpoise" || key == "ps5sx2" || key == "psswanstation" ||
           key == "eden" || key == "ecam" || key == "ps5x360" || key == "xpsemu" ||
           key == "swanstationps5" || key == "eglantineps5" || key == "psflycast" ||
           key == "megastation" || key == "genesisplusgx";
}

constexpr const char *kN64 = "Nintendo - Nintendo 64";

constexpr const char *kSaturn = "Sega - Saturn";

constexpr const char *k_supermodel = "Sega - Model 3";
bool supermodel_takes(const std::string &ext)
{
    return ext == "zip";
}

constexpr const char *k_fceuxs5 = "Nintendo - Nintendo Entertainment System";
bool fceuxs5_takes(const std::string &ext)
{
    return ext == "nes" || ext == "unf" || ext == "unif" || ext == "fds" || ext == "nsf" || ext == "zip" || ext == "7z";
}

constexpr const char *kJava = "Java ME";
constexpr const char *kSpectrum = "Sinclair - ZX Spectrum";

bool furry_takes(const std::string &ext)
{
    return ext == "tap" || ext == "tzx" || ext == "pzx" || ext == "csw" || ext == "z80" ||
           ext == "sna" || ext == "szx" || ext == "dsk" || ext == "scr" || ext == "rom" || ext == "zip";
}

constexpr const char *kFlash = "Adobe - Flash";
constexpr const char *kMame = "MAME";
constexpr const char *kGba = "Nintendo - Game Boy Advance";

constexpr const char *kGb = "Nintendo - Game Boy";
constexpr const char *kGbc = "Nintendo - Game Boy Color";

bool gbcx_takes(const std::string &ext)
{
    return ext == "gb" || ext == "gbc" || ext == "zip";
}

bool gbax_takes(const std::string &ext)
{
    return ext == "gba" || ext == "zip" || ext == "7z";
}

std::string arcade_title(const std::string &ext, std::string_view path, const EmulatorApp *app)
{
    if (!app || (ext != "zip" && ext != "7z"))
        return {};
    const auto catalog = app->root + "/assets/mame-metadata.tsv";
    static std::mutex mutex;
    static std::string loaded;
    static std::unordered_map<std::string, std::string> titles;
    const std::lock_guard guard(mutex);
    if (catalog != loaded)
    {
        std::string table;
        if (!save::read_file(catalog, &table, 8 * 1024 * 1024))
            return {};
        loaded = catalog;
        titles.clear();
        for (auto line : split(table, '\n', false))
        {
            const auto id = line.find('\t');
            if (id == std::string::npos)
                continue;
            if (line.ends_with('\r'))
                line.pop_back();
            const auto title_start = id + 1;
            const auto title_end = line.find('\t', title_start);
            const auto title = line.substr(title_start, title_end == std::string::npos
                                                          ? title_end : title_end - title_start);
            if (!title.empty())
                titles.emplace(lower(line.substr(0, id)), title);
        }
    }
    const auto leaf = path.substr(path.rfind('/') + 1);
    const auto it = titles.find(lower(std::string(leaf.substr(0, leaf.rfind('.')))));
    return it == titles.end() ? std::string{} : it->second;
}

constexpr const char *kAtari2600 = "Atari - 2600";

bool stella_takes(const std::string &ext)
{
    return ext == "a26" || ext == "bin" || ext == "rom" || ext == "zip" || ext == "7z";
}

bool ymir_takes(const std::string &ext)
{
    return ext == "chd" || ext == "cue" || ext == "ccd" || ext == "mds" || ext == "iso" || ext == "m3u";
}

bool psgopher_takes(const std::string &ext)
{
    return ext == "z64" || ext == "n64" || ext == "v64" || ext == "zip" || ext == "7z" ||
           ext == "ndd" || ext == "d64";
}

constexpr const char *kNeoGeo = "FBNeo - Arcade Games";
constexpr const char *kNeoPocket = "SNK - Neo Geo Pocket";

std::string_view fbneo_system(const std::string &ext, std::string_view path, const EmulatorApp *app)
{
    if (!app || (ext != "zip" && ext != "7z"))
        return {};
    const auto read_names = [](const std::string &file)
    {
        std::string list;
        save::read_file(file, &list, kMaxInfo);
        std::unordered_set<std::string> names;
        for (auto name : split(list, '\n', false))
        {
            if (name.ends_with('\r'))
                name.pop_back();
            names.insert(lower(name));
        }
        return names;
    };
    static std::mutex mutex;
    static std::string loaded;
    static std::unordered_set<std::string> arcade, pocket;
    const std::lock_guard guard(mutex);
    if (loaded != app->root)
    {
        arcade = read_names(app->root + "/neo-geo.txt");
        pocket = read_names(app->root + "/neo-geo-pocket.txt");
        loaded = arcade.empty() && pocket.empty() ? std::string{} : app->root;
    }
    const auto leaf = path.substr(path.rfind('/') + 1);
    const auto set = lower(std::string(leaf.substr(0, leaf.rfind('.'))));
    if (pocket.contains(set))
        return kNeoPocket;
    if (arcade.contains(set))
        return kNeoGeo;
    if (pocket.contains("ngp_" + set))
        return kNeoPocket;
    return {};
}

constexpr const char *kPce = "NEC - PC Engine - TurboGrafx 16";

bool beetlepce_takes(const std::string &ext)
{
    return ext == "pce" || ext == "sgx" || ext == "cue" || ext == "chd" ||
           ext == "ccd" || ext == "toc" || ext == "m3u" || ext == "zip" || ext == "7z";
}

constexpr const char *kSnes = "Nintendo - Super Nintendo Entertainment System";

bool snes9x_takes(const std::string &ext)
{
    return ext == "smc" || ext == "sfc" || ext == "zip";
}

constexpr const char *kPs1 = "Sony - PlayStation";
constexpr const char *kGameCube = "Nintendo - GameCube";
constexpr const char *kWii = "Nintendo - Wii";
constexpr const char *kPs2 = "Sony - PlayStation 2";
constexpr const char *kWiiU = "Nintendo - Wii U";
constexpr const char *k3ds = "Nintendo - Nintendo 3DS";
constexpr const char *kDs = "Nintendo - Nintendo DS";
constexpr const char *kSwitch = "Nintendo - Switch";
constexpr const char *kSwitch2 = "Nintendo - Switch 2";
constexpr const char *kSwanStationData = "/data/SwanStationPS5";
constexpr const char *kEglantineData = "/data/eglantineps5";
constexpr const char *kPsp = "Sony - PlayStation Portable";
constexpr const char *kGenesis = "Sega - Mega Drive - Genesis";
constexpr const char *kSegaCd = "Sega - Mega-CD - Sega CD";
constexpr const char *k32x = "Sega - 32X";
constexpr const char *kDreamcast = "Sega - Dreamcast";
constexpr const char *kXbox = "Microsoft - Xbox";
constexpr const char *kXbox360 = "Microsoft - Xbox 360";
// PS5-ECAM's sides, as its library.json and its covers folders name them.
struct EcamSide
{
    const char *side;
    const char *system;
};
constexpr EcamSide kEcamSides[] = {
    {"wiiu", kWiiU},
    {"3ds", k3ds},
    {"ds", kDs},
    {"switch", kSwitch},
};
constexpr std::size_t kDiscHead = 1024; // enough for every header read_nintendo_disc knows

std::uint32_t big32(std::string_view bytes, std::size_t at)
{
    if (at + 4 > bytes.size())
        return 0;
    return static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at])) << 24 |
           static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + 1])) << 16 |
           static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + 2])) << 8 |
           static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + 3]));
}

// The header GameCube and Wii discs start with: the game's ID, a magic word
// that says which console, and the title.
bool disc_header(std::string_view head, std::size_t at, Disc *disc)
{
    if (head.size() < at + 0x60)
        return false;
    if (big32(head, at + 0x1c) == 0xC2339F3Du)
        disc->system = kGameCube;
    else if (big32(head, at + 0x18) == 0x5D1C9EA3u)
        disc->system = kWii;
    else
        return false;
    disc->id.clear();
    for (std::size_t i = 0; i < 6; ++i)
    {
        const char c = head[at + i];
        if (std::isalnum(static_cast<unsigned char>(c)) == 0)
        {
            disc->id.clear();
            break;
        }
        disc->id += c;
    }
    const std::string_view name = head.substr(at + 0x20, 0x40);
    disc->title = trim(name.substr(0, std::min(name.find('\0'), name.size())));
    // Some titles are Shift-JIS; a name that is not plain text is left out.
    if (std::any_of(disc->title.begin(), disc->title.end(),
                    [](char c) {
                        return static_cast<unsigned char>(c) < 0x20 ||
                               static_cast<unsigned char>(c) > 0x7e;
                    }))
        disc->title.clear();
    return true;
}

std::string read_head(const std::string &file)
{
    std::string head(kDiscHead, '\0');
    std::FILE *in = std::fopen(file.c_str(), "rb");
    if (in == nullptr)
        return "";
    const std::size_t got = std::fread(head.data(), 1, head.size(), in);
    std::fclose(in);
    head.resize(got);
    return head;
}

bool porpoise_takes(const std::string &ext)
{
    // .wad: a WiiWare or Virtual Console download, which Porpoise installs
    // and starts like a disc.
    for (const char *known : {"iso", "gcm", "rvz", "wia", "wbfs", "ciso", "gcz", "wad"})
    {
        if (ext == known)
            return true;
    }
    return false;
}

// The system a PS5-ECAM game's file is for, from its extension (empty when
// PS5-ECAM does not take it): Cemu, Azahar, melonDS and Eden's own formats.
std::string ecam_system(const std::string &ext)
{
    for (const char *known : {"tmd", "wua", "wud", "wux", "rpx", "wuhb"})
    {
        if (ext == known)
            return kWiiU;
    }
    for (const char *known :
         {"3ds", "cci", "cia", "cxi", "3dsx", "app", "elf", "axf", "z3ds", "zcci", "zcxi", "z3dsx", "zcia"})
    {
        if (ext == known)
            return k3ds;
    }
    if (ext == "nds" || ext == "srl" || ext == "dsi")
        return kDs;
    for (const char *known : {"xci", "nsp", "nro"})
    {
        if (ext == known)
            return kSwitch;
    }
    return "";
}

bool ecam_takes(const std::string &system, const std::string &ext)
{
    // melonDS opens a DS game zipped, as No-Intro sets come.
    return ecam_system(ext) == system || (system == kDs && ext == "zip");
}

bool psflycast_takes(const std::string &ext)
{
    return ext == "chd" || ext == "gdi" || ext == "cdi" || ext == "cue";
}

bool xps_takes(const std::string &ext)
{
    // Single-file images supported by XPSemu's dashboard. Split images
    // and extracted game folders need their own grouping rules.
    return ext == "iso" || ext == "xiso" || ext == "chd" || ext == "cci" || ext == "cso";
}

std::string sega_system(std::string_view ext, bool mega)
{
    if (ext == "md" || ext == "gen" || ext == "smd")
        return kGenesis;
    if (ext == "cue" || ext == "chd")
        return kSegaCd;
    if (ext == "32x" && mega)
        return k32x;
    if (ext == "sms" && !mega)
        return "Sega - Master System - Mark III";
    if (ext == "gg" && !mega)
        return "Sega - Game Gear";
    if (ext == "sg" && !mega)
        return "Sega - SG-1000";
    return {};
}

bool psp_takes(std::string_view ext)
{
    return ext == "iso" || ext == "cso" || ext == "chd" || ext == "pbp";
}

bool ps2_takes(const std::string &ext)
{
    for (const char *known : {"iso", "chd", "cso", "zso"})
    {
        if (ext == known)
            return true;
    }
    return false;
}

// PSwanStation's discs (a .bin goes with its .cue, which is the game).
bool swan_takes(const std::string &ext)
{
    for (const char *known : {"chd", "cue", "iso", "img", "pbp", "ecm", "mds"})
    {
        if (ext == known)
            return true;
    }
    return false;
}

// ProsperoEden's Switch games.
bool eden_takes(const std::string &ext)
{
    return ext == "xci" || ext == "nsp" || ext == "nro";
}

// A Switch update or add-on kept beside the games (it is installed into the
// emulator, not played). Dumps name them by their 16-digit title ID, which
// ends in 000 only for a game itself ([0100ABCD12345800] is its update), or
// by a tag.
bool switch_add_on(std::string_view file)
{
    const std::string name = lower(file);
    for (const char *tag :
         {"[dlc", "(dlc", "[upd", "(upd", "[update", "(update", "[addon", "[add-on", "[patch"})
    {
        if (name.find(tag) != std::string::npos)
            return true;
    }
    for (std::size_t at = name.find('['); at != std::string::npos; at = name.find('[', at + 1))
    {
        if (at + 17 >= name.size() || name[at + 17] != ']')
            continue;
        const std::string_view id = std::string_view(name).substr(at + 1, 16);
        if (std::all_of(id.begin(), id.end(),
                        [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; }))
            return id.substr(13) != "000";
    }
    return false;
}

// A folder of Switch updates or add-ons, by its name.
bool switch_add_on_folder(std::string_view folder)
{
    const std::string name = lower(folder);
    for (const char *known : {"dlc", "dlcs", "update", "updates", "upd", "patches", "addons",
                              "add-ons", "nand", "keys", "cache", "config", "covers", "shaders"})
    {
        if (name == known)
            return true;
    }
    return false;
}

// An Xbox 360 executable's header is a few kilobytes; its execution info is
// in the first 64.
constexpr std::size_t kXexHead = 64u << 10;
// The root folder of an Xbox disc is one or two sectors; anything near this
// is not one.
constexpr std::uint32_t kMaxXboxFolder = 1u << 20;
constexpr long long kXboxSector = 2048;

std::uint32_t little32(std::string_view bytes, std::size_t at)
{
    if (at + 4 > bytes.size())
        return 0;
    return static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at])) |
           static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + 1])) << 8 |
           static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + 2])) << 16 |
           static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + 3])) << 24;
}

// size bytes at offset (a disc is several gigabytes: a 64-bit offset).
bool read_at(std::FILE *in, long long offset, std::size_t size, std::string *out)
{
    out->assign(size, '\0');
    if (::fseeko(in, static_cast<off_t>(offset), SEEK_SET) != 0)
        return false;
    const std::size_t got = std::fread(out->data(), 1, size, in);
    out->resize(got);
    return got == size;
}

// Read the boot executable through XDVDFS, the Xbox disc file system:
// its volume descriptor (sector 32 of the game partition, which starts where
// the disc's kind puts it) names the root folder, a binary tree of entries.
std::string xbox_disc_boot_header(const std::string &path, std::string_view executable)
{
    std::FILE *in = std::fopen(path.c_str(), "rb");
    if (in == nullptr)
        return "";
    std::string head;
    // A bare game partition (extracted), XGD3, XGD2, then XGD1.
    for (const long long partition : {0LL, 0x2080000LL, 0xFD90000LL, 0x18300000LL})
    {
        std::string volume;
        if (!read_at(in, partition + 32 * kXboxSector, 28, &volume) ||
            volume.compare(0, 20, "MICROSOFT*XBOX*MEDIA") != 0)
            continue;
        const std::uint32_t root = little32(volume, 20);
        const std::uint32_t size = little32(volume, 24);
        std::string folder;
        if (size == 0 || size > kMaxXboxFolder ||
            !read_at(in, partition + root * kXboxSector, size, &folder))
            break;
        // Each entry: left and right subtrees (in 4-byte steps from the
        // folder's start, 0 for none), first sector, size, attributes, the
        // name's length, the name. 0xFFFF pads a sector's end.
        std::vector<std::size_t> todo = {0};
        for (int steps = 0; !todo.empty() && steps < 4096; ++steps)
        {
            const std::size_t at = todo.back();
            todo.pop_back();
            if (at + 14 > folder.size())
                continue;
            const std::uint32_t links = little32(folder, at);
            const std::uint32_t left = links & 0xffffu;
            const std::uint32_t right = links >> 16;
            if (left == 0xffffu)
                continue;
            const std::size_t length = static_cast<unsigned char>(folder[at + 13]);
            if (at + 14 + length <= folder.size() &&
                !(static_cast<unsigned char>(folder[at + 12]) & 0x10u) &&
                lower(folder.substr(at + 14, length)) == executable)
            {
                const std::uint32_t file_size = little32(folder, at + 8);
                read_at(in, partition + little32(folder, at + 4) * kXboxSector,
                        std::min<std::size_t>(file_size, kXexHead), &head);
                break;
            }
            if (left != 0)
                todo.push_back(left * 4);
            if (right != 0)
                todo.push_back(right * 4);
        }
        break;
    }
    std::fclose(in);
    return head;
}

// "... (Disc 2)" and later: PSwanStation shows a game on several discs once,
// from its first, and changes discs while it plays.
bool later_disc(const std::string &file)
{
    const std::string name = lower(file);
    const std::size_t at = name.find("(disc ");
    return at != std::string::npos && at + 6 < name.size() && name[at + 6] >= '2' &&
           name[at + 6] <= '9';
}

// A file on a drive slot ("/mnt/usb0/gbc/x.gbc") without its slot
// ("/gbc/x.gbc"); empty for anything else. The same drive is mounted at
// another slot from one start to the next, and a playlist made at each lists
// its games once per slot.
std::string drive_tail(const std::string &path)
{
    for (const char *slot : {"/mnt/usb", "/mnt/ext"})
    {
        const std::size_t length = std::string_view(slot).size();
        if (path.compare(0, length, slot) != 0)
            continue;
        const std::size_t slash = path.find('/', length);
        return slash == std::string::npos ? std::string() : path.substr(slash);
    }
    return {};
}

// The folders an emulator looks in by itself, as ORION sees them.
std::vector<std::string> own_folders(const std::string &key, const std::string &root)
{
    if (key == "supermodel")
    {
        std::vector<std::string> folders = {"/data/supermodel/roms"};
        for (int slot = 0; slot < 10; ++slot)
        {
            const std::string drive = slot < 8 ? "/mnt/usb" + std::to_string(slot)
                                               : "/mnt/ext" + std::to_string(slot - 8);
            folders.push_back(drive + "/supermodel/roms");
        }
        return folders;
    }
    if (key == "fceuxs5")
    {
        std::vector<std::string> folders = {"/data/fceuxs5/roms"};
        for (int slot = 0; slot < 10; ++slot)
        {
            const std::string drive = slot < 8 ? "/mnt/usb" + std::to_string(slot)
                                               : "/mnt/ext" + std::to_string(slot - 8);
            folders.push_back(drive + "/fceuxs5/roms");
        }
        return folders;
    }
    if (key == "capymobile")
        return {"/data/capy-mobile/games", "/data/homebrew/PPSA92280/games"};
    if (key == "furry5zx")
    {
        std::vector<std::string> folders = {"/data/Furry5ZX/roms", "/data/Furry5ZX/downloads"};
        for (int slot = 0; slot < 8; ++slot)
            folders.push_back("/mnt/usb" + std::to_string(slot) + "/Furry5ZX");
        return folders;
    }
    if (key == "ruffle")
    {
        std::vector<std::string> folders = {"/data/ruffle/games"};
        for (int slot = 0; slot < 8; ++slot)
        {
            const std::string drive = "/mnt/usb" + std::to_string(slot);
            folders.push_back(drive + "/ruffle/games");
            folders.push_back(drive + "/ruffle");
        }
        const auto roots = folders;
        for (const auto &folder : roots)
            for (const auto &entry : save::list_directory(folder))
                if (entry.directory && !entry.name.starts_with('.'))
                    folders.push_back(folder + "/" + entry.name);
        return folders;
    }
    if (key == "gbcx")
    {
        std::vector<std::string> folders = {"/data/PS5GBC/games", "/data/PS5GBC/roms", "/data/GB", "/data/GBC"};
        for (int slot = 0; slot < 10; ++slot)
        {
            const std::string drive = slot < 8 ? "/mnt/usb" + std::to_string(slot)
                                               : "/mnt/ext" + std::to_string(slot - 8);
            for (const char *folder : {"/PS5GBC/games", "/PS5GBC/roms", "/homebrew/PS5GBC/games",
                                       "/homebrew/PS5GBC/roms", "/GB", "/GBC"})
                folders.push_back(drive + folder);
        }
        return folders;
    }
    if (key == "gbax")
    {
        std::vector<std::string> folders = {"/data/PS5GBA/games", "/data/PS5GBA/roms", "/data/GBA"};
        for (int slot = 0; slot < 10; ++slot)
        {
            const std::string drive = slot < 8 ? "/mnt/usb" + std::to_string(slot)
                                               : "/mnt/ext" + std::to_string(slot - 8);
            for (const char *folder : {"/PS5GBA/games", "/PS5GBA/roms", "/homebrew/PS5GBA/games",
                                       "/homebrew/PS5GBA/roms", "/GBA"})
                folders.push_back(drive + folder);
        }
        return folders;
    }
    if (key == "ymirstation")
    {
        std::vector<std::string> folders = {"/data/YmirStation/games", "/data/YmirPS5/games"};
        for (int slot = 0; slot < 10; ++slot)
        {
            const std::string drive = slot < 8 ? "/mnt/usb" + std::to_string(slot)
                                               : "/mnt/ext" + std::to_string(slot - 8);
            for (const char *folder : {"/YmirStation", "/YmirPS5", "/saturn"})
            {
                folders.push_back(drive + folder);
                folders.push_back(drive + folder + "/games");
            }
        }
        return folders;
    }
    if (key == "snes9x" || key == "beetlepce" || key == "fbneo" || key == "psgopher" || key == "stella" || key == "arcadeps5")
    {
        const std::string folder = key == "snes9x" ? "/snes9x/roms"
                                   : key == "beetlepce" ? "/pce/roms"
                                   : key == "fbneo" ? "/fbneo/roms" : key == "stella" ? "/stella/roms" : key == "arcadeps5" ? "/arcade/roms" : "/psgopher/roms";
        std::vector<std::string> folders = {"/data" + folder};
        if (key == "stella")
            folders.push_back("/data/stella/roms/Atari2600");
        for (int slot = 0; slot < 10; ++slot)
        {
            const std::string drive = slot < 8 ? "/mnt/usb" + std::to_string(slot)
                                               : "/mnt/ext" + std::to_string(slot - 8);
            folders.push_back(drive + folder);
            if (key == "stella")
                folders.push_back(drive + folder + "/Atari2600");
        }
        return folders;
    }
    if (key == "ps5sx3" && !root.empty())
        return {root + "/rpcs3/games"};
    if (key == "psp5" || key == "genesisplusgx" || key == "megastation")
    {
        std::vector<std::string> folders;
        if (key == "psp5" && !root.empty())
            folders.push_back(root + "/memstick/PSP/GAME");
        else if (key == "genesisplusgx")
            folders.emplace_back("/data/genplus/roms");
        else if (key == "megastation")
            folders.emplace_back("/data/MegaStation/games");
        for (int slot = 0; slot < 10; ++slot)
        {
            const std::string drive = slot < 8 ? "/mnt/usb" + std::to_string(slot)
                                               : "/mnt/ext" + std::to_string(slot - 8);
            if (key == "psp5")
                folders.push_back(drive + "/PSP/GAME");
            else if (key == "genesisplusgx")
                folders.push_back(drive + "/genplus/roms");
            else
            {
                folders.push_back(drive + "/MegaStation/games");
                folders.push_back(drive + "/MegaStation");
            }
        }
        return folders;
    }
    if (key == "swanstationps5")
    {
        std::vector<std::string> folders = {std::string(kSwanStationData) + "/games",
                                            "/data/PSXS5/games"};
        for (int slot = 0; slot < 10; ++slot)
        {
            const std::string drive = slot < 8 ? "/mnt/usb" + std::to_string(slot)
                                               : "/mnt/ext" + std::to_string(slot - 8);
            for (const char *family : {"SwanStationPS5", "PSXS5"})
            {
                folders.push_back(drive + "/" + family + "/games");
                folders.push_back(drive + "/" + family);
            }
        }
        return folders;
    }
    if (key == "psswanstation")
    {
        // Its games folder, and with its "USB drives" setting on, a folder of
        // PS1 games at the top of a drive.
        std::vector<std::string> folders = {root + "/games"};
        for (const char *drive : {"/mnt/usb0", "/mnt/usb1", "/mnt/usb2", "/mnt/usb3", "/mnt/ext0"})
        {
            for (const char *name : {"psx", "PSX", "ps1", "PS1", "playstation", "PlayStation"})
                folders.push_back(std::string(drive) + "/" + name);
        }
        return folders;
    }
    if (key == "porpoise")
    {
        std::vector<std::string> folders = {root + "/porpoise/games", "/data/porpoise/games",
                                            "/data/games", "/data/roms", "/data/iso"};
        if (root == "/app0/porpoise-runtime")
        {
            for (const char *path : {"/data/GameCube", "/data/gamecube", "/data/Wii", "/data/wii",
                                     "/data/ROMs", "/data/ISO", "/mnt/ext0", "/mnt/ext1"})
                folders.emplace_back(path);
            for (int slot = 0; slot < 8; ++slot)
                folders.push_back("/mnt/usb" + std::to_string(slot));
            folders.push_back(root + "/content");
        }
        return folders;
    }
    if (key == "psflycast")
    {
        std::vector<std::string> folders = {"/data/psflycast/games", root + "/games",
                                            "/data/homebrew/PPSA99247/games"};
        for (const auto &data : {root, std::string("/data/psflycast"),
                                 std::string("/data/homebrew/PPSA99247")})
        {
            std::string config;
            if (!save::read_file(data + "/folders.cfg", &config, kMaxInfo))
                continue;
            for (const auto &line : split(config, '\n', false))
            {
                const auto eq = line.find('=');
                if (eq == std::string::npos || trim(line.substr(0, eq)) != "game")
                    continue;
                const auto folder = trim(line.substr(eq + 1));
                if (!folder.empty() && folder.front() == '/')
                    folders.push_back(folder);
            }
        }
        for (const char *drive : {"/mnt/ext0", "/mnt/ext1", "/mnt/usb0", "/mnt/usb1",
                                  "/mnt/usb2", "/mnt/usb3", "/mnt/usb4", "/mnt/usb5",
                                  "/mnt/usb6", "/mnt/usb7"})
            folders.push_back(std::string(drive) + "/PSFlyCast/games");
        return folders;
    }
    if (key == "xpsemu")
    {
        std::vector<std::string> folders = {"/data/xpsemu/games", "/data/xemu/games"};
        for (int slot = 0; slot < 8; ++slot)
        {
            const std::string mount = "/mnt/usb" + std::to_string(slot);
            folders.push_back(mount + "/xpsemu/games");
            folders.push_back(mount + "/xemu/games");
        }
        return folders;
    }
    if (key == "ps5x360")
    {
        // Its own default locations: a folder per game, or disc images.
        const std::string default_assets =
            root == "/app0" ? root + "/assets/ps5x360" : root + "/assets";
        std::vector<std::string> folders =
            {default_assets + "/roms", root + "/assets/roms", "/data/xbox360"};
        std::string configured;
        if (save::read_file("/download0/xbox360ps5/game_paths.txt", &configured, 64u << 10) ||
            save::read_file(default_assets + "/game_paths.txt", &configured, 64u << 10))
        {
            for (const auto &line : split(configured, '\n', false))
            {
                auto path = trim(line);
                while (path.size() > 1 && path.back() == '/')
                    path.pop_back();
                if (path.size() > 1 && path.size() <= 1024 && path.front() == '/' &&
                    path.find_first_of("\\\r\n") == std::string::npos &&
                    path.find('\0') == std::string::npos)
                    folders.push_back(std::move(path));
            }
        }
        for (const char *drive : {"/mnt/usb0", "/mnt/usb1", "/mnt/usb2", "/mnt/usb3",
                                  "/mnt/usb4", "/mnt/usb5", "/mnt/usb6", "/mnt/usb7",
                                  "/mnt/ext0", "/mnt/ext1"})
            folders.push_back(std::string(drive) + "/xbox360");
        return folders;
    }
    if (key != "ps5sx2")
        return {};
    std::vector<std::string> folders = {"/data/PCSX2/games", "/data/PCSX2"};
    for (const char *drive : {"/mnt/usb0", "/mnt/usb1", "/mnt/usb2", "/mnt/usb3", "/mnt/ext0"})
    {
        folders.push_back(std::string(drive) + "/PS2");
        folders.push_back(std::string(drive) + "/PCSX2/games");
    }
    return folders;
}

// The file as the emulator sees it: its own folder is /app0 to it.
std::string seen_by(const EmulatorApp &app, const std::string &path)
{
    if (!app.root.empty() && !app.root.starts_with("/app0/") && path.size() > app.root.size() &&
        path.compare(0, app.root.size(), app.root) == 0 && path[app.root.size()] == '/')
        return "/app0" + path.substr(app.root.size());
    return path;
}

// Games found, sorted by name, onto their systems (made when there is none
// yet, with the RetroArch cores that play it) and appended to *roms.
int place_games(Emulator &emulator, std::vector<Title> &found, std::vector<Title> *roms)
{
    std::sort(found.begin(), found.end(),
              [](const Title &a, const Title &b) { return a.name < b.name; });
    int added = 0;
    for (Title &rom : found)
    {
        const auto at = system_for(emulator, rom.system);
        if (at->games >= static_cast<int>(kMaxRomsPerSystem))
            continue;
        ++at->games;
        ++added;
        roms->push_back(std::move(rom));
    }
    return added;
}

// Vita3K's installed applications live in ux0/app/<title-id>.
std::string ps1_disc_id(const std::string &path);

int add_vita_games(Emulator &emulator, const std::string &root, std::vector<Title> *roms)
{
    std::unordered_set<std::string> listed;
    for (const Title &rom : *roms)
        listed.insert(rom.id);

    FolderIndex files;
    std::vector<Title> found;
    for (const auto &entry : save::list_directory(root))
    {
        if (!entry.directory || !is_title_id(entry.name))
            continue;
        const std::string folder = root + "/" + entry.name;
        const std::string executable = folder + "/eboot.bin";
        std::string sfo;
        Title title;
        if (!files.has(executable) ||
            !save::read_file(folder + "/sce_sys/param.sfo", &sfo, 64u << 10) ||
            !read_param_sfo(sfo, &title) || title.id != entry.name)
            continue;
        title.serial = title.id;
        title.id = rom_id(executable);
        if (!listed.insert(title.id).second)
            continue;
        title.system = kVita;
        title.path = executable;
        title.rom = executable;
        title.content_folder = folder;
        title.category = Category::game;
        title.platform = Platform::unknown;
        title.source = Source::image;
        if (files.has(folder + "/sce_sys/icon0.png"))
            title.icon = folder + "/sce_sys/icon0.png";
        found.push_back(std::move(title));
    }
    return place_games(emulator, found, roms);
}

// One folder's games for PS5-ECAM (system: the side whose folder it is, or
// empty to tell from each file). A Wii U game kept as its NUS files is a
// folder holding title.tmd, which is what PS5-ECAM starts.
int add_ecam_folder(Emulator &emulator, std::size_t app_index, const std::string &dir,
                    const std::string &system, std::vector<Title> *roms)
{
    const EmulatorApp &app = emulator.apps[app_index];
    std::unordered_set<std::string> listed;
    for (const Title &rom : *roms)
        listed.insert(rom.id);
    std::vector<Title> found;
    // name: what the game is called by, its folder's for a title.tmd ("."
    // so that rom_display_name keeps all of it).
    const auto add = [&](const std::string &path, const std::string &name, const std::string &ext)
    {
        const std::string own = !system.empty() ? system : ecam_system(ext);
        const bool bundled = app.root == "/app0/playtendoh";
        const bool archive = bundled && !system.empty() &&
                             (ext == "zip" || ext == "7z" || ext == "rar");
        if (own.empty() || (bundled && own == kSwitch) ||
            (!archive && ext != "wiiu-folder" && !ecam_takes(own, ext)))
            return;
        Title rom;
        rom.rom = path;
        rom.id = rom_id(path);
        if (!listed.insert(rom.id).second)
            return;
        rom.system = own;
        rom.name = rom_display_name(name);
        rom.launcher = app.title_id;
        rom.category = Category::game;
        rom.platform = Platform::unknown;
        rom.source = Source::image;
        rom.path = path;
        found.push_back(std::move(rom));
    };
    const std::size_t slash = dir.rfind('/');
    const std::string folder_name = slash == std::string::npos ? dir : dir.substr(slash + 1);
    if (app.root == "/app0/playtendoh" && system == kWiiU &&
        is_folder(dir + "/code") && is_folder(dir + "/content"))
    {
        struct stat meta = {};
        if (::stat((dir + "/meta/meta.xml").c_str(), &meta) == 0 && S_ISREG(meta.st_mode))
            add(dir, folder_name + ".", "wiiu-folder");
    }
    for (const save::DirectoryEntry &entry : save::list_directory(dir))
    {
        if (entry.name.front() == '.')
            continue;
        const std::string path = dir + "/" + entry.name;
        if (entry.directory)
        {
            struct stat info = {};
            const std::string tmd = path + "/title.tmd";
            if (::stat(tmd.c_str(), &info) == 0 && S_ISREG(info.st_mode))
                add(tmd, entry.name + ".", "tmd");
        }
        else if (entry.name == "title.tmd")
            add(path, folder_name + ".", "tmd");
        else
            add(path, entry.name, extension_of(entry.name));
    }
    const int added = place_games(emulator, found, roms);
    emulator.apps[app_index].games += added;
    return added;
}

// One folder's discs for Porpoise or PS5SX2 (system: the player's choice, or
// empty to tell from each disc). Games already listed are skipped.
// One folder's games for PSwanStation (PS1) or ProsperoEden (Switch), with
// the covers each keeps: PSwanStation's covers/<file name>.png or .jpg (in its
// folder or in kSwanData), ProsperoEden's by title (eden_covers).
int add_file_folder(Emulator &emulator, std::size_t app_index, const std::string &dir,
                    const std::string &system, std::vector<Title> *roms)
{
    const EmulatorApp &app = emulator.apps[app_index];
    const bool new_swan = app.key == "swanstationps5";
    const bool swan = new_swan || app.key == "psswanstation";
    const bool xbox = app.key == "xpsemu";
    const bool dreamcast = app.key == "psflycast";
    const bool eglantine = app.key == "eglantineps5";
    const std::string own = swan                              ? kPs1
                            : xbox                            ? kXbox
                            : dreamcast                       ? kDreamcast
                            : eglantine && system == kSwitch2 ? kSwitch2
                                                              : kSwitch;
    if (!system.empty() && system != own)
        return 0;
    std::unordered_set<std::string> listed;
    for (const Title &rom : *roms)
        listed.insert(rom.id);
    const std::unordered_map<std::string, std::string> covers =
        swan || xbox || dreamcast ? std::unordered_map<std::string, std::string>()
                                  : eden_covers(eglantine ? kEglantineData : kEdenData);
    FolderIndex pictures;
    std::vector<Title> found;
    const auto entries = save::list_directory(dir);
    std::unordered_set<std::string> playlist_discs;
    if (new_swan)
    {
        for (const auto &entry : entries)
        {
            std::string contents;
            if (entry.directory || extension_of(entry.name) != "m3u" ||
                !save::read_file(dir + "/" + entry.name, &contents, kMaxInfo))
                continue;
            // The emulator's playlists reference discs beside the playlist.
            for (std::string line : split(contents, '\n', false))
            {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                if (!line.empty() && line.front() != '#' &&
                    line.find_first_of("/\\") == std::string::npos)
                    playlist_discs.insert(line);
            }
        }
    }
    for (const save::DirectoryEntry &entry : entries)
    {
        const std::string ext = extension_of(entry.name);
        const std::string stem = entry.name.substr(0, entry.name.rfind('.'));
        const std::size_t part = stem.rfind('.');
        const bool numbered_part =
            part != std::string::npos && part + 1 < stem.size() &&
            stem.find_first_not_of("0123456789", part + 1) == std::string::npos;
        const auto switch_title = eglantine && !entry.directory
            ? eglantine_title_id(dir + "/" + entry.name) : std::string{};
        const bool switch2 = eglantine && (system == kSwitch2 ||
                                           (system.empty() && switch_title.starts_with("0400")));
        if (entry.directory || entry.name.front() == '.' ||
            !(swan ? (swan_takes(ext) || (new_swan && ext == "m3u")) && !later_disc(entry.name) &&
                         playlist_discs.count(entry.name) == 0
              : dreamcast ? psflycast_takes(ext)
              : xbox      ? !numbered_part && xps_takes(ext) &&
                           entry.name.find_first_of("\r\n") == std::string::npos
              : eglantine ? (ext == "xci" || ext == "nsp" ||
                             (ext == "nup" && (!system.empty() || !switch_title.empty()))) &&
                                !switch_add_on(entry.name)
                          : eden_takes(ext) && !switch_add_on(entry.name)))
            continue;
        const std::string path = dir + "/" + entry.name;
        Title rom;
        rom.rom = seen_by(app, path);
        rom.id = rom_id(rom.rom);
        if (!listed.insert(rom.id).second)
            continue;
        rom.system = switch2 ? kSwitch2 : own;
        rom.name = rom_display_name(entry.name);
        if (swan)
        {
            for (const std::string &folder :
                 {app.root + "/covers",
                  std::string(new_swan ? kSwanStationData : kSwanData) + "/covers"})
            {
                for (const char *kind : {".png", ".jpg"})
                {
                    if (rom.icon.empty() && pictures.has(folder + "/" + stem + kind))
                        rom.icon = folder + "/" + stem + kind;
                }
            }
        }
        else if (const auto cover = covers.find(art_key(rom.name)); cover != covers.end())
            rom.icon = cover->second;
        rom.launcher = app.title_id;
        rom.category = Category::game;
        rom.platform = Platform::unknown;
        rom.source = Source::image;
        rom.path = path;
        found.push_back(std::move(rom));
    }
    const int added = place_games(emulator, found, roms);
    emulator.apps[app_index].games += added;
    return added;
}

// Recognisable single-file games in the published PSP5 and Sega library layouts.
int add_psp_sega_folder(Emulator &emulator, std::size_t index, const std::string &dir,
                        const std::string &filter, std::vector<Title> *roms)
{
    const EmulatorApp &app = emulator.apps[index];
    const bool psp = app.key == "psp5";
    const bool mega = app.key == "megastation";
    std::unordered_set<std::string> listed;
    for (const Title &rom : *roms)
        listed.insert(rom.id);
    std::vector<Title> found;
    for (const auto &entry : save::list_directory(dir))
    {
        if (entry.directory || entry.name.front() == '.')
            continue;
        const auto ext = extension_of(entry.name);
        const std::string system = psp ? (psp_takes(ext) ? kPsp : "") : sega_system(ext, mega);
        if (system.empty() || (!filter.empty() && system != filter))
            continue;
        Title rom;
        rom.path = dir + "/" + entry.name;
        rom.rom = seen_by(app, rom.path);
        rom.id = rom_id(rom.path);
        if (!listed.insert(rom.id).second)
            continue;
        rom.name = lower(entry.name) == "eboot.pbp"
                       ? rom_display_name(dir.substr(dir.rfind('/') + 1) + ".")
                       : rom_display_name(entry.name);
        rom.system = system;
        rom.launcher = app.title_id;
        rom.source = Source::image;
        found.push_back(std::move(rom));
    }
    const int added = place_games(emulator, found, roms);
    emulator.apps[index].games += added;
    return added;
}

// One folder's games for PS5X360: disc images, and folders holding an
// extracted game's default.xex (named for the folder). Covers as it keeps
// them: cover.png or cover.jpg in a game's folder, or a picture named as the
// disc beside it.
int add_x360_folder(Emulator &emulator, std::size_t app_index, const std::string &dir,
                    const std::string &system, std::vector<Title> *roms)
{
    if (!system.empty() && system != kXbox360)
        return 0;
    const EmulatorApp &app = emulator.apps[app_index];
    std::unordered_set<std::string> listed;
    for (const Title &rom : *roms)
        listed.insert(rom.id);
    const std::size_t slash = dir.rfind('/');
    const std::string folder_name = slash == std::string::npos ? dir : dir.substr(slash + 1);
    FolderIndex files;
    std::vector<Title> found;
    // name: what the game is called by ("." keeps all of a folder's name).
    const auto image_key = [](const std::string &path)
    {
        struct stat media = {};
        if (::stat(path.c_str(), &media) != 0 || media.st_ino == 0)
            return std::string();
        return std::to_string(media.st_dev) + ":" + std::to_string(media.st_ino);
    };
    // A disc copied to two volumes won't have the same inode. Check its title
    // ID and sample the image, so other discs and revisions can stay listed.
    const auto disc_key = [](const std::string &path, const std::string &serial)
    {
        struct stat info = {};
        if (serial.empty() || extension_of(path) != "iso" ||
            ::stat(path.c_str(), &info) != 0 || info.st_size < 4096)
            return std::string{};
        std::unique_ptr<std::FILE, decltype(&std::fclose)> file(
            std::fopen(path.c_str(), "rb"), &std::fclose);
        if (!file)
            return std::string{};
        constexpr long long sample = 4096;
        std::uint64_t hash = 1469598103934665603ull;
        const long long size = info.st_size;
        for (const auto offset : {0ll, size / 4, size / 2, size - size / 4 - sample, size - sample})
        {
            std::string bytes;
            if (!read_at(file.get(), std::max(0ll, offset), sample, &bytes))
                return std::string{};
            for (const unsigned char byte : bytes)
                hash = (hash ^ byte) * 1099511628211ull;
        }
        return serial + ":" + std::to_string(size) + ":" + std::to_string(hash);
    };
    std::unordered_set<std::string> images, discs;
    for (const auto &entry : *roms)
        if (entry.system == kXbox360)
        {
            images.insert(image_key(entry.path));
            discs.insert(disc_key(entry.path, entry.serial));
        }
    const auto add = [&](const std::string &path, const std::string &name,
                         const std::vector<std::string> &covers)
    {
        Title rom;
        rom.rom = seen_by(app, path);
        rom.id = rom_id(rom.rom);
        const auto file = image_key(path);
        if (!file.empty() && !images.insert(file).second)
            return;
        if (!listed.insert(rom.id).second)
            return;
        rom.system = kXbox360;
        if (extension_of(path) == "iso")
            rom.serial = xbox360_title_id(path);
        const auto disc = disc_key(path, rom.serial);
        if (!disc.empty() && !discs.insert(disc).second)
            return;
        rom.name = rom_display_name(name);
        for (const std::string &cover : covers)
        {
            if (rom.icon.empty() && files.has(cover))
                rom.icon = cover;
        }
        rom.launcher = app.title_id;
        rom.category = Category::game;
        rom.platform = Platform::unknown;
        rom.source = Source::image;
        rom.path = path;
        found.push_back(std::move(rom));
    };
    if (app.key == "ps5x360")
    {
        const auto scan = [&](const auto &visit, const std::string &folder, int depth,
                              const std::vector<std::string> &parent_covers) -> void
        {
            const auto entries = save::list_directory(folder);
            const std::string name = folder.substr(folder.rfind('/') + 1);
            std::vector<std::string> box = {folder + "/cover.png", folder + "/cover.jpg"};
            box.insert(box.end(), parent_covers.begin(), parent_covers.end());
            const save::DirectoryEntry *executable = nullptr;
            int count = 0;
            for (const auto &entry : entries)
            {
                if (entry.directory || extension_of(entry.name) != "xex")
                    continue;
                executable = &entry;
                if (lower(entry.name) == "default.xex")
                {
                    count = 1;
                    break;
                }
                ++count;
            }
            if (count == 1)
            {
                add(folder + "/" + executable->name, name + ".", box);
                if (depth != 0)
                    return;
            }
            for (const auto &entry : entries)
            {
                if (entry.name.front() == '.')
                    continue;
                const auto path = folder + "/" + entry.name;
                const auto ext = extension_of(entry.name);
                if (entry.directory)
                {
                    struct stat info = {};
                    if (depth < 6 && ext != "data" &&
                        ::lstat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode))
                        visit(visit, path, depth + 1, box);
                }
                else if (ext == "iso")
                {
                    const auto stem = entry.name.substr(0, entry.name.rfind('.'));
                    const auto generic = lower(stem);
                    add(path, generic == "game" || generic == "default" ? name + "." : entry.name,
                        {folder + "/" + stem + ".png", folder + "/" + stem + ".jpg", box[0], box[1]});
                }
                else if (ext.empty() || ext == "xbla" || ext == "god")
                {
                    std::unique_ptr<std::FILE, decltype(&std::fclose)> file(
                        std::fopen(path.c_str(), "rb"), &std::fclose);
                    std::string bytes, id, title;
                    if (file && read_at(file.get(), 0, kStfsHead, &bytes) &&
                        stfs_package(bytes, &id, &title))
                        add(path, (title.empty() ? entry.name : title) + ".", box);
                }
            }
        };
        scan(scan, dir, 0, {});
        const int added = place_games(emulator, found, roms);
        emulator.apps[app_index].games += added;
        return added;
    }
    // A digital game's package in `folder`, its title ID folder, or a
    // folder named for the game around that: <folder>[/<title ID>]/<type>/<file>.
    const auto package = [&](const std::string &folder, std::string *name) -> std::string
    {
        std::vector<std::string> tries = {folder};
        for (const save::DirectoryEntry &inner : save::list_directory(folder))
        {
            if (inner.directory && inner.name.size() == 8)
                tries.push_back(folder + "/" + inner.name);
        }
        for (const std::string &base : tries)
        {
            for (const char *type : {"00007000", "000D0000", "000d0000"})
            {
                const std::string kind = base + "/" + type;
                for (const save::DirectoryEntry &file : save::list_directory(kind))
                {
                    if (file.directory || file.name.front() == '.' ||
                        !extension_of(file.name).empty())
                        continue;
                    std::string head;
                    std::string id;
                    std::FILE *in = std::fopen((kind + "/" + file.name).c_str(), "rb");
                    if (in == nullptr)
                        continue;
                    read_at(in, 0, kStfsHead, &head);
                    std::fclose(in);
                    if (stfs_package(head, &id, name))
                        return kind + "/" + file.name;
                }
            }
        }
        return {};
    };
    for (const save::DirectoryEntry &entry : save::list_directory(dir))
    {
        if (entry.name.front() == '.')
            continue;
        const std::string path = dir + "/" + entry.name;
        if (entry.directory)
        {
            std::string name;
            if (files.has(path + "/default.xex") &&
                (app.key == "ps5x360" || read_head(path + "/default.xex").starts_with("XEX2")))
                add(path + "/default.xex", entry.name + ".",
                    {path + "/cover.png", path + "/cover.jpg"});
            else if (const std::string found = package(path, &name); !found.empty())
                // Its own name, unless it has none; then the folder's (a title
                // ID folder's name is no name, but better than nothing).
                add(found, name.empty() ? entry.name + "." : name + ".",
                    {path + "/cover.png", path + "/cover.jpg"});
            continue;
        }
        if (entry.name == "default.xex" &&
            (app.key == "ps5x360" || read_head(path).starts_with("XEX2")))
        {
            add(path, folder_name + ".", {dir + "/cover.png", dir + "/cover.jpg"});
            continue;
        }
        if (extension_of(entry.name) != "iso" ||
            (app.key == "trinity360" && xbox360_title_id(path).empty()))
            continue;
        const std::string stem = entry.name.substr(0, entry.name.rfind('.'));
        // A disc in a folder of its own may be called just game.iso.
        const std::string generic = lower(stem);
        const std::string name =
            generic == "game" || generic == "default" ? folder_name + "." : entry.name;
        add(path, name,
            {dir + "/" + stem + ".png", dir + "/" + stem + ".jpg", dir + "/cover.png",
             dir + "/cover.jpg"});
    }
    const int added = place_games(emulator, found, roms);
    emulator.apps[app_index].games += added;
    return added;
}

// Standard extracted PS3 discs and installed PS3 game directories. Only user
// configured roots are scanned until the PS5SX3 build's defaults are verified.
int add_ps3_folder(Emulator &emulator, std::size_t app_index, const std::string &path,
                   const std::string &system, std::vector<Title> *roms)
{
    constexpr std::string_view ps3 = "Sony - PlayStation 3";
    if (!system.empty() && system != ps3)
        return 0;
    auto &app = emulator.apps[app_index];
    FolderIndex files;
    std::vector<Title> found;
    for (const std::string &folder : {path + "/PS3_GAME", path})
    {
        std::string sfo;
        Title title;
        if (!files.has(folder + "/USRDIR/EBOOT.BIN") ||
            !save::read_file(folder + "/PARAM.SFO", &sfo, 64u << 10) ||
            !read_param_sfo(sfo, &title))
            continue;
        title.serial = title.id;
        title.system = ps3;
        title.path = folder + "/USRDIR/EBOOT.BIN";
        title.content_folder = path;
        title.rom = seen_by(app, title.path);
        title.id = rom_id(title.rom);
        title.launcher = app.title_id;
        title.category = Category::game;
        title.platform = Platform::unknown;
        title.source = Source::image;
        for (const std::string &cover :
             {path + "/cover.png", path + "/cover.jpg", folder + "/ICON0.PNG"})
        {
            if (files.has(cover))
            {
                title.icon = cover;
                break;
            }
        }
        found.push_back(std::move(title));
        break;
    }
    const int added = place_games(emulator, found, roms);
    app.games += added;
    return added;
}

int add_app_folder(Emulator &emulator, std::size_t app_index, const std::string &dir,
                   const std::string &system, std::vector<Title> *roms)
{
    const std::string &key = emulator.apps[app_index].key;
    if (key == "psswanstation" || key == "swanstationps5" || key == "eden" ||
        key == "eglantineps5" || key == "xpsemu" || key == "psflycast")
        return add_file_folder(emulator, app_index, dir, system, roms);
    if (key == "psp5" || key == "genesisplusgx" || key == "megastation")
        return add_psp_sega_folder(emulator, app_index, dir, system, roms);
    if (key == "ps5sx3")
        return add_ps3_folder(emulator, app_index, dir, system, roms);
    if (key == "ps5x360" || key == "trinity360")
        return add_x360_folder(emulator, app_index, dir, system, roms);
    const EmulatorApp &app = emulator.apps[app_index];
    if (key == "ecam" || key == "ecam2")
        return add_ecam_folder(emulator, app_index, dir, key == "ecam2" ? k3ds : system, roms);
    const bool porpoise = key == "porpoise" || key == "porpoise2";
    std::vector<Title> found;
    for (const save::DirectoryEntry &entry : save::list_directory(dir))
    {
        const std::string ext = extension_of(entry.name);
        const auto fbneo = key == "fbneo" ? fbneo_system(ext, entry.name, &app) : std::string_view{};
        const auto arcade = key == "arcadeps5" ? arcade_title(ext, entry.name, &app) : std::string{};
        if (entry.directory || entry.name.front() == '.' ||
            !(porpoise ? porpoise_takes(ext) : key == "snes9x" ? snes9x_takes(ext)
              : key == "beetlepce" ? beetlepce_takes(ext)
              : key == "fbneo" ? !fbneo.empty()
              : key == "psgopher" ? psgopher_takes(ext) : key == "ymirstation" ? ymir_takes(ext) : key == "stella" ? stella_takes(ext)
              : key == "arcadeps5" ? !arcade.empty() : key == "gbax" ? gbax_takes(ext) : key == "gbcx" ? gbcx_takes(ext) : key == "ruffle" ? ext == "swf"
              : key == "capymobile" ? ext == "jar" : key == "furry5zx" ? furry_takes(ext) : key == "supermodel" ? supermodel_takes(ext) : key == "fceuxs5" ? fceuxs5_takes(ext) : ps2_takes(ext)))
            continue;
        const std::string path = dir + "/" + entry.name;
        Title rom;
        rom.rom = seen_by(app, path);
        rom.id = rom_id(rom.rom);
        if (std::any_of(roms->begin(), roms->end(),
                        [&](const Title &t) { return t.id == rom.id; }) ||
            std::any_of(found.begin(), found.end(), [&](const Title &t) { return t.id == rom.id; }))
            continue;
        Disc disc;
        const bool wad = porpoise && ext == "wad";
        if (wad)
            disc.system = kWii;
        const bool nintendo =
            wad || ((porpoise || key == "ps5sx2") && read_nintendo_disc(read_head(path), &disc));
        // A shared folder (/data/roms, /data/iso) holds both kinds of .iso.
        if ((porpoise && (!nintendo || (key == "porpoise2" && disc.system != kGameCube))) ||
            (key == "ps5sx2" && nintendo))
            continue;
        if (porpoise)
            rom.system = disc.system;
        else if (!fbneo.empty())
            rom.system = fbneo;
        else if (key == "gbcx" && ext != "zip")
            rom.system = ext == "gb" ? kGb : kGbc;
        else if (!system.empty())
            rom.system = system;
        else if (key == "gbcx")
            rom.system = system_of_folder(dir.substr(dir.rfind('/') + 1), emulator) == kGb
                ? kGb : kGbc;
        else
            rom.system = key == "snes9x" ? kSnes : key == "beetlepce" ? kPce : key == "psgopher" ? kN64
                         : key == "ymirstation" ? kSaturn : key == "stella" ? kAtari2600
                         : key == "arcadeps5" ? kMame : key == "gbax" ? kGba : key == "ruffle" ? kFlash
                         : key == "capymobile" ? kJava : key == "furry5zx" ? kSpectrum : key == "supermodel" ? k_supermodel : key == "fceuxs5" ? k_fceuxs5 : kPs2;
        if (porpoise)
            rom.serial = disc.id;

        rom.name = !arcade.empty() ? std::string(arcade)
                   : !disc.title.empty() ? disc.title : rom_display_name(entry.name);
        // Porpoise keeps the covers it downloads by the disc's ID.
        if (porpoise && !disc.id.empty())
        {
            for (const std::string &covers :
                 {std::string("/data/porpoise/covers"), app.root + "/porpoise/covers"})
            {
                struct stat info = {};
                const std::string cover = covers + "/" + disc.id + ".png";
                if (rom.icon.empty() && ::stat(cover.c_str(), &info) == 0 && S_ISREG(info.st_mode))
                    rom.icon = cover;
            }
        }
        rom.launcher = app.title_id;
        rom.category = Category::game;
        rom.platform = Platform::unknown;
        rom.source = Source::image;
        rom.path = path;
        found.push_back(std::move(rom));
    }
    const int added = place_games(emulator, found, roms);
    emulator.apps[app_index].games += added;
    return added;
}

// A folder and the folders in it, one level down: a subfolder named for
// another system (roms/gba) is not this emulator's.
int add_app_tree(Emulator &emulator, std::size_t app_index, const std::string &path,
                 const std::string &system, std::vector<Title> *roms, int depth = 0)
{
    int added = add_app_folder(emulator, app_index, path, system, roms);
    if (emulator.apps[app_index].key == "ps5x360")
        return added;
    const std::vector<std::string> plays = known_systems(emulator, emulator.apps[app_index].key);
    for (const save::DirectoryEntry &entry : save::list_directory(path, nullptr, false))
    {
        if (!entry.directory || entry.name.empty() || entry.name.front() == '.' ||
            ((emulator.apps[app_index].key == "swanstationps5" ||
              emulator.apps[app_index].key == "megastation") &&
             entry.name == "games") ||
            ((emulator.apps[app_index].key == "eden" ||
              emulator.apps[app_index].key == "eglantineps5") &&
             switch_add_on_folder(entry.name)))
            continue;
        std::string inner = system;
        const std::string named = system_of_folder(entry.name, emulator);
        if (!named.empty())
        {
            if (std::find(plays.begin(), plays.end(), named) == plays.end())
                continue;
            if (inner.empty())
                inner = named;
        }
        const auto child = path + "/" + entry.name;
        if (depth < 3 && retro_runtime(&emulator.apps[app_index]))
            added += add_app_tree(emulator, app_index, child, inner, roms, depth + 1);
        else
            added += add_app_folder(emulator, app_index, child, inner, roms);
    }
    return added;
}

// PS5-ECAM's games: the list it keeps (read_ecam_library), then whatever its
// sides' folders (ps5cemu.json) hold that it has not listed yet.
// ProsperoEden's games: the Switch folder its settings name
// (config/prosperoeden.json, "game_files"), and its own roms folder.
void add_eden_games(Emulator &emulator, std::size_t index, const std::string &data,
                    std::vector<Title> *roms)
{
    std::vector<std::string> folders = {data + "/roms"};
    std::string text;
    json::Value root;
    const bool eglantine = emulator.apps[index].key == "eglantineps5";
    const char *config = eglantine ? "/config/eglantineps5.json" : "/config/prosperoeden.json";
    if (save::read_file(data + config, &text, kMaxInfo) && json::parse(text, &root) &&
        root.is_object())
    {
        std::string files = root["game_files"].string_or("");
        while (files.size() > 1 && files.back() == '/')
            files.pop_back();
        if (!files.empty() && files != data && files != folders.front())
        {
            const std::string games = files + "/roms";
            folders.insert(folders.begin(), eglantine && is_folder(games) ? games : files);
        }
    }
    for (const std::string &folder : folders)
    {
        if (!is_folder(folder))
            continue;
        std::vector<std::string> &own = emulator.apps[index].folders;
        if (std::find(own.begin(), own.end(), folder) == own.end())
            own.push_back(folder);
        add_app_tree(emulator, index, folder, eglantine ? "" : kSwitch, roms);
    }
}

void add_ecam_games(Emulator &emulator, std::size_t index, const std::string &data,
                    std::vector<Title> *roms)
{
    std::string text;
    if (save::read_file(data + "/library.json", &text, kMaxPlaylist))
        read_ecam_library(emulator, text, data, roms);
    json::Value root;
    if (!save::read_file(data + "/ps5cemu.json", &text, kMaxInfo) || !json::parse(text, &root) ||
        !root.is_object())
        return;
    // The Wii U's folder is at the top; each other side has an object.
    const std::pair<std::string, const char *> folders[] = {
        {root["gamesFolder"].string_or(""), kWiiU},
        {root["n3ds"]["gamesFolder"].string_or(""), k3ds},
        {root["nds"]["gamesFolder"].string_or(""), kDs},
        {root["switch"]["gamesFolder"].string_or(""), kSwitch},
    };
    for (const auto &[folder, system] : folders)
    {
        const auto &systems = emulator.apps[index].systems;
        if (std::find(systems.begin(), systems.end(), system) == systems.end() ||
            folder.empty() || !is_folder(folder))
            continue;
        std::vector<std::string> &own = emulator.apps[index].folders;
        if (std::find(own.begin(), own.end(), folder) == own.end())
            own.push_back(folder);
        add_app_tree(emulator, index, folder, system, roms);
    }
}

} // namespace

std::span<const KnownEmulator> known_emulators()
{
    return kKnownEmulators;
}

bool supports_emulator_scan(std::string_view key)
{
    // Folder discovery is independent of the emulator's launch interface.
    return starts_games(key) || key == "psp5" || key == "ps5sx3" || key == "trinity360" ||
           key == "porpoise2" || key == "ecam2" || key == "vita3k" || key == "supermodel" ||
           key == "fceuxs5" || key == "capymobile" || key == "furry5zx" || key == "ruffle" ||
           key == "arcadeps5" || key == "gbcx" || key == "gbax" || key == "stella" ||
           key == "ymirstation" || key == "psgopher" || key == "fbneo" || key == "beetlepce" ||
           key == "snes9x";
}

namespace
{

bool valid_psp_disc_id(std::string_view id)
{
    return is_title_id(id);
}

std::string psp_cheat_path(const std::string &root, const std::string &id)
{
    return root + "/memstick/PSP/Cheats/" + id + ".ini";
}

bool read_psp_cheat_preferences(const std::string &root, const std::string &id, std::string *text)
{
    if (root.empty() || root.front() != '/' || !valid_psp_disc_id(id))
        return false;
    std::string cheats;
    if (!save::read_file(psp_cheat_path(root, id), &cheats, 256u << 10))
        return false;
    const auto lines = split(cheats, '\n', false);
    if (std::none_of(lines.begin(), lines.end(),
                     [](const std::string &line) { return line.rfind("_L ", 0) == 0; }))
        return false;
    return save::read_file(root + "/config/psp5.txt", text, 64u << 10);
}

constexpr long long kIsoSector = 2048;

using IsoReader = std::function<bool(long long, std::size_t, std::string *)>;

bool read_iso_entry(const IsoReader &read, std::string_view entry, std::string *out,
                    std::size_t limit = 64u << 10)
{
    if (entry.size() < 34 || (entry[25] & 0x80) != 0)
        return false;
    const auto size = little32(entry, 10);
    return size > 0 && size <= limit &&
           read(static_cast<long long>(little32(entry, 2)) * kIsoSector, size, out);
}

std::string_view find_iso_entry(std::string_view dir, std::string_view name, bool directory)
{
    for (std::size_t at = 0; at < dir.size();)
    {
        const unsigned length = static_cast<unsigned char>(dir[at]);
        if (length == 0)
        {
            at = ((at / kIsoSector) + 1) * kIsoSector;
            continue;
        }
        if (length < 34 || length > dir.size() - at)
            break;
        const auto entry = dir.substr(at, length);
        at += length;
        const unsigned name_size = static_cast<unsigned char>(entry[32]);
        if (name_size > entry.size() - 33 || ((entry[25] & 2) != 0) != directory)
            continue;
        const auto filename = entry.substr(33, name_size);
        if (filename.substr(0, filename.find(';')) == name)
            return entry;
    }
    return {};
}

bool read_iso_root(const IsoReader &read, std::string *root)
{
    std::string volume;
    return read(16 * kIsoSector, kIsoSector, &volume) &&
           volume.substr(0, 7) == std::string_view("\x01"
                                                   "CD001"
                                                   "\x01",
                                                   7) &&
           read_iso_entry(read, std::string_view(volume).substr(156, 34), root);
}

std::string ps1_disc_id(const std::string &path)
{
    const auto ext = extension_of(path);
    if (ext == "m3u")
    {
        std::string playlist;
        if (!save::read_file(path, &playlist, 64u << 10))
            return {};
        if (playlist.starts_with("\xef\xbb\xbf"))
            playlist.erase(0, 3);
        for (const auto &entry : split(playlist, '\n', false))
        {
            const auto disc = trim(entry);
            if (disc.empty() || disc.front() == '#')
                continue;
            const auto format = extension_of(disc);
            if ((format != "cue" && format != "iso" && format != "img" && format != "bin") ||
                disc.front() == '/' || disc.find(':') != std::string::npos ||
                disc.find('\\') != std::string::npos)
                return {};
            const auto parts = split(disc, '/', false);
            if (std::find(parts.begin(), parts.end(), "..") != parts.end())
                return {};
            // The playlist identifies the game by its first disc, as the emulator does.
            return ps1_disc_id(path.substr(0, path.rfind('/') + 1) + disc);
        }
        return {};
    }
    std::string image = path;
    long long track_start = 0;
    if (ext == "cue")
    {
        std::string cue;
        if (!save::read_file(path, &cue, 64u << 10))
            return {};
        std::string track_file;
        bool data_track = false;
        for (const auto &item : split(cue, '\n', false))
        {
            const std::string line = trim(item);
            const std::string folded = lower(line);
            if (folded.starts_with("file "))
            {
                const auto first = line.find('"');
                const auto last = line.rfind('"');
                track_file = first < last ? line.substr(first + 1, last - first - 1) : "";
            }
            else if (folded.starts_with("track "))
                data_track = folded.find("mode1/") != std::string::npos ||
                             folded.find("mode2/") != std::string::npos;
            else if (data_track && folded.starts_with("index 01 "))
            {
                int minute = 0, second = 0, frame = 0;
                if (track_file.empty() || track_file.front() == '/' ||
                    track_file.find("..") != std::string::npos ||
                    track_file.find('\\') != std::string::npos ||
                    std::sscanf(line.c_str() + 9, "%2d:%2d:%2d", &minute, &second, &frame) != 3 ||
                    minute < 0 || second < 0 || second >= 60 || frame < 0 || frame >= 75)
                    return {};
                image = path.substr(0, path.rfind('/') + 1) + track_file;
                track_start = (minute * 60 + second) * 75 + frame;
                break;
            }
        }
        if (image == path)
            return {};
    }
    else if (ext != "iso" && ext != "img" && ext != "bin")
        return {};

    std::unique_ptr<std::FILE, decltype(&std::fclose)> file(std::fopen(image.c_str(), "rb"),
                                                            &std::fclose);
    if (!file)
        return {};
    for (const auto &[stride, payload] : {std::pair{2048, 0}, std::pair{2352, 16},
                                          std::pair{2352, 24}, std::pair{2448, 24}})
    {
        const IsoReader read = [&](long long offset, std::size_t bytes, std::string *out)
        {
            out->clear();
            while (bytes != 0)
            {
                const auto sector = offset / kIsoSector;
                const auto within = offset % kIsoSector;
                const auto take = std::min(bytes, static_cast<std::size_t>(kIsoSector - within));
                std::string chunk;
                if (!read_at(file.get(), (track_start + sector) * stride + payload + within,
                             take, &chunk))
                    return false;
                out->append(chunk);
                offset += take;
                bytes -= take;
            }
            return true;
        };
        std::string root, config;
        if (!read_iso_root(read, &root) ||
            !read_iso_entry(read, find_iso_entry(root, "SYSTEM.CNF", false), &config))
            continue;
        for (const auto &line : split(config, '\n', false))
        {
            const auto equals = line.find('=');
            if (equals == std::string::npos || lower(trim(line.substr(0, equals))) != "boot")
                continue;
            const auto boot = trim(line.substr(equals + 1));
            const auto colon = boot.find(':');
            if (colon == std::string::npos || lower(boot.substr(0, colon)) != "cdrom")
                continue;
            const auto start = boot.find_first_not_of("/\\", colon + 1);
            if (start == std::string::npos)
                continue;
            auto executable = boot.substr(start, boot.find(';', start) - start);
            if (executable.size() != 11 || executable[4] != '_' || executable[8] != '.')
                continue;
            auto serial = executable.substr(0, 4) + executable.substr(5, 3) + executable.substr(9);
            for (char &letter : serial)
                letter = static_cast<char>(std::toupper(static_cast<unsigned char>(letter)));
            if (is_title_id(serial))
                return serial;
        }
    }
    return {};
}

std::string psp_sfo_disc_id(std::string_view sfo)
{
    if (sfo.size() < 20 || sfo.substr(0, 4) != std::string_view("\0PSF", 4))
        return {};
    const auto keys = little32(sfo, 8);
    const auto data = little32(sfo, 12);
    const auto count = little32(sfo, 16);
    if (count > 256 || 20u + count * 16u > sfo.size() || keys > sfo.size() || data > sfo.size())
        return {};
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const auto at = 20u + i * 16u;
        const auto key = static_cast<std::size_t>(keys) + (little32(sfo, at) & 0xffffu);
        const auto field = sfo.substr(std::min(key, sfo.size()));
        if (field.substr(0, field.find('\0')) != "DISC_ID" || (little32(sfo, at) >> 16) != 0x0204)
            continue;
        const auto length = little32(sfo, at + 4);
        const std::size_t offset = static_cast<std::size_t>(data) + little32(sfo, at + 12);
        if (offset > sfo.size() || length > sfo.size() - offset)
            return {};
        const auto value = sfo.substr(offset, length);
        std::string id(value.substr(0, value.find('\0')));
        if (id.size() == 10 && id[4] == '-')
            id.erase(4, 1);
        if (valid_psp_disc_id(id))
            return id;
    }
    return {};
}

std::string psp_iso_disc_id(const IsoReader &read)
{
    std::string root, game, sfo;
    if (!read_iso_root(read, &root))
        return {};
    if (read_iso_entry(read, find_iso_entry(root, "PSP_GAME", true), &game) &&
        read_iso_entry(read, find_iso_entry(game, "PARAM.SFO", false), &sfo))
    {
        if (auto id = psp_sfo_disc_id(sfo); !id.empty())
            return id;
    }
    // UMDs can also identify themselves in the root's UMD_DATA.BIN record.
    if (!read_iso_entry(read, find_iso_entry(root, "UMD_DATA.BIN", false), &sfo))
        return {};
    const auto separator = sfo.find('|');
    if (separator == std::string::npos || separator > 10)
        return {};
    auto id = sfo.substr(0, separator);
    if (id.size() == 10 && id[4] == '-')
        id.erase(4, 1);
    return valid_psp_disc_id(id) ? id : std::string{};
}

IsoReader psp_cso_reader(std::FILE *in)
{
    std::string header;
    if (!read_at(in, 0, 24, &header) || !header.starts_with("CISO") ||
        static_cast<unsigned char>(header[20]) > 1)
        return {};
    const auto frame = little32(header, 16);
    const auto shift = static_cast<unsigned char>(header[21]);
    const auto bytes =
        std::uint64_t(little32(header, 8)) | (std::uint64_t(little32(header, 12)) << 32);
    if (frame < kIsoSector || frame > (128u << 10) || (frame & (frame - 1)) != 0 || shift > 16 ||
        bytes < 17 * kIsoSector || bytes > (8ull << 30))
        return {};
    const auto frames = (bytes + frame - 1) / frame;
    const auto table_end = 24 + (frames + 1) * 4;
    return
        [in, frame, shift, bytes, table_end](long long offset, std::size_t count, std::string *out)
    {
        if (offset < 0 || std::uint64_t(offset) > bytes || count > bytes - offset)
            return false;
        out->clear();
        out->reserve(count);
        std::string index, block, decoded(frame, '\0');
        std::uint64_t position = offset;
        while (count > 0)
        {
            const auto number = position / frame;
            const auto within = position % frame;
            const auto take = std::min<std::size_t>(count, frame - within);
            if (!read_at(in, 24 + number * 4, 8, &index))
                return false;
            const auto first = little32(index, 0);
            const auto begin = std::uint64_t(first & 0x7fffffffu) << shift;
            const auto end = std::uint64_t(little32(index, 4) & 0x7fffffffu) << shift;
            if (begin < table_end || end <= begin || end > LLONG_MAX)
                return false;
            if ((first & 0x80000000u) != 0)
            {
                if (end - begin < within + take || !read_at(in, begin + within, take, &block))
                    return false;
                out->append(block);
            }
            else
            {
                const auto packed = end - begin;
                if (packed > frame + (1ull << shift) + 1024 ||
                    !read_at(in, begin, static_cast<std::size_t>(packed), &block))
                    return false;
                const int written =
                    stbi_zlib_decode_noheader_buffer(decoded.data(), static_cast<int>(frame),
                                                     block.data(), static_cast<int>(block.size()));
                if (written < 0 || std::uint64_t(written) < within + take)
                    return false;
                out->append(decoded, within, take);
            }
            position += take;
            count -= take;
        }
        return true;
    };
}

// Some ports can open CHDs without exposing their block decoder to Limitless.
// An explicitly supplied ID in the filename is used only when media metadata
// is unavailable and the filename contains one unambiguous PSP title ID.
std::string psp_named_id(const std::string &path)
{
    const auto name = path.substr(path.rfind('/') + 1);
    std::string selected;
    for (std::size_t at = 0; (at = name.find('[', at)) != std::string::npos; ++at)
    {
        const auto close = name.find(']', at + 1);
        if (close == std::string::npos)
            break;
        auto id = name.substr(at + 1, close - at - 1);
        if (id.size() == 10 && id[4] == '-')
            id.erase(4, 1);
        for (char &ch : id)
            ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        if (!valid_psp_disc_id(id) || (id.front() != 'U' && id.front() != 'N'))
            continue;
        if (!selected.empty() && selected != id)
            return {};
        selected = std::move(id);
    }
    return selected;
}

} // namespace

static Ps2DiscIdentity ps2_identity_from_iso_reader(const IsoReader &read)
{
    std::string root, config;
    if (!read_iso_root(read, &root) ||
        !read_iso_entry(read, find_iso_entry(root, "SYSTEM.CNF", false), &config))
        return {};
    for (const auto &line : split(config, '\n', false))
    {
        const auto eq = line.find('=');
        if (eq == std::string::npos || lower(trim(line.substr(0, eq))) != "boot2")
            continue;
        const auto boot = trim(line.substr(eq + 1));
        const auto delim = boot.find(':');
        if (delim == std::string::npos || lower(boot.substr(0, delim)) != "cdrom0")
            return {};
        const auto start = boot.find_first_not_of("/\\", delim + 1);
        if (start == std::string::npos)
            return {};
        const auto name = boot.substr(start, boot.find(';', start) - start);
        if (name.size() != 11 || name[4] != '_' || name[8] != '.')
            return {};
        const auto serial = name.substr(0, 4) + name.substr(5, 3) + name.substr(9);
        if (!is_title_id(serial))
            return {};
        std::string executable;
        if (!read_iso_entry(read, find_iso_entry(root, name, false), &executable, 16u << 20) ||
            !executable.starts_with("\x7f"
                                    "ELF"))
            return {};
        std::uint32_t crc = 0;
        for (std::size_t i = 0; i + 4 <= executable.size(); i += 4)
            crc ^= little32(executable, i);
        if (crc == 0)
            return {};
        char hex[9];
        std::snprintf(hex, sizeof(hex), "%08X", crc);
        return {serial.substr(0, 4) + "-" + serial.substr(4), hex};
    }
    return {};
}

Ps2DiscIdentity ps2_iso_identity(const std::string &game)
{
    const auto ext = extension_of(game);
    if (ext != "iso" && ext != "bin" && ext != "img")
        return {};
    std::unique_ptr<std::FILE, decltype(&std::fclose)> in(std::fopen(game.c_str(), "rb"),
                                                          &std::fclose);
    if (!in)
        return {};
    // In raw CD images the ISO payload starts after a sector header. Verify
    // the primary volume descriptor before interpreting any directory entries.
    int stride = 2048, payload = 0;
    std::string descriptor;
    const auto is_iso = [&](int sector_bytes, int header)
    {
        return read_at(in.get(), 16LL * sector_bytes + header, 7, &descriptor) &&
               descriptor == std::string_view("\x01" "CD001" "\x01", 7);
    };
    if (!is_iso(stride, payload))
    {
        stride = 2352;
        if (is_iso(stride, 16))
            payload = 16;
        else if (is_iso(stride, 24))
            payload = 24;
        else
            return {};
    }
    const IsoReader read = [&](long long offset, std::size_t count, std::string *out)
    {
        if (stride == 2048)
            return read_at(in.get(), offset, count, out);
        out->clear();
        out->reserve(count);
        std::string piece;
        while (count > 0)
        {
            const auto in_sector = offset % kIsoSector;
            const auto take = std::min(count, static_cast<std::size_t>(kIsoSector - in_sector));
            const auto physical = offset / kIsoSector * stride + payload + in_sector;
            if (!read_at(in.get(), physical, take, &piece))
                return false;
            out->append(piece);
            offset += static_cast<long long>(take);
            count -= take;
        }
        return true;
    };
    return ps2_identity_from_iso_reader(read);
}

#ifdef HUI_PS2_CHD
template <typename Inspect, typename Valid>
static auto inspect_chd_iso(const std::string &game, Inspect inspect, Valid valid)
    -> decltype(inspect(IsoReader{}))
{
    chd_header header = {};
    if (chd_read_header(game.c_str(), &header) != CHDERR_NONE ||
        header.version != 5 || header.hunkbytes == 0 || header.hunkbytes > (1u << 20) ||
        header.totalhunks == 0 || header.totalhunks > 4'500'000 ||
        header.logicalbytes > (10ull << 30) ||
        (header.unitbytes != 2048 && header.unitbytes != 2352 && header.unitbytes != 2448) ||
        header.hunkbytes % header.unitbytes != 0 ||
        std::any_of(std::begin(header.parentsha1), std::end(header.parentsha1),
                    [](auto byte) { return byte != 0; }))
        return {};

    chd_file *file = nullptr;
    if (chd_open(game.c_str(), CHD_OPEN_READ, nullptr, &file) != CHDERR_NONE)
        return {};
    std::unique_ptr<chd_file, decltype(&chd_close)> image(file, chd_close);
    std::vector<char> hunk(header.hunkbytes);
    uint32_t cached = header.totalhunks;
    unsigned payload = 0;
    const IsoReader read = [&](long long offset, std::size_t count, std::string *out)
    {
        out->clear();
        while (count > 0)
        {
            const auto within = static_cast<unsigned>(offset % kIsoSector);
            const auto physical = static_cast<uint64_t>(offset / kIsoSector) * header.unitbytes +
                                  payload + within;
            const auto take = std::min(count, static_cast<std::size_t>(kIsoSector - within));
            if (physical > header.logicalbytes || take > header.logicalbytes - physical)
                return false;
            const auto index = static_cast<uint32_t>(physical / header.hunkbytes);
            if (index != cached)
            {
                if (chd_read(image.get(), index, hunk.data()) != CHDERR_NONE)
                    return false;
                cached = index;
            }
            out->append(hunk.data() + physical % header.hunkbytes, take);
            offset += static_cast<long long>(take);
            count -= take;
        }
        return true;
    };
    if (header.unitbytes == 2048)
        return inspect(read);
    for (const unsigned header_bytes : {16u, 24u, 0u})
    {
        payload = header_bytes;
        auto identity = inspect(read);
        if (valid(identity))
            return identity;
    }
    return {};
}
#endif

Ps2DiscIdentity ps2_disc_identity(const std::string &game)
{
#ifdef HUI_PS2_CHD
    if (extension_of(game) == "chd")
        return inspect_chd_iso(game, ps2_identity_from_iso_reader,
                               [](const Ps2DiscIdentity &identity) { return !identity.crc.empty(); });
#endif
    return ps2_iso_identity(game);
}

std::string psp5_disc_id(const std::string &game)
{
    const std::string extension = extension_of(game);
    if (!psp_takes(extension))
        return {};
    std::string id;
    if (extension == "chd")
    {
        struct stat info = {};
        if (game.find_first_of("\r\n") == std::string::npos &&
            ::stat(game.c_str(), &info) == 0 && S_ISREG(info.st_mode))
        {
            std::uint64_t key = 1469598103934665603ull;
            for (const unsigned char byte : game)
                key = (key ^ byte) * 1099511628211ull;
            const std::string file = "/app0/psp5/cache/disc-" + std::to_string(key) + ".txt";
            const std::string match = std::to_string(info.st_size) + "\n" +
                                      std::to_string(info.st_mtime) + "\n" + game + "\n";
            std::string cached;
            if (save::read_file(file, &cached, 8u << 10) && cached.starts_with(match) &&
                cached.size() == match.size() + 10 && cached.back() == '\n')
            {
                const auto id = cached.substr(match.size(), 9);
                if (valid_psp_disc_id(id))
                    return id;
            }
        }
#ifdef HUI_PS2_CHD
        id = inspect_chd_iso(game, psp_iso_disc_id,
                             [](const std::string &result) { return !result.empty(); });
#endif
    }
    else
    {
        std::FILE *in = std::fopen(game.c_str(), "rb");
        if (in == nullptr)
            return psp_named_id(game);
        std::string header;
        if (extension == "iso")
            id = psp_iso_disc_id([in](long long offset, std::size_t count, std::string *out)
                                 { return read_at(in, offset, count, out); });
        else if (extension == "cso")
        {
            if (const auto read = psp_cso_reader(in))
                id = psp_iso_disc_id(read);
        }
        else if (read_at(in, 0, 40, &header) && header.substr(0, 4) == std::string_view("\0PBP", 4))
        {
            const auto begin = little32(header, 8);
            const auto end = little32(header, 12);
            std::string sfo;
            if (begin >= 40 && end > begin && end - begin <= 64u << 10 &&
                read_at(in, begin, end - begin, &sfo))
                id = psp_sfo_disc_id(sfo);
        }
        std::fclose(in);
    }
    return id.empty() ? psp_named_id(game) : id;
}

std::string psp5_cheat_disc_id(const std::string &game, const std::string &app_root)
{
    const auto id = psp5_disc_id(game);
    std::string config;
    return read_psp_cheat_preferences(app_root, id, &config) ? id : std::string();
}

namespace
{
constexpr std::array<std::string_view, 4> kPsp5Keys = {
    "replacetextures=", "savenewtextures=", "usbpads=", "framegen="};
} // namespace

Psp5Options psp5_options(const std::string &root)
{
    Psp5Options options;
    std::string text;
    if (!save::read_file(root + "/config/psp5.txt", &text, 64u << 10))
        return options;
    for (const std::string &line : split(text, '\n', false))
    {
        for (std::size_t i = 0; i < kPsp5Keys.size(); ++i)
        {
            if (!line.starts_with(kPsp5Keys[i]))
                continue;
            std::string_view value(line);
            value.remove_prefix(kPsp5Keys[i].size());
            value = value.substr(0, value.find_first_of(" \t\r"));
            if (value == "0" || value == "1")
                options[i] = value == "1";
        }
    }
    return options;
}

bool write_psp5_options(const std::string &root, const Psp5Options &options)
{
    const std::string path = root + "/config/psp5.txt";
    std::string text;
    if (!save::read_file(path, &text, 64u << 10))
        return false;
    for (std::size_t start = 0; start < text.size();)
    {
        std::size_t end = text.find('\n', start);
        if (end == std::string::npos)
            end = text.size();
        const std::string_view line = std::string_view(text).substr(start, end - start);
        for (std::size_t i = 0; i < kPsp5Keys.size(); ++i)
        {
            const std::string_view key = kPsp5Keys[i];
            if (!options[i].has_value() || !line.starts_with(key))
                continue;
            const std::size_t value = start + key.size();
            if (value < end && (text[value] == '0' || text[value] == '1') &&
                (value + 1 == end ||
                 std::string_view(" \t\r").find(text[value + 1]) != std::string_view::npos))
                text[value] = *options[i] ? '1' : '0';
            break;
        }
        start = end + 1;
    }
    return save::write_atomic(path, text).empty();
}

bool psp5_cheats_enabled(const std::string &app_root, const std::string &disc_id)
{
    std::string text;
    if (!read_psp_cheat_preferences(app_root, disc_id, &text))
        return false;
    const std::string flag = "cheats=" + disc_id;
    const auto lines = split(text, '\n', false);
    return std::find(lines.begin(), lines.end(), flag) != lines.end();
}

bool set_psp5_cheats(const std::string &app_root, const std::string &disc_id, bool enabled)
{
    std::string text;
    if (!read_psp_cheat_preferences(app_root, disc_id, &text))
        return false;
    const std::string flag = "cheats=" + disc_id;
    std::string revised;
    for (std::size_t start = 0; start < text.size();)
    {
        const auto newline = text.find('\n', start);
        const auto end = newline == std::string::npos ? text.size() : newline + 1;
        const std::string_view line = std::string_view(text).substr(start, end - start);
        if (trim(line) != flag)
            revised += line;
        start = end;
    }
    if (enabled)
    {
        if (!revised.empty() && revised.back() != '\n')
            revised += '\n';
        revised += flag + "\n";
    }
    // Replacing another app's settings must leave its original in place
    // if its filesystem or sandbox refuses the rename.
    const std::string path = app_root + "/config/psp5.txt";
    const std::string staged = path + ".orion";
    if (!save::write_atomic(staged, revised).empty())
        return false;
    if (std::rename(staged.c_str(), path.c_str()) == 0)
        return true;
    std::remove(staged.c_str());
    return false;
}

std::string emulator_key(const Title &title)
{
    // A folder app, or one installed as a package (RecompStore and the like
    // install them so): only RetroArch needs its folder (its cores).
    if (title.source != Source::folder && title.source != Source::installed)
        return "";
    // The title IDs they ship with, for a tile renamed or a build named
    // otherwise: ProsperoEden's two (the original and its Switch UI, one data
    // folder between them) and the others as their releases have them.
    static constexpr std::pair<std::string_view, const char *> kShippedIds[] = {
        {"PPSA99008", "eden"},           {"PPSA99186", "eden"},
        {"PPSA99764", "porpoise"},       {"PPSA99203", "ps5sx2"},
        {"PPSA99248", "psswanstation"},  {"PPSA99360", "ecam"},
        {"PPSA50011", "ps5x360"},        {"PPSA97358", "xpsemu"},
        {"PPSA83600", "trinity360"},     {"PPSA99131", "psp5"},
        {"PPSA98510", "swanstationps5"}, {"PPSA99303", "ps5sx3"},
        {"PPSA99921", "genesisplusgx"},  {"PPSA98645", "megastation"},
        {"PPSA98515", "eglantineps5"},   {"PPSA99765", "porpoise2"},
        {"PPSA99361", "ecam2"},          {"PPSA99247", "psflycast"}};
    for (const auto &[id, key] : kShippedIds)
    {
        if (title.id == id)
            return key;
    }
    if (is_retroarch(title))
        return "retroarch";
    const std::string name = lower(title.name);
    if (name.find("porpoise") != std::string::npos || name.find("dolphin") != std::string::npos ||
        is_folder(title.path + "/porpoise"))
        return "porpoise";
    if (name.find("ps5sx2") != std::string::npos || name.find("pcsx2") != std::string::npos)
        return "ps5sx2";
    if (name.find("ecam") != std::string::npos || name.find("ps5cemu") != std::string::npos)
        return "ecam";
    if (name.find("swanstationps5") != std::string::npos)
        return "swanstationps5";
    if (name.find("swanstation") != std::string::npos)
        return "psswanstation";
    if (name.find("prosperoeden") != std::string::npos)
        return "eden";
    if (name.find("ps5x360") != std::string::npos || name.find("xenia") != std::string::npos)
        return "ps5x360";
    return "";
}

bool read_nintendo_disc(std::string_view head, Disc *disc)
{
    *disc = Disc();
    // WIA and RVZ: the disc's type at 0x48 (1 GameCube, 2 Wii), a copy of its
    // header at 0x58.
    if (head.size() >= 0x58 && (head.substr(0, 4) == std::string_view("WIA\x01", 4) ||
                                head.substr(0, 4) == std::string_view("RVZ\x01", 4)))
    {
        if (disc_header(head, 0x58, disc))
            return true;
        const std::uint32_t type = big32(head, 0x48);
        if (type != 1 && type != 2)
            return false;
        disc->system = type == 1 ? kGameCube : kWii;
        return true;
    }
    // GCZ: a magic word, then the kind (0 GameCube, 1 Wii), little-endian.
    if (head.size() >= 8 && big32(head, 0) == 0x01C00BB1u)
    {
        disc->system = head[4] == 1 ? kWii : kGameCube;
        return true;
    }
    // WBFS keeps Wii discs only, its header a sector in.
    if (head.substr(0, 4) == "WBFS")
    {
        if (!disc_header(head, 0x200, disc))
            disc->system = kWii;
        return true;
    }
    // CISO: blocks of a disc, its header 32 KiB in; nearly always GameCube.
    if (head.substr(0, 4) == "CISO")
    {
        disc->system = kGameCube;
        return true;
    }
    return disc_header(head, 0, disc);
}

std::string porpoise_arguments(const std::string &title_id, const std::string &disc,
                               bool exit_after_game)
{
    // Its own tiles pass the title ID first, as a program's name.
    return title_id + "\n--rom\n" + disc + "\n" + (exit_after_game ? "--exit-after-game\n" : "");
}

ThreeDsImage inspect_3ds_image(const std::string &path)
{
    const int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK);
    if (fd < 0)
        return {};
    std::array<unsigned char, 0x200> header{};
    const auto read = [&](off_t offset)
    {
        return ::pread(fd, header.data(), header.size(), offset) ==
               static_cast<ssize_t>(header.size());
    };
    const auto magic = [&](std::string_view tag)
    { return std::equal(tag.begin(), tag.end(), header.begin() + 0x100); };
    struct stat info
    {
    };
    bool valid = ::fstat(fd, &info) == 0 && S_ISREG(info.st_mode) && read(0);
    if (valid && magic("NCSD"))
    {
        const std::uint64_t sector = static_cast<std::uint32_t>(header[0x120]) |
                                     (static_cast<std::uint32_t>(header[0x121]) << 8) |
                                     (static_cast<std::uint32_t>(header[0x122]) << 16) |
                                     (static_cast<std::uint32_t>(header[0x123]) << 24);
        valid = sector != 0 && read(static_cast<off_t>(sector * header.size()));
    }
    ::close(fd);
    if (!valid || !magic("NCCH"))
        return {};
    std::uint64_t program = 0;
    for (int i = 0; i < 8; ++i)
        program |= static_cast<std::uint64_t>(header[0x118 + i]) << (8 * i);
    char id[17] = {};
    if (program != 0)
        std::snprintf(id, sizeof(id), "%016llx", static_cast<unsigned long long>(program));
    return {id, (header[0x18f] & 4) == 0};
}

std::string game_arguments(const std::string &game)
{
    return game + "\n";
}

std::string xex_title_id(std::string_view head)
{
    if (head.size() < 24 || head.substr(0, 4) != "XEX2")
        return "";
    // Optional headers after the fixed ones: a key and a value each; the
    // execution info's value is where it is (media ID, version, base
    // version, title ID, ...).
    const std::uint32_t count = big32(head, 20);
    for (std::uint32_t i = 0; i < count && i < 256; ++i)
    {
        const std::size_t at = 24 + static_cast<std::size_t>(i) * 8;
        if (at + 8 > head.size())
            break;
        if (big32(head, at) != 0x00040006u)
            continue;
        const std::uint32_t id = big32(head, static_cast<std::size_t>(big32(head, at + 4)) + 12);
        if (id == 0)
            return "";
        char text[9];
        std::snprintf(text, sizeof(text), "%08X", static_cast<unsigned>(id));
        return text;
    }
    return "";
}

bool stfs_package(std::string_view head, std::string *title_id, std::string *name)
{
    if (head.size() < kStfsHead ||
        (head.substr(0, 4) != "LIVE" && head.substr(0, 4) != "PIRS" && head.substr(0, 4) != "CON "))
        return false;
    // Its metadata, as Free60 documents it: the content type at 0x344
    // (0x7000 Games on Demand, 0xD0000 Arcade), the title ID at 0x360, the
    // display name at 0x411 (English first of its languages) and the title's
    // name at 0x1691, both 0x80 bytes of UTF-16 big-endian.
    const std::uint32_t type = big32(head, 0x344);
    if (type != 0x7000u && type != 0xD0000u)
        return false;
    char id[9];
    std::snprintf(id, sizeof(id), "%08X", static_cast<unsigned>(big32(head, 0x360)));
    *title_id = id;
    const auto text_at = [&](std::size_t at)
    {
        std::string out;
        for (std::size_t i = at; i + 1 < at + 0x80; i += 2)
        {
            std::uint32_t c = (static_cast<unsigned char>(head[i]) << 8) |
                              static_cast<unsigned char>(head[i + 1]);
            if (c == 0)
                break;
            if (c >= 0xD800 && c <= 0xDFFF)
                c = '?'; // a surrogate pair: no game's name was seen to need one
            if (c < 0x80)
                out += static_cast<char>(c);
            else if (c < 0x800)
            {
                out += static_cast<char>(0xC0 | (c >> 6));
                out += static_cast<char>(0x80 | (c & 0x3F));
            }
            else
            {
                out += static_cast<char>(0xE0 | (c >> 12));
                out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (c & 0x3F));
            }
        }
        return out;
    };
    *name = text_at(0x411);
    if (name->empty())
        *name = text_at(0x1691);
    return true;
}

std::string xbox360_title_id(const std::string &path)
{
    if (extension_of(path).empty())
    {
        std::string head;
        std::string id;
        std::string name;
        std::FILE *in = std::fopen(path.c_str(), "rb");
        if (in == nullptr)
            return "";
        read_at(in, 0, kStfsHead, &head);
        std::fclose(in);
        return stfs_package(head, &id, &name) ? id : "";
    }
    if (extension_of(path) != "xex")
        return xex_title_id(xbox_disc_boot_header(path, "default.xex"));
    std::string head;
    std::FILE *in = std::fopen(path.c_str(), "rb");
    if (in == nullptr)
        return "";
    read_at(in, 0, kXexHead, &head);
    std::fclose(in);
    return xex_title_id(head);
}

// Eglantine's NUP container stores its base program ID in a hashed table
// of contents. Reading the table avoids opening or decoding the game itself.
static std::string nup_base_title_id(const std::string &path, const struct stat &info)
{
    constexpr std::size_t super_size = 0x80, toc_header = 0x30, package_size = 0x40;
    const auto u64 = [](std::string_view bytes, std::size_t offset)
    {
        return std::uint64_t(little32(bytes, offset)) |
               (std::uint64_t(little32(bytes, offset + 4)) << 32);
    };
    std::unique_ptr<std::FILE, decltype(&std::fclose)> in(std::fopen(path.c_str(), "rb"), &std::fclose);
    std::string header, toc;
    if (!in || !read_at(in.get(), 0, super_size, &header) ||
        !header.starts_with("NUP\x01") || (little32(header, 4) & 0xffff) < super_size ||
        little32(header, 76) != 0)
        return {};
    const auto offset = u64(header, 8);
    const auto size = u64(header, 16);
    const auto blob = u64(header, 56);
    const auto file_size = u64(header, 64);
    const auto count = little32(header, 72);
    if (file_size != static_cast<std::uint64_t>(info.st_size) || offset < super_size ||
        blob > file_size || blob % 16 || offset > blob || size > blob - offset ||
        size > (16u << 20) || size < toc_header || count == 0 ||
        count > (size - toc_header) / package_size ||
        !read_at(in.get(), static_cast<long long>(offset), static_cast<std::size_t>(size), &toc) ||
        !toc.starts_with("TOC\x01") || little32(toc, 4) != count)
        return {};
    const char digits[] = "0123456789abcdef";
    std::string digest;
    for (const unsigned char byte : std::string_view(header).substr(24, 32))
    {
        digest += digits[byte >> 4];
        digest += digits[byte & 15];
    }
    if (sha256_hex(toc) != digest)
        return {};
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const auto entry = toc_header + package_size * i;
        if (toc[entry + 0x18] != 0)
            continue;
        char id[17];
        std::snprintf(id, sizeof(id), "%016llX",
                      static_cast<unsigned long long>(u64(toc, entry)));
        return id;
    }
    return {};
}

std::string eglantine_title_id(std::string_view path)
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
    std::string recorded;
    if (!valid(id) && path.find('/') != std::string_view::npos &&
        path.find_first_of("\r\n") == std::string_view::npos)
    {
        const std::string file(path);
        struct stat info = {};
        if (::stat(file.c_str(), &info) == 0 && S_ISREG(info.st_mode))
        {
            std::uint64_t key = 1469598103934665603ull;
            for (const unsigned char byte : path)
                key = (key ^ byte) * 1099511628211ull;
            const std::string prefix = std::to_string(info.st_size) + "\n" +
                                       std::to_string(info.st_mtime) + "\n" + file + "\n";
            const std::string cache = std::string(kEglantineData) + "/title-ids/" +
                                      std::to_string(key) + ".txt";
            if (save::read_file(cache, &recorded, 8u << 10) && recorded.starts_with(prefix) &&
                recorded.size() == prefix.size() + 17 && recorded.back() == '\n')
                id = std::string_view(recorded).substr(prefix.size(), 16);
            else if (extension_of(file) == "nup")
            {
                recorded = nup_base_title_id(file, info);
                id = recorded;
            }
        }
    }
    if (!valid(id))
        return {};
    std::string upper(id);
    for (char &ch : upper)
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    return upper;
}

std::string xbox_title_id(const std::string &path)
{
    const auto ext = extension_of(path);
    if (ext != "iso" && ext != "xiso")
        return {};
    const auto header = xbox_disc_boot_header(path, "default.xbe");
    if (header.size() < 0x11c || !header.starts_with("XBEH"))
        return {};
    const auto base = little32(header, 0x104);
    const auto header_size = little32(header, 0x108);
    const auto cert = little32(header, 0x118);
    if (cert < base)
        return {};
    const std::size_t offset = cert - base;
    const auto available = std::min<std::size_t>(header_size, header.size());
    if (offset < 0x11c || offset > available || available - offset < 12 ||
        little32(header, offset) < 12)
        return {};
    const auto title = little32(header, offset + 8);
    if (title == 0)
        return {};
    char id[9]{};
    std::snprintf(id, sizeof(id), "%08X", static_cast<unsigned>(title));
    return id;
}

std::unordered_map<std::string, std::string> ps5sx3_game_tiles(const Library &library)
{
    std::unordered_map<std::string, std::string> matches;
    const auto *app = library.emulator.app("ps5sx3");
    if (!app || app->root.empty())
        return matches;

    const std::string root = app->root + "/rpcs3";
    constexpr std::string_view root_prefix = "@root/games/";
    for (const Title &tile : library.titles)
    {
        if (!tile.homebrew || tile.is_rom() || tile.id == app->title_id ||
            !tile.id.starts_with("PPSA") || !is_title_id(tile.id) || tile.path.empty())
            continue;
        std::string descriptor, tile_root, param;
        if (!save::read_file(tile.path + "/ps5sx3-game-tile.txt", &descriptor, 4096) ||
            !save::read_file(tile.path + "/rpcs3-root.txt", &tile_root, 4096) ||
            trim(tile_root) != root ||
            !save::read_file(tile.path + "/sce_sys/param.json", &param, kMaxInfo))
            continue;
        json::Value metadata;
        if (!json::parse(param, &metadata) || metadata["titleId"].string_or("") != tile.id ||
            metadata["contentId"].string_or("") != "UP9000-" + tile.id + "_00-PS5SX3GAMETILE02")
            continue;

        const auto lines = split(descriptor, '\n', false);
        if (lines.empty() || trim(lines.front()) != "ps5sx3-game-tile 1")
            continue;
        std::unordered_map<std::string, std::string> fields;
        for (const auto &line : lines)
        {
            const auto equals = line.find('=');
            if (equals != std::string::npos)
                fields.try_emplace(line.substr(0, equals), trim(line.substr(equals + 1)));
        }
        const auto &path = fields["path"];
        const auto &serial = fields["title_id"];
        if (fields["tile"] != tile.id || fields["kind"] != "Game folder" || !is_title_id(serial) ||
            !path.starts_with(root_prefix))
            continue;
        const std::string folder = root + "/" + path.substr(sizeof("@root/") - 1);
        for (const Title &game : library.titles)
        {
            if (game.launcher != app->title_id || game.serial != serial ||
                game.system != "Sony - PlayStation 3" ||
                (game.path != folder + "/PS3_GAME/USRDIR/EBOOT.BIN" &&
                 game.path != folder + "/USRDIR/EBOOT.BIN"))
                continue;
            auto [entry, inserted] = matches.try_emplace(game.id, tile.id);
            if (!inserted && tile.id < entry->second)
                entry->second = tile.id;
        }
    }
    return matches;
}

std::string cover_id(const Title &game)
{
    if (!game.serial.empty() || game.system != kXbox360)
        return game.serial;
    return xbox360_title_id(game.path);
}

std::string art_stem(std::string_view rom)
{
    const std::size_t slash = rom.rfind('/');
    const std::string_view file = slash == std::string_view::npos ? rom : rom.substr(slash + 1);
    const std::size_t dot = file.rfind('.');
    const std::string_view stem =
        dot == std::string_view::npos || dot == 0 ? file : file.substr(0, dot);
    const std::string name = lower(file);
    if ((name != "title.tmd" && name != "default.xex" && name != "game.iso") ||
        slash == std::string_view::npos || slash == 0)
        return std::string(stem);
    const std::size_t before = rom.rfind('/', slash - 1);
    return std::string(before == std::string_view::npos
                           ? rom.substr(0, slash)
                           : rom.substr(before + 1, slash - before - 1));
}

std::string ps5sx2_launch_note(const std::string &game)
{
    return game + "\n";
}

std::vector<std::string> known_systems(const Emulator &emulator, std::string_view key)
{
    if (key == "snes9x")
        return {kSnes};
    if (key == "supermodel")
        return {k_supermodel};
    if (key == "fceuxs5")
        return {k_fceuxs5};
    if (key == "stella")
        return {kAtari2600};
    if (key == "arcadeps5")
        return {kMame};
    if (key == "gbax")
        return {kGba};
    if (key == "gbcx")
        return {kGb, kGbc};
    if (key == "ruffle")
        return {kFlash};
    if (key == "capymobile")
        return {kJava};
    if (key == "furry5zx")
        return {kSpectrum};
    if (key == "beetlepce")
        return {kPce};
    if (key == "fbneo")
        return {kNeoGeo, kNeoPocket};
    if (key == "psgopher")
        return {kN64};
    if (key == "ymirstation")
        return {kSaturn};
    if (key == "porpoise")
        return {kGameCube, kWii};
    if (key == "ps5sx2")
        return {kPs2};
    if (key == "ecam")
        return {kWiiU, k3ds, kDs, kSwitch};
    if (key == "psswanstation")
        return {kPs1};
    if (key == "eden")
        return {kSwitch};
    if (key == "ps5x360")
        return {kXbox360};
    if (key == "xpsemu")
        return {kXbox};
    if (key == "trinity360")
        return {kXbox360};
    if (key == "psp5")
        return {kPsp};
    if (key == "swanstationps5")
        return {kPs1};
    if (key == "ps5sx3")
        return {"Sony - PlayStation 3"};
    if (key == "porpoise2")
        return {kGameCube};
    if (key == "ecam2")
        return {k3ds};
    if (key == "psflycast")
        return {"Sega - Dreamcast"};
    if (key == "megastation")
        return {kGenesis, kSegaCd, k32x};
    if (key == "genesisplusgx")
        return {kGenesis, kSegaCd, "Sega - Master System - Mark III", "Sega - Game Gear",
                "Sega - SG-1000"};
    if (key == "eglantineps5")
        return {kSwitch, kSwitch2};
    return known_systems(emulator);
}

std::vector<std::string> distinct_folders(const std::vector<std::string> &folders)
{
    std::vector<std::string> kept;
    std::vector<std::pair<dev_t, ino_t>> seen;
    for (const std::string &folder : folders)
    {
        struct stat info = {};
        if (::stat(folder.c_str(), &info) != 0 || !S_ISDIR(info.st_mode))
            continue;
        const std::pair<dev_t, ino_t> identity{info.st_dev, info.st_ino};
        if (std::find(seen.begin(), seen.end(), identity) != seen.end())
            continue;
        seen.push_back(identity);
        kept.push_back(folder);
    }
    return kept;
}

std::unordered_map<std::string, std::string> eden_covers(const std::string &data)
{
    std::unordered_map<std::string, std::string> covers;
    const std::string folder = data + "/covers";
    for (const save::DirectoryEntry &entry : save::list_directory(folder))
    {
        if (entry.directory || extension_of(entry.name) != "name")
            continue;
        std::string title;
        const std::string stem = entry.name.substr(0, entry.name.size() - 5);
        struct stat info = {};
        const std::string picture = folder + "/" + stem + ".tga";
        if (save::read_file(folder + "/" + entry.name, &title, 1024) &&
            ::stat(picture.c_str(), &info) == 0)
            covers.emplace(art_key(title), picture);
    }
    return covers;
}

int read_ecam_library(Emulator &emulator, std::string_view text, const std::string &data_dir,
                      std::vector<Title> *roms)
{
    std::size_t index = emulator.apps.size();
    for (std::size_t i = 0; i < emulator.apps.size(); ++i)
    {
        if (emulator.apps[i].key == "ecam")
            index = i;
    }
    json::Value root;
    if (index == emulator.apps.size() || !json::parse(text, &root) || !root.is_object())
        return 0;
    const EmulatorApp &app = emulator.apps[index];
    // Where each game listed so far is, for the covers of games another
    // emulator listed first (RetroArch's DS games).
    constexpr std::size_t kNew = static_cast<std::size_t>(-1);
    std::unordered_map<std::string, std::size_t> listed;
    for (std::size_t i = 0; i < roms->size(); ++i)
        listed.emplace((*roms)[i].id, i);
    FolderIndex files;
    const auto cover_for = [&](const char *side, const json::Value &item)
    {
        const std::string covers = data_dir + "/covers";
        const std::string title_id = item["titleId"].string_or("");
        const std::string game_id = item["gameId"].string_or("");
        std::vector<std::string> candidates;
        // The box (GameTDB's, by the game's ID), then the game's own icon:
        // the DS side's in a folder of its own, the Wii U's at the top.
        if (!game_id.empty())
            candidates.push_back(covers + "/boxart/" + side + "/" + game_id + ".tga");
        if (!title_id.empty())
        {
            candidates.push_back(covers + "/" + side + "/" + title_id + ".tga");
            candidates.push_back(covers + "/" + title_id + ".tga");
        }
        for (const std::string &candidate : candidates)
        {
            if (files.has(candidate))
                return candidate;
        }
        return std::string();
    };
    std::vector<Title> found;
    for (const EcamSide &side : kEcamSides)
    {
        if (app.root == "/app0/playtendoh" &&
            std::find(app.systems.begin(), app.systems.end(), side.system) == app.systems.end())
            continue;
        for (const json::Value &item : root[side.side].elements())
        {
            std::string path = item["path"].string_or("");
            if (path.empty() || path.size() > 1024)
                continue;
            if (path.rfind("/app0/", 0) == 0)
                path = app.root + path.substr(5);
            const std::string id = rom_id(path);
            const auto known = listed.find(id);
            if (known != listed.end())
            {
                if (known->second != kNew && (*roms)[known->second].icon.empty())
                    (*roms)[known->second].icon = cover_for(side.side, item);
                continue;
            }
            listed.emplace(id, kNew);
            // As with RetroArch's lists: a game deleted since (its folder is
            // there, the file is not) is left out.
            struct stat info = {};
            if (files.folder_of(path) && !files.has(path) && ::stat(path.c_str(), &info) != 0)
                continue;
            Title rom;
            rom.rom = path;
            rom.id = id;
            rom.path = path;
            rom.system = side.system;
            const std::string name = item["name"].string_or("");
            rom.name = !name.empty() ? name : rom_display_name(path.substr(path.rfind('/') + 1));
            rom.icon = cover_for(side.side, item);
            rom.serial = item["gameId"].string_or("");
            rom.launcher = app.title_id;
            rom.category = Category::game;
            rom.platform = Platform::unknown;
            rom.source = Source::image;
            found.push_back(std::move(rom));
        }
    }
    const int added = place_games(emulator, found, roms);
    emulator.apps[index].games += added;
    return added;
}

int read_retroarch_playlist(Emulator &emulator, std::string_view text, const std::string &name,
                            std::vector<Title> *roms)
{
    EmulatorApp *app = nullptr;
    for (EmulatorApp &candidate : emulator.apps)
    {
        if (candidate.key == "retroarch")
            app = &candidate;
    }
    json::Value root;
    if (app == nullptr || !json::parse(text, &root) || !root.is_object())
        return 0;
    const auto stem = [](std::string file)
    {
        const std::size_t slash = file.rfind('/');
        if (slash != std::string::npos)
            file.erase(0, slash + 1);
        const std::size_t dot = file.rfind('.');
        return dot == std::string::npos ? file : file.substr(0, dot);
    };
    // A core's file ("/app0/cores/snes9x_libretro.so") to the system it plays.
    // Each lookup walks every core's systems; a big playlist asks the same
    // few names thousands of times.
    std::unordered_map<std::string, std::string> systems;
    const auto system_named = [&](const std::string &name) -> const std::string &
    {
        const auto known = systems.find(name);
        if (known != systems.end())
            return known->second;
        return systems[name] = system_of_folder(name, emulator);
    };
    const auto core_system = [&](const std::string &core_path)
    {
        const std::size_t slash = core_path.rfind('/');
        const std::string file =
            slash == std::string::npos ? core_path : core_path.substr(slash + 1);
        for (const Core &core : emulator.cores)
        {
            if (core.file == file && !core.databases.empty())
                return core.databases.front();
        }
        return std::string();
    };
    const std::string system = system_of_folder(stem(name), emulator);
    const std::string default_core = root["default_core_path"].string_or("");
    const std::string scanned = root["scan_content_dir"].string_or("");
    if (!scanned.empty() &&
        std::find(app->folders.begin(), app->folders.end(), scanned) == app->folders.end())
        app->folders.push_back(scanned);

    std::unordered_set<std::string> listed;
    // The games already listed from a drive slot, by their path without it.
    std::unordered_map<std::string, std::size_t> on_drives; // tail: index in *roms
    for (std::size_t i = 0; i < roms->size(); ++i)
    {
        const Title &rom = (*roms)[i];
        listed.insert(rom.id);
        if (const std::string tail = drive_tail(rom.path); !tail.empty())
            on_drives.emplace(tail, i);
    }
    std::vector<Title> found;
    std::unordered_map<std::string, std::size_t> found_on_drives; // tail: index in found
    FolderIndex folders;
    // The folder RetroArch scanned to make the playlist: one of its own.
    if (const std::string scanned = root["scan_content_dir"].string_or("");
        !scanned.empty() && scanned.front() == '/' &&
        std::find(app->folders.begin(), app->folders.end(), scanned) == app->folders.end())
        app->folders.push_back(scanned);
    for (const json::Value &item : root["items"].elements())
    {
        Title rom;
        rom.rom = item["path"].string_or("");
        if (rom.rom.empty() || rom.rom.size() > 1024)
            continue;
        rom.id = rom_id(rom.rom);
        if (!listed.insert(rom.id).second)
            continue;
        rom.system = system_named(stem(item["db_name"].string_or("")));
        if (rom.system.empty())
            rom.system = core_system(item["core_path"].string_or(""));
        if (rom.system.empty())
            rom.system = system;
        // An archive's member ("game.zip#game.sfc") is RetroArch's to open.
        const std::string file = rom.rom.substr(0, rom.rom.find('#'));
        // A playlist of several systems ("usb0.lpl", its cores "DETECT")
        // names none: the game's folder may ("/mnt/usb0/psp/...").
        if (rom.system.empty())
        {
            const std::size_t slash = file.rfind('/');
            const std::size_t before = slash == std::string::npos || slash == 0
                                           ? std::string::npos
                                           : file.rfind('/', slash - 1);
            if (before != std::string::npos)
                rom.system =
                    system_of_folder(file.substr(before + 1, slash - before - 1), emulator);
        }
        // The extension, where it names a system (.gba, .nds), before a core
        // that plays several (mGBA: Game Boy, Color and Advance).
        if (rom.system.empty())
            rom.system = system_named(extension_of(rom.rom));
        if (rom.system.empty())
            rom.system = core_system(default_core);
        if (rom.system.empty())
            continue; // nothing says what plays it
        rom.path = file.rfind("/app0/", 0) == 0 ? app->root + file.substr(5) : file;
        // A game deleted since RetroArch listed it (its folder is there, the
        // file is not) is not listed; one on a drive not plugged in still is.
        // The folder is listed once; a stat only for a name not in it (a
        // drive that ignores case).
        {
            struct stat info = {};
            if (folders.folder_of(rom.path) && !folders.has(rom.path) &&
                ::stat(rom.path.c_str(), &info) != 0)
                continue;
        }
        const std::string label = item["label"].string_or("");
        // Labels have no extension; the dot keeps rom_display_name from
        // taking one off ("Super Mario Bros. 3").
        rom.name = rom_display_name(label.empty() ? file.substr(file.rfind('/') + 1) : label + ".");
        rom.launcher = app->title_id;
        rom.category = Category::game;
        rom.platform = Platform::unknown;
        rom.source = Source::image;
        // The same game listed from another slot of the same drive: one copy,
        // the one whose folder is there now.
        if (const std::string tail = drive_tail(rom.path); !tail.empty())
        {
            Title *other = nullptr;
            if (const auto at = on_drives.find(tail); at != on_drives.end())
                other = &(*roms)[at->second];
            else if (const auto mine = found_on_drives.find(tail); mine != found_on_drives.end())
                other = &found[mine->second];
            if (other != nullptr)
            {
                if (!folders.folder_of(other->path) && folders.folder_of(rom.path))
                {
                    other->path = rom.path;
                    other->rom = rom.rom;
                }
                continue;
            }
            found_on_drives.emplace(tail, found.size());
        }
        found.push_back(std::move(rom));
    }
    const int added = place_games(emulator, found, roms);
    app->games += added;
    return added;
}

std::vector<Player> players_for(const Emulator &emulator, const Title &game)
{
    std::vector<Player> players;
    if (!game.is_rom() || game.system == kVita)
        return players;
    const EmulatorApp *found_by = emulator.app_of(game);
    if (game.system == kSwitch || game.system == kSwitch2)
    {
        const auto *app = emulator.app("eglantineps5");
        const auto ext = extension_of(game.path);
        if (app != nullptr && (ext == "xci" || ext == "nsp" || ext == "nup"))
            players.push_back({"eglantineps5",
                               app->name,
                               app,
                               {},
                               app == found_by ? game.rom : seen_by(*app, game.path)});
        return players;
    }
    // Games discovered for these standalone ports keep their emulator association.
    if (found_by != nullptr &&
        (found_by->key == "ps5sx3" || found_by->key == "psp5" || found_by->key == "trinity360"))
        return players;
    // The file as another emulator sees it: its own folder is /app0 to it.
    const auto file_for = [&](const EmulatorApp &app)
    { return &app == found_by ? game.rom : seen_by(app, game.path); };
    const std::string ext = extension_of(game.path);
    if (const EmulatorApp *retroarch = emulator.app("retroarch"))
    {
        for (const Core &core : emulator.cores)
        {
            const bool ps3 = game.system == "Sony - PlayStation 3";
            const bool psp = game.system == kPsp;
            if (ps3 || psp)
            {
                struct stat info
                {
                };
                if (core.file != (ps3 ? "rpcs3_libretro.so" : "ppsspp_libretro.so") ||
                    std::find(core.extensions.begin(), core.extensions.end(), ext) ==
                        core.extensions.end() ||
                    ::stat((retroarch->root + "/cores/" + core.file).c_str(), &info) != 0 ||
                    !S_ISREG(info.st_mode))
                    continue;
            }
            else if (std::find(core.databases.begin(), core.databases.end(), game.system) ==
                     core.databases.end())
                continue;
            Player player;
            player.key = "retroarch:" + core.file;
            player.label = "RetroArch · " + core.name;
            player.app = retroarch;
            player.core = core.file;
            player.rom = (ps3 || psp) ? seen_by(*retroarch, game.path) : file_for(*retroarch);
            players.push_back(std::move(player));
        }
    }
    const auto standalone = [&](const char *key, const char *label, bool takes)
    {
        const EmulatorApp *app = emulator.app(key);
        if (app == nullptr || !takes)
            return;
        Player player;
        player.key = key;
        player.label = label;
        player.app = app;
        player.rom = file_for(*app);
        players.push_back(std::move(player));
    };
    standalone("porpoise", "Porpoise",
               (game.system == kGameCube || game.system == kWii) && porpoise_takes(ext));
    standalone("ps5sx2", "PS5SX2", game.system == kPs2 && ps2_takes(ext));
    standalone("psswanstation", "PSwanStation", game.system == kPs1 && swan_takes(ext));
    standalone("swanstationps5", "SwanStationPS5",
               game.system == kPs1 && (swan_takes(ext) || ext == "m3u"));
    const auto *ecam = emulator.app("ecam");
    standalone("ecam", ecam && ecam->root == "/app0/playtendoh" ? "Playtendoh" : "PS5-ECAM",
               ecam_takes(game.system, ext) || (ecam == found_by && ecam != nullptr));
    standalone("supermodel", "Supermodel PS5", game.system == k_supermodel && supermodel_takes(ext));
    standalone("fceuxs5", "fceuxs5", game.system == k_fceuxs5 && fceuxs5_takes(ext));
    standalone("capymobile", "Capy Mobile", game.system == kJava && ext == "jar");
    standalone("furry5zx", "Furry5ZX", game.system == kSpectrum && furry_takes(ext));
    standalone("ruffle", "Ruffle Flash PS5", game.system == kFlash && ext == "swf");
    const auto indexed_archive = [&](std::string_view key)
    {
        return (ext == "zip" || ext == "7z") && found_by && found_by->key == key &&
               retro_runtime(found_by);
    };
    standalone("arcadeps5", "Arcade PS5", game.system.starts_with(kMame) &&
               (indexed_archive("arcadeps5") || !arcade_title(ext, game.path, emulator.app("arcadeps5")).empty()));
    standalone("gbcx", "PS5GBCX", (game.system == kGb || game.system == kGbc) && gbcx_takes(ext));
    standalone("gbax", "PS5GBAX", game.system == kGba && gbax_takes(ext));
    standalone("stella", "Stella PS5", game.system == kAtari2600 && stella_takes(ext));
    standalone("ymirstation", "YmirStation", game.system == kSaturn && ymir_takes(ext));
    standalone("psgopher", "PSGopher", game.system == kN64 && psgopher_takes(ext));
    standalone("fbneo", "FBNeo PS5", (game.system == kNeoGeo || game.system == kNeoPocket ||
                                  game.system == "SNK - Neo Geo Pocket Color") &&
                                      (indexed_archive("fbneo") || !fbneo_system(ext, game.path, emulator.app("fbneo")).empty()));
    standalone("beetlepce", "Beetle PCE PS5", game.system == kPce && beetlepce_takes(ext));
    standalone("snes9x", "Snes9x PS5", game.system == kSnes && snes9x_takes(ext));
    standalone("psflycast", "PSFlyCast", game.system == kDreamcast && psflycast_takes(ext));
    standalone("xpsemu", "XPSemu", game.system == kXbox && xps_takes(ext));
    standalone("megastation", "MegaStation", sega_system(ext, true) == game.system);
    standalone("genesisplusgx", "Genesis Plus GX PS5", sega_system(ext, false) == game.system);
    // A digital game is its package, a file with no extension.
    standalone("ps5x360", "PS5X360",
               game.system == kXbox360 &&
                   (ext == "iso" || ext == "xex" || ext == "xbla" || ext == "god" || ext.empty()));
    // PS5SX2 reads its launch note after its jailbreak, where /data is /data.
    if (!players.empty() && players.back().key == "ps5sx2")
        players.back().rom = game.path;
    return players;
}

namespace
{
struct RetroRuntime
{
    const char *executable;
    const char *key;
    const char *name;
    const char *root;
    std::vector<std::string> systems;
};

const RetroRuntime kRetroRuntimes[] = {
    {"/app0/supermodel.bin", "supermodel", "Supermodel PS5", "/app0/supermodel", {k_supermodel}},
    {"/app0/fceuxs5.bin", "fceuxs5", "fceuxs5", "/app0/fceuxs5", {k_fceuxs5}},
    {"/app0/capymobile.bin", "capymobile", "Capy Mobile", "/app0/capymobile", {kJava}},
    {"/app0/furry5zx.bin", "furry5zx", "Furry5ZX", "/app0/furry5zx", {kSpectrum}},
    {"/app0/ruffle.bin", "ruffle", "Ruffle Flash PS5", "/app0/ruffle", {kFlash}},
    {"/app0/arcade.bin", "arcadeps5", "Arcade PS5", "/app0/arcade", {kMame}},
    {"/app0/gbcx.bin", "gbcx", "PS5GBCX", "/app0/gbcx", {kGb, kGbc}},
    {"/app0/gbax.bin", "gbax", "PS5GBAX", "/app0/gbax", {kGba}},
    {"/app0/stella.bin", "stella", "Stella PS5", "/app0/stella", {kAtari2600}},
    {"/app0/ymirstation.bin", "ymirstation", "YmirStation", "/app0/ymirstation", {kSaturn}},
    {"/app0/psgopher.bin", "psgopher", "PSGopher", "/app0/psgopher", {kN64}},
    {"/app0/fbneo.bin", "fbneo", "FBNeo PS5", "/app0/fbneo", {kNeoGeo, kNeoPocket}},
    {"/app0/beetlepce.bin", "beetlepce", "Beetle PCE PS5", "/app0/beetlepce", {kPce}},
    {"/app0/snes9x.bin", "snes9x", "Snes9x PS5", "/app0/snes9x", {kSnes}},
    {"/app0/genplusgx.bin", "genesisplusgx", "Genesis Plus GX PS5", "/app0/genplusgx", {kGenesis, kSegaCd, "Sega - Master System - Mark III", "Sega - Game Gear", "Sega - SG-1000"}},
};
} // namespace

const char *retro_runtime(const EmulatorApp *app)
{
    if (app && app->starts_games)
        for (const auto &runtime : kRetroRuntimes)
            if (app->key == runtime.key && app->root == runtime.root)
                return runtime.executable;
    return nullptr;
}

std::string retro_launch_request(const EmulatorApp &app, std::string_view rom)
{
    // The ports read the first line into a 4096-byte C buffer, including
    // the newline and terminating null.
    if (!retro_runtime(&app) || rom.empty() || rom.front() != '/' || rom.size() >= 4095 ||
        rom.find_first_of("\r\n") != std::string_view::npos ||
        rom.find('\0') != std::string_view::npos)
        return {};
    std::string request(rom);
    request += '\n';
    request += rom_id(rom);
    request += '\n';
    return request;
}

Player retro_player(const Emulator &emulator, const Title &game, std::string_view core)
{
    auto candidates = players_for(emulator, game);
    for (auto &player : candidates)
    {
        if (retro_runtime(player.app))
        {
            // Bundled runtimes share the launcher's mount.
            player.rom = game.path;
            return std::move(player);
        }
    }
    for (auto &player : candidates)
        if (player.app->key == "retroarch" && player.app->starts_games && player.core == core)
            return std::move(player);
    for (auto &player : candidates)
        if (player.app->key == "retroarch" && player.app->starts_games)
            return std::move(player);
    return {};
}

static int scan_vita_folder(Emulator &emulator, const std::string &folder,
                            std::vector<Title> *roms)
{
    if (folder.empty() || folder == "/")
        return 0;
    std::string root = folder;
    while (root.size() > 1 && root.back() == '/')
        root.pop_back();
    const std::string installed = root.ends_with("/ux0/app") ? root
                                  : root.ends_with("/ux0")  ? root + "/app"
                                                            : root + "/ux0/app";
    int added = add_vita_games(emulator, installed, roms);
    std::unordered_set<std::string> listed;
    for (const Title &rom : *roms)
        if (rom.system == kVita)
            listed.insert(rom.serial);
    std::vector<Title> packages;
    const auto scan = [&](const std::string &path, bool children, const auto &visit) -> void
    {
        for (const auto &entry : save::list_directory(path))
        {
            if (entry.name.empty() || entry.name.front() == '.')
                continue;
            const std::string file = path + "/" + entry.name;
            if (entry.directory)
            {
                if (children && entry.name != "ux0")
                    visit(file, false, visit);
                continue;
            }
            if (extension_of(entry.name) != "vpk")
                continue;
            std::string sfo;
            Title title;
            if (!read_zip_member(file, "sce_sys/param.sfo", 64u << 10, &sfo) ||
                !read_param_sfo(sfo, &title) ||
                !listed.insert(title.id).second)
                continue;
            title.serial = title.id;
            title.id = rom_id(file);
            if (title.name.empty() || title.name == title.serial)
                title.name = rom_display_name(entry.name);
            title.system = kVita;
            title.path = file;
            title.rom = file;
            title.category = Category::game;
            title.platform = Platform::unknown;
            title.source = Source::image;
            packages.push_back(std::move(title));
        }
    };
    scan(root, true, scan);
    if (installed != root)
        scan(installed, false, scan);
    added += place_games(emulator, packages, roms);
    return added;
}

int scan_game_folder(Emulator &emulator, const GameFolder &folder, std::vector<Title> *roms)
{
    std::string key = folder.emulator.empty() ? "retroarch" : folder.emulator;
    if (key == "vita3k" || folder.system == kVita)
    {
        const int added = scan_vita_folder(emulator, folder.path, roms);
        for (auto &app : emulator.apps)
            if (app.key == "vita3k")
                app.games += added;
        sort_systems(emulator);
        return added;
    }
    if (key == "ps5x360" && emulator.app("ps5x360") == nullptr &&
        emulator.app("trinity360") != nullptr)
        key = "trinity360";
    if (key == "porpoise2")
        if (const auto *app = emulator.app("porpoise");
            app && app->root == "/app0/porpoise-runtime")
            key = "porpoise";
    if (key == "retroarch")
    {
        const auto before = roms->size();
        const int added = scan_rom_folder(emulator, folder.path, folder.system, roms);
        for (auto &app : emulator.apps)
            if (app.key == key)
                app.games += static_cast<int>(std::count_if(roms->begin() + before, roms->end(),
                                                          [](const Title &title)
                                                          { return title.system != kVita; }));
        return added;
    }
    for (std::size_t i = 0; i < emulator.apps.size(); ++i)
    {
        if (emulator.apps[i].key != key)
            continue;
        if (!supports_emulator_scan(key))
            return 0;
        std::string path = folder.path;
        while (path.size() > 1 && path.back() == '/')
            path.pop_back();
        std::string system = folder.system;
        if (system.empty() && key == "gbcx")
        {
            const auto named = system_of_folder(path.substr(path.rfind('/') + 1), emulator);
            const auto &supported = emulator.apps[i].systems;
            if (std::find(supported.begin(), supported.end(), named) != supported.end())
                system = named;
        }
        const int added = add_app_tree(emulator, i, path, system, roms);
        sort_systems(emulator);
        return added;
    }
    return 0;
}

Emulator scan_emulators(const std::vector<Title> &titles, const std::vector<GameFolder> &folders,
                        std::vector<Title> *roms)
{
    Emulator emulator;
    for (const Title &title : titles)
    {
        if (emulator_key(title) == "retroarch")
        {
            emulator = scan_retroarch(title, roms);
            emulator.apps.front().games = static_cast<int>(roms->size());
            // And what its playlists list; the history ones are only what was
            // played (builtin/content_history.lpl).
            for (const save::DirectoryEntry &entry :
                 save::list_directory(title.path + "/playlists"))
            {
                std::string text;
                if (entry.directory || extension_of(entry.name) != "lpl" ||
                    entry.name.rfind("content_", 0) == 0 ||
                    !save::read_file(title.path + "/playlists/" + entry.name, &text, kMaxPlaylist))
                    continue;
                read_retroarch_playlist(emulator, text, entry.name, roms);
            }
            break;
        }
    }
    const auto detect_bundled = [&](const char *binary, const char *key, const char *name,
                                    const char *root, std::vector<std::string> systems)
    {
        struct stat runtime = {};
        if (::stat(binary, &runtime) != 0 || !S_ISREG(runtime.st_mode) || runtime.st_size <= 0)
            return false;
        EmulatorApp app;
        app.key = key;
        app.name = name;
        app.title_id = "PPSA99062";
        app.root = root;
        app.systems = std::move(systems);
        app.starts_games = true;
        app.folders = distinct_folders(own_folders(app.key, app.root));
        emulator.apps.push_back(std::move(app));
        const auto index = emulator.apps.size() - 1;
        const auto own = emulator.apps[index].folders;
        for (const auto &folder : own)
            add_app_tree(emulator, index, folder, "", roms);
        return true;
    };
    if (detect_bundled("/app0/playtendoh.bin", "ecam", "Playtendoh", "/app0/playtendoh",
                       {kWiiU, kDs, k3ds}))
    {
        const auto index = emulator.apps.size() - 1;
        add_ecam_games(emulator, index, kEcamData, roms);
        for (const auto &[folder, system] :
             {std::pair{"/data/cemu/games", kWiiU}, std::pair{"/data/azahar/games", k3ds},
              std::pair{"/data/melonds/games", kDs}, std::pair{"/data/ps5cemu/games", kWiiU},
              std::pair{"/data/ps5cemu/azahar/games", k3ds},
              std::pair{"/data/ps5cemu/melonds/games", kDs}})
            add_app_tree(emulator, index, folder, system, roms);
    }
    const bool bundled_xbox360 =
        detect_bundled("/app0/ps5x360.bin", "ps5x360", "PS5X360", "/app0", {kXbox360});
    if (detect_bundled("/app0/eglantine.bin", "eglantineps5", "EglantinePS5", "/app0/eglantine",
                       {kSwitch, kSwitch2}))
        add_eden_games(emulator, emulator.apps.size() - 1, kEglantineData, roms);
    for (const auto &runtime : kRetroRuntimes)
        detect_bundled(runtime.executable, runtime.key, runtime.name, runtime.root, runtime.systems);
    detect_bundled("/app0/psflycast.bin", "psflycast", "PSFlyCast", "/app0/psflycast", {kDreamcast});
    detect_bundled("/app0/xpsemu.bin", "xpsemu", "XPSemu", "/app0/xpsemu", {kXbox});
    detect_bundled("/app0/ps5sx2.bin", "ps5sx2", "PS5SX2", "/app0/ps5sx2", {kPs2});
    detect_bundled("/app0/psp5.bin", "psp5", "PSP5", "/app0/psp5", {kPsp});
    detect_bundled("/app0/swanstation.bin", "swanstationps5", "SwanStationPS5", "/app0/swanstation",
                   {kPs1});
    const bool bundled_porpoise = detect_bundled("/app0/porpoise.bin", "porpoise", "Porpoise",
                                                 "/app0/porpoise-runtime", {kGameCube, kWii});
    for (const KnownEmulator &known : kKnownEmulators)
    {
        if (std::string_view(known.key) == "retroarch" ||
            (bundled_xbox360 && std::string_view(known.key) == "trinity360") ||
            (bundled_porpoise && std::string_view(known.key) == "porpoise2"))
            continue;
        for (const Title &title : titles)
        {
            if (emulator.app(known.key) != nullptr || emulator_key(title) != known.key)
                continue;
            EmulatorApp app;
            app.key = known.key;
            app.name = known.name;
            app.title_id = title.id;
            app.root = title.path;
            app.systems = known_systems(emulator, known.key);
            app.starts_games = starts_games(app.key);
            app.folders = distinct_folders(own_folders(app.key, app.root));
            emulator.apps.push_back(std::move(app));
            const std::size_t index = emulator.apps.size() - 1;
            if (known.key == std::string_view("ecam"))
            {
                add_ecam_games(emulator, index, kEcamData, roms);
                continue;
            }
            if (std::string_view key = known.key; key == "eden" || key == "eglantineps5")
            {
                add_eden_games(emulator, index, key == "eglantineps5" ? kEglantineData : kEdenData,
                               roms);
                continue;
            }
            const std::vector<std::string> own = emulator.apps[index].folders;
            for (const std::string &folder : own)
                add_app_tree(emulator, index, folder, "", roms);
        }
    }
    int vita_games = scan_vita_folder(emulator, "/data/Vita3K", roms);
    for (const char *drive : {"/mnt/ext0", "/mnt/ext1", "/mnt/usb0", "/mnt/usb1",
                              "/mnt/usb2", "/mnt/usb3", "/mnt/usb4", "/mnt/usb5",
                              "/mnt/usb6", "/mnt/usb7"})
        vita_games += scan_vita_folder(emulator, std::string(drive) + "/Vita3K", roms);
    struct stat vita_runtime = {};
    EmulatorApp vita;
    vita.key = "vita3k";
    vita.name = "Vita3K";
    vita.title_id = "PPSA99062";
    vita.root = "/data/Vita3K";
    vita.systems = {kVita};
    vita.folders = {vita.root + "/ux0/app"};
    vita.games = vita_games;
    vita.starts_games = ::stat("/app0/vita3k.bin", &vita_runtime) == 0 &&
                        S_ISREG(vita_runtime.st_mode) && vita_runtime.st_size > 0;
    emulator.apps.push_back(std::move(vita));
    for (const GameFolder &folder : folders)
        scan_game_folder(emulator, folder, roms);
    if (EmulatorApp *retroarch = emulator.apps.empty() ? nullptr : &emulator.apps.front();
        retroarch != nullptr && retroarch->key == "retroarch")
        retroarch->systems = known_systems(emulator);
    sort_systems(emulator);
    return emulator;
}

int attach_emulator_covers(std::vector<Title> &roms, const std::string &pcsx2_dir,
                           const std::string &porpoise_dir)
{
    const auto is_file = [](const std::string &file)
    {
        struct stat info = {};
        return ::stat(file.c_str(), &info) == 0 && S_ISREG(info.st_mode);
    };
    // PS5SX2's serials, by the file as ORION sees it (its paths are the same).
    std::unordered_map<std::string, std::string> serials;
    std::string cache;
    if (save::read_file(pcsx2_dir + "/chd-serials.txt", &cache, 4u << 20))
    {
        for (const std::string &line : split(cache, '\n', false))
        {
            const std::vector<std::string> fields = split(line, '\t', false);
            if (fields.size() >= 4 && !fields[3].empty())
                serials[fields[0]] = fields[3];
        }
    }
    int found = 0;
    for (Title &rom : roms)
    {
        if (!rom.is_rom() || !rom.icon.empty())
            continue;
        std::vector<std::string> candidates;
        if (rom.system == kPs2)
        {
            const auto serial = serials.find(rom.path);
            if (serial != serials.end())
            {
                candidates.push_back(pcsx2_dir + "/covers/" + serial->second + ".jpg");
                candidates.push_back(pcsx2_dir + "/covers/" + serial->second + ".png");
            }
        }
        else if (rom.system == kGameCube || rom.system == kWii)
        {
            Disc disc;
            if (read_nintendo_disc(read_head(rom.path), &disc) && !disc.id.empty())
                candidates.push_back(porpoise_dir + "/covers/" + disc.id + ".png");
        }
        const std::size_t extension = rom.path.rfind('.');
        if (extension != std::string::npos && extension > rom.path.rfind('/'))
        {
            const std::string stem = rom.path.substr(0, extension);
            for (const char *suffix : {".png", ".jpg", ".jpeg", ".webp"})
                candidates.push_back(stem + suffix);
        }
        for (const std::string &candidate : candidates)
        {
            if (is_file(candidate))
            {
                rom.icon = candidate;
                ++found;
                break;
            }
        }
    }
    return found;
}

int version_score(std::string_view file)
{
    const std::size_t slash = file.rfind('/');
    if (slash != std::string_view::npos)
        file.remove_prefix(slash + 1);
    const std::size_t dot = file.rfind('.');
    if (dot != std::string_view::npos)
        file = file.substr(0, dot);
    const auto flag = [](std::string_view tag, char letter)
    {
        // [b], [b1], [b2]...: GoodTools' marks are a letter and a number.
        return !tag.empty() && tag[0] == letter &&
               (tag.size() == 1 || std::isdigit(static_cast<unsigned char>(tag[1])) != 0);
    };
    int score = 0;
    int region = 0;
    for (std::size_t at = 0; at < file.size(); ++at)
    {
        const char open = file[at];
        if (open != '[' && open != '(')
            continue;
        const std::size_t close = file.find(open == '[' ? ']' : ')', at + 1);
        if (close == std::string_view::npos)
            break;
        const std::string_view tag = file.substr(at + 1, close - at - 1);
        at = close;
        if (open == '[')
        {
            if (tag == "!")
                score += 20; // verified good
            else if (flag(tag, 'b'))
                score -= 100; // bad dump
            else if (flag(tag, 'o'))
                score -= 60; // overdump
            else if (flag(tag, 'h'))
                score -= 50; // hack
            else if (flag(tag, 'p'))
                score -= 40; // pirate
            else if (flag(tag, 't'))
                score -= 30; // trainer
            else if (tag.rfind("T+", 0) == 0 || tag.rfind("T-", 0) == 0)
                score -= 25; // translation
            else if (flag(tag, 'f'))
                score -= 20; // fixed
            else if (flag(tag, 'a'))
                score -= 10; // alternate
            continue;
        }
        const std::string words = lower(tag);
        for (const char *poor : {"hack", "beta", "proto", "demo", "sample", "kiosk", "debug"})
        {
            if (words.find(poor) != std::string::npos)
                score -= words.find("hack") != std::string::npos ? 50 : 35;
        }
        if (words.rfind("rev ", 0) == 0 || (words.size() > 1 && words[0] == 'v' &&
                                            std::isdigit(static_cast<unsigned char>(words[1]))))
            score += 1; // a later revision
        // The region, as GoodTools (U, E, J, UE) and No-Intro (USA, Europe) write it.
        for (const std::string &part : split(words, ',', true))
        {
            const std::string name = trim(part);
            if (name == "u" || name == "usa" || name == "ue" || name == "ju" || name == "w" ||
                name == "world")
                region = std::max(region, 15);
            else if (name == "e" || name == "europe" || name == "uk" || name == "a" ||
                     name == "australia")
                region = std::max(region, 10);
            else if (name == "j" || name == "japan")
                region = std::max(region, 5);
        }
    }
    return score + region;
}

int keep_best_versions(std::vector<Title> &roms, const std::string &launcher)
{
    // A game is its system's tab and its name; a disc or side keeps its own
    // ("(Disc 2)"), since those are not versions of each other.
    const auto key_of = [](const Title &rom)
    {
        std::string key = shelf_system(rom.system) + "\n" + lower(rom.name);
        const std::string file = lower(rom.path);
        for (const char *part : {"(disc ", "(side ", "(disk "})
        {
            const std::size_t at = file.rfind(part);
            if (at != std::string::npos)
                key += file.substr(at, file.find(')', at) - at);
        }
        return key;
    };
    std::unordered_map<std::string, std::size_t> best;
    std::vector<bool> keep(roms.size(), true);
    for (std::size_t i = 0; i < roms.size(); ++i)
    {
        const Title &rom = roms[i];
        if (!rom.is_rom() || rom.launcher != launcher || launcher.empty())
            continue;
        const auto [at, fresh] = best.emplace(key_of(rom), i);
        if (fresh)
            continue;
        const Title &held = roms[at->second];
        const int mine = version_score(rom.path);
        const int theirs = version_score(held.path);
        // A game on the console beats a server's copy of it, whatever its file.
        const bool better = rom.remote.empty() != held.remote.empty() ? rom.remote.empty()
                            : mine != theirs                          ? mine > theirs
                            : rom.path.size() != held.path.size()
                                ? rom.path.size() < held.path.size()
                                : rom.path < held.path;
        keep[better ? at->second : i] = false;
        if (better)
            at->second = i;
    }
    int dropped = 0;
    std::size_t to = 0;
    for (std::size_t i = 0; i < roms.size(); ++i)
    {
        if (!keep[i])
        {
            ++dropped;
            continue;
        }
        if (to != i)
            roms[to] = std::move(roms[i]);
        ++to;
    }
    roms.resize(to);
    return dropped;
}

namespace
{

std::string file_of(const std::string &path)
{
    const std::size_t slash = path.rfind('/');
    return lower(slash == std::string::npos ? path : path.substr(slash + 1));
}

} // namespace

OwnedGames::OwnedGames(const std::vector<Title> &roms)
{
    for (const Title &rom : roms)
    {
        if (!rom.is_rom() || !rom.remote.empty())
            continue;
        const std::string shelf = shelf_system(rom.system);
        keys_.insert(shelf + "\n" + file_of(rom.path));
        keys_.insert(shelf + "\t" + art_key(rom.name));
        // Its file's own name too, whatever system it was put under: a
        // playlist that mixes systems can say the wrong one, and a file named
        // "101-in-1 Megamix [NPEH00068] [PSP].zip" is that game anywhere.
        keys_.insert("*\n" + file_of(rom.path)); // no system is called "*"
    }
}

bool OwnedGames::has(const std::string &system, const std::string &path,
                     const std::string &name) const
{
    const std::string shelf = shelf_system(system);
    std::string file = file_of(path);
    const bool zipped = file.size() > 4 && file.compare(file.size() - 4, 4, ".zip") == 0;
    return keys_.count(shelf + "\n" + file) != 0 || keys_.count("*\n" + file) != 0 ||
           (zipped && keys_.count(shelf + "\n" + file.substr(0, file.size() - 4)) != 0) ||
           keys_.count(shelf + "\t" + art_key(name)) != 0;
}

// Whether a file in a system's folder is a game: what one of the system's
// cores takes, or a ZIP or 7z (RetroArch unpacks those for any core); with no
// core for it yet, any file (the core may come later).
static bool takes_file(const Emulator &emulator, const std::string &system, const std::string &file)
{
    const auto at = std::find_if(emulator.systems.begin(), emulator.systems.end(),
                                 [&](const System &s) { return s.name == system; });
    const std::string ext = extension_of(file);
    if (ext.empty())
        return false;
    if (at == emulator.systems.end() || at->cores.empty() || ext == "zip" || ext == "7z")
        return true;
    return std::any_of(emulator.cores.begin(), emulator.cores.end(),
                       [&](const Core &core)
                       {
                           return takes(core, ext) && std::find(at->cores.begin(), at->cores.end(),
                                                                core.file) != at->cores.end();
                       });
}

int add_remote_games(Emulator &emulator, const std::vector<RemoteGame> &games,
                     std::vector<Title> *roms, bool missing_only)
{
    const EmulatorApp *retroarch = emulator.app("retroarch");
    std::unordered_set<std::string> listed;
    for (const Title &rom : *roms)
        listed.insert(rom.id);
    const OwnedGames owned(*roms);
    std::vector<Title> found;
    for (const RemoteGame &game : games)
    {
        if (static_cast<int>(found.size()) >= kMaxRemoteListed)
            break;
        const std::string system = system_of_folder(game.system_folder, emulator);
        if (system.empty() || game.path.empty())
            continue;
        if (game.filtered && !takes_file(emulator, system, game.path))
            continue;
        if (missing_only && owned.has(system, game.path, game.name))
            continue;
        Title rom;
        rom.rom = game.path;
        rom.id = rom_id(rom.rom);
        if (!listed.insert(rom.id).second)
            continue;
        rom.system = system;
        rom.name = game.name;
        rom.path = game.path;
        rom.remote = game.remote;
        rom.remote_cover = game.cover;
        rom.launcher = retroarch != nullptr ? retroarch->title_id : std::string();
        rom.category = Category::game;
        rom.platform = Platform::unknown;
        rom.source = Source::image;
        found.push_back(std::move(rom));
    }
    return place_games(emulator, found, roms);
}

int add_emulator_games(Library &library, const std::vector<GameFolder> &folders,
                       const std::string &art_dir, bool every_version,
                       const std::function<void(const char *)> &step,
                       const std::vector<RemoteGame> &remote, bool remote_missing_only)
{
    const auto at = [&step](const char *stage)
    {
        if (step)
            step(stage);
    };
    std::erase_if(library.titles, [](const Title &title) { return title.is_rom(); });
    std::vector<Title> roms;
    library.emulator = scan_emulators(library.titles, folders, &roms);
    if (!remote.empty())
    {
        const int added = add_remote_games(library.emulator, remote, &roms, remote_missing_only);
        for (EmulatorApp &app : library.emulator.apps)
        {
            if (app.key == "retroarch")
                app.games += added; // they play in RetroArch
        }
        sort_systems(library.emulator);
    }
    // SwanStation keys its serial cache by path, file size and mtime.
    // Reuse its disc decoder's result for formats Limitless cannot read itself.
    std::unordered_map<std::string, std::string> swan_serials;
    if (const auto *swan = library.emulator.app("swanstationps5"))
    {
        for (const auto &root : {swan->root, std::string(kSwanStationData)})
        {
            std::string cache;
            if (!save::read_file(root + "/cache/serials.tsv", &cache, 4u << 20))
                continue;
            for (const auto &line : split(cache, '\n', false))
            {
                const auto tab = line.find('\t');
                if (tab != std::string::npos && tab != 0)
                    swan_serials.try_emplace(line.substr(0, tab), trim(line.substr(tab + 1)));
            }
        }
    }
    for (Title &rom : roms)
    {
        if (!rom.serial.empty() || !rom.remote.empty())
            continue;
        if (rom.system == kPsp)
            rom.serial = psp5_disc_id(rom.path);
        else if (rom.system == kPs1)
        {
            rom.serial = ps1_disc_id(rom.path);
            if (!rom.serial.empty())
                continue;
            auto record = swan_serials.find(rom.path);
            if (record == swan_serials.end())
                record = swan_serials.find(rom.rom);
            struct stat info = {};
            if (record == swan_serials.end() || ::stat(rom.path.c_str(), &info) != 0 ||
                !S_ISREG(info.st_mode))
                continue;
            const auto stamp = std::to_string(info.st_size) + "\t" +
                               std::to_string(info.st_mtime) + "\t";
            if (!record->second.starts_with(stamp))
                continue;
            auto id = record->second.substr(stamp.size());
            if (id.size() == 10 && id[4] == '-')
                id.erase(4, 1);
            if (is_title_id(id))
                rom.serial = std::move(id);
        }
    }
    at("emulator games found");
    if (const EmulatorApp *retroarch = library.emulator.app("retroarch");
        !every_version && retroarch != nullptr)
        keep_best_versions(roms, retroarch->title_id);
    for (System &system : library.emulator.systems)
        system.games = static_cast<int>(std::count_if(roms.begin(), roms.end(),
                             [&](const Title &rom) { return shelf_system(rom.system) == system.name; }));
    for (EmulatorApp &app : library.emulator.apps)
    {
        app.games = static_cast<int>(std::count_if(roms.begin(), roms.end(), [&](const Title &rom)
        {
            const auto platform_matches = [&](const std::string &system)
                { return shelf_system(system) == shelf_system(rom.system); };
            const bool supports = std::any_of(app.systems.begin(), app.systems.end(), platform_matches);
            if (app.key == "vita3k")
                return rom.system == kVita;
            if (rom.launcher == app.title_id && !app.title_id.empty() &&
                (app.title_id != "PPSA99062" || supports))
                return true;
            if (!supports)
                return false;
            const auto players = players_for(library.emulator, rom);
            return std::any_of(players.begin(), players.end(),
                               [&](const Player &player) { return player.app == &app; });
        }));
    }
    // The emulators' own covers first: high quality, and nothing to download.
    attach_emulator_covers(roms, "/data/PCSX2", "/data/porpoise");
    at("emulator covers");
    const EmulatorApp *retroarch = library.emulator.app("retroarch");
    attach_rom_art(roms, retroarch != nullptr ? retroarch->root : std::string(), art_dir);
    // A server game with no emulator art: a cover kept from its server.
    if (!remote.empty())
    {
        std::unordered_map<std::string, std::string> kept;
        for (const RemoteGame &game : remote)
        {
            if (!game.icon.empty())
                kept.emplace(game.path, game.icon);
        }
        for (Title &rom : roms)
        {
            if (rom.icon.empty() && !rom.remote.empty())
                if (const auto found = kept.find(rom.path); found != kept.end())
                    rom.icon = found->second;
        }
    }
    at("box art found");
    const int count = static_cast<int>(roms.size());
    for (Title &rom : roms)
        library.titles.push_back(std::move(rom));
    return count;
}

int add_downloaded_games(Library &library, const std::vector<RemoteGame> &games,
                         const std::string &art_dir)
{
    std::unordered_set<std::string> listed;
    for (const Title &title : library.titles)
    {
        if (title.is_rom())
            listed.insert(title.id);
    }
    std::vector<RemoteGame> fresh;
    for (const RemoteGame &game : games)
    {
        if (listed.count(rom_id(game.path)) == 0)
            fresh.push_back(game);
    }
    std::vector<Title> roms;
    const int added = add_remote_games(library.emulator, fresh, &roms, false);
    if (added == 0)
        return 0;
    for (EmulatorApp &app : library.emulator.apps)
    {
        if (app.key == "retroarch")
            app.games += added;
    }
    sort_systems(library.emulator);
    const EmulatorApp *retroarch = library.emulator.app("retroarch");
    attach_rom_art(roms, retroarch != nullptr ? retroarch->root : std::string(), art_dir);
    for (Title &rom : roms)
        library.titles.push_back(std::move(rom));
    return added;
}

} // namespace hui::library

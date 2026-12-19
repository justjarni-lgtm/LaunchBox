// ORION Media Center - Design "Library": the titles installed on this console.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later
//
// ORION's home: every title ShadowMountPlus can mount (library/library.hpp),
// as a grid of covers on shelves: All, Games, Homebrew, Media, Favourites,
// then the player's own tabs. Cross launches a title; Options opens its menu
// (star it, move it to a tab, Settings); R3 opens Settings directly (orion/settings_panel.hpp),
// where the look and the library's behaviour are edited live. Everything the player chooses is
// written to <state_dir> the moment it changes: favourites.json, library.json (tabs, placements,
// last tab, sort) and theme.json (the look). Titles without artwork get a monogram on a colour
// derived from their ID, so the same title always looks the same.

#include "concepts/concepts.hpp"

#include "core/sha256.hpp"
#include "core/save_file.hpp"
#include "core/tween.hpp"
#include "library/animation.hpp"
#include "library/recompiled.hpp"
#include "library/art_match.hpp"
#include "library/case_templates.hpp"
#include "library/emulators.hpp"
#include "library/favourites.hpp"
#include "library/json.hpp"
#include "orion/art_fetcher.hpp"
#include "orion/cheatrunner.hpp"
#include "core/i18n.hpp"
#include "orion/backdrop_copies.hpp"
#include "orion/languages.hpp"
#include "orion/registered_titles.hpp"
#include "orion/key_page.hpp"
#include "orion/romm.hpp"
#include "orion/romm_browser.hpp"
#include "orion/romm_saves.hpp"
#include "orion/shares.hpp"
#include "platform/ps5/game_copy.hpp"
#include "platform/ps5/smb.hpp"
#include "orion/steamgriddb.hpp"
#include "orion/wide_copies.hpp"
#include "orion/game_install.hpp"
#include "orion/look.hpp"
#include "orion/playtime.hpp"
#include "orion/emulator_game_settings.hpp"
#include "orion/game_description.hpp"
#include "orion/ps2_content.hpp"
#include "orion/prefs.hpp"
#include "orion/settings_panel.hpp"
#include "orion/sizes.hpp"
#include "orion/setup_panel.hpp"
#include "orion/storage.hpp"
#include "orion/theme_file.hpp"
#include "orion/console_share.hpp"
#include "orion/drives.hpp"
#include "orion/title_details.hpp"
#include "orion/packages.hpp"
#include "orion/updates.hpp"
#include "orion/weather.hpp"
#include "orion/activity_panel.hpp"
#include "orion/whats_new.hpp"
#include "platform/ps5/system.hpp"
#include "ui/components/carousel.hpp"
#include "ui/components/grid.hpp"
#include "ui/components/keyboard.hpp"
#include "ui/components/dialog.hpp"
#include "ui/components/menu.hpp"
#include "ui/components/select.hpp"
#include "ui/components/tabs.hpp"
#include "ui/glyphs.hpp"
#include "ui/motion.hpp"
#include "ui/widgets.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <atomic>
#include <chrono>
#include <deque>
#include <memory>
#include <optional>
#include <mutex>
#include <string>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <sys/stat.h>

namespace hui::concepts
{

using i18n::tr;
using i18n::trf;

namespace
{

using gfx::Color;
using gfx::Rect;
using library::Title;

constexpr float kMargin = 96.0f;
constexpr float kTabsTop = 204.0f;
constexpr float kTabEdge = 76.0f;     // room for L1 (and R1 after the tabs)
constexpr float kTabsWidth = 1180.0f; // the tab bar between them
// ORION's title ID since 01.103.000. Another app had PPSA99061 in a catalog
// first, so ORION moved: an ORION still on PPSA99061 installs a release built
// as PPSA99062 beside itself, the player deletes the old tile and opens the
// new one (everything else lives in /data/orion and comes along).
constexpr const char *kNextTitleId = "PPSA99062";
constexpr float kSortWidth = 330.0f; // the sort picker in the header
constexpr float kViewWidth = 250.0f; // the view picker, left of it
constexpr float kGridTop = 280.0f;
constexpr float kSubTop = 262.0f;                  // the systems' row under the Emulators tab
constexpr float kSubRoom = 56.0f;                  // how far the covers move down for it
constexpr const char *kEmulatorsTab = "emulators"; // its key
constexpr const char *kHiddenTab = "hidden";       // the titles the player hid, last
constexpr float kContinueRoom = 196.0f;    // the Continue playing row over the All tab's covers
constexpr std::size_t kContinueCount = 10; // titles in it
constexpr float kGridBottom = 972.0f;
// Seven columns keep two whole rows in view, so scrolling never leaves a
// single row alone on the screen.
constexpr int kColumns = 7;
constexpr std::size_t kMaxQuery = 40; // bytes
constexpr std::size_t kMaxName = 24;  // bytes, as orion::LibraryPrefs keeps them
constexpr std::size_t kMaxPath = 160; // bytes, as orion::valid_art_dir takes them
// The launch helper shipped in the app folder, and the console's ELF loader.
constexpr const char *kLauncherPath = "/app0/assets/payloads/orion-launcher.elf";
constexpr int kLoaderPort = 9021;
// The rest-mode watcher, which ORION sends itself (payload/resume).
constexpr const char *kResumePath = "/app0/assets/payloads/orion-resume.elf";
// The reader of the system's play time, sent once as ORION starts (payload/playtime).
constexpr const char *kPlaytimePath = "/app0/assets/payloads/orion-playtime.elf";
// The go-between that hands a package to the console's installer (payload/pkginstall).
constexpr const char *kPkgInstallPath = "/app0/assets/payloads/orion-pkginstall.elf";
// The server that shares the console's drives with PCs (payload/smbshare).
constexpr const char *kSmbSharePath = "/app0/assets/payloads/orion-smbshare.elf";
constexpr float kHoldToDelete = 1.5f; // seconds of Cross on Delete
// The launch helper reads a request of 4 KiB; a game's path is one line of it.
constexpr std::size_t kMaxRequestPath = 1024;
// The FTP server payload players commonly run (ftpsrv): it can read what
// ORION's sandbox cannot, the system's copies of home-screen pictures.
constexpr int kFtpPort = 2121;
// Continue's config for one start, as RetroArch sees it (its folder is /app0).
constexpr const char *kContinueConfig = "/app0/orion-continue.cfg";
// The band down the left of an older Game Boy Advance box, as a share of its width.
constexpr float kGbaBand = 0.2f;
// Games without box art a run looks for by itself (Find box art now: all).
constexpr std::size_t kArtPerRun = 300;
// How long Circle is held to close ORION.
constexpr float kHoldToExit = 1.2f;
// The search panel sits under the first row of covers, so the results of
// what is typed stay in view above it.
constexpr Rect kSearchPanel{544.0f, 590.0f, 832.0f, 378.0f};
constexpr Rect kSearchField{560.0f, 606.0f, 800.0f, 56.0f};
constexpr Rect kKeysRect{560.0f, 670.0f, 800.0f, 290.0f};

// The built-in shelves, by the key library.json remembers them with.
struct Shelf
{
    const char *key;
    const char *name;
};
constexpr Shelf kShelves[] = {
    {"all", i18n::marked("All")},
    {"games", i18n::marked("Games")},
    {"homebrew", i18n::marked("Homebrew")},
    {"media", i18n::marked("Media")},
    {"favourites", i18n::marked("Favourites")},
};

// In the order of orion::kSortKeys.
enum class Sort : int
{
    name,
    name_reversed,
    recent,
    platform,
    tag,
    played,
    most_played,
    largest,
    smallest,
    custom,
};

// What the on-screen keyboard is typing into.
enum class Typing : std::uint8_t
{
    none,
    search,
    new_tab,           // from Settings > Tabs > New tab
    new_tab_for_title, // from a title's menu: the title moves into it
    rename_tab,
    rename_title,        // from a title's menu
    theme_name,          // from Settings > Save as new theme
    art_folder,          // from Settings > Box art > Your own folder
    rom_folder,          // from Settings > Storage > Add a ROM folder
    grid_key,            // from Settings > Box art > SteamGridDB key
    art_name,            // from a title's menu: the name SteamGridDB is asked for
    romm_url,            // from Settings > Emulators > RomM server
    romm_code,           // from Settings > Emulators > Pair with RomM
    romm_search,         // from the RomM Games screen: words to look for
    new_label,           // from Settings > Labels > New label
    new_label_for_title, // from a title's menu: the title wears it
    rename_label,        // from a label's page in Settings
    share_address,       // from Settings > Network drives > Add: its address,
    share_user,          // then the user (empty: a guest),
    share_password,      // then the password (shown as stars)
    console_user,        // from Settings > Network drives > This console: its user name
    console_password,    // and its password (shown as stars)
    local_name,
    payload_catalog_search,
    payload_catalog_url,
};

// Tags of the menu items.
enum : int
{
    kItemFavourite = 1,
    kItemNewTab,
    kItemUnplace,
    kItemLaunch,
    kItemHide,
    kItemSelect,     // Select several: ticks titles, then moves them together
    kItemArrange,    // Move within this tab: the title's place in the tab's own order
    kItemSelectDone, // the selection's menu: stop selecting
    kItemPlayWith,
    kItemRemove,
    kItemRemoveHome,
    kItemRemoveErase,
    kItemRemoveRom,
    kItemHdArt,
    kItemRename,
    kItemPicture,    // Choose picture…
    kItemOwnPicture, // Use its own picture
    kItemFindArt,    // Find other art… (SteamGridDB)
    kItemMusic,      // Choose music…
    kItemOwnMusic,   // Use its own music
    kItemPickUp,     // the picture browser: up one folder
    kItemPickMore,   // its next page
    kItemPickLess,   // its page before
    kItemMoveMenu,   // Move to tab…: the list of tabs
    kItemDetails,    // Details…: the title's page
    kItemHubContent,
    kItemFindArtName,    // Find art by name… (SteamGridDB)
    kItemContinue,       // Continue from the last save state (RetroArch)
    kItemLabelMenu,      // Label…: ORION's label, then the player's
    kItemLabelOwn,       // ORION's label again
    kItemNewLabel,       // New label…: typed, then worn
    kItemInstallUp,      // the install browser: up one folder
    kItemInstallMore,    // its next page
    kItemInstallLess,    // its page before
    kItemInstallHere,    // Install this game folder
    kItemInstallMissing, // Install every package here that is not in
    kItemSelFavourite,   // the selection's menu: star (or unstar) them all
    kItemSelHide,        // hide them all, or show them again on Hidden
    kItemSelDelete,      // Delete…: every one that can be
    kItemSelAll,         // tick every title in the tab, or untick them all
    kItemCopyMenu,       // Also show in…: the player's tabs
    kItemUncopy,         // Remove from this tab, where it is a copy
    kItemPageMore,       // a paged menu of tabs or labels: its next page
    kItemPageLess,       // its page before
    kItemCheatRunnerCheats,
    kItemCheatRunnerPatches,
    kItemCheatRunnerDownloadCheats,
    kItemCheatRunnerDownloadPatches,
    kItemCheatRunnerAutoCheats,
    kItemCheatRunnerAutoPatches,
    kItemCheatRunnerExtraCheats,
    kItemCheatRunnerExtraPatches,
    kItemMove = 100,          // + the tab's index
    kItemShelf = 250,         // + a built-in shelf's index in kShelves
    kItemPlayer = 300,        // 0: the default, then 1 + an index in library::players_for
    kItemPickPlace = 500,     // + an index in pick_places_
    kItemPickDir = 1000,      // + an index in pick_dirs_
    kItemPickFile = 3000,     // + an index in pick_files_
    kItemLabel = 5000,        // + an index in custom_labels()
    kItemLabelBuiltin = 5400, // + an index in every_label()
    kItemInstallPlace = 6000, // + an index in install_places_
    kItemInstallItem = 6100,  // + an index in install_entries_
    kItemFoundServer = 11000, // + an index in found_servers_
    kItemFoundShare = 11500,  // + an index in found_shares_
    kItemTabPlace = 12000, // where a new tab goes: 0 the tab bar, else 1 + an index in place_keys_
    kItemCheatRunnerEntry = 15000,
    kItemCopyGameSettings = 16000,
    kItemRetroOption = 18000,
    kItemCopy = 13000, // + the tab's index: shown there too (or not any more)
};

// The picture browser shows this many folders and pictures at a time: the
// menu does not scroll.
constexpr int kPickPage = 10;
// The menus of the player's tabs and labels show this many at a time, with
// Back… and More… around them and room left for the menu's other rows
// (issue #33: past the first page, tabs could not be chosen at all).
constexpr int kMenuPage = 8;

// Which paged menu Back… and More… turn the page of.
enum class PagedMenu : std::uint8_t
{
    none,
    move,  // Move to tab…
    copy,  // Also show in…
    label, // Label…
    place, // where a new tab goes
};
constexpr std::size_t kPickMost = 1500; // entries read from one folder

constexpr const char *kTechniques[] = {
    "Reads the console's library the way ShadowMountPlus does: folders, images, icon cache",
    "Shelves from the metadata itself: DRM-free titles are homebrew, the Media area is media",
    "Custom tabs and placements, the last tab and the sort kept in library.json",
    "A look edited live in Settings and kept in theme.json, over any base theme",
    "Live search from the on-screen keyboard; the grid filters as you type",
    "Launches through a helper payload, since a title cannot start while Limitless is in front",
    "Logs every launch step, Limitless's and the helper's, to launch.txt",
};

constexpr app::TourStep kTour[] = {
    {0.3f, 0, Direction::none, "hub"},
    {0.2f, 0, Direction::none, "emulator-shelf"},
    {0.3f, action_bit(Action::confirm)},
    {0.9f, 0, Direction::none, "platform-library"},
    {0.3f, action_bit(Action::jump_next)},
    {0.4f, 0, Direction::none, "cheatrunner-menu"},
    {0.3f, action_bit(Action::back)},
    {0.3f, action_bit(Action::west)},
    {0.5f, 0, Direction::none, "game-options"},
    {0.3f, action_bit(Action::back)},
    {0.3f, action_bit(Action::back)},
    {0.4f, 0, Direction::none, "collapsed-tabs"},
    {0.4f, action_bit(Action::north)},
    {0.6f, 0, Direction::none, "hub-search"},
    {0.4f, action_bit(Action::back)},
    {0.7f, action_bit(Action::confirm), Direction::none, "hub-search-details"},
    {0.4f, action_bit(Action::back)},
    {0.4f, action_bit(Action::back)},
    {0.2f, 0, Direction::down},
    {0.2f, 0, Direction::down},
    {0.2f, 0, Direction::right},
    {0.2f, 0, Direction::right},
    {0.3f, action_bit(Action::confirm)},
    {0.6f, 0, Direction::none, "manage-games"},
    {0.3f, action_bit(Action::back)},
    {0.3f, action_bit(Action::r3)},
    {0.8f, 0, Direction::none, "settings"},
};

// iOS-like clear glass for the search keyboard: keys of frosted white at low
// opacity with white lettering, the focused one lit almost solid white, and
// no tint from the page, so it floats over the sky instead of sitting on it.
ui::Theme clear_glass(const ui::Theme &base)
{
    ui::Theme t = base;
    t.surface = Color::rgb(0xffffff, 0.1f);
    t.surface_high = Color::rgb(0xffffff, 0.16f);
    t.secondary = Color::rgb(0xffffff, 0.12f);
    t.on_secondary = Color::rgb(0xffffff);
    t.text = Color::rgb(0xffffff);
    t.text_muted = Color::rgb(0xffffff, 0.72f);
    t.primary = Color::rgb(0xffffff, 0.92f);
    t.on_primary = Color::rgb(0x0a0c16);
    t.accent = Color::rgb(0xffffff);
    t.outline = Color::rgb(0xffffff, 0.16f);
    t.focus = Color::rgb(0xffffff);
    t.light = Color::rgb(0xffffff, 0.34f);
    t.shadow = Color::rgb(0x000000, 0.25f);
    return t;
}

// h, s and v in 0..1.
Color hsv(float h, float s, float v)
{
    const float sector = h * 6.0f;
    const float chroma = v * s;
    const float x = chroma * (1.0f - std::fabs(std::fmod(sector, 2.0f) - 1.0f));
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    switch (static_cast<int>(sector) % 6)
    {
    case 0:
        r = chroma, g = x;
        break;
    case 1:
        r = x, g = chroma;
        break;
    case 2:
        g = chroma, b = x;
        break;
    case 3:
        g = x, b = chroma;
        break;
    case 4:
        r = x, b = chroma;
        break;
    default:
        r = chroma, b = x;
        break;
    }
    const float m = v - chroma;
    return Color{r + m, g + m, b + m, 1.0f};
}

// FNV-1a of the ID, then a finaliser: IDs differ only in their last digits,
// and without the mixing neighbouring IDs land on neighbouring hues.
Color hashed_color(const std::string &id, float saturation, float value)
{
    std::uint32_t hash = 2166136261u;
    for (char c : id)
        hash = (hash ^ static_cast<unsigned char>(c)) * 16777619u;
    hash ^= hash >> 16;
    hash *= 0x7feb352du;
    hash ^= hash >> 15;
    hash *= 0x846ca68bu;
    hash ^= hash >> 16;
    const float hue = static_cast<float>(hash % 360u) / 60.0f;
    const float chroma = value * saturation;
    const float x = chroma * (1.0f - std::fabs(std::fmod(hue, 2.0f) - 1.0f));
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    switch (static_cast<int>(hue))
    {
    case 0:
        r = chroma, g = x;
        break;
    case 1:
        r = x, g = chroma;
        break;
    case 2:
        g = chroma, b = x;
        break;
    case 3:
        g = x, b = chroma;
        break;
    case 4:
        r = x, b = chroma;
        break;
    default:
        r = chroma, b = x;
        break;
    }
    const float m = value - chroma;
    return Color{r + m, g + m, b + m, 1.0f};
}

// Up to two letters: the initials of the first two words.
std::string monogram(const std::string &name)
{
    std::string letters;
    bool start = true;
    for (char c : name)
    {
        const bool letter = std::isalnum(static_cast<unsigned char>(c)) != 0;
        if (letter && start)
        {
            letters += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            if (letters.size() == 2)
                break;
        }
        start = !letter;
    }
    return letters;
}

// emulator: the app that plays a game for an emulator ("RetroArch").
// A RomM game's file is on the console once it was played (downloaded).
bool game_file_here(const std::string &path)
{
    struct stat info = {};
    return !path.empty() && ::stat(path.c_str(), &info) == 0;
}

std::string describe(const Title &title, const std::string &emulator)
{
    if (title.is_rom() && !title.remote.empty() && !game_file_here(title.path))
        return library::short_system_name(title.system) + "  ·  " +
               (title.remote.rfind(orion::kShareScheme, 0) == 0 ? tr("On a network drive")
                                                                : tr("On RomM"));
    if (title.is_rom())
        return library::short_system_name(title.system) + "  ·  " + emulator;
    std::string text = library::platform_name(title.platform);
    if (!text.empty())
        text += "  ·  ";
    text += title.source == library::Source::image       ? tr("Image")
            : title.source == library::Source::installed ? tr("Installed")
            : title.source == library::Source::payload   ? tr("ELF program")
                                                         : tr("Folder");
    return text;
}

const char *shelf_name(library::Shelf shelf)
{
    switch (shelf)
    {
    case library::Shelf::games:
        return i18n::marked("Game");
    case library::Shelf::homebrew:
        return i18n::marked("Homebrew");
    case library::Shelf::media:
        return i18n::marked("Media");
    }
    return "";
}

std::string folded(std::string_view text)
{
    std::string out(text);
    for (char &c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// In the order of orion::kViewKeys.
enum class View : int
{
    grid,
    cases,
    list,
};

View view_of(const std::string &key)
{
    for (int i = 0; i < orion::kViewCount; ++i)
    {
        if (key == orion::kViewKeys[i])
            return static_cast<View>(i);
    }
    return View::grid;
}

Sort sort_of(const std::string &key)
{
    for (int i = 0; i < orion::kSortCount; ++i)
    {
        if (key == orion::kSortKeys[i])
            return static_cast<Sort>(i);
    }
    return Sort::name;
}

// A colour brighter by a factor, for clouds drawn from the nebula's colours.
Color lifted(Color colour, float factor)
{
    return Color{std::min(1.0f, colour.r * factor), std::min(1.0f, colour.g * factor),
                 std::min(1.0f, colour.b * factor), 1.0f};
}

// A menu row with just a label (MenuItem holds strings, so it is filled field
// by field rather than brace-initialised in part).
ui::MenuItem menu_item(std::string label)
{
    ui::MenuItem item;
    item.label = std::move(label);
    return item;
}

class Library final : public app::Concept
{
  public:
    explicit Library(app::Context &context, bool grid_fixture = false)
        : context_(context), prefs_(orion::load_prefs(context.library.state_dir)),
          favourites_(library::load_favourites(context.library.state_dir)),
          plays_(load_plays(context.library.state_dir)),
          sizes_(orion::read_sizes(context.library.state_dir))
    {
        tabs_.style.kind = ui::TabKind::pill;
        tabs_.style.focus_zoom = 0.04f;
        tabs_.style.height = 52.0f;
        tabs_.style.text_size = 21.0f;
        tabs_.style.badge_size = 16.0f;
        tabs_.style.padding = 20.0f;
        tabs_.style.on_page = true;
        tabs_.style.focus_ring = false;
        // Between L1 and R1, which say there is more to either side.
        tabs_.set_bounds({kMargin + kTabEdge, kTabsTop, kTabsWidth, 56.0f});
        // The systems, when they share the Emulators tab: a lighter row.
        subtabs_.style.kind = ui::TabKind::underline;
        subtabs_.style.focus_zoom = 0.04f;
        subtabs_.style.track = false;
        subtabs_.style.height = 42.0f;
        subtabs_.style.text_size = 19.0f;
        subtabs_.style.badge_size = 14.0f;
        subtabs_.style.padding = 16.0f;
        subtabs_.style.thickness = 3.0f;
        subtabs_.style.on_page = true;
        subtabs_.style.focus_ring = false;
        subtabs_.set_bounds({kMargin + kTabEdge, kSubTop, kTabsWidth, 44.0f});

        // The tab's order, at the header's right.
        sort_.style.label = ui::SelectLabel::none;
        sort_.style.field_height = 50.0f;
        sort_.style.value_size = 22.0f;
        sort_.style.padding = 18.0f;
        sort_.style.on_page = true;
        sort_.style.max_rows = 7;
        sort_.style.row_height = 52.0f;
        sort_.style.option_size = 22.0f;
        sort_.set_bounds({gfx::kVirtualWidth - kMargin - kSortWidth, 132.0f, kSortWidth, 50.0f});
        sort_.set_limits({0.0f, 0.0f, gfx::kVirtualWidth, gfx::kVirtualHeight - 60.0f});
        view_pick_.style = sort_.style;
        view_pick_.style.max_rows = 4;
        view_pick_.set_bounds({sort_.bounds().x - 16.0f - kViewWidth, 132.0f, kViewWidth, 50.0f});
        view_pick_.set_limits({0.0f, 0.0f, gfx::kVirtualWidth, gfx::kVirtualHeight - 60.0f});

        grid_.style.columns = kColumns;
        grid_.style.gap_x = 28.0f;
        grid_.style.gap_y = 30.0f;
        // Every edge refuses, as the home screen's own grids do, but the top
        // one: up from the first row goes to the sort picker.
        grid_.style.wrap = ui::GridWrap::none;
        grid_.style.exits.up = true;
        grid_.style.card.title_size = 22.0f;
        grid_.style.card.subtitle_size = 17.0f;
        grid_.style.card.badge_corner = ui::CardCorner::top_right;
        grid_.style.card.glow = true;
        grid_.art = [this](ui::Canvas &canvas, const Rect &art, float radius,
                           const ui::CardItem &item, float focus)
        {
            if (view() == View::cases)
                draw_case(canvas, art, item, focus);
            else
                draw_art(canvas, art, radius, item, focus);
        };
        grid_card_ = grid_.style.card;
        cases_.art = grid_.art;
        grid_.set_bounds(
            {kMargin, kGridTop, gfx::kVirtualWidth - 2.0f * kMargin, kGridBottom - kGridTop});

        // Continue playing: small covers in a row, the name under each.
        continue_.title = tr("Continue playing");
        continue_.style.title_size = 20.0f;
        continue_.style.title_gap = 10.0f;
        continue_.style.counter = false;
        continue_.style.item_width = 118.0f;
        continue_.style.gap = 20.0f;
        continue_.style.peek = 0.0f;
        continue_.style.card.art_aspect = 1.0f;
        continue_.style.card.title_size = 16.0f;
        continue_.style.card.subtitle_size = 0.0f;
        continue_.style.card.text_gap = 8.0f;
        continue_.style.card.focus_scale = 1.04f;
        continue_.style.card.glow = true;
        continue_.art = grid_.art;
        continue_.set_bounds(
            {kMargin, kGridTop - 6.0f, gfx::kVirtualWidth - 2.0f * kMargin, kContinueRoom});

        keys_.style.bindings = ui::KeyboardBindings::standard();
        keys_.style.bindings.done = Action::menu;
        keys_.set_bounds(kKeysRect);
        keys_.on_text = [this](std::string_view utf8) { type(utf8); };
        keys_.on_backspace = [this] { erase(); };

        menu_.set_bounds({kMargin, 120.0f, gfx::kVirtualWidth - 2.0f * kMargin, 900.0f});
        menu_.style.width = 420.0f;  // room for "Remove from home screen…"
        menu_.style.backing = 0.86f; // readable over bright covers
        menu_.style.scrim = 0.25f;

        // Every theme ORION can wear: the app's files, then the player's.
        const std::string &state = context_.library.state_dir;
        themes_.load(context_.library.themes_dir, state.empty() ? "" : state + "/themes");
        if (!state.empty() && !themes_.problems().empty())
        {
            std::string report;
            for (const std::string &problem : themes_.problems())
                report += problem + "\n";
            save::write_atomic(state + "/themes.txt", report);
        }
        look_ = orion::load_look(state, themes_);
        // The languages: ORION's files beside its themes, then the player's.
        {
            std::string builtin = context_.library.themes_dir;
            const std::size_t slash = builtin.rfind('/');
            builtin = slash == std::string::npos ? "lang" : builtin.substr(0, slash) + "/lang";
            languages_.load(builtin, state.empty() ? "" : state + "/lang");
            if (!state.empty() && !languages_.problems().empty())
            {
                std::string report;
                for (const std::string &problem : languages_.problems())
                    report += problem + "\n";
                save::write_atomic(state + "/languages.txt", report);
            }
            use_language();
        }
        settings_.set_themes(themes_);
        settings_.set_state_dir(state);
        art_folder_was_ = orion::art_folder(prefs_, state);
        settings_.set_emulator(context_.library.emulator);
        setup_.set_themes(themes_);
        setup_.set_emulator(context_.library.emulator);
        setup_.set_state_dir(state);
        setup_.set_titles(static_cast<int>(std::count_if(
            titles().begin(), titles().end(), [](const Title &t) { return !t.is_rom(); })));
        setup_.set_autostart_payload(autostart_payload());
        setup_.set_tabs(every_tab());
        setup_.set_games(setup_games());
        setup_.set_background(!background_file().empty());
        // An install that ends the app leaves its last step in shares.txt.
        game_install_.set_log([dir = context_.library.state_dir](const std::string &line)
                              { orion::log_share(dir, line); });
        // Where the folder browser starts; the ones not plugged in are left out.
        set_browse_places();
        settings_.set_app_settings(context_.settings);
        settings_.set_autostart_payload(autostart_payload());
        // A console that has not been set up yet starts on the setup.
        // ORION keeps everything in /data/orion. A title's sandbox has /data
        // only when ShadowMountPlus mounts it there (its sandbox watcher,
        // backport_fakelib); without it nothing can be saved or launched,
        // and the setup would come back on every start. Say so plainly.
        data_missing_ = sys::on_console() && (context_.library.state_dir.empty() ||
                                              !save::ensure_directory(context_.library.state_dir));
        if (data_missing_)
            sys::notify(tr("Limitless cannot reach /data: update ShadowMountPlus, keep its "
                           "backport_fakelib on and turn BackPork off"));
        setup_pending_ = context_.library.offer_setup && !prefs_.setup_done && !data_missing_;
        restyle();
        // ORION reopens where it was left, when asked to.
        std::string start = prefs_.reopen_last_tab ? prefs_.last_tab : std::string("all");
        // A removal the launch helper did while ORION was closed.
        take_remove_result();
        take_update_result();
        tidy_update_folder();
        start_resume_watcher();
        watcher_sent_ = prefs_.reopen_after_rest;
        read_hover_music();
        take_new_title_id();
        if (!own_title_id().empty())
            settings_.set_title_id(own_title_id());
        settings_.set_grid_key(!grid_key().empty());
        show_romm_state();
        // The key page: the SteamGridDB key typed on a phone or PC; a network
        // drive added there is tried first.
        key_page_.set_share_check(sys::smb_list);
        if (sys::on_console() && !data_missing_ && !context_.library.state_dir.empty() &&
            key_page_.start(context_.library.state_dir))
        {
            const std::string address = orion::local_address();
            if (!address.empty())
                settings_.set_key_page("http://" + address + ":" +
                                       std::to_string(orion::kKeyPagePort));
        }
        else if (!sys::on_console())
            settings_.set_key_page("http://192.168.1.20:" + std::to_string(orion::kKeyPagePort));
        index_titles();
        rebuild_tabs(start);
        restyle();
        rebuild();
        // RetroArch's own files, if the launch helper could not put them back
        // after a game (library/emulators.hpp): ORION does it now.
        if (const library::EmulatorApp *retroarch = context_.library.emulator.app("retroarch"))
        {
            put_back(retroarch->root + "/args.txt");
            put_back(retroarch->root + "/test-run.txt");
            put_back(retroarch->root + "/config/frontend.cfg"); // earlier builds
        }
        generation_ = context_.library.generation;
        const bool returning = !state.empty() && file_exists(state + "/return-selection.txt");
        payload_autoload_checked_ = returning;
        startup_returning_ = returning;
        if (returning)
            age_ = kStartupSeconds;
        if (grid_fixture)
            hub_mode_ = -2;
        else
            restore_hub_selection();
        // New games for an emulator look for their box art in the background.
        if (prefs_.auto_art && sys::on_console())
        {
            sys::art_trace("Limitless started; looking for box art", true);
            start_art(false);
        }
        // Requests are read once, by a helper that cannot remove them: any
        // still here are leftovers, never to be taken for new ones.
        if (sys::on_console())
        {
            std::remove((state + "/launch-request.txt").c_str());
            std::remove((state + "/backdrop-request.txt").c_str());
        }
        if (prefs_.game_backgrounds && sys::on_console())
            request_backdrops();
        if (sys::on_console())
            save::ensure_directory("/data/LIMITLESS");
        if (hub_mode_ != -2 && !context_.settings.reduced_motion)
        {
            const auto &themes = context_.library.themes_dir;
            const auto slash = themes.rfind('/');
            const std::string assets = slash == std::string::npos ? "" : themes.substr(0, slash);
            const char *video = returning ? "/boot.mp4" : "/splashscreen.mp4";
            for (const auto &path :
                 {selected_video(returning ? "launch" : "startup"),
                  state.empty() ? "" : state + video,
                  state.empty() ? "" : state + (returning ? "/bootafter.mp4" : "/first boot.mp4"),
                  state.empty() || returning ? "" : state + "/splash.mp4",
                  assets.empty() ? "" : assets + video,
                  assets.empty() || returning ? "" : assets + "/splash.mp4"})
                if (!path.empty() && file_exists(path))
                {
                    context_.background_video_path = path;
                    context_.background_video_once = true;
                    context_.background_video_speed = returning ? 2.0f : 1.0f;
                    context_.background_video_finished = false;
                    break;
                }
        }
        context_.wallpaper_path = background_file();
        if (sys::on_console())
            request_icons();
        // Installed packages and images mounted from elsewhere.
        if (sys::on_console() && !state.empty())
            registered_.start(state, ftp_port());
    }

    // ---- sharper pictures for the console's titles ----
    // ShadowMountPlus keeps 128-pixel icons of the games it mounts from
    // images; the home screen has the 512-pixel icon0.png in
    // /user/appmeta/<ID>/. It is copied once, through the console's FTP
    // server, to <state>/icons/<ID>.png (or <ID>.none when there is none),
    // and shown from there (library::prefer_saved_icons).
    std::string icon_folder() const
    {
        return context_.library.state_dir + "/icons";
    }

    void request_icons()
    {
        if (context_.library.state_dir.empty())
            return;
        const std::string folder = icon_folder();
        std::vector<std::string> ids;
        for (const Title &title : titles())
        {
            struct stat info = {};
            // A copy made before is in the run too: it is fetched again when
            // the system's picture changed (orion/backdrop_copies.hpp).
            const bool copied = ::stat((folder + "/" + title.id + ".png").c_str(), &info) == 0;
            if (title.is_rom() ||
                (!copied && title.icon.find("/icon-cache/") == std::string::npos) ||
                ::stat((folder + "/" + title.id + ".none").c_str(), &info) == 0)
                continue;
            ids.push_back(title.id);
        }
        if (!ids.empty())
            icons_waiting_ = std::move(ids); // after the backgrounds: one FTP run at a time
    }

    // False while a run is going.
    bool start_icon_copies(std::vector<std::string> ids)
    {
        if (icon_copies_.running() || backdrop_copies_.running() ||
            !orion::make_directories(icon_folder()))
            return false;
        icon_ids_ = ids;
        return icon_copies_.start(std::move(ids), icon_folder(), ftp_port(), {"/icon0.png"});
    }

    // Starts the waiting run when the FTP server is free; reports what a run
    // copied, so the covers show it at once.
    void poll_icon_copies()
    {
        if (!icons_waiting_.empty() && start_icon_copies(icons_waiting_))
            icons_waiting_.clear();
        if (icon_ids_.empty() || icon_copies_.running())
            return;
        for (const std::string &id : icon_ids_)
        {
            const std::string path = icon_folder() + "/" + id + ".png";
            struct stat info = {};
            if (::stat(path.c_str(), &info) == 0)
                context_.new_icons.emplace_back(id, path);
        }
        icon_ids_.clear();
    }

    // Titles with no home-screen picture in their own folder: the launch
    // helper, outside the sandbox, copies the system's into ORION's
    // backdrops folder. Each title is asked about once (<ID>.png or <ID>.none).
    // Where the copies of the system's pictures go: ORION's own folder.
    std::string backdrop_folder() const
    {
        return context_.library.state_dir + "/backdrops";
    }

    // Titles with no home-screen picture in their own folder get the
    // system's, fetched through the console's FTP server (orion/backdrop_copies.hpp).
    // Each title is asked about once (<ID>.png or <ID>.none).
    // "The system has none" is not for ever: a game just installed gets its
    // pictures a while later (a console showed two games marked so, their
    // pic0.png there the next day). An answer this old is asked again.
    static constexpr std::time_t kNoneFor = 12 * 60 * 60;

    // Whether <file>.none says "none" still: there, and younger than kNoneFor.
    static bool still_none(const std::string &file)
    {
        struct stat info = {};
        if (::stat(file.c_str(), &info) != 0)
            return false;
        if (std::time(nullptr) - info.st_mtime < kNoneFor)
            return true;
        std::remove(file.c_str());
        return false;
    }

    void request_backdrops()
    {
        if (context_.library.state_dir.empty() || backdrop_copies_.running())
            return;
        const std::string folder = backdrop_folder();
        std::vector<std::string> ids;
        for (const Title &title : titles())
        {
            if (title.is_rom())
                continue;
            struct stat info = {};
            const auto exists = [&](const std::string &file)
            { return ::stat(file.c_str(), &info) == 0; };
            if (title.source == library::Source::folder &&
                (exists(title.path + "/sce_sys/pic0.png") ||
                 exists(title.path + "/sce_sys/pic1.png")))
                continue;
            if (still_none(folder + "/" + title.id + ".none"))
                continue;
            ids.push_back(title.id);
        }
        // A run that never ended (ORION closed, or worse, during it) leaves
        // its marker: then this start does without, so a failing fetch can
        // never keep ORION from opening.
        const std::string marker = folder + "/.fetching";
        struct stat info = {};
        if (::stat(marker.c_str(), &info) == 0)
        {
            std::remove(marker.c_str());
            sys::art_trace("background copies skipped: the last run did not finish");
            return;
        }
        if (!ids.empty())
        {
            // ORION's payload copies them too, with no FTP server.
            std::string want;
            for (const std::string &id : ids)
                want += "pic0 " + id + "\n";
            save::write_atomic(context_.library.state_dir + "/system-want.txt", want);
        }
        if (!ids.empty() && orion::make_directories(folder) &&
            save::write_atomic(marker, "").empty())
            backdrop_copies_.start(std::move(ids), folder, ftp_port());
    }

    const app::ConceptInfo &info() const override
    {
        static const app::ConceptInfo kInfo{
            "library",
            "Library",
            "Every title on this console, as ShadowMountPlus sees it",
            "src/concepts/library.cpp",
            audio::SoundSet::glass,
            Color::rgb(0x8fe3ff), // ORION's accent
            kTechniques,
        };
        return kInfo;
    }

    void enter() override
    {
        age_ = 0.0f;
        gameplay_focus_.clear();
        gameplay_dwell_ = 0.0f;
        grid_.enter();
    }

    void update(const InputFrame &input, float dt, app::Feedback &feedback) override
    {
        // The app scanned the emulators again: indices into the titles are
        // stale until everything is rebuilt.
        if (context_.library.generation != generation_)
        {
            generation_ = context_.library.generation;
            index_titles();
            if (std::exchange(scan_asked_, false))
                emulators_scanned(feedback);
            else
                library_changed();
        }
        // The song playing now, for Settings, Sound.
        if (context_.now_playing != now_playing_)
        {
            now_playing_ = context_.now_playing;
            settings_.set_now_playing(now_playing_);
            if (settings_.is_open() && settings_.section() == orion::SettingsPanel::Section::sound)
                settings_.refresh(look_, prefs_);
        }
        const bool was_starting = starting_up();
        age_ += dt;
        clock_ += dt;
        if (was_starting)
        {
            const bool skip = input.is_pressed(Action::confirm) || input.is_pressed(Action::back);
            if (context_.background_video_once &&
                (skip || context_.background_video_finished || context_.background_video_failed ||
                 (age_ >= (startup_returning_ ? kStartupSeconds + 1.0f : 4.0f) &&
                  context_.background_video_texture == 0)))
            {
                context_.background_video_once = false;
                context_.background_video_speed = 1.0f;
                context_.background_video_path.clear();
                if (!context_.background_video_failed || startup_returning_)
                    age_ = kStartupSeconds;
                else
                    age_ = 0.0f;
            }
            if (skip)
                age_ = kStartupSeconds;
            return;
        }
        weather_.set_kind(
            static_cast<orion::Weather::Kind>(orion::picture_effect_index(prefs_.picture_effect)));
        constexpr float weather_speeds[] = {0.5f, 1.0f, 1.75f};
        weather_.update(dt * weather_speeds[std::clamp(prefs_.weather_speed, 0, 2)],
                        context_.settings.reduced_motion || !shown_.motion);
        // A message waiting (the new title ID), once nothing else is up.
        if (!info_title_.empty() && clock_ > 1.5f && !dialog_.is_open() && !setup_.is_open() &&
            !settings_.is_open() && !menu_.is_open() && game_profile_id_.empty() &&
            typing_ == Typing::none)
        {
            ui::DialogContent content;
            content.icon = ui::StatusKind::info;
            content.title = std::exchange(info_title_, std::string());
            content.body = std::exchange(info_body_, std::string());
            content.buttons = {{tr("OK"), ui::ButtonKind::primary, false}};
            dialog_info_ = true;
            dialog_.open(std::move(content), feedback);
        }
        update_title_music(dt);
        follow_backdrop(dt);
        poll_art(feedback);
        poll_icon_copies();
        follow_install(feedback);
        follow_share_check(feedback);
        follow_finder(feedback);
        follow_package(feedback);
        follow_payload_catalog();
        start_payload_autoload();
        follow_local_files(feedback);
        follow_emulator_release(feedback);
        follow_uninstall(feedback);
        follow_program(feedback);
        if (registered_.take_finished() && registered_.result().changed)
            context_.registered_changed = true;
        const bool reduced = context_.settings.reduced_motion;
        if (reduced != reduced_)
        {
            reduced_ = reduced;
            restyle();
        }

        const bool browsing = !prefs_.launcher_lock && hub_mode_ == -1 && typing_ == Typing::none &&
                              !menu_.is_open() && !settings_.is_open() && !setup_.is_open() &&
                              !dialog_.is_open();
        const bool back_held = (input.held & action_bit(Action::back)) != 0;
        if (browsing && input.is_pressed(Action::back))
            hold_armed_ = true;
        if (!back_held || !browsing)
            hold_armed_ = false;
        hold_back_ = hold_armed_ ? hold_back_ + dt : 0.0f;
        if (hold_back_ >= kHoldToExit && !context_.exit_requested)
        {
            context_.exit_requested = true;
            feedback.play(audio::Cue::back);
        }

        if (setup_pending_)
        {
            setup_pending_ = false;
            setup_.open(look_, prefs_, feedback);
        }
        // One layer has the input: the keyboard, then a menu, then the setup
        // or Settings, then the library itself. Activity (L3) opens over any
        // of them but a question or the keyboard.
        poll_preview(feedback);
        poll_cheat_runner(feedback);
        activity_.set_jobs(jobs());
        const auto focus = hub_focus();
        if (!hub_launch_id_.empty())
        {
            if (input.is_pressed(Action::back))
            {
                hub_launch_id_.clear();
                stop_hub_launch_video();
                feedback.play(audio::Cue::back);
            }
            else
            {
                hub_launch_time_ -= dt;
                const bool video_done =
                    hub_launch_video_ &&
                    (context_.background_video_finished || context_.background_video_failed ||
                     (hub_launch_time_ < 29.0f && context_.background_video_texture == 0));
                if (video_done || hub_launch_time_ <= 0.0f)
                {
                    const std::string id = std::exchange(hub_launch_id_, std::string());
                    stop_hub_launch_video();
                    launch(id, feedback);
                }
            }
        }
        else if (activity_.is_open())
        {
            if (activity_.handle(input, feedback))
                activity_.close(feedback);
            if (activity_.take_clear())
                finished_.clear();
        }
        else if (!cheat_page_title_.empty())
            update_cheat_page(input, feedback);
        else if (input.is_pressed(Action::l3) && !dialog_.is_open() && typing_ == Typing::none &&
                 !previewing() && game_profile_id_.empty())
            activity_.open(feedback);
        else if (dialog_.is_open())
            update_dialog(input, dt, feedback);
        else if (previewing())
            update_preview(input, feedback);
        else if (typing_ != Typing::none)
            update_typing(input, feedback);
        else if (menu_.is_open())
            update_menu(input, feedback);
        else if (romm_browser_.is_open())
            update_romm_browser(input, feedback);
        else if (whats_new_.is_open())
        {
            if (whats_new_.handle(input, feedback))
                whats_new_.close(feedback);
        }
        else if (!game_profile_id_.empty())
            update_game_settings(input, dt, feedback);
        else if (details_.is_open())
            update_details(input, feedback);
        else if (setup_.is_open())
            update_setup(input, feedback);
        else if (settings_.is_open())
            update_settings(input, feedback);
        else if (hub_mode_ != -2)
            update_hub(input, dt, feedback);
        else if (input.is_pressed(Action::back) && query_.empty() && !selecting_ && !arranging_ &&
                 !header_focus_ && !sort_.is_open() && !view_pick_.is_open())
        {
            hub_mode_ = -1;
            feedback.play(audio::Cue::back);
        }
        else
            update_browse(input, feedback);
        hub_open_ = std::min(1.0f, hub_open_ + dt * 4.5f);
        hub_focus_age_ = focus != hub_focus() ? 0.0f : std::min(0.24f, hub_focus_age_ + dt);
        update_payload_import(feedback);
        follow_folder_delete(feedback);
        update_gameplay_preview(dt);
        update_background_video(dt);
        update_game_description(hub_mode_ >= 0 && hub_mode_ != kHubManage &&
                                        hub_mode_ != kHubMedia && hub_mode_ != kHubPayloads &&
                                        hub_mode_ != kHubHomebrew
                                    ? hub_title()
                                    : nullptr);
        follow_folder_measurement();
        if (hub_mode_ >= 0 && hub_mode_ != kHubManage)
        {
            const Title *title = hub_title();
            hub_title_bytes_ = title != nullptr ? size_of(*title) : 0;
            if (title && title->system == "Sony - PlayStation 3" && !folder_measurement_)
            {
                const int first =
                    std::max(0, std::min(hub_row_ - kHubVisibleRows / 2,
                                         static_cast<int>(hub_rows_.size()) - kHubVisibleRows));
                for (int i = first;
                     i < std::min(first + kHubVisibleRows, static_cast<int>(hub_rows_.size())) &&
                     !folder_measurement_;
                     ++i)
                    if (const auto *game = find_title(hub_rows_[i]))
                        size_of(*game);
            }
            update_hub_mods(title);
        }
        if (hub_mode_ != -2 &&
            (hub_time_.empty() || static_cast<int>(clock_) != static_cast<int>(clock_ - dt)))
        {
            const std::time_t now = std::time(nullptr);
            std::tm local{};
            if (::localtime_r(&now, &local) != nullptr)
            {
                char text[8];
                std::snprintf(text, sizeof(text), "%02u:%02u",
                              static_cast<unsigned>(local.tm_hour) % 24,
                              static_cast<unsigned>(local.tm_min) % 60);
                hub_time_ = text;
            }
        }

        if (hub_mode_ != -2 && clock_ >= next_network_check_)
        {
            next_network_check_ = clock_ + 3.0f;
            hub_network_ = sys::network_status();
            const auto address = sys::on_console() ? orion::local_address() : std::string();
            hub_ftp_ = address.empty() ? std::string()
                                       : "FTP " + address + ":" + std::to_string(ftp_port());
        }

        tabs_.update(dt);
        subtabs_.update(dt);
        grid_.set_active(!header_focus_ && !continue_focus_);
        grid_.update(dt);
        continue_.set_active(continue_focus_ && !header_focus_);
        continue_.update(dt);
        update_cases(dt);
        update_wide();
        sort_.set_active(header_focus_ && !header_on_view_);
        sort_.update(dt);
        view_pick_.set_active(header_focus_ && header_on_view_);
        view_pick_.update(dt);
        header_refusal_.update(dt);
        update_status(dt);
        update_updates();
        update_installer();
        if (update_waiting_ && !dialog_.is_open() && !menu_.is_open() && !settings_.is_open() &&
            !setup_.is_open() && typing_ == Typing::none && launch_pending_ <= 0.0f)
            ask_update(feedback);
        want_icons();
        keys_.update(dt);
        menu_.update(dt);
        dialog_.update(dt);
        settings_.update(dt);
        details_.update(dt);
        whats_new_.update(dt);
        activity_.update(dt);
        romm_browser_.update(dt);
        // After an update, once: what changed (orion/whats_new.hpp).
        if (!whats_new_checked_ && clock_ > 2.0f && !setup_.is_open() && !dialog_.is_open() &&
            info_title_.empty() && launch_pending_ <= 0.0f)
        {
            whats_new_checked_ = true;
            const orion::WhatsNewNotes notes = whats_new_notes();
            if (orion::show_whats_new(notes, context_.version, prefs_.whats_new_seen,
                                      prefs_.setup_done))
                whats_new_.open(notes, feedback);
            // Seen, or nothing to see (a new install): not asked again for it.
            // Only for this version's notes: a test build still numbered as
            // the last release must not mark the next one's notes seen.
            if (!notes.version.empty() && notes.version == context_.version &&
                prefs_.whats_new_seen != notes.version)
            {
                prefs_.whats_new_seen = notes.version;
                save_prefs();
            }
        }
        follow_drive_space();
        // The console's free space for the header: the last answer at once,
        // a fresh one asked for once ORION is up.
        if (!std::exchange(space_asked_, true))
        {
            show_drive_space();
            ask_drive_space();
        }
        follow_focused_size();
        follow_system_play_time();
        follow_console_share();
        follow_romm(feedback);
        follow_shares(feedback);
        // A network drive added on a phone or PC: its games are looked for.
        if (key_page_.take_shares_changed())
        {
            refresh_shares();
            scan_shares(feedback, true);
        }
        if (key_page_.take_saved())
        {
            // Either form: the SteamGridDB key, or RomM's address and a code
            // to pair with (exchanged here, where the network calls are).
            const std::string &state = context_.library.state_dir;
            const std::string key = orion::read_service_key(state, orion::kSteamGridDb);
            const std::string code = orion::read_service_key(state, orion::kRommPairCode);
            show_romm_state();
            if (key != grid_key_)
            {
                grid_key_ = key;
                settings_.set_grid_key(!grid_key_.empty());
                if (settings_.is_open())
                    settings_.refresh(look_, prefs_);
                arm_grid();
                show_note(true, grid_key_.empty() ? tr("SteamGridDB key removed")
                                                  : tr("SteamGridDB key saved"));
                feedback.play(audio::Cue::saved);
            }
            else if (!code.empty())
            {
                orion::write_service_key(state, orion::kRommPairCode, "");
                pair_romm(code, feedback);
            }
            else
            {
                show_note(true, trf("RomM server: {0}. Now pair with it", {romm_base()}));
                feedback.play(audio::Cue::saved);
            }
        }
        last_dt_ = dt;
        follow_preview();
        setup_.update(dt);
        if (launch_exit_ > 0.0f)
        {
            launch_exit_ -= dt;
            if (launch_exit_ <= 0.0f)
                context_.exit_requested = true;
        }
        launch_shown_ = std::max(0.0f, launch_shown_ - dt);
        launch_pending_ = std::max(0.0f, launch_pending_ - dt);
        launch_card_.target = launch_shown_ > 0.0f ? 1.0f : 0.0f;
        launch_card_.update(dt, reduced ? 60.0f : 14.0f);
        keyboard_shown_.target = typing_ != Typing::none ? 1.0f : 0.0f;
        keyboard_shown_.update(dt, reduced ? 60.0f : 16.0f);
    }

    void draw(app::Frame &frame) const override
    {
        const bool still = context_.settings.reduced_motion || !shown_.motion;
        const float drift = still ? 0.0f : clock_;
        frame.backdrop = theme_.backdrop;
        frame.backdrop.time = drift;
        if (frame.backdrop.mode == gfx::BackdropMode::stars)
        {
            // The star layers slide at different fractions of the camera: a
            // slow pan is enough to make the sky feel deep.
            frame.backdrop.params[0] = drift * 6.0f;
            frame.backdrop.params[1] = std::sin(drift * 0.05f) * 40.0f;
        }
        const bool video_background =
            context_.background_video_texture != 0 && !context_.background_video_path.empty();
        const bool own = !prefs_.hide_wallpaper && context_.wallpaper_texture != 0 &&
                         !context_.wallpaper_path.empty();
        if (theme_.style == ui::SurfaceStyle::glass)
        {
            if (!own && !video_background)
                draw_clouds(frame.scene, drift);
            frame.glass = true;
        }
        if (video_background)
        {
            const Rect screen = hub_mode_ == -1 ? Rect{0, 85, 1920, 482} : Rect{0, 0, 1920, 1080};
            frame.scene.image(context_.background_video_texture, screen,
                              fill_uv(context_.background_video_aspect, screen.w / screen.h),
                              Color::rgb(0xffffff), 0.0f, prefs_.video_blur * 16.0f);
            frame.scene.gradient_rect(screen, 0, Color::rgb(0x030b20, 0.23f),
                                      Color::rgb(0x030b20, 0.89f));
        }
        else if (own)
        {
            draw_wallpaper(frame.scene);
        }
        if (hub_mode_ == -2 && !video_background)
            draw_backdrop(frame.scene);
        else if (hub_mode_ != -2)
        {
            frame.backdrop.mode = gfx::BackdropMode::gradient;
            frame.backdrop.colors[0] = Color::rgb(hub_mode_ >= 0 ? 0x05070d : 0x070e22);
            frame.backdrop.colors[1] = Color::rgb(hub_mode_ >= 0 ? 0x101128 : 0x13234a);
            const float drift = context_.settings.reduced_motion || !shown_.motion ? 0.0f : clock_;
            // Use the shared backdrop shader on the hub. This avoids drawing four
            // overlapping screen-sized shadow meshes every frame.
            frame.backdrop.mode = gfx::BackdropMode::stars;
            constexpr float period = 24.0f;
            const float phase = std::fmod(drift, period) * (6.2831853f / period);
            const float wave = std::sin(phase);
            frame.backdrop.time = 1.0f - std::cos(phase);
            frame.backdrop.params[0] = wave * 52.0f;
            frame.backdrop.params[1] = std::sin(phase * 2.0f) * 24.0f;
            if (!own && !video_background)
            {
                const Title *game = hub_mode_ == -1 ? hub_title() : nullptr;
                const auto *scenery = platform_image("hub-alpine");
                if (scenery && !prefs_.hide_wallpaper)
                {
                    const Rect screen{0, 0, 1920, 1080};
                    frame.scene.image(scenery->texture, screen, fill_uv(scenery->aspect),
                                      Color::rgb(0xffffff, hub_mode_ == -1 ? 1.0f : 0.6f),
                                      0.0f, prefs_.wallpaper_blur * 16.0f);
                }
                if (game && context_.backdrop_texture && backdrop_alpha_ > 0.0f &&
                    backdrop_drawn_.starts_with("file:"))
                {
                    const Rect hero{0, 0, 1920, 543};
                    const float alpha = tween::smoothstep(backdrop_alpha_);
                    frame.scene.image(context_.backdrop_texture, hero,
                                      fill_uv(context_.backdrop_aspect, hero.w / hero.h),
                                      Color::rgb(0xffffff, alpha));
                    frame.scene.gradient_rect({0, 329, 1920, 214}, 0, Color::rgb(0x030b20, 0.0f),
                                              Color::rgb(0x030b20, alpha));
                }
                frame.scene.gradient_rect({0, 0, 1920, 95}, 0, Color::rgb(0x030b20, 0.85f),
                                          Color::rgb(0x030b20, 0.0f));
                if (game)
                    frame.scene.rounded_rect({0, 100, 715, 260}, 10, Color::rgb(0x030b20, 0.48f));
            }
            frame.scene.arc(930 + wave * 90, 1740, 1070, 4, -3.05f, -0.12f,
                            Color::rgb(0x438dff, 0.35f));
            frame.scene.arc(1000 - wave * 105, 1840, 1190, 3, -3.02f, -0.11f,
                            Color::rgb(0x995cf0, 0.37f));
        }

        if (prefs_.weather_coverage > 0.0f && prefs_.weather_intensity > 0.0f)
        {
            const float height = 1080.0f * prefs_.weather_coverage;
            frame.overlay.push_clip({0, (1080.0f - height) * 0.5f, 1920, height});
            frame.overlay.push_opacity(prefs_.weather_intensity);
            weather_.draw(frame.overlay);
            frame.overlay.pop_opacity();
            frame.overlay.pop_clip();
        }
        gfx::DrawList &list = frame.overlay;
        const std::uint32_t glass = frame.glass ? frame.glass_texture : 0;
        ui::Canvas canvas{list, context_.fonts, glass, clock_};
        ui::Painter paint(list, context_.fonts, theme_, glass);
        const float intro = tween::cubic_out(age_ / 0.35f);
        // The covers go in the scene, under the glass capture: every frosted
        // panel drawn over them (the keyboard, the plates) shows them blurred,
        // which is what makes the glass read as glass.
        if (hub_mode_ == -2 && grid_.count() > 0)
        {
            ui::Canvas covers{frame.scene, context_.fonts, 0, clock_};
            frame.scene.push_opacity(intro);
            if (view() == View::cases)
                cases_.draw(covers);
            else
                grid_.draw(covers);
            frame.scene.pop_opacity();
        }
        if (hub_mode_ == -2 && continue_shown())
        {
            ui::Canvas row{frame.scene, context_.fonts, 0, clock_};
            frame.scene.push_opacity(intro);
            continue_.draw(row);
            frame.scene.pop_opacity();
        }
        list.push_opacity(intro);

        if (!cheat_page_title_.empty())
            draw_cheat_page(list);
        else if (hub_mode_ != -2)
            draw_hub(list);
        else
        {
            draw_header(list, paint);
            sort_.draw(canvas);
            view_pick_.draw(canvas);
            tabs_.draw(canvas);
            draw_tab_edges(list, paint, tabs_, ui::Button::l1, ui::Button::r1, 40.0f, false);
            if (has_subrow())
            {
                subtabs_.draw(canvas);
                draw_tab_edges(list, paint, subtabs_, ui::Button::l2, ui::Button::r2, 34.0f, true);
            }
            draw_tab_sheen(list);
            draw_query(list, paint);
            if (grid_.count() > 0)
                draw_details(list, paint);
            else
                draw_empty(list, paint);
        }
        // A keyboard Settings asked for (a folder to type) goes over it: the
        // sheet covers the whole screen.
        // And over the RomM Games screen (its search).
        const bool over_settings =
            settings_.visible() || romm_browser_.is_open() || setup_.visible();
        if (keyboard_shown_.value > 0.01f && !over_settings)
            draw_keyboard(canvas, paint);
        else if (keyboard_shown_.value <= 0.01f && hub_mode_ == -2)
            draw_hints(list, paint);
        if (cheat_page_title_.empty())
            draw_launch_card(list, paint);
        draw_hub_launch(list);
        draw_hold_to_exit(list, paint);
        details_.draw(canvas);
        settings_.draw(canvas);
        whats_new_.draw(canvas);
        draw_activity_badge(canvas);
        activity_.draw(canvas);
        romm_browser_.draw(canvas);
        setup_.draw(canvas);
        if (keyboard_shown_.value > 0.01f && over_settings)
            draw_keyboard(canvas, paint);
        if (cheat_page_title_.empty() && cheat_runner_request_ &&
            cheat_runner_request_->downloading.load())
        {
            const auto fonts = canvas.fonts;
            const auto ink = Color::rgb(0xf4f1ff);
            const auto violet = Color::rgb(0xa280ff);
            const Rect panel{1310, 68, 500, 88};
            hub_panel(list, panel, false, violet);
            const int percent = cheat_runner_request_->percent.load();
            const auto label = percent < 0 ? std::string("CheatRunner · Downloading")
                                           : "CheatRunner · " + std::to_string(percent) + "%";
            ui::text(list, fonts.semibold, label.c_str(), 1334, 106, 23, ink);
            list.rounded_rect({1334, 122, 452, 8}, 4, violet.with_alpha(0.25f));
            if (percent < 0)
                list.rounded_rect({1334 + 340 * std::abs(std::sin(clock_ * 2)), 122, 112, 8}, 4,
                                  violet);
            else if (percent > 0)
                list.rounded_rect({1334, 122, 452 * percent / 100.0f, 8}, 4, violet);
        }
        if (game_profile_id_.empty())
            menu_.draw(canvas); // it belongs to whatever it was opened over
        dialog_.draw(canvas);   // a question over everything
        sort_.draw_popover(canvas);
        view_pick_.draw_popover(canvas);
        if (!game_profile_id_.empty())
        {
            draw_game_settings(list);
            menu_.draw(canvas);
        }
        list.pop_opacity();
        if (starting_up())
            draw_startup(list);
    }

    std::span<const app::TourStep> tour() const override
    {
        return kTour;
    }

  private:
    // ---- ORION platform hub ----
    // The fixed home order follows the approved design. A category's label is
    // not an emulator installation ID; only the scanner can establish that.
    struct HubTile
    {
        const char *label;
        const char *system;
        bool integrated;
        const char *logo;
    };
    static constexpr std::array<HubTile, 41> kHubTiles{{
        {"PS5", "", true, "ps5"},
        {"PS4", "", true, "ps4"},
        {"PS3", "Sony - PlayStation 3", true, "ps3"},
        {"PS2", "Sony - PlayStation 2", true, "ps2"},
        {"PS1", "Sony - PlayStation", true, "ps1"},
        {"PSP", "Sony - PlayStation Portable", true, "psp"},
        {"Original Xbox", "Microsoft - Xbox", true, "xbox"},
        {"Xbox 360", "Microsoft - Xbox 360", true, "xbox360"},
        {"Switch", "Nintendo - Switch", true, "switch"},
        {"Switch 2", "Nintendo - Switch 2", true, "switch2"},
        {"Wii U", "Nintendo - Wii U", true, "wiiu"},
        {"3DS", "Nintendo - Nintendo 3DS", true, "n3ds"},
        {"Wii", "Nintendo - Wii", true, "wii"},
        {"GameCube", "Nintendo - GameCube", true, "gc"},
        {"Dreamcast", "Sega - Dreamcast", true, "dreamcast"},
        {"SEGA Genesis", "Sega - Mega Drive - Genesis", true, "genesis"},
        {"Recomp Games", "", true, "recomp"},
        {"Retro", "", true, "retroarch"},
        {"Nintendo 2DS", "", true, "2ds"},
        {"Game Boy Colour", "Nintendo - Game Boy Color", true, "gbc"},
        {"Game Boy Original", "Nintendo - Game Boy", true, "gb"},
        {"Game Boy Advance", "Nintendo - Game Boy Advance", true, "gba"},
        {"Nintendo Entertainment System", "Nintendo - Nintendo Entertainment System", true, "nes"},
        {"Super Nintendo", "Nintendo - Super Nintendo Entertainment System", true, "snes"},
        {"Nintendo 64", "Nintendo - Nintendo 64", true, "n64"},
        {"Neo Geo", "FBNeo - Arcade Games", true, "fbneo"},
        {"Neo Geo Pocket", "SNK - Neo Geo Pocket", true, "ngp"},
        {"SEGA Saturn", "Sega - Saturn", true, "saturn"},
        {"Game Gear", "Sega - Game Gear", true, "gamegear"},
        {"Master System", "Sega - Master System - Mark III", true, "mastersystem"},
        {"PC Engine", "NEC - PC Engine - TurboGrafx 16", true, "pcengine"},
        {"MAME", "MAME", true, "mame"},
        {"Sega 32X", "Sega - 32X", true, "sega32x"},
        {"Virtual Boy", "Nintendo - Virtual Boy", true, "virtualboy"},
        {"Nintendo DS", "Nintendo - Nintendo DS", true, "nds"},
        {"Atari 2600", "Atari - 2600", true, "atari2600"},
        {"Flash", "Adobe - Flash", true, "flash"},
        {"Java ME", "Java ME", true, "javame"},
        {"ZX Spectrum", "Sinclair - ZX Spectrum", true, "zxspectrum"},
        {"Sega Model 3", "Sega - Model 3", true, "model3"},
        {"PS Vita", "Sony - PlayStation Vita", true, "psvita"},
    }};
    static constexpr int kHubRecomp = 16;
    static constexpr const char *kTorBoxId = "PPSA97630";
    static constexpr int kHubRetroarch = 17;
    static constexpr int kHub2ds = 18;
    static constexpr int kHubMame = 31;
    static constexpr int kHubVita = 40;
    static constexpr std::array<int, 22> kRetroPlatforms{20, 21, 19, 31, 25, 26, 18, 24, 22,
                                                         30, 32, 28, 15, 29, 27, 23, 33, 35, 36, 37, 38, 39};
    static bool retro_platform(int mode)
    {
        return std::find(kRetroPlatforms.begin(), kRetroPlatforms.end(), mode) !=
               kRetroPlatforms.end();
    }
    static constexpr int kHubSearch = static_cast<int>(kHubTiles.size());
    static constexpr int kHubFavourites = kHubSearch + 1;
    static constexpr int kHubMedia = kHubSearch + 2;
    static constexpr int kHubManage = kHubSearch + 3;
    static constexpr int kHubPayloads = kHubSearch + 4;
    static constexpr int kHubRecent = kHubSearch + 5;
    static constexpr int kHubHomebrew = kHubSearch + 6;
    static constexpr std::array<const char *, 8> kManageActions = {"All Games",
                                                                   "Rescan library",
                                                                   "Download artwork",
                                                                   "Settings",
                                                                   "Install from network storage",
                                                                   "File Manager",
                                                                   "Install local PKG",
                                                                   "TorBox Downloader"};
    static constexpr int kHubActionCount = 5;

    static constexpr float kStartupSeconds = 1.05f;
    static constexpr int kPlatformColumns = 7;
    static constexpr int kPlatformPageSize = kPlatformColumns * 4;
    static constexpr std::array<const char *, 4> kHomeShortcuts = {"Favourites", "Media",
                                                                   "Payloads", "Homebrew"};

    bool starting_up() const
    {
        return hub_mode_ != -2 && !context_.settings.reduced_motion &&
               ((context_.background_video_once && !hub_launch_video_) || age_ < kStartupSeconds);
    }

    enum class HubPane
    {
        games,
        platforms,
        actions,
        video
    };
    static constexpr std::array<const char *, 4> kHubStorage = {"All storage", "Internal",
                                                                "External", "Expansion Bay"};

    static constexpr Rect kHubVideo{746, 162, 1136, 466};
    static constexpr Rect kHubDetails{746, 646, 1136, 302};
    static constexpr Rect kHubList{38, 162, 684, 786};
    static constexpr int kHubVisibleRows = 8;

    static Rect hub_action_button(int action)
    {
        return {38.0f + action * 371.0f, 982, 360, 66};
    }

    static int hub_storage_of(const Title &title)
    {
        const std::string drive = orion::drive_of(title.path);
        if (drive == "/data")
            return 1;
        if (drive.starts_with("/mnt/usb"))
            return 2;
        return drive.starts_with("/mnt/ext") ? 3 : 0;
    }

    static const char *hub_storage_name(int storage)
    {
        return storage == 0 ? "Unknown" : kHubStorage[storage];
    }

    static bool shows_installed_content(const Title &title)
    {
        if (!title.is_rom())
            return orion::cheatrunner::supports(title) && !library::is_recompiled_game(title);
        static constexpr std::string_view systems[] = {"Sony - PlayStation 3", "Nintendo - Switch",
                                                       "Nintendo - Switch 2",
                                                       "Microsoft - Xbox 360", "Nintendo - Wii U"};
        return std::find(std::begin(systems), std::end(systems), title.system) != std::end(systems);
    }

    int hub_category(const Title &title) const
    {
        if (removed_ids_.count(title.id) != 0)
            return -1;
        if (!title.is_rom() && title.source != library::Source::payload &&
            recomp_ids_.contains(folded(title.id)))
            return kHubRecomp;
        if (prefs_.title_hidden(title.id))
            return -1;
        if (!title.remote.empty() && !file_exists(title.path))
            return -1;
        if (!title.is_rom())
        {
            if (library::shelf_of(title) != library::Shelf::games)
                return -1;
            return title.platform == library::Platform::ps5   ? 0
                   : title.platform == library::Platform::ps4 ? 1
                                                              : -1;
        }
        for (int i = 2; i < kHubSearch; ++i)
        {
            const HubTile &tile = kHubTiles[static_cast<std::size_t>(i)];
            if ((i == kHubMame &&
                 (title.system.starts_with("MAME ") || title.system.starts_with("MAME -"))) ||
                (std::string_view(tile.logo) == "ngp" &&
                 title.system == "SNK - Neo Geo Pocket Color"))
                return i;
            if (tile.system[0] != '\0' && title.system == tile.system)
                return i;
        }
        return -1;
    }

    const Title *hub_title() const
    {
        return hub_row_ >= 0 && hub_row_ < static_cast<int>(hub_rows_.size())
                   ? find_title(hub_rows_[static_cast<std::size_t>(hub_row_)])
                   : nullptr;
    }

    struct DescriptionRequest
    {
        std::atomic<bool> done{false};
        std::string key;
        orion::game_description::Synopsis synopsis;
    };

    void update_game_description(const Title *title)
    {
        namespace synopsis = orion::game_description;
        if (description_request_ && description_request_->done.load())
        {
            const auto result = std::exchange(description_request_, nullptr);
            if (result->key == description_key_)
                description_ = result->synopsis;
        }
        const std::string next_id = title && title->description.empty() ? title->id : "";
        if (next_id != description_id_)
        {
            description_id_ = next_id;
            description_key_.clear();
            description_ = {};
            description_due_ = clock_ + 0.5f;
            if (!next_id.empty())
            {
                const auto platform =
                    title->is_rom() ? title->system : library::platform_name(title->platform);
                description_platform_ = synopsis::platform_query(platform);
                description_key_ =
                    synopsis::cache_key(title->name, description_platform_ + "|gemini");
                if (!context_.library.state_dir.empty())
                    description_ = synopsis::cached(context_.library.state_dir + "/descriptions/" +
                                                    description_key_);
            }
        }
        if (description_key_.empty() || !description_.text.empty() || description_request_ ||
            !sys::on_console() || clock_ < description_due_ ||
            description_attempts_.count(description_key_) != 0)
            return;
        auto request = std::make_shared<DescriptionRequest>();
        request->key = description_key_;
        description_attempts_.insert(description_key_);
        description_request_ = request;
        const auto &state = context_.library.state_dir;
        std::thread(
            [request, name = title->name, platform = description_platform_,
             directory = state.empty() ? std::string() : state + "/descriptions"]
            {
                std::string body, error;
                const auto state =
                    directory.empty() ? std::string() : directory.substr(0, directory.rfind('/'));
                const auto key = orion::read_service_key(state, "gemini");
                if (!key.empty() && key.size() < 256 &&
                    key.find_first_not_of(
                        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") ==
                        std::string::npos &&
                    sys::http_post(synopsis::kGeminiUrl,
                                   {"Content-Type: application/json", "x-goog-api-key: " + key},
                                   synopsis::gemini_request(name, platform), 128u << 10, &body,
                                   &error))
                {
                    request->synopsis = synopsis::gemini_result(body);
                    const auto &found = request->synopsis;
                    if (!found.text.empty() && !directory.empty() &&
                        save::ensure_directory(directory))
                        save::write_atomic(directory + "/" + request->key,
                                           found.page + "\n" + found.text);
                }
                request->done.store(true);
            })
            .detach();
    }

    std::string selected_video(const char *role) const
    {
        std::string path;
        const auto &state = context_.library.state_dir;
        if (!state.empty() &&
            save::read_file(state + "/" + role + "-video-path.txt", &path, 1024) &&
            path.starts_with('/') && path.find_first_of("\r\n") == std::string::npos &&
            path.find('\0') == std::string::npos && folded(path).ends_with(".mp4") &&
            file_exists(path))
            return path;
        if (!sys::on_console())
            return {};
        const std::string_view kind(role);
        if (kind == "startup")
            return file_exists("/data/LIMITLESS/splashscreen.mp4")
                       ? "/data/LIMITLESS/splashscreen.mp4"
                       : "/data/LIMITLESS/first boot.mp4";
        if (kind == "launch")
            return file_exists("/data/LIMITLESS/boot.mp4") ? "/data/LIMITLESS/boot.mp4"
                                                           : "/data/LIMITLESS/bootafter.mp4";
        return "/data/LIMITLESS/background.mp4";
    }

    void update_background_video(float dt)
    {
        if (hub_launch_video_)
            return;
        if (!prefs_.background_video || context_.settings.reduced_motion || !shown_.motion)
        {
            context_.background_video_path.clear();
            background_video_check_ = 0.0f;
            return;
        }
        background_video_check_ -= dt;
        if (background_video_check_ > 0.0f)
            return;
        background_video_check_ = 2.0f;
        if (context_.background_video_failed &&
            failed_background_path_ != context_.background_video_path)
        {
            failed_background_path_ = context_.background_video_path;
            show_note(false,
                      "Background MP4 could not be decoded. Use H.264, 8-bit, 1080p or lower.");
        }
        const auto &themes = context_.library.themes_dir;
        const auto slash = themes.rfind('/');
        const std::string bundled =
            slash == std::string::npos ? "" : themes.substr(0, slash) + "/background.mp4";
        const auto &state = context_.library.state_dir;
        const std::array<std::string, 6> paths{
            selected_video("background"),
            state.empty() ? "" : state + "/background.mp4",
            state.empty() ? "" : state + "/background.MP4",
            state.empty() ? "" : state + "/videos/background.mp4",
            state.empty() ? "" : state + "/videos/background.MP4",
            bundled};
        for (const auto &path : paths)
        {
            struct stat info = {};
            if (!path.empty() && path != failed_background_path_ &&
                ::stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode) && info.st_size > 0)
            {
                context_.background_video_path = path;
                return;
            }
        }
        context_.background_video_path.clear();
    }

    void update_gameplay_preview(float dt)
    {
        const Title *title = hub_mode_ >= 0 && hub_mode_ != kHubManage && hub_mode_ != kHubMedia &&
                                     hub_mode_ != kHubPayloads && hub_mode_ != kHubHomebrew &&
                                     cheat_page_title_.empty() &&
                                     !context_.settings.reduced_motion && !settings_.is_open() &&
                                     !details_.is_open() && !setup_.is_open() &&
                                     game_profile_id_.empty() && typing_ == Typing::none &&
                                     hub_launch_id_.empty() && launch_pending_ <= 0.0f
                                 ? hub_title()
                                 : nullptr;
        const std::string id = title != nullptr ? title->id : std::string();
        if (gameplay_focus_ != id)
        {
            gameplay_focus_ = id;
            gameplay_dwell_ = 0.0f;
            context_.gameplay_preview_paused = false;
            context_.gameplay_preview_path.clear();
        }
        if (title == nullptr || context_.library.state_dir.empty() || gameplay_dwell_ >= 0.6f)
            return;
        gameplay_dwell_ += dt;
        if (gameplay_dwell_ < 0.6f)
            return;
        const std::array<std::string, 2> roots = {context_.library.state_dir + "/media/",
                                                  context_.library.state_dir + "/videos/"};
        // Search every local clip first, then user-configured HTTPS sources.
        for (const bool remote : {false, true})
            for (const auto &root : roots)
            {
                for (const std::string *stem : {&title->id, &title->name, &title->own_name})
                {
                    if (stem->empty() || *stem == "." || *stem == ".." ||
                        stem->find_first_of("/\\\r\n") != std::string::npos)
                        continue;
                    for (const char *ext : {".mp4", ".MP4", ".webp", ".gif", ".url"})
                    {
                        if (remote != (std::string_view(ext) == ".url"))
                            continue;
                        const std::string path = root + *stem + ext;
                        struct stat info = {};
                        if (::stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode))
                        {
                            context_.gameplay_preview_path = path;
                            return;
                        }
                    }
                }
            }
    }

    std::unordered_set<std::string> load_hub_title_ids(const char *file, const char *heading)
    {
        std::unordered_set<std::string> ids;
        if (context_.library.state_dir.empty())
            return ids;
        const std::string path = context_.library.state_dir + "/" + file;
        if (!file_exists(path))
            save::write_atomic(path, heading);
        std::string text;
        if (!save::read_file(path, &text, 64u << 10))
            return ids;
        std::string_view remaining(text);
        if (remaining.starts_with("\xef\xbb\xbf"))
            remaining.remove_prefix(3);
        while (!remaining.empty())
        {
            const auto end = remaining.find('\n');
            auto line = remaining.substr(0, end);
            remaining.remove_prefix(end == std::string_view::npos ? remaining.size() : end + 1);
            const auto first = line.find_first_not_of(" \t\r");
            if (first == std::string_view::npos || line[first] == '#')
                continue;
            line.remove_prefix(first);
            line = line.substr(0, line.find_first_of(" \t\r#"));
            if (line.size() == 13 && line.ends_with("_000"))
                line.remove_suffix(4);
            std::string id(line);
            for (char &ch : id)
                ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            if (library::is_title_id(id))
                ids.insert(folded(id));
        }
        return ids;
    }

    void rebuild_hub()
    {
        recomp_ids_ = load_hub_title_ids(
            "recomp-games.txt",
            "# Limitless Recomp Games. Enter one installed title ID per line.\n");
        const auto homebrew_ids = load_hub_title_ids(
            "homebrew-apps.txt",
            "# Limitless Homebrew. Enter one installed app title ID per line.\n");
        const std::string keep = hub_row_ >= 0 && hub_row_ < static_cast<int>(hub_rows_.size())
                                     ? hub_rows_[static_cast<std::size_t>(hub_row_)]
                                     : std::string();
        hub_counts_.fill(0);
        hub_rows_.clear();
        struct Match
        {
            const Title *title;
            std::string name;
            std::int64_t last;
        };
        std::vector<Match> matches;
        const std::string needle = folded(query_);
        for (const Title &title : titles())
        {
            const int category = hub_category(title);
            if (category >= 0)
                ++hub_counts_[static_cast<std::size_t>(category)];
            const bool local_game = removed_ids_.count(title.id) == 0 &&
                                    !prefs_.title_hidden(title.id) &&
                                    (title.remote.empty() || file_exists(title.path)) &&
                                    (title.is_rom() || category >= 0);
            const bool in = hub_mode_ >= 0 && hub_mode_ < kHubSearch ? category == hub_mode_
                            : hub_mode_ == kHubSearch                ? local_game
                            : hub_mode_ == kHubPayloads
                                ? title.source == library::Source::payload &&
                                      removed_ids_.count(title.id) == 0 &&
                                      !prefs_.title_hidden(title.id) &&
                                      (!payload_favourites_only_ || favourite_of(title.id))
                            : hub_mode_ == kHubFavourites ? local_game && favourite_of(title.id)
                            : hub_mode_ == kHubMedia ? title.category == library::Category::media &&
                                                           removed_ids_.count(title.id) == 0 &&
                                                           !prefs_.title_hidden(title.id)
                            : hub_mode_ == kHubHomebrew
                                ? !title.is_rom() && title.source != library::Source::payload &&
                                      (homebrew_ids.contains(folded(title.id)) ||
                                       (title.id == "PTDL00000" && !file_exists("/app0/torrent-dl.bin")) ||
                                       std::any_of(std::begin(library::kBundledUtilities),
                                                   std::end(library::kBundledUtilities),
                                                   [&](const auto &tool) { return title.path == tool.path; })) &&
                                      removed_ids_.count(title.id) == 0
                            : hub_mode_ == kHubRecent ? local_game && played(title).sessions > 0
                                                      : false;
            if (!in || (hub_storage_ != 0 && hub_storage_ != hub_storage_of(title)))
                continue;
            auto name = folded(title.name);
            if (needle.empty() || name.find(needle) != std::string::npos ||
                folded(title.id).find(needle) != std::string::npos)
                matches.push_back(
                    {&title, std::move(name), (hub_mode_ == kHubRecent) ? played(title).last : 0});
        }
        std::stable_sort(matches.begin(), matches.end(),
                         [this](const Match &a, const Match &b)
                         {
                             if (a.last != b.last)
                                 return a.last > b.last;
                             return hub_reverse_ ? b.name < a.name : a.name < b.name;
                         });
        hub_row_ = 0;
        for (const Match &match : matches)
        {
            const Title *title = match.title;
            if (title->id == keep)
                hub_row_ = static_cast<int>(hub_rows_.size());
            hub_rows_.push_back(title->id);
        }
    }

    void open_hub(int mode, app::Feedback &feedback)
    {
        hub_mode_ = mode;
        if (mode >= 0 && mode < kHubSearch)
            hub_platform_ = mode;
        hub_pane_ = (mode == -1 || mode == kHubRetroarch) ? HubPane::platforms : HubPane::games;
        home_shortcuts_focused_ = false;
        hub_video_fullscreen_ = false;
        context_.gameplay_preview_paused = false;
        manage_focus_ = 0;
        hub_storage_ = 0;
        hub_open_ = 0.0f;
        hub_mods_id_.clear();
        hub_native_mods_ = {};
        hub_rows_.clear();
        hub_row_ = 0;
        query_.clear();
        rebuild_hub();
        if (mode == kHubVita && sys::on_console() && file_exists("/app0/vita3k.bin") &&
            !orion::make_directories("/data/Vita3K/ux0/app"))
            show_note(false, "Vita3K could not prepare its game storage on the PS5.");
        if (mode == kHubPayloads)
        {
            load_payload_catalog();
            payload_catalog_focused_ = false;
            payload_catalog_installed_only_ = false;
            payload_catalog_row_ = 0;
            payload_autoload_list_.clear();
            save::read_file(context_.library.state_dir + "/payload-autoload.txt",
                            &payload_autoload_list_, 32u << 10);
        }
        if (mode >= 0)
            hub_installed_ = orion::read_installed(context_.library.state_dir);
        feedback.play(audio::Cue::select);
    }

    void update_hub(const InputFrame &input, float dt, app::Feedback &feedback)
    {
        if (hub_moving_tile_ >= 0 || hub_confirm_pending_)
        {
            update_home(input, dt, feedback);
            return;
        }
        if (hub_mode_ == kHubRetroarch)
        {
            if (input.is_pressed(Action::back))
            {
                open_hub(-1, feedback);
                hub_platform_ = kHubRetroarch;
            }
            else
                update_home(input, dt, feedback);
            return;
        }

        if (hub_mode_ == kHubManage)
        {
            update_manage(input, feedback);
            return;
        }
        if (hub_mode_ >= 0 && input.is_pressed(Action::jump_next))
        {
            if (const Title *title = hub_title(); title && orion::cheatrunner::supports(*title))
            {
                open_cheat_runner(*title, feedback);
                return;
            }
        }
        if (hub_mode_ >= 0 && input.is_pressed(Action::jump_prev))
        {
            if (const Title *title = hub_title())
                ask_direct_delete(*title, feedback);
            return;
        }
        if (hub_pane_ == HubPane::video)
        {
            if (input.is_pressed(Action::back))
            {
                if (hub_video_fullscreen_)
                    hub_video_fullscreen_ = false;
                else
                    hub_pane_ = HubPane::games;
            }
            else if (input.is_pressed(Action::confirm))
                context_.gameplay_preview_paused = !context_.gameplay_preview_paused;
            else if (input.is_pressed(Action::west))
                hub_video_fullscreen_ = !hub_video_fullscreen_;
            else if (input.nav == Direction::left || input.nav == Direction::right)
                context_.gameplay_preview_seek = input.nav == Direction::left ? -5.0f : 5.0f;
            else if (input.nav == Direction::down && !hub_video_fullscreen_)
                hub_pane_ = HubPane::games;
            return;
        }
        if (hub_mode_ == kHubPayloads && input.nav == Direction::right)
        {
            payload_catalog_focused_ = true;
            feedback.play(audio::Cue::focus);
            return;
        }
        if (hub_mode_ == kHubPayloads && payload_catalog_focused_)
        {
            const auto rows = payload_catalog_rows();
            if (input.is_pressed(Action::jump_next))
            {
                payload_catalog_installed_only_ = !payload_catalog_installed_only_;
                payload_catalog_row_ = 0;
                feedback.play(audio::Cue::tab);
                return;
            }
            if (input.nav == Direction::left || input.is_pressed(Action::back))
            {
                payload_catalog_focused_ = false;
                feedback.play(audio::Cue::focus);
            }
            else if (!rows.empty() &&
                     (input.nav == Direction::up || input.nav == Direction::down))
            {
                payload_catalog_row_ =
                    std::clamp(payload_catalog_row_ + (input.nav == Direction::down ? 1 : -1), 0,
                               static_cast<int>(rows.size()) - 1);
                feedback.play(audio::Cue::focus);
            }
            else if (input.is_pressed(Action::confirm) && !rows.empty())
                download_payload(payload_catalog_[rows[std::min(
                    payload_catalog_row_, static_cast<int>(rows.size()) - 1)]], feedback);
            else if (input.is_pressed(Action::north))
            {
                start_typing(Typing::payload_catalog_search, payload_catalog_query_);
                feedback.play(audio::Cue::modal_open);
            }
            else if (input.is_pressed(Action::r3))
                refresh_payload_catalog(feedback);
            else if (input.is_pressed(Action::west))
                update_installed_payloads(feedback);
            else if (input.is_pressed(Action::menu))
            {
                std::string source;
                save::read_file(context_.library.state_dir + "/payload-catalog-source.txt",
                                &source, 1024);
                start_typing(Typing::payload_catalog_url, std::move(source));
                feedback.play(audio::Cue::modal_open);
            }
            return;
        }
        if (hub_mode_ == kHubPayloads && input.is_pressed(Action::menu))
        {
            payload_favourites_only_ = !payload_favourites_only_;
            rebuild_hub();
            feedback.play(audio::Cue::tab);
            return;
        }
        if (hub_mode_ == kHubPayloads && input.is_pressed(Action::jump_next))
        {
            if (const Title *title = hub_title())
                toggle_favourite(title->id, feedback);
            return;
        }
        if (hub_mode_ == kHubPayloads && input.is_pressed(Action::west))
        {
            import_usb_payloads(feedback);
            return;
        }
        if (hub_mode_ == kHubPayloads && input.is_pressed(Action::page_prev))
        {
            if (const Title *title = hub_title())
                toggle_payload_autoload(*title, feedback);
            return;
        }
        if (hub_mode_ == kHubPayloads && input.is_pressed(Action::north))
        {
            payload_catalog_focused_ = true;
            return;
        }
        if (hub_mode_ == kHubPayloads && input.is_pressed(Action::r3))
        {
            if (const Title *title = hub_title())
                ask_payload_update(*title, feedback);
            return;
        }
        if (input.is_pressed(Action::r3))
        {
            if (const auto *app = platform_emulator())
                open_settings(feedback, orion::SettingsPanel::Section::emulators, app->key);
            else
                open_settings(feedback);
            return;
        }
        if (input.is_pressed(Action::north))
        {
            if (hub_mode_ == -1)
                open_hub(kHubSearch, feedback);
            start_typing(Typing::search, query_);
            feedback.play(audio::Cue::modal_open);
            return;
        }
        if (hub_mode_ >= 0)
        {
            if (input.is_pressed(Action::back))
            {
                if (!query_.empty())
                {
                    query_.clear();
                    rebuild_hub();
                }
                else
                {
                    const int previous = hub_mode_;
                    const auto order = platform_order();
                    const auto divider = std::find(order.begin(), order.end(), kHubRetroarch);
                    const auto tile = std::find(order.begin(), order.end(), previous);
                    const bool in_retro = tile != order.end() && tile > divider;
                    open_hub(in_retro ? kHubRetroarch : -1, feedback);
                    if (in_retro)
                        hub_platform_ = previous;
                }
                return;
            }
            if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next))
            {
                if (input.is_pressed(Action::page_prev))
                    hub_storage_ = (hub_storage_ + 1) % static_cast<int>(kHubStorage.size());
                else
                    hub_reverse_ = !hub_reverse_;
                rebuild_hub();
                feedback.play(audio::Cue::tab);
                return;
            }

            const Direction nav = input.nav;
            const int vertical = nav == Direction::down ? 1 : nav == Direction::up ? -1 : 0;
            if (hub_mode_ == kHubMedia || hub_mode_ == kHubHomebrew)
            {
                if (!hub_rows_.empty() && vertical != 0)
                {
                    hub_row_ =
                        std::clamp(hub_row_ + vertical, 0, static_cast<int>(hub_rows_.size()) - 1);
                    feedback.play(audio::Cue::focus);
                }
                if (const Title *title = hub_title())
                {
                    if (input.is_pressed(Action::confirm))
                        queue_hub_launch(title->id, feedback);
                    else if (input.is_pressed(Action::west))
                        open_details(title->id, feedback, orion::TitleDetails::Page::details);
                }
                return;
            }
            if (!hub_rows_.empty() && vertical != 0)
            {
                hub_row_ =
                    std::clamp(hub_row_ + vertical, 0, static_cast<int>(hub_rows_.size()) - 1);
                feedback.play(audio::Cue::focus);
            }
            if (hub_mode_ == kHubPayloads)
            {
                if (const Title *title = hub_title();
                    title && input.is_pressed(Action::confirm) && !program_sent_)
                    queue_hub_launch(title->id, feedback);
                return;
            }
            if (const Title *title = hub_title())
            {
                if (nav == Direction::right && hub_preview_ready())
                    hub_pane_ = HubPane::video;
                else if (input.is_pressed(Action::confirm))
                {
                    if (hub_mode_ == kHubSearch || (!query_.empty() && !title->is_rom()))
                        open_details(title->id, feedback, orion::TitleDetails::Page::options);
                    else
                        queue_hub_launch(title->id, feedback);
                }
                else if (input.is_pressed(Action::west) && !open_game_settings(*title, feedback))
                    open_details(title->id, feedback, orion::TitleDetails::Page::options);
                else if (input.is_pressed(Action::menu))
                    open_hub_more(*title, feedback);
            }
            return;
        }

        update_home(input, dt, feedback);
    }

    struct PayloadImport
    {
        std::atomic<bool> done{false};
        std::atomic<int> total{-1};
        std::atomic<int> processed{0};
        int copied = 0;
        int skipped = 0;
        int failed = 0;
        bool update = false;
        std::string error;
        std::string download_name;
    };

    struct PayloadRelease
    {
        std::string name, version, filename, url, sha256, description;
        std::string icon_key, category, author;
    };

    static constexpr std::string_view kPayloadCatalogUrl =
        "https://itsplk.github.io/ps5-payloads-mirror/payloads_v2.json";
    static bool payload_filename(std::string_view name)
    {
        return name.size() > 4 && name.size() <= 100 && name.front() != '.' &&
               name.ends_with(".elf") &&
               name.find_first_not_of(
                   "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") ==
                   std::string_view::npos;
    }

    static void merge_payload_catalog(std::vector<PayloadRelease> &official,
                                      std::vector<PayloadRelease> extra)
    {
        std::unordered_set<std::string> identities;
        for (const auto &entry : official)
            identities.insert(folded(entry.filename));
        for (auto &entry : extra)
            if (identities.insert(folded(entry.filename)).second)
                official.push_back(std::move(entry));
        std::sort(official.begin(), official.end(),
                  [](const auto &a, const auto &b) { return folded(a.name) < folded(b.name); });
    }

    std::vector<std::size_t> payload_catalog_rows() const
    {
        std::vector<std::size_t> rows;
        const auto query = folded(payload_catalog_query_);
        for (std::size_t i = 0; i < payload_catalog_.size(); ++i)
        {
            const auto &release = payload_catalog_[i];
            if (!query.empty() && folded(release.name + " " + release.category + " " +
                                         release.author + " " + release.filename).find(query) ==
                                      std::string::npos)
                continue;
            const auto path = context_.library.state_dir + "/payloads/" + release.filename;
            if (!payload_catalog_installed_only_ ||
                std::any_of(titles().begin(), titles().end(),
                            [&](const Title &title) { return title.path == path; }))
                rows.push_back(i);
        }
        return rows;
    }

    void load_payload_catalog()
    {
        if (!payload_catalog_.empty())
            return;
        const auto &state = context_.library.state_dir;
        const auto &themes = context_.library.themes_dir;
        const auto slash = themes.rfind('/');
        const std::string assets = slash == std::string::npos ? "assets" : themes.substr(0, slash);
        for (const std::string &path :
             {state + "/payload-catalog.json", assets + "/payload-catalog.json",
              std::string("assets/payload-catalog.json")})
        {
            std::string bytes;
            if (save::read_file(path, &bytes, 1u << 20))
                payload_catalog_ = read_payload_catalog(bytes);
            if (!payload_catalog_.empty())
                break;
        }
        std::string source, extra;
        if (save::read_file(state + "/payload-catalog-source.txt", &source, 1024) &&
            valid_payload_catalog_url(source) &&
            save::read_file(state + "/payload-catalog-custom.json", &extra, 1u << 20))
            merge_payload_catalog(payload_catalog_, read_payload_catalog(extra));
    }

    static std::vector<PayloadRelease> read_payload_catalog(std::string_view text)
    {
        json::Value root;
        if (!json::parse(text, &root))
            return {};
        std::vector<PayloadRelease> releases;
        std::unordered_set<std::string> filenames;
        const auto &entries = root.is_object() ? root["payloads"] : root;
        for (const auto &entry : entries.elements())
        {
            PayloadRelease release{entry["name"].string_or(""),
                                   entry["version"].string_or(""),
                                   entry["filename"].string_or(""),
                                   entry["url"].string_or(""),
                                   folded(entry["checksum"].string_or("")),
                                   entry["description"].string_or(""),
                                   entry["icon_key"].string_or(""),
                                   entry["category"].string_or(""),
                                   entry["author"].string_or("")};
            if (release.name.empty() || release.name.size() > 110 || release.version.size() > 50 ||
                !payload_filename(release.filename) || !release.url.starts_with("https://") ||
                release.sha256.size() != 64 ||
                release.sha256.find_first_not_of("0123456789abcdef") != std::string::npos)
                continue;
            if (release.icon_key.size() != 64 ||
                release.icon_key.find_first_not_of("0123456789abcdef") != std::string::npos)
                release.icon_key.clear();
            if (release.category.size() > 90)
                release.category.clear();
            if (release.author.size() > 110)
                release.author.clear();
            const auto id = entry["id"].string_or("");
            if (!id.empty() && payload_filename(id + ".elf"))
                release.filename = id + ".elf";
            if (folded(release.name) == "cheatrunner")
                release.filename = "CheatRunner.elf";
            else if (folded(release.name) == "ftpsrv")
                release.filename = "ftpsrv-ps5.elf";
            if (filenames.insert(folded(release.filename)).second)
                releases.push_back(std::move(release));
        }
        std::sort(releases.begin(), releases.end(),
                  [](const auto &a, const auto &b) { return folded(a.name) < folded(b.name); });
        return releases;
    }

    struct CatalogRefresh
    {
        std::atomic<bool> done{false};
        std::vector<PayloadRelease> releases;
    };

    static bool valid_payload_catalog_url(std::string_view source)
    {
        if (!source.starts_with("https://") || source.size() > 1024 ||
            source.find_first_of("\r\n\t @#\\") != std::string_view::npos)
            return false;
        const auto authority = source.substr(8, source.find('/', 8) - 8);
        return !authority.empty() && authority.find_first_not_of(
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:") ==
            std::string_view::npos;
    }

    void refresh_payload_catalog(app::Feedback &feedback)
    {
        if (payload_catalog_refresh_ || context_.library.state_dir.empty())
            return;
        std::string source;
        save::read_file(context_.library.state_dir + "/payload-catalog-source.txt", &source, 1024);
        if (!valid_payload_catalog_url(source))
            source = kPayloadCatalogUrl;
        auto result = std::make_shared<CatalogRefresh>();
        payload_catalog_refresh_ = result;
        show_note(true, "Refreshing Payload Manager catalog…");
        feedback.play(audio::Cue::select);
        std::thread(
            [result, source = std::move(source),
             state = context_.library.state_dir]
            {
                const auto fetch = [](const std::string &url, const std::string &cache)
                {
                    std::string bytes, error;
                    if (sys::http_get(url, 1u << 20, &bytes, &error))
                    {
                        auto releases = read_payload_catalog(bytes);
                        if (!releases.empty())
                        {
                            save::write_atomic(cache, bytes);
                            return releases;
                        }
                    }
                    return save::read_file(cache, &bytes, 1u << 20)
                               ? read_payload_catalog(bytes) : std::vector<PayloadRelease>{};
                };
                result->releases = fetch(std::string(kPayloadCatalogUrl),
                                         state + "/payload-catalog.json");
                if (source != kPayloadCatalogUrl)
                    merge_payload_catalog(result->releases,
                                          fetch(source, state + "/payload-catalog-custom.json"));
                result->done = true;
            })
            .detach();
    }

    void follow_payload_catalog()
    {
        if (!payload_catalog_refresh_ || !payload_catalog_refresh_->done.load())
            return;
        auto result = std::exchange(payload_catalog_refresh_, nullptr);
        if (result->releases.empty())
        {
            show_note(false, "Catalog could not refresh. The last available catalog is kept.");
            return;
        }
        payload_catalog_ = std::move(result->releases);
        payload_catalog_row_ = 0;
        show_note(true, "Payload Manager catalog updated.");
    }

    void toggle_payload_autoload(const Title &title, app::Feedback &feedback)
    {
        const auto &state = context_.library.state_dir;
        const auto name = title.path.substr(title.path.rfind('/') + 1);
        if (!managed_payload(title) || !payload_filename(name))
            return;
        if (payload_import_)
        {
            show_note(false, "Wait for the payload transfer to finish.");
            return;
        }
        load_payload_catalog();
        const auto release =
            std::find_if(payload_catalog_.begin(), payload_catalog_.end(),
                         [&](const auto &entry) { return entry.filename == name; });
        if (release == payload_catalog_.end())
        {
            show_note(false, "Only verified catalog downloads can be queued for startup.");
            return;
        }
        const auto file = state + "/payload-autoload.txt";
        std::string old;
        save::read_file(file, &old, 32u << 10);
        std::string pending;
        bool removed = false;
        for (std::size_t from = 0; from < old.size();)
        {
            const auto to = old.find('\n', from);
            const auto line = old.substr(from, to == std::string::npos ? to : to - from);
            if (line.starts_with(name + "\t"))
                removed = true;
            else if (!line.empty())
                pending += line + "\n";
            if (to == std::string::npos)
                break;
            from = to + 1;
        }
        if (!removed)
            pending += name + "\t" + release->sha256 + "\n";
        const bool saved = save::write_atomic(file, pending).empty();
        if (saved)
            payload_autoload_list_ = pending;
        show_note(saved, !saved    ? "Could not save payload autoload settings."
                         : removed ? "Payload autoload disabled."
                                   : "Payload autoload enabled for cold starts.");
        feedback.play(saved ? audio::Cue::saved : audio::Cue::error);
    }

    void start_payload_autoload()
    {
        if (payload_autoload_checked_ || !sys::on_console() || context_.library.state_dir.empty())
            return;
        payload_autoload_checked_ = true;
        const auto state = context_.library.state_dir;
        const auto path = state + "/payload-autoload.txt";
        std::string queue;
        if (!save::read_file(path, &queue, 32u << 10) || queue.empty())
            return;
        std::thread(
            [queue = std::move(queue), state]
            {
                std::unordered_set<std::string> dispatched;
                for (std::size_t start = 0; start < queue.size();)
                {
                    const auto end = queue.find('\n', start);
                    const auto line = std::string_view(queue).substr(
                        start, end == std::string::npos ? end : end - start);
                    const auto tab = line.find('\t');
                    if (tab != std::string::npos && payload_filename(line.substr(0, tab)))
                    {
                        const auto digest = line.substr(tab + 1);
                        const std::string filename(line.substr(0, tab));
                        std::string bytes;
                        if (digest.size() == 64 && !dispatched.contains(filename) &&
                            save::read_file(state + "/payloads/" + filename, &bytes, 16u << 20) &&
                            bytes.starts_with("\x7f"
                                              "ELF") &&
                            sha256_hex(bytes) == digest)
                        {
                            dispatched.insert(filename);
                            sys::send_payload(bytes, kLoaderPort);
                        }
                    }
                    if (end == std::string::npos)
                        break;
                    start = end + 1;
                }
            })
            .detach();
    }

    void download_payload(const PayloadRelease &release, app::Feedback &feedback)
    {
        if (payload_import_ || !sys::on_console() || context_.library.state_dir.empty())
        {
            show_note(false, payload_import_ ? "A payload transfer is already running"
                                             : "Payload downloads run on the PS5");
            feedback.play(audio::Cue::error);
            return;
        }
        const std::string dir = context_.library.state_dir + "/payloads";
        auto result = std::make_shared<PayloadImport>();
        result->download_name = release.name + " " + release.version;
        result->total.store(1);
        payload_import_ = result;
        const auto autoload = context_.library.state_dir + "/payload-autoload.txt";
        std::thread(
            [result, dir, release, autoload]
            {
                constexpr std::size_t limit = 16u << 20;
                const std::string path = dir + "/" + release.filename;
                std::string bytes;
                const auto previous = save::read_file(path, &bytes, limit) ? sha256_hex(bytes) : "";
                if (previous == release.sha256)
                    ++result->skipped;
                else if (!sys::http_get(release.url, limit, &bytes, &result->error))
                {
                    if (result->error.empty())
                        result->error = "The release file could not be downloaded.";
                }
                else if (!bytes.starts_with("\x7f"
                                            "ELF") ||
                         sha256_hex(bytes) != release.sha256)
                    result->error = "The release file did not match its pinned checksum.";
                else if (!save::ensure_directory(dir) || !save::write_atomic(path, bytes).empty())
                    result->error = "The release file could not be saved.";
                else
                {
                    ++result->copied;
                    std::string queue;
                    if (!previous.empty() && save::read_file(autoload, &queue, 32u << 10))
                    {
                        const std::string old_entry = release.filename + "\t" + previous + "\n";
                        const auto pos = queue.find(old_entry);
                        if (pos != std::string::npos && (pos == 0 || queue[pos - 1] == '\n'))
                        {
                            queue.replace(pos, old_entry.size(),
                                          release.filename + "\t" + release.sha256 + "\n");
                            if (!save::write_atomic(autoload, queue).empty())
                                result->error = "Payload updated, but its autoload entry could not be saved.";
                        }
                    }
                }
                result->processed.store(1);
                result->done.store(true);
            })
            .detach();
        feedback.play(audio::Cue::select);
    }

    void update_installed_payloads(app::Feedback &feedback)
    {
        if (payload_import_ || !sys::on_console() || payload_catalog_.empty())
            return;
        payload_update_batch_.clear();
        for (const auto &release : payload_catalog_)
        {
            const auto path = context_.library.state_dir + "/payloads/" + release.filename;
            if (std::any_of(titles().begin(), titles().end(), [&](const Title &title)
                            { return managed_payload(title) && title.path == path; }))
                payload_update_batch_.push_back(release);
        }
        if (payload_update_batch_.empty())
        {
            show_note(false, "No installed catalog payloads to update.");
            return;
        }
        payload_batch_updated_ = payload_batch_failed_ = payload_batch_current_ = 0;
        payload_batch_completed_ = 0;
        payload_batch_active_ = true;
        next_payload_update(feedback);
    }

    void next_payload_update(app::Feedback &feedback)
    {
        auto release = std::move(payload_update_batch_.front());
        payload_update_batch_.erase(payload_update_batch_.begin());
        download_payload(release, feedback);
    }

    std::vector<PayloadRelease> payload_update_batch_;
    int payload_batch_updated_ = 0, payload_batch_failed_ = 0, payload_batch_current_ = 0;
    int payload_batch_completed_ = 0;
    bool payload_batch_active_ = false;

    bool managed_payload(const Title &title) const
    {
        const std::string parent = context_.library.state_dir + "/payloads/";
        return !context_.library.state_dir.empty() && title.source == library::Source::payload &&
               title.path.starts_with(parent) &&
               title.path.find('/', parent.size()) == std::string::npos;
    }

    void ask_payload_update(const Title &title, app::Feedback &feedback)
    {
        if (payload_import_ || !managed_payload(title))
        {
            show_note(false, "Only payloads in Limitless's local folder can be updated here.");
            feedback.play(audio::Cue::error);
            return;
        }
        load_payload_catalog();
        const auto filename = title.path.substr(title.path.rfind('/') + 1);
        const auto release = std::find_if(payload_catalog_.begin(), payload_catalog_.end(),
                                           [&](const auto &entry) { return entry.filename == filename; });
        if (release != payload_catalog_.end())
        {
            download_payload(*release, feedback);
            return;
        }
        payload_update_path_ = title.path;
        ui::DialogContent content;
        content.icon = ui::StatusKind::info;
        content.title = "Update from USB";
        content.body = "Replace " + title.path.substr(title.path.rfind('/') + 1) +
                       " with a same-named file from USB?";
        content.buttons = {{"Cancel", ui::ButtonKind::secondary, false},
                           {"Update", ui::ButtonKind::primary, false}};
        dialog_.open(std::move(content), feedback);
    }

    void import_usb_payloads(app::Feedback &feedback, std::string update_path = {})
    {
        if (payload_import_ || !sys::on_console() || context_.library.state_dir.empty())
        {
            feedback.play(audio::Cue::error);
            return;
        }
        auto result = std::make_shared<PayloadImport>();
        payload_import_ = result;
        result->update = !update_path.empty();
        show_note(true, "Looking for ELF files on USB…");
        feedback.play(audio::Cue::select);
        std::thread(
            [result, destination = context_.library.state_dir + "/payloads",
             update_path = std::move(update_path)]()
            {
                std::vector<std::string> sources;
                for (int drive = 0; drive < 8; ++drive)
                {
                    const auto root = "/mnt/usb" + std::to_string(drive);
                    sources.push_back(root);
                    sources.push_back(root + "/payloads");
                }
                const auto files = library::scan_payloads(sources);
                if (!update_path.empty())
                {
                    const auto filename = update_path.substr(update_path.rfind('/') + 1);
                    const Title *candidate = nullptr;
                    for (const auto &file : files)
                    {
                        if (file.path.substr(file.path.rfind('/') + 1) != filename)
                            continue;
                        if (candidate)
                        {
                            result->error =
                                "More than one USB file matches. Leave one copy on USB.";
                            break;
                        }
                        candidate = &file;
                    }
                    result->total.store(1);
                    std::string current, replacement;
                    struct stat info = {};
                    if (result->error.empty())
                    {
                        if (!candidate)
                            result->error = "No same-named payload found on USB.";
                        else if (::lstat(update_path.c_str(), &info) != 0 ||
                                 !S_ISREG(info.st_mode) ||
                                 !save::read_file(update_path, &current, 32u << 20))
                            result->error = "The installed payload could not be read.";
                        else if (!save::read_file(candidate->path, &replacement, 32u << 20) ||
                                 !replacement.starts_with("\x7f"
                                                          "ELF"))
                            result->error = "The USB file is unreadable or is not an ELF.";
                        else if (replacement == current)
                            ++result->skipped;
                        else if (!save::write_atomic(update_path, replacement).empty())
                            result->error = "The updated payload could not be saved.";
                        else
                            ++result->copied;
                    }
                    result->processed.store(1);
                    result->done.store(true);
                    return;
                }
                result->total.store(static_cast<int>(files.size()));
                for (const Title &file : files)
                {
                    const auto name = file.path.substr(file.path.rfind('/') + 1);
                    const auto output = destination + "/" + name;
                    struct stat info = {};
                    if (::lstat(output.c_str(), &info) == 0)
                    {
                        ++result->skipped;
                        ++result->processed;
                        continue;
                    }
                    std::string bytes;
                    if (!save::read_file(file.path, &bytes, 32u << 20) ||
                        !bytes.starts_with("\x7f"
                                           "ELF") ||
                        !save::ensure_directory(destination) ||
                        !save::write_atomic(output, bytes).empty())
                        ++result->failed;
                    else
                        ++result->copied;
                    ++result->processed;
                }
                result->done.store(true);
            })
            .detach();
    }

    void update_payload_import(app::Feedback &feedback)
    {
        if (!payload_import_ || !payload_import_->done.load())
            return;
        const auto result = std::exchange(payload_import_, {});
        if (result->copied > 0)
            context_.rescan_requested = true;
        if (!result->download_name.empty())
        {
            if (result->copied > 0)
            {
                payload_autoload_list_.clear();
                save::read_file(context_.library.state_dir + "/payload-autoload.txt",
                                &payload_autoload_list_, 32u << 10);
            }
            if (payload_batch_active_)
            {
                ++payload_batch_completed_;
                payload_batch_updated_ += result->copied;
                payload_batch_current_ += result->skipped;
                if (!result->error.empty())
                    ++payload_batch_failed_;
                if (!payload_update_batch_.empty())
                {
                    next_payload_update(feedback);
                    return;
                }
                payload_batch_active_ = false;
                payload_activity_ = std::to_string(payload_batch_updated_) + " updated · " +
                                    std::to_string(payload_batch_current_) + " current · " +
                                    std::to_string(payload_batch_failed_) + " errors";
                show_note(payload_batch_failed_ == 0, payload_activity_);
                return;
            }
            payload_activity_ = !result->error.empty() ? result->error
                                : result->skipped > 0
                                    ? result->download_name + " is already installed"
                                    : result->download_name + " downloaded and verified";
            show_note(result->error.empty(), payload_activity_);
            return;
        }
        if (result->update)
        {
            payload_activity_ = !result->error.empty() ? result->error
                                : result->skipped > 0  ? "Payload is already up to date"
                                                       : "Payload updated from USB";
            show_note(result->error.empty(), payload_activity_);
            return;
        }
        const std::string status = result->copied + result->skipped + result->failed == 0
                                       ? "No ELF files found on USB"
                                       : std::to_string(result->copied) + " imported · " +
                                             std::to_string(result->skipped) +
                                             " already present · " +
                                             std::to_string(result->failed) + " failed";
        payload_activity_ = status;
        show_note(result->failed == 0, status);
    }

    void open_home_shortcut(int shortcut, app::Feedback &feedback)
    {
        constexpr int collections[] = {kHubFavourites, kHubMedia, kHubPayloads, kHubHomebrew};
        open_hub(collections[shortcut], feedback);
    }

    std::vector<int> platform_order() const
    {
        std::vector<int> order;
        for (const auto &key : prefs_.platform_order)
        {
            const auto match = std::find_if(kHubTiles.begin(), kHubTiles.end(),
                                            [&](const auto &tile) { return key == tile.logo; });
            if (match != kHubTiles.end())
                order.push_back(static_cast<int>(match - kHubTiles.begin()));
        }
        if (std::find(order.begin(), order.end(), kHubRetroarch) == order.end())
        {
            order.clear();
            for (int i = 0; i < kHubRetroarch; ++i)
                if (!retro_platform(i))
                    order.push_back(i);
            order.push_back(34); // Nintendo DS
            order.push_back(kHubVita);
            order.push_back(kHubRetroarch);
        }
        for (int i : kRetroPlatforms)
            if (std::find(order.begin(), order.end(), i) == order.end())
                order.push_back(i);
        for (int i = 0; i < kHubSearch; ++i)
            if (std::find(order.begin(), order.end(), i) == order.end())
                order.insert(std::find(order.begin(), order.end(), kHubRetroarch), i);
        return order;
    }

    std::vector<int> visible_home_platforms() const
    {
        auto order = platform_order();
        const auto divider = std::find(order.begin(), order.end(), kHubRetroarch);
        if (hub_mode_ == kHubRetroarch)
            order.erase(order.begin(), divider + 1);
        else
            order.erase(divider + 1, order.end());
        std::erase_if(order, [&](int i)
        {
            const auto &tile = kHubTiles[i];
            return (std::string_view(tile.logo) == "nds" && !context_.library.emulator.app("ecam")) ||
                   (i != kHubRetroarch &&
                    prefs_.tab_hidden(std::string("hub:") + tile.logo));
        });
        return order;
    }

    void update_home(const InputFrame &input, float dt, app::Feedback &feedback)
    {
        if (hub_moving_tile_ >= 0)
        {
            if (input.is_pressed(Action::back))
            {
                hub_moving_tile_ = -1;
                hub_move_order_.clear();
                feedback.play(audio::Cue::back);
                return;
            }
            if (input.is_pressed(Action::page_next) || input.is_pressed(Action::page_prev))
            {
                open_hub(hub_mode_ == kHubRetroarch ? -1 : kHubRetroarch, feedback);
                const auto targets = visible_home_platforms();
                hub_platform_ = targets.empty() ? kHubRetroarch : targets.front();
                return;
            }
            if (input.is_pressed(Action::confirm))
            {
                auto order = std::move(hub_move_order_);
                const int moving = std::exchange(hub_moving_tile_, -1);
                if (moving != hub_platform_)
                {
                    const auto from = std::find(order.begin(), order.end(), moving);
                    const auto before = std::find(order.begin(), order.end(), hub_platform_);
                    const auto old_divider = std::find(order.begin(), order.end(), kHubRetroarch);
                    const bool insert_after = before != order.end() && before != old_divider &&
                                              (from > old_divider) == (before > old_divider) &&
                                              from < before;
                    std::erase(order, moving);
                    auto target = std::find(order.begin(), order.end(), hub_platform_);
                    const auto divider = std::find(order.begin(), order.end(), kHubRetroarch);
                    if (hub_mode_ == kHubRetroarch && target == divider)
                        target = order.end();
                    else if (hub_mode_ != kHubRetroarch && target == order.end())
                        target = divider;
                    order.insert(insert_after ? target + 1 : target, moving);
                }
                prefs_.platform_order.clear();
                for (const int tile : order)
                    prefs_.platform_order.emplace_back(kHubTiles[tile].logo);
                hub_platform_ = moving;
                save_prefs();
                feedback.play(audio::Cue::saved);
                return;
            }
        }
        if (hub_confirm_pending_)
        {
            if (input.is_pressed(Action::back))
            {
                hub_confirm_pending_ = false;
                hub_confirm_time_ = 0.0f;
                return;
            }
            if (input.is_held(Action::confirm))
            {
                hub_confirm_time_ += dt;
                if (hub_confirm_time_ >= 2.0f)
                {
                    hub_confirm_pending_ = false;
                    hub_confirm_time_ = 0.0f;
                    hub_moving_tile_ = hub_platform_;
                    hub_move_order_ = platform_order();
                    show_note(true, "Choose a position. L1 / R1 switches between Home and Retro.");
                    feedback.play(audio::Cue::select);
                }
                return;
            }
            hub_confirm_pending_ = false;
            hub_confirm_time_ = 0.0f;
            open_hub(hub_platform_, feedback);
            return;
        }
        const Direction nav = input.nav;
        const int horizontal = nav == Direction::left ? -1 : nav == Direction::right ? 1 : 0;
        const int vertical = nav == Direction::up ? -1 : nav == Direction::down ? 1 : 0;
        const auto platforms = visible_home_platforms();
        const auto focused = std::find(platforms.begin(), platforms.end(), hub_platform_);
        int slot = focused == platforms.end() ? 0 : static_cast<int>(focused - platforms.begin());
        const int count = static_cast<int>(platforms.size());
        if (count == 0 && hub_mode_ == kHubRetroarch)
            return;
        if (count == 0)
            home_shortcuts_focused_ = true;
        if (count > kPlatformPageSize &&
            (input.is_pressed(Action::page_next) || input.is_pressed(Action::page_prev)))
        {
            const int pages = (count + kPlatformPageSize - 1) / kPlatformPageSize;
            const int page = slot / kPlatformPageSize;
            const int next =
                (page + pages + (input.is_pressed(Action::page_next) ? 1 : -1)) % pages;
            hub_platform_ =
                platforms[std::min(next * kPlatformPageSize + slot % kPlatformPageSize, count - 1)];
            home_shortcuts_focused_ = false;
            feedback.play(audio::Cue::tab);
            return;
        }
        if (home_shortcuts_focused_)
        {
            if (vertical < 0 && count > 0)
                home_shortcuts_focused_ = false;
            else
                home_shortcut_ = std::clamp(home_shortcut_ + horizontal, 0,
                                            static_cast<int>(kHomeShortcuts.size()) - 1);
        }
        else
        {
            const int row = slot / kPlatformColumns;
            const int column = slot % kPlatformColumns;
            if (horizontal != 0)
                slot = std::min(row * kPlatformColumns +
                                    std::clamp(column + horizontal, 0, kPlatformColumns - 1),
                                count - 1);
            else if (vertical < 0 && row > 0)
                slot -= kPlatformColumns;
            else if (vertical > 0 && row % 4 != 3 && (row + 1) * kPlatformColumns < count)
                slot = std::min(slot + kPlatformColumns, count - 1);
            else if (vertical > 0 && hub_mode_ != kHubRetroarch && hub_moving_tile_ < 0)
                home_shortcuts_focused_ = true;
        }
        if (count > 0)
            hub_platform_ = platforms[slot];
        if (nav != Direction::none)
            feedback.play(audio::Cue::focus);
        if (hub_moving_tile_ >= 0)
            return;
        if (input.is_pressed(Action::menu))
            open_settings(feedback);
        else if (input.is_pressed(Action::confirm))
        {
            if (home_shortcuts_focused_)
                open_home_shortcut(home_shortcut_, feedback);
            else if (hub_platform_ != kHubRetroarch && input.is_held(Action::confirm))
                hub_confirm_pending_ = true;
            else
                open_hub(hub_platform_, feedback);
        }
    }

    void launch_settings_utility(std::size_t index, app::Feedback &feedback)
    {
        const auto &utility = library::kBundledUtilities[index];
        const char *executable = utility.path;
        if (!file_exists(executable))
            show_note(false, std::string(utility.name) + " is unavailable in this build.");
        else
        {
            const auto &state = context_.library.state_dir;
            const auto checkpoint = state + "/return-selection.txt";
            if (state.empty() ||
                !save::write_atomic(checkpoint, std::string("manage-tool:") + utility.id).empty())
                show_note(false, "Could not save the return to Homebrew.");
            else
            {
                sys::launch_bundled_emulator(executable);
                std::remove(checkpoint.c_str());
                show_note(false, "The PS5 refused to start the bundled tool.");
            }
        }
        feedback.play(audio::Cue::error);
    }

    void update_manage(const InputFrame &input, app::Feedback &feedback)
    {
        if (input.is_pressed(Action::back))
            open_hub(-1, feedback);
        else if (input.nav == Direction::up || input.nav == Direction::down)
        {
            manage_focus_ = std::clamp(manage_focus_ + (input.nav == Direction::down ? 1 : -1), 0,
                                       static_cast<int>(kManageActions.size()) - 1);
            feedback.play(audio::Cue::focus);
        }
        else if (input.is_pressed(Action::confirm))
        {
            switch (manage_focus_)
            {
            case 0:
                open_hub(kHubSearch, feedback);
                break;
            case 1:
                scan_emulators(feedback);
                break;
            case 2:
                start_art(true);
                feedback.play(audio::Cue::select);
                break;
            case 3:
                open_settings(feedback, orion::SettingsPanel::Section::system);
                break;
            case 4:
                open_settings(feedback, orion::SettingsPanel::Section::network);
                break;
            case 5:
                open_local_files(feedback);
                break;
            case 6:
                open_local_files(feedback, true);
                break;
            case 7:

                if (const auto *app = find_title(kTorBoxId); app && !removed_ids_.contains(app->id))
                    queue_hub_launch(app->id, feedback);
                else
                {
                    show_note(false, "TorBox Downloader (PPSA97630) is not installed.");
                    feedback.play(audio::Cue::error);
                }
                break;
            }
        }
    }

    using SettingsCategory = orion::GameSettingsCategory;
    struct GameSettingsSection
    {
        SettingsCategory category;
        const char *name;
    };

    static constexpr GameSettingsSection kPs3SettingsSections[] = {
        {SettingsCategory::cpu, "CPU"},
        {SettingsCategory::graphics, "Graphics"},
        {SettingsCategory::audio, "Audio"},
        {SettingsCategory::performance, "Performance"},
        {SettingsCategory::controller, "Controller"},
        {SettingsCategory::system, "System"},
        {SettingsCategory::network, "Network"},
        {SettingsCategory::saves, "Savestate Settings"},
        {SettingsCategory::advanced, "Advanced Settings"}};

    static constexpr GameSettingsSection kPs2SettingsSections[] = {
        {SettingsCategory::cpu, "CPU and Emulation"},
        {SettingsCategory::graphics, "Graphics"},
        {SettingsCategory::rendering, "Rendering"},
        {SettingsCategory::display, "Display"},
        {SettingsCategory::performance, "Performance"},
        {SettingsCategory::speedhacks, "Speedhacks"},
        {SettingsCategory::game_fixes, "Hardware Fixes"},
        {SettingsCategory::audio, "Audio"},
        {SettingsCategory::controller, "Controller"},
        {SettingsCategory::system, "BIOS and System"},
        {SettingsCategory::memory_cards, "Memory Cards"},
        {SettingsCategory::cheats, "Cheats"},
        {SettingsCategory::patches, "Game Patches"},
        {SettingsCategory::textures, "Texture Replacement"},
        {SettingsCategory::saves, "Save Management"},
        {SettingsCategory::advanced, "Advanced Settings"}};

    static std::string library_display_id(const library::Title &title)
    {
        if (!title.serial.empty())
            return title.serial;
        if (title.id.starts_with("rom-") &&
            (title.system == "Sony - PlayStation" ||
             title.system == "Sony - PlayStation Portable"))
            return "Serial unavailable";
        return title.id;
    }

    static constexpr GameSettingsSection kPspSettingsSections[] = {
        {SettingsCategory::graphics, "Graphics"},
        {SettingsCategory::performance, "Performance"},
        {SettingsCategory::audio, "Audio"},
        {SettingsCategory::system, "System"},
        {SettingsCategory::advanced, "Advanced Settings"}};

    static constexpr GameSettingsSection kPorpoiseSettingsSections[] = {
        {SettingsCategory::graphics, "Graphics"},
        {SettingsCategory::performance, "Performance"},
        {SettingsCategory::audio, "Audio"},
        {SettingsCategory::controller, "Controller"},
        {SettingsCategory::saves, "Saves and Screenshots"},
        {SettingsCategory::system, "Console and Online"},
        {SettingsCategory::textures, "Textures"},
        {SettingsCategory::cheats, "Cheats"},
        {SettingsCategory::advanced, "Advanced Settings"}};

    static constexpr GameSettingsSection kSwanSettingsSections[] = {
        {SettingsCategory::display, "Display"},
        {SettingsCategory::graphics, "Graphics"},
        {SettingsCategory::controller, "Controls"},
        {SettingsCategory::mapping, "Button Mapping"},
        {SettingsCategory::audio, "Sound"},
        {SettingsCategory::achievements, "Achievements"},
        {SettingsCategory::performance, "Performance"},
        {SettingsCategory::system, "System"},
        {SettingsCategory::game_fixes, "Game Fixes"},
        {SettingsCategory::advanced, "Advanced Settings"}};

    static constexpr GameSettingsSection kGenesisSettingsSections[] = {
        {SettingsCategory::graphics, "Graphics"},
        {SettingsCategory::audio, "Audio"},
        {SettingsCategory::controller, "Controller"},
        {SettingsCategory::system, "System"},
        {SettingsCategory::advanced, "Advanced Settings"}};

    static constexpr GameSettingsSection kXpsSettingsSections[] = {
        {SettingsCategory::graphics, "Graphics"},
        {SettingsCategory::performance, "Performance"},
        {SettingsCategory::audio, "Audio"},
        {SettingsCategory::controller, "Controller"},
        {SettingsCategory::advanced, "Advanced Settings"}};

    static bool supports_game_profile(std::string_view key)
    {
        return key == "vita3k" || key == "ps5sx2" || key == "ps5sx3" || key == "psp5" || key == "porpoise" ||
               key == "swanstationps5" || key == "genesisplusgx" || key == "xpsemu" ||
               key == "eglantineps5" || key == "psflycast" || key == "ecam" || key == "ps5x360" ||
               key == "trinity360" || key == "snes9x" || key == "beetlepce" || key == "fbneo" || key == "psgopher" || key == "ymirstation" || key == "stella" || key == "arcadeps5" || key == "gbax" || key == "gbcx" || key == "ruffle" || key == "capymobile" || key == "supermodel" || key == "fceuxs5" || key == "furry5zx";
    }

    std::span<const GameSettingsSection> game_settings_sections() const
    {
        static constexpr GameSettingsSection vita[] = {
            {SettingsCategory::graphics, "Graphics"},
            {SettingsCategory::performance, "Performance"},
            {SettingsCategory::audio, "Audio"},
            {SettingsCategory::textures, "Textures"},
            {SettingsCategory::system, "System"},
            {SettingsCategory::advanced, "Advanced Settings"}};
        if (game_profile_.engine() == orion::ProfileEngine::vita3k)
            return vita;
        static constexpr GameSettingsSection flycast[] = {{SettingsCategory::graphics, "Graphics"},
                                                          {SettingsCategory::system, "System"}};
        if (game_profile_.engine() == orion::ProfileEngine::psflycast)
            return flycast;
        static constexpr GameSettingsSection n64[] = {
            {SettingsCategory::graphics, "Graphics"},
            {SettingsCategory::performance, "Performance"},
            {SettingsCategory::audio, "Audio"},
            {SettingsCategory::controller, "Controller"},
            {SettingsCategory::system, "System"}};
        if (game_profile_.engine() == orion::ProfileEngine::psgopher)
            return n64;
        static constexpr GameSettingsSection java[] = {
            {SettingsCategory::graphics, "Graphics"},
            {SettingsCategory::performance, "Performance"}};
        if (game_profile_.engine() == orion::ProfileEngine::capymobile)
            return java;
        static constexpr GameSettingsSection saturn[] = {
            {SettingsCategory::graphics, "Graphics"},
            {SettingsCategory::performance, "Performance"},
            {SettingsCategory::audio, "Audio"},
            {SettingsCategory::controller, "Controller"},
            {SettingsCategory::system, "System"}};
        if (game_profile_.engine() == orion::ProfileEngine::fbneo ||
            game_profile_.engine() == orion::ProfileEngine::beetlepce ||
            game_profile_.engine() == orion::ProfileEngine::ymirstation ||
            game_profile_.engine() == orion::ProfileEngine::arcadeps5 ||
            game_profile_.engine() == orion::ProfileEngine::gbax ||
            game_profile_.engine() == orion::ProfileEngine::gbcx ||
            game_profile_.engine() == orion::ProfileEngine::ruffle ||
            game_profile_.engine() == orion::ProfileEngine::supermodel ||
            game_profile_.engine() == orion::ProfileEngine::fceuxs5 ||
            game_profile_.engine() == orion::ProfileEngine::furry5zx)
            return saturn;
        static constexpr GameSettingsSection eglantine[] = {
            {SettingsCategory::graphics, "Graphics"},
            {SettingsCategory::performance, "Performance"},
            {SettingsCategory::audio, "Audio"},
            {SettingsCategory::controller, "Controller"},
            {SettingsCategory::system, "System"},
            {SettingsCategory::advanced, "Advanced Settings"}};
        static constexpr GameSettingsSection ecam[] = {
            {SettingsCategory::graphics, "Graphics"},
            {SettingsCategory::performance, "Performance"},
            {SettingsCategory::audio, "Audio"},
            {SettingsCategory::system, "System"},
            {SettingsCategory::advanced, "Advanced Settings"}};
        if (game_profile_.engine() == orion::ProfileEngine::snes9x ||
            game_profile_.engine() == orion::ProfileEngine::stella)
            return std::span(ecam, 3);
        if (game_profile_.engine() == orion::ProfileEngine::ecam_ds)
            return std::span(ecam, std::size(ecam) - 1);
        if (game_profile_.engine() == orion::ProfileEngine::ecam_wiiu ||
            game_profile_.engine() == orion::ProfileEngine::ecam_3ds)
            return ecam;
        if (game_profile_.engine() == orion::ProfileEngine::eglantine)
            return eglantine;
        if (game_profile_.is_psp5())
            return kPspSettingsSections;
        if (game_profile_.engine() == orion::ProfileEngine::porpoise)
            return kPorpoiseSettingsSections;
        if (game_profile_.engine() == orion::ProfileEngine::swanstation)
        {
            std::span<const GameSettingsSection> sections(kSwanSettingsSections);
            return game_profile_id_ == "swanstation-defaults" ? sections.first(6) : sections;
        }
        if (game_profile_.engine() == orion::ProfileEngine::genesis)
            return kGenesisSettingsSections;
        static constexpr GameSettingsSection trinity[] = {
            {SettingsCategory::graphics, "Graphics"},
            {SettingsCategory::performance, "Performance"},
            {SettingsCategory::system, "System"}};
        if (game_profile_.engine() == orion::ProfileEngine::trinity360)
            return trinity;
        static constexpr GameSettingsSection x360[] = {
            {SettingsCategory::graphics, "Graphics"},
            {SettingsCategory::performance, "Performance"},
            {SettingsCategory::audio, "Audio"},
            {SettingsCategory::controller, "Controller"},
            {SettingsCategory::system, "System"},
            {SettingsCategory::advanced, "Advanced Settings"}};
        if (game_profile_.engine() == orion::ProfileEngine::ps5x360)
            return x360;
        if (game_profile_.engine() == orion::ProfileEngine::xpsemu)
            return kXpsSettingsSections;
        return game_profile_.is_ps5sx2()
                   ? std::span<const GameSettingsSection>(kPs2SettingsSections)
                   : std::span<const GameSettingsSection>(kPs3SettingsSections);
    }

    static constexpr const char *kProfileActions[] = {
        "Apply Recommended Settings",     "Use Emulator Defaults",
        "Reset Known Defaults",           "Import Configuration",
        "Export Configuration",           "Backup Configuration",
        "Restore Configuration",          "Enable Custom Game Settings",
        "Copy Settings from Another Game"};

    struct RetroOption
    {
        const char *label;
        const char *key;
    };
    static constexpr RetroOption kRetroOptions[] = {
        {"Bilinear filtering", "video_smooth"},
        {"Integer scaling", "video_scale_integer"},
        {"Vertical sync", "video_vsync"},
        {"Audio mute", "audio_mute_enable"},
    };

    std::string retro_settings_path(const Title &title) const
    {
        const auto &state = context_.library.state_dir;
        return state.empty() || !library::is_item_id(title.id)
                   ? std::string()
                   : state + "/retro-settings/" + title.id + ".txt";
    }

    std::string retro_settings(const Title &title) const
    {
        std::string values;
        if (!save::read_file(retro_settings_path(title), &values, 32) ||
            values.size() != std::size(kRetroOptions) ||
            values.find_first_not_of("-01") != std::string::npos)
            values.assign(std::size(kRetroOptions), '-');
        return values;
    }

    void open_retro_settings(const Title &title, app::Feedback &feedback)
    {
        const auto values = retro_settings(title);
        menu_title_ = title.id;
        std::vector<ui::MenuItem> items;
        auto heading = menu_item(title.name + " · RetroArch settings");
        heading.disabled = true;
        items.push_back(std::move(heading));
        for (std::size_t i = 0; i < std::size(kRetroOptions); ++i)
        {
            auto item = menu_item(std::string(kRetroOptions[i].label) + "   ·   " +
                                  (values[i] == '-'   ? "Default"
                                   : values[i] == '1' ? "On"
                                                      : "Off"));
            item.tag = kItemRetroOption + static_cast<int>(i);
            items.push_back(std::move(item));
        }
        menu_.set_items(std::move(items));
        menu_.open(hub_action_button(1), feedback);
    }

    bool open_game_settings(const Title &title, app::Feedback &feedback)
    {
        const auto *app = game_emulator(title);
        if (app == nullptr || !supports_game_profile(app->key))
        {
            if (retro_platform(hub_mode_) && title.is_rom())
            {
                open_retro_settings(title, feedback);
                return true;
            }
            return false;
        }
        const bool ps2 = app->key == "ps5sx2";
        const bool psp = app->key == "psp5";
        const bool porpoise = app->key == "porpoise";
        const bool swan = app->key == "swanstationps5";
        const bool genesis = app->key == "genesisplusgx";
        const bool snes = app->key == "snes9x";
        const bool pce = app->key == "beetlepce";
        const bool neo = app->key == "fbneo";
        const bool java = app->key == "capymobile";
        const bool supermodel = app->key == "supermodel";
        const bool fceuxs5 = app->key == "fceuxs5";
        const bool spectrum = app->key == "furry5zx";
        const bool flash = app->key == "ruffle";
        const bool mame = app->key == "arcadeps5";
        const bool gbc = app->key == "gbcx";
        const bool gba = app->key == "gbax";
        const bool atari = app->key == "stella";
        const bool saturn = app->key == "ymirstation";
        const bool n64 = app->key == "psgopher";
        const bool flycast = app->key == "psflycast";
        const bool xps = app->key == "xpsemu";
        const bool ps5x360 = app->key == "ps5x360";
        const bool trinity = app->key == "trinity360";
        const bool eglantine = app->key == "eglantineps5";
        const bool ecam = app->key == "ecam";
        if (ecam && title.system != "Nintendo - Wii U" && title.system != "Nintendo - Nintendo 3DS" &&
            title.system != "Nintendo - Nintendo DS")
            return false;
        constexpr const char *swan_data = "/data/SwanStationPS5";
        const auto disc =
            (ps5x360 || trinity) ? library::xbox360_title_id(title.path)
            : eglantine          ? orion::GameProfile::eglantine_title_id(title.path)
            : psp                ? (!title.serial.empty() ? title.serial : library::psp5_disc_id(title.path))
            : swan ? orion::GameProfile::swanstation_disc(swan_data, title.path, title.rom)
            : xps  ? library::xbox_title_id(title.path)
                   : title.serial;
        if ((ps5x360 || trinity) && disc.empty())
        {
            show_note(false, "Game settings need a readable Xbox 360 title ID.");
            feedback.play(audio::Cue::error);
            return true;
        }
        if (eglantine && disc.empty() && app->root != "/app0/eglantine")
        {
            show_note(false, "Eglantine has no title ID for this file yet. Launch it once to record its ID.");
            feedback.play(audio::Cue::error);
            return true;
        }
        if (xps && disc.empty())
        {
            show_note(false, "XPSemu settings need the Xbox title ID from a readable ISO.");
            feedback.play(audio::Cue::error);
            return true;
        }
        if (genesis && !library::retro_runtime(app))
        {
            const auto key = orion::GameProfile::genesis_profile_key(title.system, title.path);
            if (!key.empty() && std::any_of(titles().begin(), titles().end(),
                                            [&](const Title &other)
                                            {
                                                return other.id != title.id &&
                                                       other.launcher == title.launcher &&
                                                       orion::GameProfile::genesis_profile_key(
                                                           other.system, other.path) == key;
                                            }))
            {
                show_note(false, "Two ROMs have the same Genesis Plus GX profile name.");
                feedback.play(audio::Cue::error);
                return true;
            }
        }
        if ((psp || porpoise || swan) && disc.empty())
        {
            show_note(false, psp ? "This PSP image has no readable DISC_ID in PSP_GAME/PARAM.SFO."
                                 : "This emulator's disc ID is unavailable. Scan the disc in the "
                                   "emulator first.");
            feedback.play(audio::Cue::error);
            return true;
        }
        const std::string ps2_data = !sys::on_console() && ps2 && !app->root.empty()
                                         ? app->root : "/data/PCSX2";
        if (ps2)
        {
            const auto stem = orion::GameProfile::ps5sx2_stem(title.path);
            const bool shared =
                !stem.empty() &&
                std::any_of(titles().begin(), titles().end(),
                            [&](const Title &other)
                            {
                                return other.id != title.id && other.system == title.system &&
                                       orion::GameProfile::ps5sx2_stem(other.path) == stem;
                            });
            if (shared)
            {
                show_note(false, "Two PS2 images share the same filename stem. PS5SX2 would use "
                                 "one profile for both.");
                feedback.play(audio::Cue::error);
                return true;
            }
        }
        const auto xbox360_data =
            app->root == "/app0" && ps5x360
                ? "/download0/xbox360ps5"
                : "/mnt/sandbox/" + app->title_id + "_000/download0/xbox360ps5";
        if (ps5x360)
            orion::GameProfile::apply_pending_ps5x360(xbox360_data, disc,
                                                      context_.library.state_dir);
        const std::string flycast_data = app->root != "/app0/psflycast" ? app->root
                                         : file_exists("/data/homebrew/PPSA99247/emu.cfg")
                                             ? "/data/homebrew/PPSA99247"
                                             : "/data/psflycast";
        const bool loaded =
            app->key == "vita3k" ? game_profile_.open_vita3k(app->root, title.serial)
            : trinity  ? game_profile_.open_trinity360("/data/homebrew/PPSA83600", disc)
            : ps5x360  ? game_profile_.open_ps5x360(xbox360_data, disc, context_.library.state_dir)
            : ps2      ? game_profile_.open_ps5sx2(ps2_data, title.path, context_.library.state_dir)
            : psp      ? game_profile_.open_psp5(app->root, disc, context_.library.state_dir)
            : porpoise ? game_profile_.open_porpoise(
                             orion::GameProfile::porpoise_data("/data/porpoise", app->root), disc,
                             context_.library.state_dir)
            : swan ? game_profile_.open_swanstation(orion::GameProfile::swanstation_user(swan_data),
                                                    disc, context_.library.state_dir)
            : java ? game_profile_.open_retro_ini(orion::ProfileEngine::capymobile, title.path, {}, context_.library.state_dir)
            : supermodel ? game_profile_.open_retro_ini(orion::ProfileEngine::supermodel, title.path, {}, context_.library.state_dir)
            : fceuxs5 ? game_profile_.open_retro_ini(orion::ProfileEngine::fceuxs5, title.path, {}, context_.library.state_dir)
            : spectrum ? game_profile_.open_retro_ini(orion::ProfileEngine::furry5zx, title.path, {}, context_.library.state_dir)
            : flash ? game_profile_.open_retro_ini(orion::ProfileEngine::ruffle, title.path, {}, context_.library.state_dir)
            : mame ? game_profile_.open_retro_ini(orion::ProfileEngine::arcadeps5, title.path, {}, context_.library.state_dir)
            : gbc ? game_profile_.open_retro_ini(orion::ProfileEngine::gbcx, title.path, {}, context_.library.state_dir)
            : gba ? game_profile_.open_retro_ini(orion::ProfileEngine::gbax, title.path, {}, context_.library.state_dir)
            : atari ? game_profile_.open_retro_ini(orion::ProfileEngine::stella, title.path, {}, context_.library.state_dir)
            : saturn ? game_profile_.open_retro_ini(orion::ProfileEngine::ymirstation, title.path, {}, context_.library.state_dir)
            : n64 ? game_profile_.open_retro_ini(orion::ProfileEngine::psgopher, title.path, {}, context_.library.state_dir)
            : snes || pce || neo ? game_profile_.open_retro_ini(
                  snes ? orion::ProfileEngine::snes9x : pce ? orion::ProfileEngine::beetlepce
                                                           : orion::ProfileEngine::fbneo, title.path, {}, context_.library.state_dir)
            : genesis ? game_profile_.open_genesis("/data/genplus", title.system, title.path,
                                                   context_.library.state_dir, library::retro_runtime(app) != nullptr)
            : ecam
                ? game_profile_.open_ecam(library::kEcamData, app->root, title.path, title.system)
            : eglantine ? game_profile_.open_eglantine("/data/eglantineps5", disc,
                                                       app->root == "/app0/eglantine", title.path)
            : flycast   ? game_profile_.open_psflycast(flycast_data, title.path)
            : xps ? game_profile_.open_xpsemu("/data/xpsemu", disc, context_.library.state_dir,
                                              app->root == "/app0/xpsemu")
                  : game_profile_.open(app->root, title.serial, context_.library.state_dir);
        if (!loaded)
        {
            if (ps5x360)
            {
                show_note(false,
                          "PS5X360's settings storage is unavailable while its sandbox is closed.");
                feedback.play(audio::Cue::error);
                return true;
            }
            show_note(false,
                      flycast ? "Start this game once so PSFlyCast can identify its settings."
                      : ecam  ? "Launch this game once to identify its settings profile."
                              : "Could not read this game's emulator configuration");
            feedback.play(audio::Cue::error);
            return true;
        }
        game_profile_id_ = title.id;
        game_profile_ps2_root_ = ps2_data;
        auto serial = orion::ps2_content::canonical_serial(title.serial);
        if (ps2 && serial.empty())
            serial = orion::ps2_content::canonical_serial(
                orion::GameProfile::ps5sx2_serial(ps2_data, title.path));
        game_profile_serial_ = ps2 ? serial : disc;
        const auto *emulator_title = find_title(app->title_id);
        game_profile_emulator_version_ = emulator_title ? emulator_title->version : "";
        game_profile_crc_ = ps2 ? orion::GameProfile::ps5sx2_cached_crc(ps2_data, serial) : "";
        game_profile_ps2_identity_checked_ = false;
        game_profile_content_.clear();
        ps2_group_names_.clear();
        ps2_expanded_row_ = -1;
        game_profile_category_ = ps2 || app->key == "ps5sx3" ? 1 : 0;
        game_profile_row_ = 0;
        game_profile_edit_ = true;
        game_profile_confirm_ = false;
        game_profile_age_ = 0.0f;
        game_profile_message_.clear();
        feedback.play(audio::Cue::modal_open);
        return true;
    }

    std::vector<std::size_t> game_settings_rows() const
    {
        std::vector<std::size_t> rows;
        const auto &settings = game_profile_.settings();
        for (std::size_t i = 0; i < settings.size(); ++i)
            if (!settings[i].hidden &&
                settings[i].category == game_settings_sections()[game_profile_category_].category)
                rows.push_back(i);
        return rows;
    }

    struct Ps2ContentRequest
    {
        std::atomic<bool> done{false};
        std::string title, status, serial, crc;
        bool ok = false;
    };

    bool game_settings_content_row() const
    {
        const auto category = game_settings_sections()[game_profile_category_].category;
        return game_profile_.is_ps5sx2() &&
               (category == SettingsCategory::patches || category == SettingsCategory::cheats ||
                category == SettingsCategory::textures);
    }

    void refresh_ps2_content()
    {
        game_profile_content_.clear();
        ps2_group_names_.clear();
        ps2_expanded_row_ = -1;
        if (!game_settings_content_row())
            return;
        if (!game_profile_ps2_identity_checked_)
        {
            game_profile_ps2_identity_checked_ = true;
            if (const auto *title = find_title(game_profile_id_))
            {
                const auto disc = library::ps2_iso_identity(title->path);
                if (!disc.serial.empty())
                {
                    game_profile_serial_ = disc.serial;
                    game_profile_crc_ = disc.crc;
                }
            }
        }
        game_profile_content_ = orion::ps2_content::installed(
            game_profile_ps2_root_, game_profile_serial_, game_profile_crc_,
            game_settings_sections()[game_profile_category_].category);
    }

    void download_ps2_content(app::Feedback &feedback, bool identify_only = false)
    {
        const auto *title = find_title(game_profile_id_);
        const auto data = game_profile_ps2_root_;
        auto serial = game_profile_serial_;
        const auto category = game_settings_sections()[game_profile_category_].category;
        if (ps2_content_)
            return;
        if (!sys::on_console())
            game_profile_message_ = "PS5SX2 downloads are available on the console.";
        else if (title != nullptr)
        {
            auto request = std::make_shared<Ps2ContentRequest>();
            request->title = game_profile_id_;
            ps2_content_ = request;
            game_profile_message_ = identify_only ? "Reading PS2 disc identity…"
                                                  : "Downloading PS5SX2 content…";
            feedback.play(audio::Cue::select);
            std::thread(
                [request, data, serial, crc = game_profile_crc_, category, path = title->path, identify_only]() mutable
                {
                    // Prefer the selected image's executable CRC to the last CRC cached
                    // for its serial, since two revisions can share the same serial.
                    const auto disc = library::ps2_disc_identity(path);
                    if (!disc.serial.empty())
                    {
                        serial = disc.serial;
                        crc = disc.crc;
                    }
                    else
                    {
                        if (serial.empty())
                            serial = orion::ps2_content::canonical_serial(
                                orion::GameProfile::ps5sx2_serial(data, path));
                        if (crc.empty())
                            crc = orion::GameProfile::ps5sx2_cached_crc(data, serial);
                    }
                    request->serial = serial;
                    request->crc = crc;
                    const auto result = serial.empty()
                        ? orion::ps2_content::Result{false, "No PS2 disc serial found. For CHD, "
                                                            "scan the game in PS5SX2 first."}
                        : category != SettingsCategory::textures && crc.empty()
                            ? orion::ps2_content::Result{false, "No executable CRC for this disc. "
                                                                "Boot it to gameplay in PS5SX2, then retry."}
                            : identify_only
                                ? orion::ps2_content::Result{true, "Disc CRC " + crc +
                                                                     " found. Select the patch again."}
                                : orion::ps2_content::download(data, serial, crc, category);
                    request->ok = result.first;
                    request->status = result.second;
                    request->done.store(true);
                })
                .detach();
            return;
        }
        feedback.play(audio::Cue::error);
    }

    bool game_settings_profile_actions() const
    {
        return game_settings_sections()[game_profile_category_].category ==
               SettingsCategory::advanced;
    }

    void open_swanstation_account(app::Feedback &feedback)
    {
        constexpr const char *runtime = "/app0/swanstation.bin";
        constexpr const char *request = "/app0/swanstation/launch-once.txt";
        const auto &state = context_.library.state_dir;
        if (game_profile_.dirty())
        {
            game_profile_message_ = "Save your changes before opening the RetroAchievements profile.";
            return;
        }
        if (state.empty() || !file_exists(runtime))
        {
            game_profile_message_ = "The bundled SwanStation account screen is unavailable.";
            return;
        }
        const auto checkpoint = state + "/return-selection.txt";
        if (save::write_atomic(checkpoint, "swanstation-account").empty())
        {
            if (save::write_atomic(request, "@ra-profile\n").empty())
            {
                sys::launch_bundled_emulator(runtime);
                std::remove(request);
            }
            std::remove(checkpoint.c_str());
        }
        game_profile_message_ = "Could not open the SwanStation account screen.";
        feedback.play(audio::Cue::error);
    }

    int ps2_group_index(int row) const
    {
        const int group = row - ps2_expanded_row_ - 1;
        return ps2_expanded_row_ >= 0 && group >= 0 &&
                       group < static_cast<int>(ps2_group_names_.size())
                   ? group : -1;
    }

    int ps2_content_index(int row, int options) const
    {
        const int groups_above = ps2_expanded_row_ >= 0 && row > ps2_expanded_row_
                                     ? static_cast<int>(ps2_group_names_.size()) : 0;
        return row - options - 1 - groups_above;
    }

    void update_game_settings(const InputFrame &input, float dt, app::Feedback &feedback)
    {
        game_profile_age_ += dt;
        if (ps2_content_ && ps2_content_->done.load())
        {
            const auto request = std::exchange(ps2_content_, nullptr);
            if (request->title == game_profile_id_)
            {
                game_profile_message_ = request->status;
                if (!request->serial.empty())
                    game_profile_serial_ = request->serial;
                if (!request->crc.empty())
                    game_profile_crc_ = request->crc;
                refresh_ps2_content();
                if (game_settings_content_row())
                    game_profile_row_ =
                        std::min(game_profile_row_, static_cast<int>(game_settings_rows().size() +
                                                                     game_profile_content_.size()) +
                                                        1);
                feedback.play(request->ok ? audio::Cue::saved : audio::Cue::error);
            }
        }
        if (input.is_pressed(Action::back))
        {
            if (game_profile_confirm_)
            {
                game_profile_confirm_ = false;
                game_profile_message_.clear();
            }
            else
            {
                const bool emulator_defaults = game_profile_id_ == "swanstation-defaults";
                game_profile_id_.clear();
                if (emulator_defaults)
                    open_settings(feedback, orion::SettingsPanel::Section::emulators, "swanstationps5");
                feedback.play(audio::Cue::modal_close);
            }
            return;
        }
        if (!game_settings_profile_actions() && input.is_pressed(Action::north))
        {
            game_profile_.reset_category(game_settings_sections()[game_profile_category_].category);
            game_profile_message_ =
                "Known category defaults staged. Select Save Game Settings to apply them.";
            return;
        }
        const auto rows = game_settings_rows();
        const bool actions = game_settings_profile_actions();
        const bool content = game_settings_content_row();
        const auto category = game_settings_sections()[game_profile_category_].category;
        if (game_profile_.is_ps5sx2() && category == SettingsCategory::memory_cards)
        {
            if (input.is_pressed(Action::west))
            {
                game_profile_message_ = game_profile_.create_memory_card();
                return;
            }
            if (input.is_pressed(Action::jump_prev))
            {
                game_profile_edit_ = false;
                feedback.play(audio::Cue::focus);
                return;
            }
            if (game_profile_edit_ && game_profile_row_ < static_cast<int>(rows.size()) &&
                game_profile_.is_memory_card_row(rows[game_profile_row_]) &&
                (input.nav == Direction::left || input.nav == Direction::right))
            {
                if (game_profile_.change(rows[game_profile_row_],
                                         input.nav == Direction::left ? -1 : 1))
                    feedback.play(audio::Cue::toggle);
                return;
            }
        }
        const int last =
            actions ? static_cast<int>(std::size(kProfileActions)) + game_profile_.is_ps5sx2()
                    : static_cast<int>(rows.size()) +
                          (content ? 1 + static_cast<int>(game_profile_content_.size() + ps2_group_names_.size()) : 0);
        const int vertical = input.nav == Direction::up ? -1 : input.nav == Direction::down ? 1 : 0;
        if (input.nav != Direction::none)
        {
            game_profile_confirm_ = false;
            game_profile_message_.clear();
            if (vertical != 0)
            {
                int &focus = game_profile_edit_ ? game_profile_row_ : game_profile_category_;
                focus = std::clamp(focus + vertical, 0,
                                   game_profile_edit_
                                       ? last
                                       : static_cast<int>(game_settings_sections().size()) - 1);
                if (!game_profile_edit_)
                {
                    game_profile_row_ = 0;
                    refresh_ps2_content();
                }
            }
            else if (!game_profile_edit_ && input.nav == Direction::right)
                game_profile_edit_ = true;
            else if (game_profile_edit_ && input.nav == Direction::left)
                game_profile_edit_ = false;
            feedback.play(audio::Cue::focus);
            return;
        }
        if (!input.is_pressed(Action::confirm))
            return;
        if (!game_profile_edit_)
        {
            game_profile_edit_ = true;
            feedback.play(audio::Cue::focus);
            return;
        }
        if (game_profile_row_ == last)
        {
            game_profile_message_ = game_profile_.save();
            const bool saved = game_profile_message_.empty();
            if (saved)
                game_profile_message_ =
                    game_profile_.settings_pending()
                        ? "Saved in Limitless. Pending until PS5X360's settings storage is "
                          "accessible."
                        : "Saved. Changes apply the next time the emulator starts this game.";
            feedback.play(saved ? audio::Cue::saved : audio::Cue::error);
            return;
        }
        if (content && game_profile_row_ == static_cast<int>(rows.size()))
        {
            download_ps2_content(feedback);
            return;
        }
        if (content && game_profile_row_ > static_cast<int>(rows.size()))
        {
            if (const int group = ps2_group_index(game_profile_row_); group >= 0)
            {
                game_profile_.toggle_mod(category == SettingsCategory::cheats, ps2_group_names_[group]);
                game_profile_message_ = "Group changed. Select Save Game Settings to apply it.";
                feedback.play(audio::Cue::toggle);
                return;
            }
            if (game_profile_row_ == ps2_expanded_row_)
            {
                ps2_group_names_.clear();
                ps2_expanded_row_ = -1;
                feedback.play(audio::Cue::focus);
                return;
            }
            const int index = ps2_content_index(game_profile_row_, static_cast<int>(rows.size()));
            if (ps2_expanded_row_ >= 0 && game_profile_row_ > ps2_expanded_row_)
                game_profile_row_ -= static_cast<int>(ps2_group_names_.size());
            ps2_expanded_row_ = -1;
            ps2_group_names_.clear();
            if (category != SettingsCategory::textures && game_profile_crc_.empty() &&
                !orion::ps2_content::patch_revision(game_profile_serial_,
                                                   game_profile_content_[index]).empty())
            {
                download_ps2_content(feedback, true);
                return;
            }
            ps2_group_names_ =
                orion::ps2_content::groups(game_profile_ps2_root_, game_profile_serial_, game_profile_crc_,
                                           category, game_profile_content_[index]);
            if (ps2_group_names_.empty())
            {
                const auto revision =
                    orion::ps2_content::patch_revision(game_profile_serial_, game_profile_content_[index]);
                if (category == SettingsCategory::textures)
                    game_profile_message_ = "Enable Texture Replacements above and save.";
                else if (!revision.empty() && game_profile_crc_.empty())
                    game_profile_message_ = "This file needs CRC " + revision +
                        ". The game CRC is unavailable, so its codes cannot be matched yet.";
                else if (!revision.empty() && revision != game_profile_crc_)
                    game_profile_message_ = "This file targets CRC " + revision +
                        ", but this game reports " + game_profile_crc_ + ".";
                else
                    game_profile_message_ =
                        "This file uses unnamed codes. PS5SX2 handles them when the matching disc boots.";
            }
            else
            {
                ps2_expanded_row_ = game_profile_row_;
                feedback.play(audio::Cue::focus);
            }
            return;
        }
        if (!actions)
        {
            if (game_profile_.engine() == orion::ProfileEngine::swanstation &&
                std::string_view(game_profile_.settings()[rows[game_profile_row_]].label) ==
                    "RetroAchievements profile / sign in")
            {
                open_swanstation_account(feedback);
                return;
            }
            if (game_profile_.engine() == orion::ProfileEngine::swanstation &&
                std::string_view(game_profile_.settings()[rows[game_profile_row_]].label) ==
                    "Player order")
            {
                const auto *title = find_title(game_profile_id_);
                const auto *app = title ? player_of(*title).app : nullptr;
                if (game_profile_.dirty())
                    game_profile_message_ = "Save first, then launch the game to assign controllers.";
                else if (!app || app->key != "swanstationps5" || app->root != "/app0/swanstation")
                    game_profile_message_ = "Open a game's Controls settings to assign players in its bundled SwanStation session.";
                else
                    launch(game_profile_id_, feedback, true);
                return;
            }
            const bool changed = game_profile_.change(rows[game_profile_row_], 1);
            feedback.play(changed ? audio::Cue::toggle : audio::Cue::error);
            return;
        }
        // Restoring or disabling a profile replaces the active file. Require
        // a separate confirmation after showing the action's effect.
        if ((game_profile_row_ == 1 || game_profile_row_ == 6) && !game_profile_confirm_)
        {
            game_profile_confirm_ = true;
            game_profile_message_ =
                game_profile_row_ == 1
                    ? "Press Select again to back up and disable this custom profile."
                    : "Press Select again to restore the backup and discard pending edits.";
            return;
        }
        game_profile_confirm_ = false;
        game_profile_message_.clear();
        if (game_profile_.is_ps5sx2() &&
            game_profile_row_ == static_cast<int>(std::size(kProfileActions)))
        {
            check_emulator_release(feedback, "ps5sx2");
            return;
        }
        const char *success = "Changes staged. Select Save Game Settings to apply them.";
        switch (game_profile_row_)
        {
        case 0:
            if (!game_profile_.has_recommended())
                game_profile_message_ = "No verified recommendations were found for this title";
            else
                game_profile_.apply_recommended();
            break;
        case 1:
            game_profile_message_ = game_profile_.use_emulator_defaults();
            success = "Custom profile disabled. The emulator will use its inherited settings.";
            break;
        case 2:
            game_profile_.reset_defaults();
            break;
        case 3:
            game_profile_message_ = game_profile_.import_values();
            break;
        case 4:
            game_profile_message_ = game_profile_.export_config();
            success = "Exported the saved profile to the Limitless data folder.";
            break;
        case 5:
            game_profile_message_ = game_profile_.backup();
            success = "Backed up the saved profile.";
            break;
        case 6:
            game_profile_message_ = game_profile_.restore();
            success = "Restored the backup. Changes apply on the next game start.";
            break;
        case 7:
            game_profile_message_ = game_profile_.enable_custom();
            success = "Custom settings enabled for this game.";
            break;
        case 8:
        {
            game_profile_copy_sources_ = game_profile_.copy_sources();
            if (game_profile_copy_sources_.empty())
            {
                game_profile_message_ = "No other saved profiles for this emulator.";
                break;
            }
            std::vector<ui::MenuItem> items;
            for (std::size_t i = 0;
                 i < std::min<std::size_t>(100, game_profile_copy_sources_.size()); ++i)
            {
                auto item = menu_item(game_profile_copy_sources_[i]);
                item.tag = kItemCopyGameSettings + static_cast<int>(i);
                items.push_back(std::move(item));
            }
            menu_.set_items(std::move(items));
            menu_.open({720, 375, 480, 48}, feedback);
            return;
        }
        }
        const bool ok = game_profile_message_.empty();
        if (ok)
            game_profile_message_ = success;
        feedback.play(ok ? audio::Cue::saved : audio::Cue::error);
    }

    void draw_game_settings(gfx::DrawList &list) const
    {
        const bool emulator_defaults = game_profile_id_ == "swanstation-defaults";
        Title emulator_title;
        if (emulator_defaults)
        {
            emulator_title.name = "SwanStationPS5";
            emulator_title.system = "Sony - PlayStation";
        }
        const Title *title = emulator_defaults ? &emulator_title : find_title(game_profile_id_);
        if (title == nullptr)
            return;
        const Color ink = Color::rgb(0xf2f5ff);
        const Color muted = Color::rgb(0xb4c0d9);
        const Color violet = Color::rgb(0xa477ff);
        const auto &fonts = context_.fonts;
        const float shown =
            context_.settings.reduced_motion ? 1.0f : tween::cubic_out(game_profile_age_ / 0.24f);
        list.push_opacity(shown);
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x040710, 0.93f));
        hub_panel(list, {148, 45, 1624, 984}, false, violet);
        const auto image = title->sharp_texture != 0 ? title->sharp_texture : title->texture;
        if (image != 0)
            list.image(image, {185, 78, 100, 108}, {0, 0, 1, 1}, ink, 9);
        const float title_x = image != 0 ? 313.0f : 185.0f;
        const auto name = fonts.display.font->fit(title->name, 42, 1330);
        ui::text(list, fonts.display, name.c_str(), title_x, 120, 42, ink);
        const auto *app = game_emulator(*title);
        std::string subtitle = library::short_system_name(title->system);
        if (app != nullptr)
            subtitle += "  /  " + app->name;
        const auto &serial = game_profile_serial_.empty() ? title->serial : game_profile_serial_;
        if (!serial.empty())
            subtitle += "  /  " + serial;
        if (!game_profile_emulator_version_.empty())
            subtitle += "  /  Emulator " + game_profile_emulator_version_;
        if (!game_profile_crc_.empty())
            subtitle += "  /  Last detected CRC " + game_profile_crc_;
        ui::text(list, fonts.regular, subtitle.c_str(), title_x, 157, 22, muted);
        ui::text(list, fonts.semibold,
                 emulator_defaults ? "Emulator Profile Settings"
                 : game_profile_.engine() == orion::ProfileEngine::ps5sx3 ? "PS5SX3 Game Settings"
                                                                        : "Game Settings",
                 title_x, 190, 24, violet);
        ui::text(list, fonts.regular,
                 emulator_defaults ? "Active SwanStation profile"
                 : game_profile_.settings_pending() ? "Pending PS5X360 profile"
                 : game_profile_.has_custom()     ? "Custom profile"
                                                  : "Emulator defaults",
                 1724, 153, 23, muted, gfx::Align::right);
        list.rounded_rect({185, 214, 1550, 1}, 0, violet.with_alpha(0.4f));

        const auto sections = game_settings_sections();
        const float step = game_profile_.is_ps5sx2() ? 36.0f : 55.0f;
        for (int i = 0; i < static_cast<int>(sections.size()); ++i)
        {
            const Rect rect{185, 247.0f + i * step, 390, step - 6};
            const bool selected = i == game_profile_category_;
            const bool focused = selected && !game_profile_edit_;
            if (focused)
                push_hub_focus(list, rect, 0.035f);
            if (selected || !game_profile_edit_)
                hub_panel(list, rect, selected && !game_profile_edit_, violet);
            ui::text(list, fonts.semibold, sections[i].name, 205, rect.y + rect.h * 0.71f, 22,
                     selected ? ink : muted);
            if (focused)
                list.pop_transform();
        }

        const auto rows = game_settings_rows();
        const bool actions = game_settings_profile_actions();
        const bool content = game_settings_content_row();
        const int options = static_cast<int>(rows.size());
        const int count =
            actions ? static_cast<int>(std::size(kProfileActions)) + game_profile_.is_ps5sx2()
                    : options + (content ? 1 + static_cast<int>(game_profile_content_.size() + ps2_group_names_.size()) : 0);
        ui::text(list, fonts.display, sections[game_profile_category_].name, 614, 280, 33, ink);
        constexpr int visible = 8;
        const int first =
            std::clamp(game_profile_row_ - visible + 1, 0, std::max(0, count - visible));
        if (count > visible)
        {
            const std::string range = std::to_string(first + 1) + "–" +
                                      std::to_string(std::min(count, first + visible)) + " of " +
                                      std::to_string(count) + " · Scroll";
            ui::text(list, fonts.semibold, range.c_str(), 1720, 280, 20, muted, gfx::Align::right);
        }
        for (int i = first; i < std::min(count, first + visible); ++i)
        {
            const Rect rect{610, 310.0f + (i - first) * 52.0f, 1110, 45};
            const bool focused = game_profile_edit_ && game_profile_row_ == i;
            if (focused)
                push_hub_focus(list, rect, 0.025f);
            hub_panel(list, rect, focused, violet);
            const auto *option =
                !actions && i < options ? &game_profile_.settings()[rows[i]] : nullptr;
            const int group = content ? ps2_group_index(i) : -1;
            const char *label =
                actions  ? (i == static_cast<int>(std::size(kProfileActions))
                                ? "Check for PS5SX2 Updates" : kProfileActions[i])
                : option ? option->label
                : group >= 0 ? ps2_group_names_[group].c_str()
                : i == options ? "Download for this game"
                               : game_profile_content_[ps2_content_index(i, options)].c_str();
            const auto visible_label = fonts.semibold.font->fit(
                label, 23, option || group >= 0 ? 675 : 1030);
            ui::text(list, fonts.semibold, visible_label.c_str(), group >= 0 ? 662 : 630,
                     rect.y + 31, 23, ink);
            if (option)
            {
                const auto value = game_profile_.display_value(rows[i]);
                const auto shown_value = fonts.regular.font->fit(value, 23, 375);
                ui::text(list, fonts.regular, shown_value.c_str(), 1698, rect.y + 31, 23,
                         option->locked ? muted : ink, gfx::Align::right);
            }
            else if (group >= 0)
            {
                const bool enabled = game_profile_.mod_enabled(
                    sections[game_profile_category_].category == SettingsCategory::cheats,
                    ps2_group_names_[group]);
                const Color state_color = enabled ? Color::rgb(0x85eba9) : muted;
                const Rect toggle{1650, rect.y + 11.0f, 48, 23};
                list.rounded_rect(toggle, 11.5f, state_color.with_alpha(0.22f));
                list.rounded_rect({toggle.x + (enabled ? 26.0f : 4.0f), toggle.y + 3.0f, 17, 17},
                                  8.5f, state_color);
                ui::text(list, fonts.semibold, enabled ? "On" : "Off", 1638, rect.y + 31, 23,
                         state_color, gfx::Align::right);
            }
            if (focused)
                list.pop_transform();
        }
        if (count == 0)
            ui::text(list, fonts.regular, "No verified per-game controls in this category", 630,
                     356, 23, muted);
        if (!actions && game_profile_edit_ && game_profile_row_ < options)
        {
            const auto &option = game_profile_.settings()[rows[game_profile_row_]];
            std::string description = option.profile_wide && !emulator_defaults
                                          ? "Applies to every game in this profile. " : "";
            description += option.description ? option.description
                           : option.locked ? "This configuration entry cannot be edited safely."
                                           : "";
            ui::paragraph(list, fonts.regular, description, 630,
                          334.0f + std::min(visible, count) * 52.0f, 23, 1050, 27, muted, 2);
        }
        const Rect save{610, 806, 1110, 64};
        const bool save_focused = game_profile_edit_ && game_profile_row_ == count;
        if (save_focused)
            push_hub_focus(list, save, 0.025f);
        hub_panel(list, save, save_focused, violet);
        ui::text(list, fonts.semibold,
                 emulator_defaults ? (game_profile_.dirty() ? "Save Emulator Settings *" : "Save Emulator Settings")
                 : game_profile_.dirty() ? "Save Game Settings *" : "Save Game Settings", save.cx(),
                 847, 25, ink, gfx::Align::center);
        if (save_focused)
            list.pop_transform();
        const std::string status =
            game_profile_message_.empty()
                ? (game_profile_.is_ps5sx2() && sections[game_profile_category_].category ==
                                                    SettingsCategory::memory_cards
                       ? "Square creates an 8 MB card. Left/Right selects a card, L2 selects "
                         "categories."
                       : "Changes apply when the game starts again. Back cancels unsaved changes.")
                : game_profile_message_;
        ui::paragraph(list, fonts.regular, status, 630, 911, 22, 1050, 26, muted, 2);
        const ui::Hint hints[] = {
            {ui::Button::triangle, "Reset category"},
            {context_.settings.swap_confirm ? ui::Button::circle : ui::Button::cross, "Select"},
            {context_.settings.swap_confirm ? ui::Button::cross : ui::Button::circle, "Back"}};
        const bool advanced = game_settings_profile_actions();
        ui::draw_hints(list, fonts, ui::GlyphStyle::dark(), hints + (advanced ? 1 : 0),
                       std::size(hints) - (advanced ? 1 : 0), 1715, true,
                       {.size = 29, .text_size = 22, .cy = 982});
        list.pop_opacity();
    }

    static bool cheat_download_tag(int tag)
    {
        return tag == kItemCheatRunnerDownloadCheats || tag == kItemCheatRunnerDownloadPatches ||
               tag == kItemCheatRunnerExtraCheats || tag == kItemCheatRunnerExtraPatches;
    }

    static const char *cheat_download_label(int tag)
    {
        if (tag == kItemCheatRunnerExtraCheats)
            return "PS5 cheat collection";
        if (tag == kItemCheatRunnerExtraPatches)
            return "CheatRunner patch collection";
        return tag == kItemCheatRunnerDownloadPatches ? "Patch collection" : "Cheat collection";
    }

    void open_cheat_runner(const Title &title, app::Feedback &feedback)
    {
        cheat_page_title_ = title.id;
        cheat_page_column_ = 0;
        for (int side = 0; side < 2; ++side)
        {
            cheat_page_cursor_[side] = 0;
            cheat_page_entries_[side].clear();
        }
        cheat_page_message_.clear();
        cheat_runner_queue_.emplace_back(title.id, kItemCheatRunnerCheats);
        cheat_runner_queue_.emplace_back(title.id, kItemCheatRunnerPatches);
        feedback.play(audio::Cue::select);
    }

    int cheat_page_extra(int side) const
    {
        if (side == 1)
            return kItemCheatRunnerExtraPatches;
        const Title *title = find_title(cheat_page_title_);
        return title && title->platform == library::Platform::ps5 ? kItemCheatRunnerExtraCheats : 0;
    }

    void update_cheat_page(const InputFrame &input, app::Feedback &feedback)
    {
        if (input.is_pressed(Action::back) || input.is_pressed(Action::jump_next))
        {
            cheat_page_title_.clear();
            feedback.play(audio::Cue::back);
            return;
        }
        if (input.nav == Direction::left || input.nav == Direction::right)
        {
            cheat_page_column_ = input.nav == Direction::right ? 1 : 0;
            feedback.play(audio::Cue::focus);
        }
        const int side = cheat_page_column_;
        int &cursor = cheat_page_cursor_[side];
        const int extra = cheat_page_extra(side);
        const int actions = extra ? 3 : 2;
        if (input.nav == Direction::up || input.nav == Direction::down)
        {
            cursor = std::clamp(cursor + (input.nav == Direction::down ? 1 : -1), 0,
                                actions + static_cast<int>(cheat_page_entries_[side].size()) - 1);
            feedback.play(audio::Cue::focus);
        }
        if (!input.is_pressed(Action::confirm))
            return;
        if (cursor == 0 || (extra && cursor == 1))
        {
            const int tag = cursor == 1 ? extra
                            : side == 1 ? kItemCheatRunnerDownloadPatches
                                        : kItemCheatRunnerDownloadCheats;
            const auto job = std::make_pair(cheat_page_title_, tag);
            if ((!cheat_runner_request_ || cheat_runner_request_->title != job.first ||
                 cheat_runner_request_->tag != job.second) &&
                std::find(cheat_runner_queue_.begin(), cheat_runner_queue_.end(), job) ==
                    cheat_runner_queue_.end())
            {
                cheat_runner_queue_.push_back(job);
                feedback.play(audio::Cue::select);
            }
        }
        else if (!cheat_runner_request_ && cheat_runner_queue_.empty())
        {
            if (cursor == actions - 1)
                run_cheat_runner(
                    cheat_page_title_,
                    side == 1 ? kItemCheatRunnerAutoPatches : kItemCheatRunnerAutoCheats, feedback);
            else
                run_cheat_runner(cheat_page_title_, kItemCheatRunnerEntry + cursor - actions,
                                 feedback, side == 1);
        }
    }

    struct CheatRunnerRequest
    {
        std::atomic<bool> done{false};
        std::atomic<bool> downloading{false};
        std::atomic<int> percent{-1};
        std::string title, error, message;
        std::vector<orion::cheatrunner::Entry> entries;
        int tag = 0;
        bool list = false;
        bool patches = false;
    };

    void run_cheat_runner(const std::string &id, int tag, app::Feedback &feedback,
                          bool patch_entry = false)
    {
        namespace runner = orion::cheatrunner;
        const Title *title = find_title(id);
        if (!title || !runner::supports(*title))
            return;
        if (!sys::on_console() || cheat_runner_request_)
        {
            const char *message =
                cheat_runner_request_ ? "Waiting for CheatRunner" : "CheatRunner runs on the PS5";
            if (cheat_page_title_ == id)
                cheat_page_message_ = message;
            show_note(false, message);
            return;
        }
        auto request = std::make_shared<CheatRunnerRequest>();
        request->title = title->id;
        request->tag = tag;
        request->list = tag == kItemCheatRunnerCheats || tag == kItemCheatRunnerPatches ||
                        tag >= kItemCheatRunnerEntry;
        request->patches = tag == kItemCheatRunnerPatches || tag == kItemCheatRunnerAutoPatches ||
                           (tag >= kItemCheatRunnerEntry && patch_entry);
        std::optional<runner::Entry> target;
        if (tag >= kItemCheatRunnerEntry)
        {
            const auto i = static_cast<std::size_t>(tag - kItemCheatRunnerEntry);
            const auto &entries = cheat_page_entries_[patch_entry ? 1 : 0];
            if (i >= entries.size() || (!entries[i].available && !entries[i].profile_editable))
                return;
            target = entries[i];
        }
        const auto download = runner::download_path(
            tag == kItemCheatRunnerDownloadCheats    ? runner::Action::download_cheats
            : tag == kItemCheatRunnerDownloadPatches ? runner::Action::download_patches
            : tag == kItemCheatRunnerExtraCheats     ? runner::Action::download_extra_cheats
            : tag == kItemCheatRunnerExtraPatches    ? runner::Action::download_extra_patches
                                                     : runner::Action::cheats,
            *title);
        cheat_runner_request_ = request;
        std::thread(
            [request, download, target, tag]
            {
                const std::string base(runner::kLocal);
                const std::string query = "?titleId=" + request->title;
                const std::string root = request->patches ? "/api/patches" : "/api/cheats";
                const auto get = [&](const std::string &path)
                {
                    std::string body, error;
                    if (!sys::http_get(base + path, 512u << 10, &body, &error))
                        body.clear();
                    return body;
                };
                const auto post = [&](const std::string &path, const std::string &data)
                {
                    std::string body, error;
                    if (!sys::http_post(base + path, {"Content-Type: application/json"}, data,
                                        16384, &body, &error))
                        body.clear();
                    return body;
                };
                const auto state = get("/api/state");
                if (!runner::service_ready(state))
                    request->error =
                        "Start CheatRunner on this PS5 with port 9999, then try R2 again.";
                else if (!download.empty())
                {
                    const auto source_start = download.find("source=") + 7;
                    const auto source = download.substr(
                        source_start, download.find('&', source_start) - source_start);
                    const bool started = runner::download_started(post(download, ""));
                    auto progress = runner::read_download(get("/api/cheats/repo/download/status"));
                    if (started || (progress.source == source && progress.state == "running"))
                    {
                        request->downloading.store(true);
                        int missed = 0;
                        for (;;)
                        {
                            if (progress.source == source && progress.state == "running")
                            {
                                missed = 0;
                                request->percent.store(progress.percent);
                            }
                            else if (progress.source == source && progress.state == "done")
                            {
                                request->message = std::to_string(progress.saved) + " saved, " +
                                                   std::to_string(progress.unchanged) +
                                                   " already present, " +
                                                   std::to_string(progress.failed) + " failed.";
                                request->patches = tag == kItemCheatRunnerDownloadPatches ||
                                                   tag == kItemCheatRunnerExtraPatches;
                                request->list = true;
                                if (request->patches)
                                    request->entries = runner::read_entries(
                                        get("/api/patches" + query), request->title, true, false);
                                else
                                    request->entries = runner::saved_cheats(
                                        get("/api/cheats" + query), request->title);
                                const auto saved = runner::profile_entries(
                                    get((request->patches ? std::string("/api/patches")
                                                          : std::string("/api/cheats")) +
                                        "/profile" + query),
                                    request->title, request->patches);
                                if (saved)
                                    for (auto &entry : request->entries)
                                    {
                                        const auto &key = request->patches ? entry.key : entry.name;
                                        entry.profile_editable = !key.empty();
                                        entry.autoload = std::find(saved->begin(), saved->end(),
                                                                   key) != saved->end();
                                    }
                                if (progress.saved + progress.unchanged == 0)
                                    request->error = "The collection did not provide any files. " +
                                                     request->message;
                                break;
                            }
                            else if (progress.source == source && progress.state == "error")
                            {
                                request->error = progress.error.empty()
                                                     ? "CheatRunner download failed."
                                                     : progress.error;
                                break;
                            }
                            else if (++missed == 3)
                            {
                                request->error = "Lost the collection download status. Try again.";
                                break;
                            }
                            std::this_thread::sleep_for(std::chrono::seconds(2));
                            progress =
                                runner::read_download(get("/api/cheats/repo/download/status"));
                        }
                        request->downloading.store(false);
                    }
                    else
                        request->error = progress.state == "running"
                                             ? "CheatRunner is downloading another collection."
                                             : "Could not start the collection download.";
                }
                else
                {
                    const auto path = root + (request->patches ? "" : "/state") + query;
                    const bool running = runner::running_title(state, request->title);
                    auto entries =
                        runner::read_entries(get(path), request->title, request->patches, running);
                    if (!running && !request->patches && entries.empty())
                        entries = runner::saved_cheats(get(root + query), request->title);
                    auto profile = runner::profile_entries(get(root + "/profile" + query),
                                                           request->title, request->patches);
                    if (target)
                    {
                        const auto match = std::find_if(
                            entries.begin(), entries.end(), [&](const auto &entry)
                            { return entry.name == target->name && entry.key == target->key; });
                        if (match == entries.end())
                            request->error = "The selected entry changed. Open the list again.";
                        else if (target->available && running && match->available &&
                                 target->active == match->active)
                        {
                            const auto operation =
                                runner::entry_path(request->title, request->patches, *match);
                            if (operation.empty() || !runner::success(get(operation)))
                                request->error = "CheatRunner could not change this entry.";
                            entries = runner::read_entries(
                                get(path), request->title, request->patches,
                                runner::running_title(get("/api/state"), request->title));
                        }
                        else if (!running && target->profile_editable && profile)
                        {
                            const auto &key = request->patches ? match->key : match->name;
                            const auto it = std::find(profile->begin(), profile->end(), key);
                            if (it == profile->end())
                                profile->push_back(key);
                            else
                                profile->erase(it);
                            if (runner::success(post(root + "/profile/save" + query,
                                                     runner::profile_body(*profile))))
                                request->message = "Autoload updated for this title.";
                            else
                            {
                                request->error = "CheatRunner could not save the autoload entry.";
                                profile = runner::profile_entries(get(root + "/profile" + query),
                                                                  request->title, request->patches);
                            }
                        }
                        else
                            request->error = "Trainer state changed. Open the list again.";
                    }
                    if (!running && profile)
                        for (auto &entry : entries)
                        {
                            const auto &key = request->patches ? entry.key : entry.name;
                            entry.profile_editable = !key.empty();
                            entry.autoload =
                                std::find(profile->begin(), profile->end(), key) != profile->end();
                        }
                    if (request->list)
                    {
                        if (!request->patches && entries.empty() && !target)
                            entries = runner::saved_cheats(get(root + query), request->title);
                        request->entries = std::move(entries);
                    }
                    else
                    {
                        const auto profile = runner::active_profile(entries, request->patches);
                        if (profile == "[]")
                            request->error = "No compatible, verified active entries to save.";
                        else if (runner::success(post(root + "/profile/save" + query, profile)))
                            request->message = "Autoload profile saved.";
                        else
                            request->error = "CheatRunner could not save the profile.";
                    }
                }
                request->done.store(true);
            })
            .detach();
        feedback.play(audio::Cue::select);
    }

    void poll_cheat_runner(app::Feedback &feedback)
    {
        if (cheat_runner_request_ && cheat_runner_request_->done.load())
        {
            const auto request = std::exchange(cheat_runner_request_, nullptr);
            cheat_runner_status_due_ = 0.0f;
            const bool on_page = cheat_page_title_ == request->title;
            if (on_page && request->list && (request->error.empty() || !request->entries.empty()))
            {
                const int side = request->patches ? 1 : 0;
                auto &entries = cheat_page_entries_[side];
                entries = std::move(request->entries);
                cheat_page_cursor_[side] =
                    std::min(cheat_page_cursor_[side],
                             (cheat_page_extra(side) ? 2 : 1) + static_cast<int>(entries.size()));
            }
            if (!request->error.empty())
            {
                if (on_page)
                    cheat_page_message_ = request->error;
                show_note(false, request->error);
                feedback.play(audio::Cue::error);
            }
            else if (!request->message.empty())
            {
                if (on_page)
                    cheat_page_message_ = request->message;
                show_note(true, request->message);
                if (cheat_download_tag(request->tag))
                    sys::notify(std::string(cheat_download_label(request->tag)) +
                                " download complete. " + request->message);
            }
        }
        if (!cheat_runner_request_ && !cheat_runner_queue_.empty())
        {
            auto [id, tag] = std::move(cheat_runner_queue_.front());
            cheat_runner_queue_.pop_front();
            if (cheat_download_tag(tag) || id == cheat_page_title_)
                run_cheat_runner(id, tag, feedback);
        }
    }

    struct CheatRunnerStatus
    {
        std::atomic<bool> done{false};
        std::string title;
        orion::cheatrunner::ModStatus status;
    };

    void update_cheat_runner_status(const Title *title)
    {
        namespace runner = orion::cheatrunner;
        if (cheat_runner_status_request_ && cheat_runner_status_request_->done.load())
        {
            const auto done = std::exchange(cheat_runner_status_request_, nullptr);
            if (title && title->id == done->title)
            {
                hub_native_mods_ = done->status;
                cheat_runner_status_due_ = clock_ + 10.0f;
            }
        }
        if (!title || !sys::on_console() || !runner::supports(*title) ||
            cheat_runner_status_request_ || cheat_runner_request_ ||
            clock_ < cheat_runner_status_due_)
            return;
        auto request = std::make_shared<CheatRunnerStatus>();
        request->title = title->id;
        cheat_runner_status_request_ = request;
        std::thread(
            [request]
            {
                const std::string base(runner::kLocal);
                const auto get = [&base](const std::string &path)
                {
                    std::string response, error;
                    if (!sys::http_get(base + path, 128u << 10, &response, &error))
                        response.clear();
                    return response;
                };
                const auto state = get("/api/state");
                if (runner::service_ready(state))
                {
                    json::Value root;
                    json::parse(state, &root);
                    const auto &running = root["running"];
                    const bool selected_running =
                        running["running"].bool_or(false) &&
                        running["titleId"].string_or("") == request->title;
                    const std::string query = "?titleId=" + request->title;
                    const auto cheats = get("/api/cheats/profile" + query);
                    const auto patches = get("/api/patches/profile" + query);
                    const auto live_cheats =
                        selected_running ? get("/api/cheats/state" + query) : "";
                    const auto live_patches = selected_running ? get("/api/patches" + query) : "";
                    request->status.cheats = runner::mod_state(live_cheats, cheats, request->title,
                                                               false, selected_running);
                    request->status.patches = runner::mod_state(
                        live_patches, patches, request->title, true, selected_running);
                }
                request->done.store(true);
            })
            .detach();
    }

    void open_hub_more(const Title &title, app::Feedback &feedback)
    {
        menu_title_ = title.id;
        std::vector<ui::MenuItem> items;
        items.push_back(local_item("Game Info", kItemDetails));
        if (shows_installed_content(title))
            items.push_back(local_item("Manage Content", kItemHubContent));
        ui::MenuItem favourite = menu_item(favourite_of(title.id) ? tr("Remove from Favourites")
                                                                  : tr("Add to Favourites"));
        favourite.tag = kItemFavourite;
        items.push_back(favourite);
        if (library::players_for(context_.library.emulator, title).size() >= 2)
        {
            ui::MenuItem player = menu_item(tr("Play with…"));
            player.tag = kItemPlayWith;
            items.push_back(player);
        }
        ui::MenuItem art = menu_item(tr("Find other art…"));
        art.tag = kItemFindArt;
        art.shortcut = "SteamGridDB";
        items.push_back(art);
        if (removable(title))
        {
            ui::MenuItem remove = menu_item(tr("Remove…"));
            remove.tag = kItemRemove;
            remove.danger = true;
            items.push_back(remove);
        }
        menu_.set_items(std::move(items));
        menu_.open(hub_action_button(kHubActionCount - 1), feedback);
    }

    void restore_hub_selection()
    {
        const std::string &state = context_.library.state_dir;
        std::string saved;
        if (state.empty() || !save::read_file(state + "/return-selection.txt", &saved, 1024))
            return;
        rebuild_hub();
        if (saved == "swanstation-account")
        {
            std::remove((state + "/return-selection.txt").c_str());
            app::Feedback feedback;
            open_settings(feedback, orion::SettingsPanel::Section::emulators, "swanstationps5");
            return;
        }
        constexpr std::string_view tool_prefix = "manage-tool:";
        if (saved.starts_with(tool_prefix))
        {
            const auto key = std::string_view(saved).substr(tool_prefix.size());
            std::remove((state + "/return-selection.txt").c_str());
            for (const auto &tool : library::kBundledUtilities)
                if (key == tool.id || key == tool.path)
                {
                    app::Feedback feedback;
                    open_hub(kHubHomebrew, feedback);
                    for (std::size_t i = 0; i < hub_rows_.size(); ++i)
                        if (hub_rows_[i] == tool.id)
                            hub_row_ = static_cast<int>(i);
                    break;
                }
            return;
        }
        const auto first = saved.find('\n');
        const std::string id = saved.substr(0, first);
        const Title *title = find_title(id);
        if (id.starts_with("vita:"))
        {
            const auto serial = std::string_view(id).substr(5);
            const auto installed = "/data/Vita3K/ux0/app/" + std::string(serial) + "/eboot.bin";
            for (const auto &candidate : titles())
            {
                if (candidate.system != "Sony - PlayStation Vita" || candidate.serial != serial)
                    continue;
                if (!title)
                    title = &candidate;
                if (candidate.path == installed)
                {
                    title = &candidate;
                    break;
                }
            }
        }
        const char *status_path =
            id.starts_with("vita:") || (title && title->system == "Sony - PlayStation Vita")
                ? "/data/Vita3K/launch-status.txt"
            : title && title->system == "Sony - PlayStation Portable"
                ? "/app0/psp5/launch-status.txt"
                : nullptr;
        if (status_path)
        {
            std::string status;
            if (save::read_file(status_path, &status, 512) && !status.empty())
                show_note(false, status);
            std::remove(status_path);
        }
        std::remove((state + "/return-selection.txt").c_str());
        if (title == nullptr)
            return;
        int mode = title->category == library::Category::media ? kHubMedia : hub_category(*title);
        int storage = 0, reverse = 0;
        std::string search;
        if (first != std::string::npos)
        {
            const auto end = saved.find('\n', first + 1);
            const auto line = std::string_view(saved).substr(first + 1);
            const bool vita_order = line.starts_with("v8 ");
            const bool ds_order = vita_order || line.starts_with("v7 ");
            const bool new_order = ds_order || line.starts_with("v6 ");
            const bool expanded_order = new_order || line.starts_with("v5 ");
            const bool current_order = expanded_order || line.starts_with("v4 ");
            const bool versioned =
                current_order || line.starts_with("v3 ") || line.starts_with("v2 ");
            int saved_mode = 0, saved_storage = 0, saved_reverse = 0;
            if (end != std::string::npos &&
                std::sscanf(line.data() + (versioned ? 3 : 0), "%d %d %d", &saved_mode,
                            &saved_storage, &saved_reverse) == 3 &&
                saved_mode >= -1 &&
                saved_mode <= (new_order        ? kHubHomebrew
                               : expanded_order ? 38
                                                : 24) &&
                saved_storage >= 0 && saved_storage < static_cast<int>(kHubStorage.size()) &&
                (saved_mode != kHubMedia || title->category == library::Category::media))
            {
                // Dreamcast was inserted before Recomp Games in the v2 tab order.
                mode = saved_mode + (!versioned && saved_mode >= 16 ? 1 : 0);
                if (new_order && !ds_order && mode >= kHubVita - 1)
                    ++mode;
                if (new_order && !vita_order && mode >= kHubVita)
                    ++mode;
                if (!new_order && expanded_order && mode >= 32)
                    mode += kHubSearch - 32;
                if (!expanded_order && mode >= 18)
                    mode += kHubSearch - 18;
                if (!current_order && (mode == 14 || mode == 16 || mode == kHubRetroarch))
                    mode = hub_category(*title);
                storage = saved_storage;
                reverse = saved_reverse != 0;
                search = saved.substr(end + 1);
            }
        }
        app::Feedback feedback;
        open_hub(mode, feedback);
        hub_storage_ = storage;
        hub_reverse_ = reverse != 0;
        query_ = std::move(search);
        rebuild_hub();
        auto at = std::find(hub_rows_.begin(), hub_rows_.end(), id);
        if (at == hub_rows_.end())
        {
            open_hub(hub_category(*title), feedback);
            at = std::find(hub_rows_.begin(), hub_rows_.end(), id);
        }
        if (at != hub_rows_.end())
        {
            hub_row_ = static_cast<int>(at - hub_rows_.begin());
        }
    }

    const library::EmulatorApp *game_emulator(const Title &title) const
    {
        if (!title.is_rom())
            return nullptr;
        if (title.system == "Sony - PlayStation Vita")
            return context_.library.emulator.app("vita3k");
        const auto *found_by = context_.library.emulator.app_of(title);
        if (found_by != nullptr && (found_by->key == "ps5sx3" || found_by->key == "psp5" ||
                                    found_by->key == "eglantineps5" || found_by->key == "ecam"))
            return found_by;
        const auto player = player_of(title);
        return player.app != nullptr ? player.app : found_by;
    }

    const library::EmulatorApp *platform_emulator() const
    {
        if (hub_mode_ < 0 || hub_mode_ >= kHubSearch)
            return nullptr;
        const std::string_view system(kHubTiles[hub_mode_].system);
        if (system.empty())
            return nullptr;
        if (const Title *title = hub_title())
            if (const auto *app = game_emulator(*title))
                return app;
        if (system == "Microsoft - Xbox 360")
        {
            const auto *bundled = context_.library.emulator.app("ps5x360");
            return bundled && bundled->root == "/app0"
                       ? bundled
                       : context_.library.emulator.app("trinity360");
        }
        for (const auto &app : context_.library.emulator.apps)
            if (std::find(app.systems.begin(), app.systems.end(), system) != app.systems.end())
                return &app;
        return nullptr;
    }

    void update_hub_mods(const Title *title)
    {
        const std::string id = title != nullptr ? title->id : std::string();
        const bool changed = hub_mods_id_ != id;
        if (changed)
        {
            hub_native_mods_ = {};
            cheat_runner_status_due_ = clock_ + 0.6f;
        }
        update_cheat_runner_status(title);
        hub_mods_id_ = id;
    }

    static bool opens_standalone_shelf(const library::EmulatorApp *app)
    {
        return app != nullptr && !app->starts_games &&
               (app->key == "ps5sx3" || app->key == "psp5" || app->key == "trinity360");
    }

    bool hub_opens_emulator(const Title &title) const
    {
        return !ps5sx3_tiles_.contains(title.id) && opens_standalone_shelf(player_of(title).app);
    }

    bool hub_can_play(const Title &title) const
    {
        if (hub_category(title) == kHubVita)
            return file_exists("/app0/vita3k.bin");
        if (!title.is_rom() || ps5sx3_tiles_.contains(title.id))
            return true;
        const auto player = player_of(title);
        return player.app != nullptr &&
               (player.app->starts_games || opens_standalone_shelf(player.app));
    }

    // The animation finishes before the launch helper is sent.
    void stop_hub_launch_video()
    {
        if (!std::exchange(hub_launch_video_, false))
            return;
        context_.background_video_once = false;
        context_.background_video_path.clear();
        background_video_check_ = 0.0f;
    }

    void queue_hub_launch(const std::string &id, app::Feedback &feedback)
    {
        if (launch_pending_ > 0.0f || !hub_launch_id_.empty())
            return;
        if (const Title *title = find_title(id); title != nullptr && !hub_can_play(*title))
        {
            show_note(false, title->system == "Sony - PlayStation 3"
                                 ? "This PS5SX3 build has no verified standalone game handoff"
                             : title->system == "Sony - PlayStation Portable"
                                 ? "This PSP5 build has no standalone game handoff"
                             : title->system == "Microsoft - Xbox 360"
                                 ? "Install Trinity 360 (PPSA83600) to open this Xbox 360 game"
                                 : hub_category(*title) == kHubVita
                                 ? "This package does not include the Vita3K runtime"
                                 : "Direct game launch unavailable");
            feedback.play(audio::Cue::error);
            return;
        }
        // The ROM header is a library hint. The 3DS loader decides whether
        // the supplied image or the installed CIA content can be opened.
        hub_launch_id_ = id;
        hub_launch_time_ = context_.settings.reduced_motion ? 0.15f : 0.55f;
        if (!context_.settings.reduced_motion)
        {
            const auto &state = context_.library.state_dir;
            const auto &themes = context_.library.themes_dir;
            const auto slash = themes.rfind('/');
            const std::string bundled =
                slash == std::string::npos ? "" : themes.substr(0, slash) + "/boot.mp4";
            for (const auto &path :
                 {selected_video("launch"), state.empty() ? "" : state + "/bootafter.mp4",
                  state.empty() ? "" : state + "/LIMITLESS-Boot.mp4",
                  state.empty() ? "" : state + "/boot.mp4", bundled})
                if (!path.empty() && file_exists(path))
                {
                    hub_launch_video_ = true;
                    hub_launch_time_ = 30.0f;
                    context_.background_video_path = path;
                    context_.background_video_once = true;
                    context_.background_video_speed = 1.0f;
                    context_.background_video_finished = false;
                    context_.background_video_failed = false;
                    break;
                }
        }
        feedback.play(audio::Cue::select);
    }

    void draw_hub_launch(gfx::DrawList &list) const
    {
        if (hub_launch_id_.empty())
            return;
        if (hub_launch_video_ && context_.background_video_texture != 0)
        {
            const Rect screen{0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight};
            list.image(context_.background_video_texture, screen,
                       fill_uv(context_.background_video_aspect), Color::rgb(0xffffff));
            return;
        }
        const Title *title = find_title(hub_launch_id_);
        const ui::Fonts &fonts = context_.fonts;
        const Color blue = Color::rgb(0x35baff);
        const float duration = context_.settings.reduced_motion ? 0.15f : 0.55f;
        const float progress = std::clamp(1.0f - hub_launch_time_ / duration, 0.0f, 1.0f);
        list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0, Color::rgb(0x03091d));
        const float radius =
            context_.settings.reduced_motion ? 160.0f : 150.0f + tween::cubic_out(progress) * 50.0f;
        const Rect ring{960.0f - radius, 460.0f - radius, 2.0f * radius, 2.0f * radius};
        list.glow(ring, radius, 40, blue.with_alpha(0.48f));
        list.ring(960, 460, radius, 3, blue.with_alpha(0.25f));
        list.arc(960, 460, radius, 6, -1.5707963f, -1.5707963f + 6.2831853f * progress, blue);
        ui::text(list, fonts.display, "LIMITLESS", 960, 480, 72, Color::rgb(0xf2f6ff),
                 gfx::Align::center, 7);
        const std::string name = fonts.semibold.font->fit(
            title != nullptr ? title->name : std::string("Game"), 32, 1500);
        ui::text(list, fonts.semibold, name.c_str(), 960, 752, 32, Color::rgb(0xf2f6ff),
                 gfx::Align::center);
        ui::text(list, fonts.regular,
                 hub_mode_ == kHubMedia      ? "Opening media app"
                 : hub_mode_ == kHubPayloads ? "Starting payload"
                                             : "Launching game",
                 960, 805, 24, blue, gfx::Align::center);
    }

    static void hub_panel(gfx::DrawList &list, const Rect &r, bool focused,
                          Color accent = Color::rgb(0x36baff))
    {
        if (focused)
            list.glow(r, 12.0f, 24.0f, accent.with_alpha(0.76f));
        list.gradient_rect(r, 10.0f,
                           focused ? gfx::mix(Color::rgb(0x12152b), accent, 0.45f)
                                   : gfx::mix(Color::rgb(0x090e17), accent, 0.08f),
                           Color::rgb(0x050812));
        list.bordered_rect(r, 10.0f, Color::rgb(0x000000, 0.0f), focused ? 3.0f : 1.0f,
                           accent.with_alpha(focused ? 1.0f : 0.55f));
    }

    std::array<int, 14> hub_focus() const
    {
        return {hub_mode_,
                static_cast<int>(hub_pane_),
                hub_row_,
                hub_platform_,
                home_shortcut_,
                home_shortcuts_focused_,
                !game_profile_id_.empty(),
                game_profile_edit_,
                game_profile_category_,
                game_profile_row_,
                !cheat_page_title_.empty(),
                cheat_page_column_,
                cheat_page_cursor_[cheat_page_column_],
                manage_focus_};
    }

    void push_hub_focus(gfx::DrawList &list, const Rect &card, float amount = 0.04f) const
    {
        const float scale =
            ui::focus_zoom_scale(hub_focus_age_, amount, context_.settings.reduced_motion);
        list.push_transform(scale, card.cx(), card.cy(), 0.0f, 0.0f);
    }

    void draw_hub_electricity(gfx::DrawList &list, const Rect &card) const
    {
        const bool still = context_.settings.reduced_motion;
        const Color blue = Color::rgb(0x28baff);
        list.bordered_rect(card, 10, Color::rgb(0x000000, 0), 2, blue);
        for (int edge = 0; edge < 2; ++edge)
        {
            const float direction = edge == 0 ? -1.0f : 1.0f;
            const float y = edge == 0 ? card.y : card.y + card.h;
            const float sweep = still ? 0.36f : 0.5f + 0.33f * std::sin(clock_ * 2.1f);
            const float distance = (edge == 0 ? sweep : 1.0f - sweep) * card.w;
            const float x = card.x + distance;
            const float span = std::min({card.w * 0.24f, distance - 8, card.w - distance - 8});
            list.line(x - span, y, x + span, y, 7, blue.with_alpha(0.21f));
            list.line(x - span, y, x + span, y, 2, Color::rgb(0xadeeff, 0.85f));
            const float fork = std::min(17.0f, span * 0.65f);
            list.line(x, y, x + fork * 0.32f, y + direction * 3.0f, 2, blue);
            list.line(x + fork * 0.32f, y + direction * 3.0f, x + fork, y + direction * 5.0f, 1,
                      blue.with_alpha(0.65f));
        }
    }

    static float icon_aspect(const Title &title, bool sharp)
    {
        const int width = sharp ? title.sharp_width : title.icon_width;
        const int height = sharp ? title.sharp_height : title.icon_height;
        return width > 0 && height > 0 ? static_cast<float>(width) / height : 1.0f;
    }

    const library::PlatformLogo *platform_image(std::string_view key) const
    {
        const auto &images = context_.library.platform_logos;
        const auto image = std::find_if(images.begin(), images.end(),
                                        [key](const auto &entry) { return entry.key == key; });
        return image == images.end() ? nullptr : &*image;
    }

    static float draw_platform_image(gfx::DrawList &list, const library::PlatformLogo &image,
                                     Rect bounds, Color ink, bool align_left = false)
    {
        const float width = std::min(bounds.w, bounds.h * image.aspect);
        const float height = width / image.aspect;
        const float x = align_left ? bounds.x : bounds.cx() - width * 0.5f;
        list.image(image.texture, {x, bounds.cy() - height * 0.5f, width, height}, {0, 0, 1, 1},
                   ink, 0);
        return x + width;
    }

    bool draw_platform_logo(gfx::DrawList &list, const HubTile &tile, Rect bounds, Color ink,
                            bool align_left = false) const
    {
        const std::string_view key(tile.logo);
        if (key == "recomp")
        {
            const float h = bounds.h * 0.65f;
            const float x = align_left ? bounds.x + h * 0.5f : bounds.cx();
            list.arc(x, bounds.cy(), h * 0.5f, 3, 0.5f, 5.9f, ink);
            ui::text(list, context_.fonts.semibold, "R", x, bounds.cy() + h * 0.23f, h * 0.70f, ink,
                     gfx::Align::center);
            return true;
        }
        const bool switch2 = key == "switch2";
        const auto *logo = platform_image(switch2 ? "switch" : key);
        if (logo == nullptr)
            return false;
        const float badge = switch2 ? bounds.h * 0.45f : 0.0f;
        bounds.w -= badge;
        const float right = draw_platform_image(list, *logo, bounds, ink, align_left);
        if (switch2)
            ui::text(list, context_.fonts.semibold, "2", right + badge * 0.5f,
                     bounds.cy() + badge * 0.33f, badge, ink, gfx::Align::center);
        return true;
    }

    static void draw_hardware_icon(gfx::DrawList &list, std::string_view key,
                                          Rect bounds, Color accent)
    {
        const float unit = std::min(bounds.w / 13.0f, bounds.h / 7.0f);
        const float x = bounds.cx(), y = bounds.cy();
        const auto frame = [&](Rect rect, float radius)
        {
            list.bordered_rect(rect, radius * unit, accent.with_alpha(0.20f),
                               unit * 0.20f, accent);
        };
        if (key == "psvita")
        {
            frame({x - 5.9f * unit, y - 2.65f * unit, 11.8f * unit, 5.3f * unit}, 1.75f);
            frame({x - 3.8f * unit, y - 2.2f * unit, 7.6f * unit, 4.4f * unit}, 0.35f);
            for (float side : {-1.0f, 1.0f})
            {
                const float px = x + side * 4.75f * unit;
                list.rounded_rect({px - 0.33f * unit, y + 0.7f * unit, 0.66f * unit,
                                   0.66f * unit}, 0.33f * unit, accent);
                list.line(px - 0.45f * unit, y - 0.72f * unit, px + 0.45f * unit,
                          y - 0.72f * unit, 0.2f * unit, accent);
            }
        }
        else if (key == "javame")
        {
            frame({x - 2.1f * unit, y - 3.45f * unit, 4.2f * unit, 6.9f * unit}, 0.6f);
            frame({x - 1.65f * unit, y - 2.7f * unit, 3.3f * unit, 2.9f * unit}, 0.22f);
            for (int row = 0; row < 3; ++row)
                for (int col = -1; col <= 1; ++col)
                    list.rounded_rect({x + (col - 0.32f) * unit, y + (0.75f + row * 0.7f) * unit,
                                       0.64f * unit, 0.34f * unit}, 0.12f * unit, accent);
        }
        else if (key == "flash")
        {
            frame({x - 4.8f * unit, y - 2.8f * unit, 9.6f * unit, 5.6f * unit}, 0.68f);
            list.line(x - 2.2f * unit, y - 1.6f * unit, x - 2.2f * unit, y + 1.6f * unit,
                      0.42f * unit, accent);
            list.line(x - 2.2f * unit, y - 1.6f * unit, x + 2.05f * unit, y, 0.42f * unit, accent);
            list.line(x + 2.05f * unit, y, x - 2.2f * unit, y + 1.6f * unit, 0.42f * unit, accent);
        }
        else if (key == "zxspectrum")
        {
            frame({x - 5.6f * unit, y - 2.45f * unit, 11.2f * unit, 4.9f * unit}, 0.55f);
            for (int row = 0; row < 3; ++row)
                for (int col = 0; col < 9; ++col)
                    list.rounded_rect({x + (-4.9f + col * 0.86f) * unit,
                                       y + (-0.95f + row * 0.8f) * unit, 0.59f * unit,
                                       0.45f * unit}, 0.12f * unit, accent);
            constexpr std::uint32_t stripes[] = {0xf75d60, 0xffd455, 0x5be48d, 0x54cfff};
            for (int i = 0; i < 4; ++i)
                list.line(x + (3.05f + i * 0.38f) * unit, y + 1.85f * unit,
                          x + (4.25f + i * 0.38f) * unit, y + 0.65f * unit, 0.23f * unit,
                          Color::rgb(stripes[i]));
        }
        else if (key == "atari2600")
        {
            frame({x - 5.65f * unit, y - 0.75f * unit, 11.3f * unit, 2.9f * unit}, 0.55f);
            list.rounded_rect({x - 5.3f * unit, y + 0.6f * unit, 10.6f * unit, 1.1f * unit},
                              0.12f * unit, Color::rgb(0xaf693c));
            for (int i = 0; i < 5; ++i)
                list.line(x + (-4.2f + i * 0.52f) * unit, y - 0.22f * unit,
                          x + (-4.2f + i * 0.52f) * unit, y + 0.25f * unit, 0.13f * unit, accent);
            frame({x + 1.55f * unit, y - 2.9f * unit, 2.8f * unit, 2.25f * unit}, 0.18f);
        }
        else if (key == "model3")
        {
            frame({x - 3.6f * unit, y - 3.3f * unit, 7.2f * unit, 6.6f * unit}, 0.65f);
            frame({x - 2.6f * unit, y - 2.5f * unit, 5.2f * unit, 3.6f * unit}, 0.45f);
            list.line(x - 1.6f * unit, y + 2 * unit, x + 1.6f * unit, y + 2 * unit,
                      unit * 0.24f, accent);
        }
        else
        {
            frame({x - 5.7f * unit, y - 1.9f * unit, 11.4f * unit, 3.8f * unit}, 0.65f);
            list.line(x - 4.1f * unit, y + 0.2f * unit, x - 0.4f * unit, y + 0.2f * unit,
                      unit * 0.25f, accent);
            for (int button = 1; button <= 3; ++button)
                list.rounded_rect({x + button * unit, y - 0.3f * unit, unit * 0.48f, unit * 0.6f},
                                  unit * 0.15f, accent);
        }
    }

    void draw_startup(gfx::DrawList &list) const
    {
        if (context_.background_video_once)
        {
            const Rect screen{0, 0, 1920, 1080};
            list.rounded_rect(screen, 0, Color::rgb(0x02050b));
            if (context_.background_video_texture != 0)
                list.image(context_.background_video_texture, screen,
                           fill_uv(context_.background_video_aspect), Color::rgb(0xffffff));
            return;
        }
        const float t = age_ / kStartupSeconds;
        const float alpha = 1.0f - tween::cubic_in_out((t - 0.61f) / 0.39f);
        const float reveal = tween::cubic_out(t / 0.48f);
        list.push_opacity(alpha);
        list.gradient_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x040817), Color::rgb(0x101d3c));
        const Color cyan = Color::rgb(0x52c7ff, reveal);
        list.arc(960, 525, 218, 4, -1.57f, -1.57f + 6.28f * reveal, cyan);
        list.arc(960, 525, 244, 2, t * 2.0f, t * 2.0f + 2.6f, cyan.with_alpha(0.36f * reveal));
        ui::text(list, context_.fonts.display, "LIMITLESS", 960, 542, 83,
                 Color::rgb(0xf0f5ff, reveal), gfx::Align::center, 9.0f);
        draw_limitless_mark(list, 960, 406, 0.9f);
        list.pop_opacity();
    }

    void draw_platform_tabs(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        const Color ink = Color::rgb(0xf0f5ff);
        const Color muted = Color::rgb(0xb5c8df);
        const Color cyan = theme_.accent;
        const auto platforms = visible_home_platforms();
        const auto focus = std::find(platforms.begin(), platforms.end(), hub_platform_);
        const int page = static_cast<int>(focus - platforms.begin()) / kPlatformPageSize;
        const int start = focus == platforms.end() ? 0 : page * kPlatformPageSize;
        const int count = static_cast<int>(platforms.size());
        if (count > kPlatformPageSize)
        {
            const auto indicator =
                "L1 / R1    " + std::to_string(page + 1) + " / " +
                std::to_string((count + kPlatformPageSize - 1) / kPlatformPageSize);
            ui::text(list, fonts.semibold, indicator, 1882, 555, 23, muted, gfx::Align::right);
        }
        const int shown = std::min(count - start, kPlatformPageSize);
        const int rows = (shown + kPlatformColumns - 1) / kPlatformColumns;
        const float top = hub_mode_ == kHubRetroarch ? 234.0f : 574.0f;
        const float height = rows == 0 ? 0.0f
                                       : std::min(hub_mode_ == kHubRetroarch ? 148.0f : 332.0f,
                                                  (906.0f - top + 9) / rows - 9);
        for (int slot = 0; slot < shown; ++slot)
        {
            const int i = platforms[start + slot];
            const int row = slot / kPlatformColumns;
            const int columns = std::min(kPlatformColumns, shown - row * kPlatformColumns);
            const float width = (1844.0f + 9) / columns - 9;
            const Rect card{38.0f + (width + 9) * (slot % kPlatformColumns),
                            top + (height + 9) * row, width, std::min(height, width * 0.60f)};
            const HubTile &tile = kHubTiles[i];
            const bool focused =
                hub_pane_ == HubPane::platforms && !home_shortcuts_focused_ && hub_platform_ == i;
            constexpr std::array<std::uint32_t, 18> accents{
                0x39baff, 0x486cff, 0x9559e8, 0x657aff, 0x41acdd, 0x9261e9,
                0x62bd67, 0x91c254, 0xe66379, 0xe66379, 0x40a5e6, 0xde727f,
                0x5bafe1, 0x9674ff, 0x43bb9e, 0x738fea, 0xf39051, 0xb45bef};
            const Color accent =
                focused || i == hub_mode_ ? cyan : Color::rgb(accents[i % accents.size()]);
            if (focused)
            {
                push_hub_focus(list, card);
                list.glow(card, 10, 20, cyan.with_alpha(0.7f));
            }
            const float tint = focused ? 0.36f : i == hub_mode_ ? 0.27f : 0.18f;
            list.gradient_rect(card, 9, Color::rgb(0x030611),
                               gfx::mix(Color::rgb(0x0b1123), accent, tint + 0.12f));
            list.bordered_rect(card, 9, Color::rgb(0x000000, 0.0f), focused ? 3.0f : 1.0f,
                               accent.with_alpha(focused ? 1.0f : 0.65f));
            if (focused)
                draw_hub_electricity(list, card);
            if (hub_moving_tile_ == i)
                list.bordered_rect(card.inset(5), 7, Color::rgb(0x000000, 0.0f), 2, cyan);
            const auto *hardware = platform_image(std::string("hardware-") + tile.logo);
            const auto *art = hardware;
            if (art == nullptr && hub_mode_ == kHubRetroarch)
                art = platform_image(std::string("retro-") + tile.logo);
            if (art == nullptr)
                art = platform_image(tile.logo);
            if (i == kHub2ds && art == nullptr)
                art = platform_image("hardware-n3ds");
            const float title_size = std::clamp(card.h * 0.18f, 13.0f, 30.0f);
            const auto label = fonts.semibold.font->fit(tile.label, title_size, card.w * 0.84f);
            const Rect logo{card.x + card.w * 0.13f, card.y + card.h * 0.06f, card.w * 0.74f,
                            card.h * 0.21f};
            if (hardware == nullptr || art != hardware ||
                !draw_platform_logo(list, tile, logo, ink))
                ui::text(list, fonts.semibold, label, card.cx(), card.y + card.h * 0.23f,
                         title_size, ink, gfx::Align::center);
            const Rect picture{card.x + card.w * 0.10f, card.y + card.h * 0.32f, card.w * 0.80f,
                               card.h * 0.60f};
            if (art)
                draw_platform_image(list, *art, picture, Color::rgb(0xffffff));
            else
                draw_hardware_icon(list, tile.logo, picture, accent);
            const std::string count =
                tile.integrated || hub_counts_[i] > 0 ? std::to_string(hub_counts_[i]) : "—";
            ui::text(list, fonts.semibold, count.c_str(), card.x + card.w - 12,
                     card.y + card.h - 10, 16, muted, gfx::Align::right);
            if (focused)
                list.pop_transform();
        }
    }

    void draw_hub_shortcuts(gfx::DrawList &list, ui::Button confirm) const
    {
        const ui::Fonts &fonts = context_.fonts;
        const Color ink = Color::rgb(0xf0f5ff);
        for (int i = 0; i < static_cast<int>(kHomeShortcuts.size()); ++i)
        {
            constexpr std::uint32_t colours[] = {0x25dcad, 0x39a4ff, 0xb65bff, 0xffa143};
            constexpr float width = 453.0f, gap = 14.0f;
            constexpr float total =
                width * kHomeShortcuts.size() + gap * (kHomeShortcuts.size() - 1);
            const Rect card{(gfx::kVirtualWidth - total) * 0.5f + (width + gap) * i, 937, width,
                            67};
            const bool focused = home_shortcuts_focused_ && home_shortcut_ == i;
            const Color accent = Color::rgb(focused ? 0x42bfff : colours[i]);
            if (focused)
                push_hub_focus(list, card);
            hub_panel(list, card, focused, accent);
            if (focused)
                draw_hub_electricity(list, card);
            constexpr float icon_width = 46.0f, label_gap = 20.0f;
            const auto label = kHomeShortcuts[i];
            const float label_width = fonts.semibold.font->measure(label, 31);
            const float left = card.cx() - (icon_width + label_gap + label_width) * 0.5f;
            const float x = left + icon_width * 0.5f;
            const float y = card.cy();
            const Color icon = Color::rgb(colours[i]);
            list.glow({x - 20, y - 20, 40, 40}, 10, 16, icon.with_alpha(0.4f));
            if (i == 2)
            {
                list.bordered_rect({x - 14, y - 14, 28, 28}, 4, icon.with_alpha(0.1f), 3, icon);
                for (int pin = -8; pin <= 8; pin += 8)
                {
                    list.line(x + pin, y - 14, x + pin, y - 23, 3, icon);
                    list.line(x + pin, y + 14, x + pin, y + 23, 3, icon);
                    list.line(x - 14, y + pin, x - 23, y + pin, 3, icon);
                    list.line(x + 14, y + pin, x + 23, y + pin, 3, icon);
                }
            }
            else if (i == 1)
            {
                list.bordered_rect({x - 23, y - 17, 46, 34}, 8, icon.with_alpha(0.1f), 3, icon);
                list.line(x - 5, y - 8, x - 5, y + 8, 3, icon);
                list.line(x - 5, y - 8, x + 8, y, 3, icon);
                list.line(x + 8, y, x - 5, y + 8, 3, icon);
            }
            else if (i == 0)
            {
                list.line(x - 15, y + 15, x + 7, y - 7, 8, icon);
                list.arc(x + 8, y - 8, 12, 4, 0.1f, 4.7f, icon);
            }
            else
            {
                for (int row : {-1, 1})
                    for (int col : {-1, 1})
                        list.bordered_rect({x + col * 11 - 8.0f, y + row * 11 - 8.0f, 16, 16}, 4,
                                           icon.with_alpha(0.18f), 2, icon);
            }
            ui::text(list, fonts.semibold, label, left + icon_width + label_gap, card.y + 43, 31,
                     ink);
            if (focused)
                list.pop_transform();
        }
        const ui::Hint hints[] = {{confirm, "Open"},
                                  {ui::Button::triangle, "Search"},
                                  {ui::Button::options, "Settings"}};
        ui::draw_hints(list, fonts, ui::GlyphStyle::dark(), hints, std::size(hints), 1885, true,
                       {.size = 32, .text_size = 22, .cy = 1041});
    }

    void draw_limitless_mark(gfx::DrawList &list, float x, float y, float scale) const
    {
        const Color cyan = Color::rgb(0x64e5ff);
        list.arc(x, y - 27 * scale, 26 * scale, 5 * scale, 2.95f, 5.78f, cyan);
        list.line(x - 26 * scale, y - 26 * scale, x - 26 * scale, y - 3 * scale, 5 * scale, cyan);
        list.bordered_rect({x - 42 * scale, y - 5 * scale, 84 * scale, 58 * scale}, 12 * scale,
                           Color::rgb(0x072843, 0.88f), 4 * scale, cyan);
        list.arc(x, y + 17 * scale, 6 * scale, 3 * scale, 0, 6.28f, cyan);
        list.line(x, y + 22 * scale, x, y + 34 * scale, 3 * scale, cyan);
    }

    void draw_home_brand(gfx::DrawList &list) const
    {
        draw_limitless_mark(list, 158, 421, 1.32f);
        ui::text(list, context_.fonts.display, "LIMITLESS", 250, 456, 83, Color::rgb(0xf2f8ff),
                 gfx::Align::left, 8);
        ui::text(list, context_.fonts.semibold, "Emulator Hub", 55, 557, 34, Color::rgb(0xf0f5ff));
        list.line(35, 567, 1885, 567, 2, Color::rgb(0x42bfff));
    }

    void draw_payload_catalog(gfx::DrawList &list) const
    {
        constexpr Rect catalog{746, 118, 1136, 580};
        constexpr Rect activity{746, 712, 1136, 198};
        const auto &fonts = context_.fonts;
        const Color ink = Color::rgb(0xf2f6ff);
        const Color muted = Color::rgb(0xa7bbd7);
        const Color cyan = theme_.accent;
        hub_panel(list, catalog, false, cyan);
        hub_panel(list, activity, false, cyan);
        ui::text(list, fonts.display,
                 payload_catalog_installed_only_ ? "Installed catalog payloads" : "Payload Manager Catalog",
                 779, 165, 34, ink);
        ui::text(list, fonts.semibold,
                 payload_favourites_only_ ? "Options · Show all" : "Options · Show favourites",
                 1848, 164, 22, muted, gfx::Align::right);
        list.line(779, 183, 1849, 183, 1, cyan.with_alpha(0.4f));
        constexpr int visible = 7;
        const auto rows = payload_catalog_rows();
        const int count = static_cast<int>(rows.size());
        const int selected = std::clamp(payload_catalog_row_, 0, std::max(0, count - 1));
        const int first = std::clamp(selected - visible / 2, 0, std::max(0, count - visible));
        if (rows.empty() && !payload_catalog_query_.empty())
            ui::text(list, fonts.regular, "No matching payloads. Press Triangle to change the search.",
                     795, 244, 22, muted);
        const PayloadRelease *description = nullptr;
        if (!payload_catalog_focused_)
            if (const Title *installed = hub_title())
            {
                const auto filename = installed->path.substr(installed->path.rfind('/') + 1);
                const auto release = std::find_if(
                    payload_catalog_.begin(), payload_catalog_.end(),
                    [&](const auto &entry) { return folded(entry.filename) == folded(filename); });
                if (release != payload_catalog_.end())
                    description = &*release;
            }

        for (int i = first; i < std::min(first + visible, count); ++i)
        {
            const auto &release = payload_catalog_[rows[i]];
            const Rect row{774, 196.0f + (i - first) * 65.0f, 1064, 58};
            const bool focus = payload_catalog_focused_ && i == selected;
            const auto path = context_.library.state_dir + "/payloads/" + release.filename;
            const bool installed =
                std::any_of(titles().begin(), titles().end(),
                            [&](const auto &title) { return title.path == path; });
            if (focus)
                description = &release;
            hub_panel(list, row, focus, cyan);
            const Color icon = installed ? Color::rgb(0x85eba9) : cyan;
            const float x = row.x + 30;
            const float y = row.cy();
            if (const auto *art = platform_image("payload-" + release.icon_key))
                draw_platform_image(list, *art, {x - 23, y - 22, 46, 44}, ink);
            else if (installed)
            {
                list.line(x - 9, y, x - 2, y + 7, 3, icon);
                list.line(x - 2, y + 7, x + 11, y - 8, 3, icon);
            }
            else
            {
                list.line(x, y - 10, x, y + 8, 3, icon);
                list.line(x - 7, y + 1, x, y + 8, 3, icon);
                list.line(x, y + 8, x + 7, y + 1, 3, icon);
            }
            const auto name = fonts.semibold.font->fit(release.name, 23, 720);
            ui::text(list, fonts.semibold, name.c_str(), row.x + 59, row.y + 35, 23, ink);
            ui::text(list, fonts.regular, release.version, row.x + row.w - 15, row.y + 35, 20,
                     muted, gfx::Align::right);
        }
        if (count > visible)
        {
            const float height = 448.0f * visible / count;
            const float top = 196 + (448.0f - height) * first / (count - visible);
            list.rounded_rect({1846, 196, 6, 448}, 3, cyan.with_alpha(0.2f));
            list.rounded_rect({1846, top, 6, height}, 3, cyan);
        }
        ui::text(list, fonts.regular,
                 payload_catalog_focused_
                     ? "X Download   △ Search   R2 Filter   □ Update   R3 Refresh   Options Source"
                     : "Right · Browse catalog",
                 779, 675, 21, muted);

        const auto detail = fonts.regular.font->wrap(
            description && !description->description.empty() ? description->description
                                                             : "No description available.",
            21, 1040);
        ui::text(list, fonts.display, "Payload details", 779, 750, 29, ink);
        if (description && (!description->category.empty() || !description->author.empty()))
        {
            const auto metadata = description->category +
                (description->category.empty() || description->author.empty() ? "" : " · ") +
                description->author;
            const auto fitted = fonts.semibold.font->fit(metadata, 20, 745);
            ui::text(list, fonts.semibold, fitted.c_str(), 1848, 748, 20, cyan, gfx::Align::right);
        }
        for (std::size_t i = 0; i < std::min(detail.size(), std::size_t{2}); ++i)
        {
            const auto line = i == 1 && detail.size() > 2
                                  ? fonts.regular.font->fit(detail[i] + " …", 21, 1040)
                                  : detail[i];
            ui::text(list, fonts.regular, line.c_str(), 779, 778 + i * 23.0f, 21, muted);
        }
        const int batch_done = payload_batch_completed_;
        const int total = payload_batch_active_
                              ? batch_done + 1 + static_cast<int>(payload_update_batch_.size())
                              : payload_import_ ? payload_import_->total.load() : -1;
        const int processed = payload_batch_active_
                                  ? batch_done
                                  : payload_import_ ? payload_import_->processed.load() : 0;
        const std::string state = payload_batch_active_ && payload_import_
                                      ? std::to_string(batch_done + 1) + " / " +
                                            std::to_string(total) + " · " + payload_import_->download_name
                                  : payload_import_ && !payload_import_->download_name.empty()
                                      ? "Downloading " + payload_import_->download_name + "…"
                                  : payload_import_ && total < 0 ? "Scanning USB…"
                                  : payload_import_ ? std::to_string(processed) + " / " +
                                                          std::to_string(total) + " files processed"
                                  : program_sent_             ? "Waiting for the ELF loader…"
                                  : payload_activity_.empty() ? "No active transfers"
                                                              : payload_activity_;
        const auto fitted = fonts.regular.font->fit(state, 24, 1040);
        ui::text(list, fonts.regular, fitted.c_str(), 779, 843, 23, muted);
        if (payload_import_ && total > 0)
        {
            const Rect track{779, 859, 1070, 12};
            list.rounded_rect(track, 6, Color::rgb(0x24466a));
            if (processed > 0)
                list.rounded_rect({track.x, track.y, track.w * processed / total, track.h}, 6,
                                  cyan);
        }
        const Title *selected_payload = hub_title();
        const bool swapped = context_.settings.swap_confirm;
        const ui::Hint hints[] = {
            {swapped ? ui::Button::circle : ui::Button::cross, "Run"},
            {ui::Button::square, "Import USB"},
            {ui::Button::l2, "Delete"},
            {ui::Button::r2, selected_payload && favourite_of(selected_payload->id) ? "Unfavourite" : "Favourite"},
            {ui::Button::right_stick, "Update USB"},
            {ui::Button::l1, "Autoload"},
            {swapped ? ui::Button::cross : ui::Button::circle, "Back"},
        };
        ui::draw_hints(list, fonts, ui::GlyphStyle::dark(), hints, std::size(hints), 1880, true,
                       {.size = 30, .text_size = 20, .cy = 1025});
    }

    bool hub_preview_ready() const
    {
        return !context_.gameplay_preview_path.empty() &&
               context_.gameplay_preview_path == context_.gameplay_preview_shown &&
               context_.gameplay_preview_texture != 0;
    }

    void draw_hub_video(gfx::DrawList &list, const Rect &bounds) const
    {
        const auto &fonts = context_.fonts;
        const Color ink = Color::rgb(0xf2f6ff);
        const Color cyan = Color::rgb(0x38c8ff);
        const bool focused = hub_pane_ == HubPane::video;
        const Rect picture{bounds.x, bounds.y, bounds.w, bounds.h - 57};
        list.image(context_.gameplay_preview_texture, picture,
                   fill_uv(context_.gameplay_preview_aspect, picture.w / picture.h), ink, 10);
        const Rect bar{bounds.x, bounds.y + bounds.h - 57, bounds.w, 57};
        hub_panel(list, bar, focused, cyan);
        const auto stamp = [](float seconds)
        {
            const int whole = static_cast<int>(seconds);
            const int remainder = whole % 60;
            return std::to_string(whole / 60) + (remainder < 10 ? ":0" : ":") +
                   std::to_string(remainder);
        };
        const float elapsed = context_.gameplay_preview_elapsed;
        const float duration = context_.gameplay_preview_duration;
        const std::string time = stamp(elapsed) + " / " + (duration > 0 ? stamp(duration) : "—");
        ui::text(list, fonts.semibold, context_.gameplay_preview_paused ? "Play" : "Pause",
                 bar.x + 16, bar.y + 35, 21, ink);
        ui::text(list, fonts.regular, time.c_str(), bar.x + 104, bar.y + 35, 21, ink);
        const Rect track{bar.x + 245, bar.cy() - 4, bar.w - 523, 8};
        list.rounded_rect(track, 4, Color::rgb(0x24466a));
        if (duration > 0 && elapsed > 0)
            list.rounded_rect(
                {track.x, track.y, track.w * std::clamp(elapsed / duration, 0.0f, 1.0f), track.h},
                4, cyan);
        ui::text(list, fonts.semibold,
                 focused
                     ? (hub_video_fullscreen_ ? "Square · Exit fullscreen" : "Square · Fullscreen")
                     : "↑ from actions · Video",
                 bar.x + bar.w - 16, bar.y + 35, 20, ink, gfx::Align::right);
    }

    void draw_cheat_page(gfx::DrawList &list) const
    {
        const auto &fonts = context_.fonts;
        const Color ink = Color::rgb(0xf2f6ff);
        const Color muted = Color::rgb(0xa7bbd7);
        const Color cyan = theme_.accent;
        const Color violet = Color::rgb(0xa280ff);
        const Color green = Color::rgb(0x53e9a0);
        list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0,
                          Color::rgb(0x040d23, 0.93f));
        ui::text(list, fonts.display, "Cheats & Patches", 48, 69, 47, ink);
        if (const Title *title = find_title(cheat_page_title_))
        {
            const std::string name = fonts.semibold.font->fit(title->name, 25, 950);
            ui::text(list, fonts.semibold, name.c_str(), 52, 107, 25, muted);
        }
        constexpr int visible = 9;
        for (int side = 0; side < 2; ++side)
        {
            const float x = 46.0f + side * 926.0f;
            const Color accent = side == 0 ? cyan : violet;
            hub_panel(list, {x, 133, 902, 672}, false, accent);
            ui::text(list, fonts.display, side == 0 ? "Cheats" : "Patches", x + 22, 179, 33, ink);
            const auto &entries = cheat_page_entries_[side];
            const int extra = cheat_page_extra(side);
            const int actions = extra ? 3 : 2;
            const int cursor = cheat_page_cursor_[side];
            const int start = std::max(0, cursor - actions - visible + 1);
            for (int i = 0; i < actions; ++i)
            {
                const Rect r{x + 17, 200.0f + i * 44, 868, 40};
                const bool focused = cheat_page_column_ == side && cursor == i;
                if (focused)
                    push_hub_focus(list, r, 0.025f);
                hub_panel(list, r, focused, accent);
                const char *label = i == 0 ? (side == 0 ? "Download Cheats" : "Download Patches")
                                    : i == actions - 1 ? "Save Active Entries to Autoload"
                                                       : cheat_download_label(extra);
                ui::text(list, fonts.semibold, label, r.x + 14, r.y + 28, 22, ink);
                if (focused)
                    list.pop_transform();
            }
            if (entries.empty())
            {
                const bool loading =
                    (cheat_runner_request_ && cheat_runner_request_->title == cheat_page_title_) ||
                    !cheat_runner_queue_.empty();
                ui::text(list, fonts.semibold,
                         loading ? "Checking for entries…" : "No matching entries", x + 32, 377, 25,
                         muted);
            }
            for (int i = start; i < static_cast<int>(entries.size()) && i < start + visible; ++i)
            {
                const auto &entry = entries[i];
                const Rect r{x + 17, 337.0f + (i - start) * 49, 868, 45};
                const bool focused = cheat_page_column_ == side && cursor == actions + i;
                if (focused)
                {
                    push_hub_focus(list, r, 0.025f);
                    hub_panel(list, r, true, accent);
                }
                else
                    list.line(r.x + 4, r.y + r.h, r.x + r.w - 4, r.y + r.h, 1,
                              accent.with_alpha(0.25f));
                const auto name = fonts.semibold.font->fit(entry.name, 24, r.w - 172);
                ui::text(list, fonts.semibold, name.c_str(), r.x + 14, r.y + 31, 24, ink);
                const bool enabled = entry.active || entry.autoload;
                const char *state = enabled                                     ? "On"
                                    : entry.available || entry.profile_editable ? "Off"
                                                                                : "Saved";
                const Rect toggle{r.x + r.w - 118, r.y + 7, 101, 31};
                list.bordered_rect(toggle, 15,
                                   enabled ? green.with_alpha(0.19f) : muted.with_alpha(0.12f), 1,
                                   enabled ? green : muted.with_alpha(0.5f));
                ui::text(list, fonts.semibold, state, toggle.cx(), toggle.y + 23, 19,
                         enabled ? green : muted, gfx::Align::center);
                if (focused)
                    list.pop_transform();
            }
            if (!entries.empty())
            {
                const std::string count =
                    std::to_string(start + 1) + "–" +
                    std::to_string(std::min(start + visible, static_cast<int>(entries.size()))) +
                    " of " + std::to_string(entries.size());
                ui::text(list, fonts.semibold, count.c_str(), x + 870, 793, 19, muted,
                         gfx::Align::right);
            }
        }
        hub_panel(list, {46, 823, 1828, 174}, false, cyan);
        const auto *active = cheat_runner_request_.get();
        const bool downloading = active && cheat_download_tag(active->tag);
        std::string heading = "Download Queue";
        std::string queued;
        int waiting = 0;
        for (const auto &[id, tag] : cheat_runner_queue_)
        {
            if (!cheat_download_tag(tag))
                continue;
            ++waiting;
            if (!queued.empty())
                queued += "  •  ";
            queued += cheat_download_label(tag);
            if (id != cheat_page_title_)
                queued += " (" + id + ")";
        }
        if (waiting > 0)
            heading += "  ·  " + std::to_string(waiting) + " waiting";
        ui::text(list, fonts.display, heading.c_str(), 70, 862, 27, ink);
        const int percent = downloading ? active->percent.load() : 0;
        if (downloading)
        {
            std::string status =
                std::string(cheat_download_label(active->tag)) + "  ·  " +
                (percent < 0 ? "Preparing download…" : std::to_string(percent) + "%");
            if (active->title != cheat_page_title_)
                status += "  ·  " + active->title;
            ui::text(list, fonts.semibold, status.c_str(), 70, 898, 23, ink);
        }
        else
        {
            const auto status = fonts.semibold.font->fit(
                cheat_page_message_.empty() ? "No active download" : cheat_page_message_, 23, 1780);
            ui::text(list, fonts.semibold, status.c_str(), 70, 898, 23, muted);
        }
        list.rounded_rect({70, 914, 1780, 10}, 5, cyan.with_alpha(0.23f));
        if (percent > 0)
            list.rounded_rect({70, 914, 1780 * std::min(percent, 100) / 100.0f, 10}, 5, cyan);
        else if (downloading && percent < 0)
        {
            const float offset =
                context_.settings.reduced_motion ? 0 : 1550 * std::abs(std::sin(clock_ * 1.8f));
            list.rounded_rect({70 + offset, 914, 230, 10}, 5, cyan);
        }
        if (!queued.empty())
        {
            const auto label = fonts.semibold.font->fit("Waiting  ·  " + queued, 21, 1780);
            ui::text(list, fonts.semibold, label.c_str(), 70, 962, 21, muted);
        }
        const bool swapped = context_.settings.swap_confirm;
        const ui::Hint hints[] = {
            {swapped ? ui::Button::circle : ui::Button::cross, "Select / Toggle"},
            {swapped ? ui::Button::cross : ui::Button::circle, "Back"},
        };
        ui::draw_hints(list, fonts, ui::GlyphStyle::dark(), hints, std::size(hints), 1850, true,
                       {.size = 30, .text_size = 20, .cy = 1032});
    }

    void draw_hub(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        const Color ink = Color::rgb(0xf2f6ff);
        const Color muted = Color::rgb(0xa7bbd7);
        const Color cyan = theme_.accent;
        const ui::Button confirm =
            context_.settings.swap_confirm ? ui::Button::circle : ui::Button::cross;
        const ui::Button back =
            context_.settings.swap_confirm ? ui::Button::cross : ui::Button::circle;
        list.gradient_rect({0, 0, 1920, 85}, 0, Color::rgb(0x122b4b, 0.97f),
                           Color::rgb(0x060e22, 0.96f));
        list.line(0, 84, 1920, 84, 2, cyan.with_alpha(0.47f));
        if (!hub_ftp_.empty())
        {
            const Rect ftp{43, 23, 320, 42};
            list.bordered_rect(ftp, 19, Color::rgb(0x04263c, 0.83f), 2, cyan);
            const float icon_x = ftp.x + 28;
            for (int tier = 0; tier < 3; ++tier)
                list.arc(icon_x, ftp.y + 12 + tier * 6, 9, 2.5f, 0.15f, 3.0f, cyan);
            const auto address = fonts.semibold.font->fit(hub_ftp_, 20, ftp.w - 57);
            ui::text(list, fonts.semibold, address.c_str(), ftp.x + 53, ftp.y + 26, 20, ink);
        }
        if (hub_mode_ >= 0 && hub_mode_ < kHubSearch)
        {
            const auto &tile = kHubTiles[hub_mode_];

            const bool has_logo = draw_platform_logo(list, tile, {82, 101, 148, 43}, ink);
            std::string name = tile.label;
            if (const auto *emulator = platform_emulator())
                name += " Emulator (" + emulator->name + ")";
            else
                name += " Library";
            const float left = has_logo ? 254.0f : 81.0f;
            const std::string label = fonts.semibold.font->fit(name, 27, 1080 - left);
            ui::text(list, fonts.semibold, label.c_str(), left, 133, 27, ink);
            const Rect count_badge{1595, 101, 287, 43};
            hub_panel(list, count_badge, false, cyan);
            const std::string count = std::to_string(hub_counts_[hub_mode_]) + " games";
            ui::text(list, fonts.semibold, count.c_str(), count_badge.cx(), 130, 23, ink,
                     gfx::Align::center);
        }
        if (hub_mode_ == kHubRetroarch)
        {
            ui::text(list, fonts.display, "Retro", 38, 181, 52, ink);
            draw_platform_tabs(list);
            const ui::Hint hints[] = {{confirm, "Open library"}, {back, "Home"}};
            ui::draw_hints(list, fonts, ui::GlyphStyle::dark(), hints, std::size(hints), 1885, true,
                           {.size = 32, .text_size = 22, .cy = 1041});
            return;
        }

        if (hub_mode_ == -1)
            list.line(1718, 20, 1718, 66, 1.5f, muted);
        float x = hub_mode_ == -1 ? 1228.0f : 1235.0f;
        for (const orion::Drive &drive : hub_drives_)
        {
            if (drive.space.capacity == 0 || x > 1520.0f)
                continue;
            const std::uint64_t used =
                drive.space.capacity - std::min(drive.space.free, drive.space.capacity);
            const std::string label = drive.kind == orion::DriveKind::console ? "Internal"
                                      : drive.kind == orion::DriveKind::usb
                                          ? "External " + std::to_string(drive.number + 1)
                                          : "Expansion Bay";
            const std::string amount =
                orion::format_bytes(used) + " / " + orion::format_bytes(drive.space.capacity);
            const std::string free = orion::format_bytes(drive.space.free) + " free";
            const std::string drive_label = label + " " + amount;
            const float label_width = fonts.regular.font->measure(drive_label, 19);
            const float label_size = std::min(19.0f, 19.0f * 196.0f / std::max(label_width, 1.0f));
            const Rect drive_icon{x, 12, 22, 17};
            list.bordered_rect(drive_icon, 4, Color::rgb(0x102a49), 1.5f, cyan);
            list.line(x + 5, 23, x + 13, 23, 2, cyan);
            ui::text(list, fonts.regular, drive_label.c_str(), x + 29, 27, label_size, ink);
            list.rounded_rect({x, 39, 225, 8}, 4, Color::rgb(0x24466a));
            list.gradient_rect(
                {x, 39,
                 225.0f * static_cast<float>(static_cast<double>(used) /
                                             static_cast<double>(drive.space.capacity)),
                 8},
                4, Color::rgb(0x64f7ff), Color::rgb(0x0086e9));
            ui::text(list, fonts.regular, free.c_str(), x, 67, 17, muted);
            x += 240.0f;
        }
        const Rect clock_badge{1785, 15, 98, 48};
        list.bordered_rect(clock_badge, 12, Color::rgb(0x08203b, 0.85f), 1.2f,
                           cyan.with_alpha(0.52f));
        ui::text(list, fonts.mono, hub_time_.c_str(), clock_badge.cx(), 48, 26, ink,
                 gfx::Align::center);
        const char *network = "";
        switch (hub_network_)
        {
        case sys::NetworkStatus::wifi:
            network = "Wi-Fi";
            break;
        case sys::NetworkStatus::online:
            network = "Network online";
            break;
        case sys::NetworkStatus::connecting:
            network = "Connecting";
            break;
        case sys::NetworkStatus::offline:
            network = "Offline";
            break;
        case sys::NetworkStatus::unknown:
            break;
        }
        if (hub_network_ == sys::NetworkStatus::wifi)
        {
            const Color wifi = Color::rgb(0x65edff);
            for (int ring = 1; ring <= 3; ++ring)
                list.arc(1763, 52, 7.5f * ring, 3.5f, -2.36f, -0.78f, wifi);
            list.rounded_rect({1760, 49, 6, 6}, 3, wifi);
        }
        else
            ui::text(list, fonts.regular, network, 1783, 84, 17, muted, gfx::Align::right);

        if (hub_mode_ == -1)
        {
            draw_home_brand(list);
            draw_platform_tabs(list);
            draw_hub_shortcuts(list, confirm);
            return;
        }

        if (hub_mode_ == kHubManage)
        {
            ui::text(list, fonts.display, "Manage Games", 96, 211, 52, ink);
            for (int i = 0; i < static_cast<int>(kManageActions.size()); ++i)
            {
                const Rect row{95, 241.0f + i * 60.0f, 760, 52};
                const bool focused = manage_focus_ == i;
                if (focused)
                    push_hub_focus(list, row, 0.035f);
                hub_panel(list, row, focused, Color::rgb(0xa477ff));
                ui::text(list, fonts.semibold, kManageActions[i], 125, row.y + 37, 28, ink);
                if (focused)
                    list.pop_transform();
            }
            const ui::Hint hints[] = {{confirm, "Open"}, {back, "Back"}};
            ui::draw_hints(list, fonts, ui::GlyphStyle::dark(), hints, std::size(hints), 1824, true,
                           {.size = 32, .text_size = 22, .cy = 1004});
            return;
        }

        const bool media = hub_mode_ == kHubMedia;
        const bool payloads = hub_mode_ == kHubPayloads;
        const bool homebrew = hub_mode_ == kHubHomebrew;
        const bool apps = media || homebrew;
        const std::string heading = hub_mode_ == 2 ? "PlayStation 3 Games"
                                    : hub_mode_ < kHubSearch
                                        ? std::string(kHubTiles[hub_mode_].label) + " Games"
                                    : hub_mode_ == kHubSearch     ? "All Games"
                                    : hub_mode_ == kHubFavourites ? "Favourites"
                                    : payloads                    ? "Payloads"
                                    : homebrew                    ? "Homebrew"
                                    : hub_mode_ == kHubRecent     ? "Recently Played"
                                                                  : "Media";
        const float shown = context_.settings.reduced_motion ? 1.0f : tween::cubic_out(hub_open_);
        const Color violet = cyan;
        list.push_opacity(shown);
        list.push_transform(1.0f, 0.0f, 0.0f, 0.0f, 12.0f * (1.0f - shown));
        const auto frame = [&](Rect panel)
        {
            list.glow(panel, 17, 25, cyan.with_alpha(0.43f));
            hub_panel(list, panel, false, cyan);
            list.bordered_rect(panel, 17, Color::rgb(0x000000, 0), 2, cyan);
        };
        list.line(35, 150, 1885, 150, 2, cyan.with_alpha(0.82f));
        list.line(35, 963, 1885, 963, 3, cyan.with_alpha(0.82f));
        frame(kHubList);
        const std::string label = fonts.display.font->fit(heading, 30, 438);
        ui::text(list, fonts.display, label.c_str(), 70, 205, 30, ink);
        const std::string summary = std::to_string(hub_rows_.size()) +
                                    (payloads   ? " payloads"
                                     : media    ? " installed apps"
                                     : homebrew ? " items"
                                                : " games") +
                                    (query_.empty() ? "" : "  /  " + query_);
        const std::string fitted = fonts.regular.font->fit(summary, 18, 380);
        ui::text(list, fonts.regular, fitted.c_str(), 72, 228, 18, muted);
        if (!apps && hub_title() && removable(*hub_title()) && hub_title()->remote.empty())
            ui::text(list, fonts.semibold, "L2  Delete", 560, 228, 18, muted, gfx::Align::right);
        ui::text(list, fonts.regular, kHubStorage[hub_storage_], 691, 228, 18, muted,
                 gfx::Align::right);
        ui::text(list, fonts.semibold, hub_reverse_ ? "Sort: Title (Z–A)" : "Sort: Title (A–Z)",
                 691, 199, 21, ink, gfx::Align::right);
        list.line(59, 236, 700, 236, 1.5f, cyan.with_alpha(0.65f));
        const int count = static_cast<int>(hub_rows_.size());
        const int first =
            std::max(0, std::min(hub_row_ - kHubVisibleRows / 2, count - kHubVisibleRows));
        for (int i = first; i < std::min(count, first + kHubVisibleRows); ++i)
        {
            const Title *title = find_title(hub_rows_[static_cast<std::size_t>(i)]);
            if (title == nullptr)
                continue;
            const Rect row{56, 245.0f + (i - first) * 86.0f, 638, 79};
            const bool focus = i == hub_row_ && hub_pane_ == HubPane::games &&
                               (!payloads || !payload_catalog_focused_);
            if (focus)
            {
                push_hub_focus(list, row, 0.035f);
                hub_panel(list, row, true, cyan);
                draw_hub_electricity(list, row);
            }
            else
                list.line(row.x + 9, row.y + row.h + 2, row.x + row.w - 8, row.y + row.h + 2, 1,
                          cyan.with_alpha(0.24f));
            const Rect thumbnail{row.x + 9, row.y + 4, 119, 71};
            const auto icon = title->texture != 0 ? title->texture : title->sharp_texture;
            const library::PlatformLogo *catalog_art = nullptr;
            if (payloads && icon == 0)
            {
                const auto filename = folded(title->path.substr(title->path.rfind('/') + 1));
                const auto release = std::find_if(payload_catalog_.begin(), payload_catalog_.end(),
                                                  [&](const auto &item)
                                                  { return folded(item.filename) == filename; });
                if (release != payload_catalog_.end())
                    catalog_art = platform_image("payload-" + release->icon_key);
            }
            if (catalog_art)
                draw_platform_image(list, *catalog_art, thumbnail.inset(4), ink);
            else if (icon != 0)
            {
                list.rounded_rect(thumbnail, 7, Color::rgb(0x101f39));
                list.image(icon, thumbnail, gfx::kFullUv, ink, 7);
            }
            else
            {
                list.rounded_rect(thumbnail, 7, Color::rgb(0x13294a));
                const int category = hub_category(*title);
                if (category >= 0)
                    draw_platform_logo(list, kHubTiles[category], thumbnail.inset(12), muted);
            }
            const std::string name = fonts.semibold.font->fit(title->name, 26, 365);
            ui::text(list, fonts.semibold, name.c_str(), row.x + 146, row.y + 36, 26, ink);
            const int drive = hub_storage_of(*title);
            std::string identity = library_display_id(*title);
            if (shows_installed_content(*title))
            {
                const auto version = hub_installed_.versions.find(title->id);
                if (version != hub_installed_.versions.end())
                    identity += " · " + version->second;
                else if (!title->version.empty())
                    identity += " · " + title->version;
            }
            if (payloads)
            {
                const auto filename = title->path.substr(title->path.rfind('/') + 1);
                const bool enabled = ("\n" + payload_autoload_list_).find("\n" + filename + "\t") !=
                                     std::string::npos;
                identity = "Installed";
                const Rect toggle{row.x + row.w - 141, row.y + 46, 131, 25};
                const Color tint = enabled ? Color::rgb(0x85eba9) : muted;
                list.bordered_rect(toggle, 12, Color::rgb(0x102a42), 1, tint.with_alpha(0.75f));
                list.circle(toggle.x + 12, toggle.cy(), 4, tint);
                ui::text(list, fonts.semibold, enabled ? "Autoload On" : "Autoload Off",
                         toggle.x + 22, toggle.y + 18, 15, tint);
            }
            const std::string sub = fonts.regular.font->fit(identity, 20, 350);
            ui::text(list, fonts.regular, sub.c_str(), row.x + 146, row.y + 63, 20, muted);
            const auto known_size = sizes_.find(title->id);
            const auto local_size = file_bytes_.find(title->path);
            const auto bytes = i == hub_row_                     ? hub_title_bytes_
                               : local_size != file_bytes_.end() ? local_size->second
                               : known_size != sizes_.end()      ? known_size->second
                                                                 : 0;
            if (bytes > 0)
                ui::text(list, fonts.semibold, orion::format_bytes(bytes).c_str(),
                         row.x + row.w - 14, row.y + 37, 21, ink, gfx::Align::right);
            if (!payloads)
                ui::text(list, fonts.regular, hub_storage_name(drive), row.x + row.w - 14,
                         row.y + 62, 18, drive == 2 ? Color::rgb(0x85eba9) : muted,
                         gfx::Align::right);
            if (focus)
                list.pop_transform();
        }
        if (count > kHubVisibleRows)
        {
            constexpr float track = 681;
            const float thumb = track * kHubVisibleRows / count;
            const float offset = (track - thumb) * first / (count - kHubVisibleRows);
            list.rounded_rect({704, 245, 7, track}, 3.5f, cyan.with_alpha(0.16f));
            list.rounded_rect({704, 245 + offset, 7, thumb}, 3.5f, Color::rgb(0x9fdcff));
        }
        if (count == 0)
        {
            const bool unavailable = hub_mode_ < kHubSearch && !kHubTiles[hub_mode_].integrated;
            ui::text(list, fonts.regular,
                     unavailable            ? "Scanner not integrated"
                     : payloads             ? "No payloads found"
                     : media                ? "No installed media apps found"
                     : homebrew             ? "No homebrew found"
                     : hub_mode_ == kHubVita ? "No Vita games or VPK files found"
                     : hub_mode_ == kHub2ds ? "No separate 2DS entries in PS5-ECAM"
                                            : "No games found",
                     115, 249, 23, muted);
        }

        if (payloads)
        {
            draw_payload_catalog(list);
            list.pop_transform();
            list.pop_opacity();
            return;
        }
        const Title *title = hub_title();
        frame(kHubVideo);
        hub_panel(list, kHubDetails, false, violet);
        if (title != nullptr)
        {
            const Rect art = kHubVideo.inset(10);
            const bool preview = hub_preview_ready();
            const std::uint32_t artwork =
                title->sharp_texture != 0 ? title->sharp_texture : title->texture;
            const float artwork_aspect = icon_aspect(*title, title->sharp_texture != 0);
            if (preview)
            {
                draw_hub_video(list, art);
            }
            else if (artwork != 0 && apps)
            {
                const float width = std::min(art.w - 40, (art.h - 40) * artwork_aspect);
                const float height = width / artwork_aspect;
                list.image(artwork, {art.cx() - width / 2, art.cy() - height / 2, width, height},
                           gfx::kFullUv, ink, 8);
            }
            else if (!apps && !payloads && title->wide_texture && title->wide_height > 0)
            {
                list.image(title->wide_texture, art, gfx::kFullUv, ink, 12);
                list.rounded_rect({art.x, art.y + art.h - 38, art.w, 38}, 8,
                                  Color::rgb(0x030818, 0.82f));
                ui::text(list, fonts.semibold,
                         context_.gameplay_preview_failed ? "MP4 found but could not be decoded"
                                                          : "No gameplay clip available",
                         art.x + 18, art.y + art.h - 12, 21, ink);
            }
            else
                ui::text(list, fonts.regular,
                         media                                       ? "Media app"
                         : title->source == library::Source::payload ? "Local ELF file"
                         : homebrew                                  ? "Homebrew app"
                         : context_.gameplay_preview_failed ? "MP4 found but could not be decoded"
                                                            : "No gameplay clip available",
                         art.cx(), art.cy(), 26, muted, gfx::Align::center);

            const Rect cover{746, 646, 270, 302};
            if (!apps && !payloads)
            {
                frame(cover);
                if (artwork)
                    list.image(artwork, cover, gfx::kFullUv, ink, 10);
            }
            const float title_x = apps || payloads ? 771.0f : 1043.0f;
            const float text_width = 1866.0f - title_x;
            const std::string name = fonts.display.font->fit(title->name, 42, text_width);
            ui::text(list, fonts.display, name.c_str(), title_x, 690, 42, ink);
            const std::string identifier = library_display_id(*title);
            const std::string identity =
                identifier + "  ·  " + hub_storage_name(hub_storage_of(*title));
            const std::string subtitle = fonts.semibold.font->fit(identity, 21, text_width);
            ui::text(list, fonts.semibold, subtitle.c_str(), title_x, 720, 21, cyan);
            const bool online = title->description.empty() && description_id_ == title->id &&
                                !description_.text.empty();
            const std::string description = online                        ? description_.text
                                            : !title->description.empty() ? title->description
                                            : description_request_ &&
                                                    description_request_->key == description_key_ &&
                                                    description_id_ == title->id
                                                ? "Looking up description…"
                                            : media    ? "Open this app to stream on your PS5."
                                            : payloads ? "Run this file using the console's loader."
                                                       : "No description available";
            ui::paragraph(list, fonts.regular, description, title_x, 754, 23, text_width, 25, ink,
                          3);
            if (online)
                ui::text(list, fonts.regular, "Google Gemini · AI-generated", title_x, 824, 17,
                         muted);
            int card = 0;
            const int fact_count = shows_installed_content(*title) ? 4 : 2;
            const float fact_width = (text_width - 14.0f * (fact_count - 1)) / fact_count;
            const auto fact = [&](const char *label, std::string value, Color accent)
            {
                const Rect bounds{title_x + card++ * (fact_width + 14), 847, fact_width, 71};
                hub_panel(list, bounds, false, accent);
                list.rounded_rect({bounds.x + 12, bounds.y + 13, 4, 49}, 2, accent);
                ui::text(list, fonts.regular, label, bounds.x + 26, bounds.y + 27, 18, muted);
                const auto fitted = fonts.semibold.font->fit(value, 23, bounds.w - 37);
                ui::text(list, fonts.semibold, fitted.c_str(), bounds.x + 26, bounds.y + 54, 23,
                         ink);
            };
            if (shows_installed_content(*title))
            {
                const auto version = hub_installed_.versions.find(title->id);
                fact(version != hub_installed_.versions.end() ? "Patch Version"
                     : title->version.empty()                 ? "Patch Version"
                                                              : "Base Version",
                     version != hub_installed_.versions.end() ? version->second
                     : title->version.empty()                 ? "Unknown"
                                                              : title->version,
                     Color::rgb(0xb864ff));
                int dlc = 0;
                const std::string prefix = title->id + "/";
                for (const std::string &entry : hub_installed_.addcont)
                    if (entry.starts_with(prefix))
                        ++dlc;
                fact("DLC Installed",
                     title->is_rom() || !hub_installed_.addcont_known
                         ? "Unknown"
                         : std::to_string(dlc) + " items",
                     Color::rgb(0x30e8a7));
            }
            fact(apps || payloads ? "Size" : "Game Size",
                 hub_title_bytes_ > 0 ? orion::format_bytes(hub_title_bytes_) : "Unknown", cyan);
            if (apps || payloads)
                fact("Storage", hub_storage_name(hub_storage_of(*title)), Color::rgb(0x30e8a7));
            else if (hub_opens_emulator(*title))
                fact("Status", "Emulator menu", cyan);
            else
                fact("Status", hub_can_play(*title) ? "Ready to Play" : "Unavailable",
                     hub_can_play(*title) ? Color::rgb(0x30e8a7) : Color::rgb(0xffae70));
            if (orion::cheatrunner::supports(*title))
            {
                const auto mod_colour = [](orion::cheatrunner::ModState state)
                {
                    return state == orion::cheatrunner::ModState::enabled ? Color::rgb(0x85eba9)
                                                                          : Color::rgb(0xa7bbd7);
                };
                const std::string cheats = std::string("Cheats: ") +
                                           orion::cheatrunner::state_label(hub_native_mods_.cheats);
                const std::string patches =
                    std::string("Patches: ") +
                    orion::cheatrunner::state_label(hub_native_mods_.patches);
                ui::text(list, fonts.semibold, cheats.c_str(), title_x, 939, 19,
                         mod_colour(hub_native_mods_.cheats));
                ui::text(list, fonts.semibold, patches.c_str(), title_x + 290, 939, 19,
                         mod_colour(hub_native_mods_.patches));
            }
            if (!apps)
            {
                const bool details = hub_mode_ == kHubSearch || (!query_.empty() && !title->is_rom());
                ui::Hint hints[8] = {{confirm, details ? "Details" : "Play"},
                                     {ui::Button::square, "Game Settings"},
                                     {ui::Button::options, "More"},
                                     {ui::Button::l2, "Delete"},
                                     {ui::Button::r2, "Cheats & Patches"}};
                int count = orion::cheatrunner::supports(*title) ? 5 : 4;
                if (hub_preview_ready())
                    hints[count++] = {ui::Button::dpad, "Right: Video"};
                hints[count++] = {ui::Button::triangle, "Search"};
                hints[count++] = {back, "Back"};
                ui::draw_hints(list, fonts, ui::GlyphStyle::dark(), hints, count, 1880, true,
                               {.size = 30, .text_size = 20, .cy = 1025});
            }
        }
        else
            ui::text(list, fonts.regular,
                     media      ? "Install streaming apps from the PS5 Media home"
                     : homebrew ? "Add app title IDs to /data/orion/homebrew-apps.txt"
                     : payloads ? "Press Square to import ELF files from USB"
                                : "No game selected",
                     kHubDetails.cx(), kHubDetails.cy(), 26, muted, gfx::Align::center);
        if (apps)
        {
            ui::Hint hints[4];
            int hint_count = 0;
            if (title != nullptr)
            {
                hints[hint_count++] = {confirm, title->source == library::Source::payload
                                                    ? "Run Payload"
                                                    : "Open App"};
                hints[hint_count++] = {ui::Button::square, "App Info"};
                if (removable(*title) && title->remote.empty())
                    hints[hint_count++] = {ui::Button::l2, "Delete"};
            }
            hints[hint_count++] = {back, "Back"};
            ui::draw_hints(list, fonts, ui::GlyphStyle::dark(), hints, hint_count, 58, false,
                           {.size = 36, .text_size = 24, .cy = 1015});
        }
        list.pop_transform();
        list.pop_opacity();
        if (hub_video_fullscreen_ && hub_preview_ready())
        {
            list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x020713));
            draw_hub_video(list, {24, 24, 1872, 1032});
        }
    }

    // ---- styling ----

    // The look's theme on every component; called when Settings changes it.
    void restyle()
    {
        shown_ = shown_look();
        theme_ = orion::themed(shown_, themes_);
        tabs_.style.theme = grid_.style.theme = menu_.style.theme = sort_.style.theme = theme_;
        dialog_.style.theme = theme_;
        dialog_.style.reduced_motion = reduced_;
        subtabs_.style.theme = theme_;
        sort_.style.reduced_motion = context_.settings.reduced_motion;
        view_pick_.style.theme = theme_;
        view_pick_.style.reduced_motion = context_.settings.reduced_motion;
        keys_.style.theme = clear_glass(theme_);
        grid_.style.card.radius = shown_.corners;
        apply_cover_shape();
        if (!shown_.chrome.cover_rim)
        {
            // The card strokes the theme's border over every picture.
            ui::Theme covers = theme_;
            covers.border = 0.0f;
            grid_.style.theme = covers;
        }
        // Plain tabs are text on the page, the active one lit and underlined,
        // as on the home screen; pills sit on a frosted track.
        const bool plain = shown_.chrome.tabs == orion::TabStyle::plain;
        tabs_.style.kind = plain ? ui::TabKind::underline : ui::TabKind::pill;
        tabs_.style.track = !plain;
        tabs_.style.text_size = plain ? 24.0f : 21.0f;
        tabs_.style.thickness = 3.0f;
        // The aurora ring replaces the theme's ring and glow on covers.
        const bool aurora = shown_.chrome.focus == orion::FocusRing::aurora;
        grid_.style.card.ring = !aurora;
        grid_.style.card.glow = !aurora;
        // The Continue playing row wears the covers' look.
        cases_.style.theme = grid_.style.theme;
        cases_.style.reduced_motion = reduced_;
        continue_.style.theme = grid_.style.theme;
        continue_.style.card.radius = shown_.corners;
        continue_.style.card.ring = !aurora;
        continue_.style.card.glow = !aurora;
        tabs_.style.reduced_motion = subtabs_.style.reduced_motion = grid_.style.reduced_motion =
            keys_.style.reduced_motion = menu_.style.reduced_motion =
                continue_.style.reduced_motion = reduced_;
        settings_.set_theme(theme_, reduced_);
        setup_.set_theme(theme_, reduced_);
        details_.set_theme(theme_, reduced_);
        whats_new_.set_theme(theme_, reduced_);
        activity_.set_theme(theme_, reduced_);
        romm_browser_.set_theme(theme_, reduced_);
    }

    // The shape of the active tab's covers: the one chosen in Settings, else
    // the one most of its pictures have (console icons are square; box art
    // is often a tall case or a wide box).
    orion::CoverShape cover_shape() const
    {
        const std::string key = active_key();
        const orion::CoverShape chosen = prefs_.tab_cover(key);
        if (chosen != orion::CoverShape::automatic)
            return chosen;
        int square = 0;
        int portrait = 0;
        int landscape = 0;
        for (const Title &title : titles())
        {
            if (title.icon_width <= 0 || title.icon_height <= 0 || !on_tab(title, key))
                continue;
            const float aspect =
                static_cast<float>(title.icon_width) / static_cast<float>(title.icon_height);
            (aspect < 0.85f ? portrait : aspect > 1.18f ? landscape : square) += 1;
        }
        if (portrait > square && portrait >= landscape)
            return orion::CoverShape::portrait;
        if (landscape > square && landscape > portrait)
            return orion::CoverShape::landscape;
        return orion::CoverShape::square;
    }

    // Tall cases want narrower columns, wide boxes wider ones, so a row of
    // covers keeps about the same weight whatever their shape.
    void apply_cover_shape()
    {
        if (view() != View::grid)
            return; // apply_view() sizes the other views
        switch (cover_shape())
        {
        case orion::CoverShape::portrait:
            grid_.style.columns = kColumns + 1;
            grid_.style.card.art_aspect = 5.0f / 7.0f;
            break;
        case orion::CoverShape::landscape:
            grid_.style.columns = kColumns - 2;
            grid_.style.card.art_aspect = 7.0f / 5.0f;
            break;
        default:
            grid_.style.columns = kColumns;
            grid_.style.card.art_aspect = 1.0f;
            break;
        }
    }

    // The view of the active tab: its own, else the Library's.
    View view() const
    {
        const std::string own = prefs_.tab_view(active_key());
        return view_of(own.empty() ? prefs_.view : own);
    }

    // The grid as the view wants it. Cases: one row of three big cases,
    // centred, as tall as the room under the tabs allows, scrolled a row at a
    // time. List: one wide row per title, drawn by draw_row().
    void apply_view(float top)
    {
        const float room = kGridBottom - top;
        const float width = gfx::kVirtualWidth - 2.0f * kMargin;
        grid_.style.card.text = grid_card_.text;
        grid_.style.card.focus_scale = grid_card_.focus_scale;
        grid_.style.cell_width = 0.0f;
        grid_.style.cell_height = 0.0f;
        grid_.style.padding = -1.0f;
        grid_.style.gap_x = 28.0f;
        grid_.style.gap_y = 30.0f;
        grid_.content = nullptr;
        switch (view())
        {
        case View::cases:
        {
            // A shelf, not a grid: the case in focus in the middle, larger,
            // the one before and after either side; left and right turn it.
            // The grid keeps the order and the focus, out of sight.
            constexpr float kAspect = 0.79f; // a disc case, 135 x 170
            constexpr float kGrow = 1.1f;    // the case in focus
            cases_.style.mode = ui::CarouselMode::centered;
            cases_.style.card = grid_.style.card;
            cases_.style.card.art_aspect = kAspect;
            cases_.style.card.focus_scale = kGrow;
            cases_.style.card.badge_corner = ui::CardCorner::top_right;
            cases_.style.counter = false;
            cases_.style.neighbour_fade = 0.3f;
            cases_.style.edge_fade = 0.6f;
            cases_.style.gap = 70.0f;
            cases_.style.peek = 0.0f;
            const float text = ui::card_height(cases_.style.card, 100.0f) - 100.0f / kAspect;
            cases_.style.item_width = std::min(((room - 48.0f) / kGrow - text) * kAspect, 540.0f);
            cases_.set_bounds({kMargin, top, width, room});
            grid_.set_bounds({kMargin, top, width, room});
            return;
        }
        case View::list:
            grid_.style.columns = 1;
            grid_.style.cell_height = 92.0f;
            grid_.style.gap_y = 12.0f;
            grid_.style.card.focus_scale = 1.0f;
            grid_.content = [this](ui::Canvas &canvas, const Rect &cell, const ui::CardItem &item,
                                   int, float focus) { draw_row(canvas, cell, item, focus); };
            break;
        default:
            apply_cover_shape();
            break;
        }
        grid_.set_bounds({kMargin, top, width, room});
    }

    // A tab the player gave wide covers (Landscape) in the grid: console
    // titles there show their 16:9 home-screen picture, not the square icon.
    bool wide_tab() const
    {
        return view() == View::grid &&
               prefs_.tab_cover(active_key()) == orion::CoverShape::landscape;
    }

    // Each frame in a wide tab: the covers near the focus want their wide
    // copies (made once, orion/wide_copies.hpp) and wear them once loaded;
    // any other tab lets them go.
    void update_wide()
    {
        std::vector<std::string> wanted;
        std::vector<std::pair<std::string, std::string>> make;
        if (wide_tab() && grid_.count() > 0)
        {
            const std::string folder = context_.library.state_dir + "/wide";
            const int columns = std::max(1, grid_.style.columns);
            const int focus = grid_.focus();
            const int first = std::max(0, focus - focus % columns - 2 * columns);
            const int last = std::min(grid_.count(), focus + 4 * columns);
            for (int i = first; i < last; ++i)
            {
                ui::CardItem &item = grid_.item(i);
                const Title &title = titles()[static_cast<std::size_t>(item.tag)];
                if (title.is_rom())
                    continue;
                wanted.push_back(title.id);
                if (title.wide_texture != 0 && item.texture != title.wide_texture)
                {
                    // Cropped to the tile's shape from the middle, so it fills it
                    // (16:9 in a 7:5 tile loses a tenth at each side).
                    const float picture = static_cast<float>(title.wide_width) /
                                          static_cast<float>(std::max(1, title.wide_height));
                    const float tile = std::max(0.2f, grid_.style.card.art_aspect);
                    item.texture = title.wide_texture;
                    item.uv = gfx::kFullUv;
                    if (picture > tile)
                    {
                        const float keep = tile / picture;
                        item.uv.x = (1.0f - keep) * 0.5f;
                        item.uv.w = keep;
                    }
                    item.image_aspect = std::min(picture, tile);
                    item.bare = false;
                }
            }
            // Every title of the tab gets its copy (from its own folder, else
            // the copy of the system's picture the backgrounds use), so
            // scrolling meets them made; each title is looked at once.
            for (int i = 0; i < grid_.count() && !wide_copies_.running(); ++i)
            {
                const Title &title = titles()[static_cast<std::size_t>(grid_.item(i).tag)];
                if (title.is_rom() || !wide_asked_.insert(title.id).second)
                    continue;
                struct stat info = {};
                if (::stat((folder + "/" + title.id + ".tga").c_str(), &info) == 0 ||
                    still_none(folder + "/" + title.id + ".none"))
                    continue;
                for (const std::string &file : {title.path + "/sce_sys/pic0.png",
                                                backdrop_folder() + "/" + title.id + ".png"})
                {
                    if (::stat(file.c_str(), &info) == 0)
                    {
                        make.emplace_back(title.id, file);
                        break;
                    }
                }
            }
            if (!make.empty())
                wide_copies_.start(std::move(make), folder);
        }
        else if (!context_.wide_icons.empty())
        {
            // Back to the square icons.
            for (int i = 0; i < grid_.count(); ++i)
            {
                ui::CardItem &item = grid_.item(i);
                const Title &title = titles()[static_cast<std::size_t>(item.tag)];
                if (title.wide_texture != 0 && item.texture == title.wide_texture)
                {
                    item.texture = title.texture;
                    item.uv = gfx::kFullUv;
                    if (title.icon_width > 0 && title.icon_height > 0)
                        item.image_aspect = static_cast<float>(title.icon_width) /
                                            static_cast<float>(title.icon_height);
                }
            }
        }
        if (wanted != context_.wide_icons)
            context_.wide_icons = std::move(wanted);
    }

    // Cases view each frame: the shelf follows the grid's focus (a jump, a
    // search) and its pictures as they arrive, and the cases near the focus
    // get sharp pictures; any other view lets them go.
    void update_cases(float dt)
    {
        std::vector<std::string> sharp;
        if (hub_mode_ != -2)
        {
            if (const Title *title = hub_title())
                sharp.push_back(title->id);
        }
        else if (view() == View::cases && grid_.count() > 0)
        {
            if (static_cast<int>(cases_.items().size()) != grid_.count())
                cases_.set_items(grid_.items());
            if (cases_.focus() != grid_.focus())
                cases_.set_focus(grid_.focus(), false);
            for (int i = 0; i < grid_.count(); ++i)
            {
                const ui::CardItem &from = grid_.items()[static_cast<std::size_t>(i)];
                ui::CardItem &to = cases_.item(i);
                to.texture = from.texture;
                to.image_aspect = from.image_aspect;
            }
            // The three in view and two either side, ready for a turn.
            constexpr int kReach = 3;
            const int focus = grid_.focus();
            for (int i = std::max(0, focus - kReach);
                 i <= std::min(grid_.count() - 1, focus + kReach); ++i)
                sharp.push_back(titles()[static_cast<std::size_t>(
                                             grid_.items()[static_cast<std::size_t>(i)].tag)]
                                    .id);
        }
        if (sharp != context_.sharp_icons)
            context_.sharp_icons = std::move(sharp);
        cases_.set_active(!header_focus_);
        cases_.update(dt);
    }

    // The order of the active tab: its own, else the Library's.
    std::string sort_key() const
    {
        const std::string own = prefs_.tab_sort(active_key());
        return own.empty() ? prefs_.sort : own;
    }

    // What the screen wears: the active tab's own theme, else the main look.
    orion::Look shown_look() const
    {
        const std::string id = prefs_.tab_theme(active_key());
        if (const orion::ThemeFile *file = id.empty() ? nullptr : themes_.find(id))
            return orion::look_of(*file);
        return look_;
    }

    void save_prefs() const
    {
        const std::string &state = context_.library.state_dir;
        orion::save_prefs(state, prefs_);
        // The autostart payload reads no JSON: a file that exists says "off".
        if (state.empty())
            return;
        const std::string off = state + "/autostart-off";
        if (prefs_.autostart)
            std::remove(off.c_str());
        else
            save::write_atomic(off, "Limitless's autostart is off (Settings, System)\n");
        // The rest-mode watcher the same way: the file says "on".
        const std::string on = state + "/reopen-after-rest";
        if (prefs_.reopen_after_rest)
            save::write_atomic(on, "Limitless opens after rest mode (Settings, System)\n");
        else
            std::remove(on.c_str());
    }

    // The rest-mode watcher (payload/resume): sent while the setting is on,
    // as ORION starts and when it is turned on. A second copy ends by itself.
    // It opens the title in title.txt, which follows ORION's own title ID.
    void start_resume_watcher() const
    {
        const std::string &state = context_.library.state_dir;
        const std::string self = own_title_id();
        if (!sys::on_console() || state.empty() || self.empty())
            return;
        save::write_atomic(state + "/title.txt", self + "\n");
        if (!prefs_.reopen_after_rest)
            return;
        save_prefs(); // the "on" file, for a watcher that wakes before any change
        std::string elf;
        if (!save::read_file(kResumePath, &elf, 1u << 20) || elf.empty())
            return;
        // On a thread of its own: a busy loader must not keep the library
        // from opening (it did: the first frame waited on the send).
        std::thread(
            [elf = std::move(elf), log = update_log_path()]()
            {
                const int error = sys::send_payload(elf, kLoaderPort);
                orion::update_log(log, error == 0 ? "orion: the rest-mode watcher is sent"
                                                  : "orion: could not send the rest-mode watcher "
                                                    "(errno " +
                                                        std::to_string(error) + ")");
            })
            .detach();
    }

    // ---- input ----

    // What ORION is doing in the background, for the line at the header's
    // top right: it shows while there is something, then fades.
    bool updating() const
    {
        return installer_.state() == orion::UpdateInstaller::State::downloading ||
               installer_.state() == orion::UpdateInstaller::State::unpacking;
    }

    // A size as people read it: "850 MB", "12.4 GB".
    static std::string size_text(std::uint64_t bytes)
    {
        constexpr std::uint64_t kGb = 1024ull * 1024ull * 1024ull;
        if (bytes < kGb)
            return megabytes(static_cast<std::size_t>(bytes));
        char text[32];
        std::snprintf(text, sizeof(text), "%.1f GB",
                      static_cast<double>(bytes) / static_cast<double>(kGb));
        return text;
    }

    static std::string megabytes(std::size_t bytes)
    {
        return std::to_string((bytes + 512u * 1024u) / (1024u * 1024u)) + " MB";
    }

    // Everything running in the background, the most wanted first: the
    // status line shows the first, Activity (L3) all of them.
    std::vector<orion::ActivityJob> jobs() const
    {
        std::vector<orion::ActivityJob> out;
        const auto add = [&out](std::string text, float progress = -1.0f)
        {
            orion::ActivityJob job;
            job.text = std::move(text);
            job.progress = progress;
            out.push_back(std::move(job));
        };
        if (game_install_.running())
        {
            // A 7z is read in more than one pass: never more than all of it.
            const std::uint64_t total = game_install_.total();
            const std::uint64_t done =
                total > 0 ? std::min(game_install_.done(), total) : game_install_.done();
            add(total > 0 ? trf("Installing {0}  ·  {1} of {2}",
                                {game_install_.name(), size_text(done), size_text(total)})
                          : trf("Installing {0}…", {game_install_.name()}),
                total > 0 ? std::min(1.0f, static_cast<float>(done) / static_cast<float>(total))
                          : -1.0f);
            out.back().detail = orion::transfer_speed(done, total, game_install_.seconds());
        }
        if (package_server_.running())
        {
            const std::uint64_t size = package_server_.size();
            const std::uint64_t sent = std::min(package_server_.sent(), size);
            add(trf("Sending {0} to the console's installer  ·  {1} of {2}",
                    {package_name_, size_text(sent), size_text(size)}),
                size > 0 ? static_cast<float>(sent) / static_cast<float>(size) : -1.0f);
        }
        if (romm_download_.running())
            add(trf("Downloading {0} from RomM  ·  {1}",
                    {romm_downloading_name_, megabytes(romm_download_.written())}));
        if (updating())
        {
            const orion::Release release = installer_.release();
            if (installer_.state() == orion::UpdateInstaller::State::unpacking)
                add(trf("Checking and unpacking Limitless {0}…", {release.version}));
            else
            {
                // The file as it grows, against the size GitHub lists.
                struct stat part = {};
                const std::size_t done = ::stat(installer_.download_path().c_str(), &part) == 0
                                             ? static_cast<std::size_t>(part.st_size)
                                             : 0;
                add(release.zip_size > 0
                        ? trf("Downloading Limitless {0}  ·  {1} of {2}",
                              {release.version, megabytes(done), megabytes(release.zip_size)})
                        : trf("Downloading Limitless {0}  ·  {1}",
                              {release.version, megabytes(done)}),
                    release.zip_size > 0
                        ? static_cast<float>(done) / static_cast<float>(release.zip_size)
                        : -1.0f);
            }
        }
        if (art_.running())
        {
            // The game looked for now, and under the bar the next few.
            const orion::ArtFetcher::Progress now = art_.progress();
            const std::vector<std::string> waiting = art_.waiting(4);
            add(waiting.empty() ? trf("Downloading box art  ·  {0} of {1}",
                                      {std::to_string(now.done), std::to_string(now.total)})
                                : trf("Downloading box art for {0}  ·  {1} of {2}",
                                      {waiting.front(), std::to_string(now.done + 1),
                                       std::to_string(now.total)}),
                now.total > 0 ? static_cast<float>(now.done) / static_cast<float>(now.total)
                              : -1.0f);
            if (waiting.size() > 1)
            {
                std::string next = waiting[1];
                for (std::size_t i = 2; i < waiting.size(); ++i)
                    next += ", " + waiting[i];
                const int more = now.total - now.done - static_cast<int>(waiting.size());
                out.back().detail =
                    more > 0 ? trf("Next: {0} and {1} more", {next, std::to_string(more)})
                             : trf("Next: {0}", {next});
            }
        }
        if (romm_sync_.running())
        {
            const orion::RommSync::Progress now = romm_sync_.progress();
            add(now.total > 0 ? trf("Listing RomM's games  ·  {0} of {1}",
                                    {std::to_string(now.games), std::to_string(now.total)})
                              : tr("Asking RomM for its games…"),
                now.total > 0
                    ? std::min(1.0f, static_cast<float>(now.games) / static_cast<float>(now.total))
                    : -1.0f);
        }
        if (context_.rescan_requested)
            add(tr("Looking for emulators and their games…"));
        if (backdrop_copies_.running())
            add(tr("Copying game backgrounds…"));
        if (icon_copies_.running())
            add(tr("Copying HD pictures…"));
        // Then what waits its turn, then what ended, the latest first.
        for (const PackageJob &job : package_queue_)
        {
            add(trf("Install {0}", {job.entry.path}));
            out.back().state = orion::ActivityState::waiting;
        }
        for (const orion::RommEntry &entry : romm_queue_)
        {
            add(trf("Download {0} from RomM", {entry.game.name}));
            out.back().state = orion::ActivityState::waiting;
        }
        out.insert(out.end(), finished_.begin(), finished_.end());
        return out;
    }

    // A job that ended, kept for Activity until Square clears it.
    void remember(std::string text, bool ok)
    {
        orion::ActivityJob job;
        job.text = std::move(text);
        job.state = ok ? orion::ActivityState::done : orion::ActivityState::failed;
        finished_.insert(finished_.begin(), std::move(job));
        if (finished_.size() > 50)
            finished_.pop_back();
    }

    void update_status(float dt)
    {
        // The status line follows what runs; what waits or ended is Activity's.
        const std::vector<orion::ActivityJob> all = jobs();
        const auto now = std::find_if(all.begin(), all.end(), [](const orion::ActivityJob &job)
                                      { return job.state == orion::ActivityState::running; });
        if (now != all.end())
        {
            status_ = now->text;
            status_progress_ = now->progress;
        }
        status_shown_.target = now == all.end() ? 0.0f : 1.0f;
        status_shown_.update(dt, context_.settings.reduced_motion ? 60.0f : 6.0f);
    }

    // Over Settings and the setup, which cover the status line: a small
    // card in the top corner with the first job, its bar, and L3 for all.
    void draw_activity_badge(ui::Canvas &canvas) const
    {
        if (status_.empty() || status_shown_.value < 0.01f || activity_.visible() ||
            !(settings_.visible() || setup_.visible()))
            return;
        gfx::DrawList &list = canvas.list;
        const ui::Painter paint(list, canvas.fonts, theme_, canvas.glass);
        const ui::Fonts &fonts = context_.fonts;
        constexpr float kWidth = 520.0f;
        const Rect card{gfx::kVirtualWidth - 48.0f - kWidth, 40.0f, kWidth, 64.0f};
        list.push_opacity(std::min(status_shown_.value, 1.0f));
        list.shadow({card.x, card.y + 6.0f, card.w, card.h}, 18.0f, 18.0f,
                    Color::rgb(0x000000, 0.35f));
        list.rounded_rect(card, 18.0f, theme_.surface.with_alpha(0.96f));
        const float glyph = ui::button_width(ui::Button::left_stick, 30.0f);
        ui::draw_button(list, fonts, ui::GlyphStyle::dark(), ui::Button::left_stick, card.x + 16.0f,
                        card.y + 32.0f, 30.0f);
        const float text_x = card.x + 28.0f + glyph;
        const std::string text =
            ui::fit_body(paint, status_, 18.0f, card.x + card.w - 16.0f - text_x);
        ui::text(list, fonts.regular, text.c_str(), text_x, card.y + 33.0f, 18.0f, theme_.text);
        const Rect track{text_x, card.y + 44.0f, card.x + card.w - 16.0f - text_x, 5.0f};
        list.rounded_rect(track, 2.5f, theme_.text.with_alpha(0.15f));
        const float part =
            status_progress_ >= 0.0f ? std::clamp(status_progress_, 0.0f, 1.0f) : 0.25f;
        const float sweep = status_progress_ >= 0.0f || reduced_
                                ? 0.0f
                                : std::fmod(clock_ * 0.45f, 1.0f) * track.w * 0.75f;
        list.rounded_rect({track.x + sweep, track.y, track.w * part, track.h}, 2.5f, theme_.accent);
        list.pop_opacity();
    }

    // A header picker wide enough for its longest choice, never narrower than
    // the English layout. Measured in the semibold face with room to spare,
    // since a theme may label in a wider one.
    float picker_width(const std::vector<ui::SelectOption> &options, float least) const
    {
        const gfx::Font *font = context_.fonts.semibold.font;
        if (font == nullptr)
            return least;
        float widest = 0.0f;
        for (const ui::SelectOption &option : options)
            widest = std::max(widest, font->measure(option.label, sort_.style.value_size));
        const float chrome = 2.0f * sort_.style.padding + 2.0f * sort_.style.chevron_size + 24.0f;
        return std::clamp(widest * 1.1f + chrome, least, least * 1.6f);
    }

    // The sort picker's choices for the active tab: the library's order,
    // then each order of its own.
    void sync_sort()
    {
        std::vector<ui::SelectOption> options;
        options.emplace_back(
            trf("Default ({0})", {tr(orion::kSortNames[static_cast<int>(sort_of(prefs_.sort))])}));
        for (int i = 0; i < orion::kSortCount; ++i)
            options.emplace_back(tr(orion::kSortNames[i]));
        const float sort_width = picker_width(options, kSortWidth);
        if (!sort_.is_open())
            sort_.set_options(std::move(options));
        const std::string own = prefs_.tab_sort(active_key());
        sort_.set_index(own.empty() ? 0 : static_cast<int>(sort_of(own)) + 1);
        // The view picker the same way: the Library's view, then each.
        std::vector<ui::SelectOption> views;
        views.emplace_back(
            trf("Default ({0})", {tr(orion::kViewNames[static_cast<int>(view_of(prefs_.view))])}));
        for (int i = 0; i < orion::kViewCount; ++i)
            views.emplace_back(tr(orion::kViewNames[i]));
        const float view_width = picker_width(views, kViewWidth);
        if (!view_pick_.is_open())
            view_pick_.set_options(std::move(views));
        // Both stay right-aligned; a language with longer words widens them.
        sort_.set_bounds({gfx::kVirtualWidth - kMargin - sort_width, 132.0f, sort_width, 50.0f});
        view_pick_.set_bounds({sort_.bounds().x - 16.0f - view_width, 132.0f, view_width, 50.0f});
        const std::string own_view = prefs_.tab_view(active_key());
        view_pick_.set_index(own_view.empty() ? 0 : static_cast<int>(view_of(own_view)) + 1);
    }

    // The sort picker has the focus: Cross opens it, down (or Circle) goes
    // back to the covers. The shoulder buttons, search and Settings still work.
    void update_header(const InputFrame &input, app::Feedback &feedback)
    {
        ui::Select &picker = header_on_view_ ? view_pick_ : sort_;
        const ui::Event event = picker.handle(input, feedback);
        if (event == ui::Event::changed)
        {
            const int choice = picker.index();
            if (header_on_view_)
                prefs_.set_tab_view(active_key(),
                                    choice <= 0 ? std::string() : orion::kViewKeys[choice - 1]);
            else
                prefs_.set_tab_sort(active_key(),
                                    choice <= 0 ? std::string() : orion::kSortKeys[choice - 1]);
            tabs_changed();
            return;
        }
        if (picker.is_open() || event != ui::Event::none)
            return;
        // Left and right step between the two pickers.
        if ((input.nav == Direction::left && !header_on_view_) ||
            (input.nav == Direction::right && header_on_view_))
        {
            header_on_view_ = !header_on_view_;
            feedback.play(audio::Cue::focus);
        }
        else if (input.nav == Direction::down || input.is_pressed(Action::back))
        {
            header_focus_ = false;
            continue_focus_ = input.nav == Direction::down && continue_shown();
            feedback.play(input.nav == Direction::down ? audio::Cue::focus : audio::Cue::back);
        }
        else if (input.nav != Direction::none)
            ui::refuse(feedback, picker.style, input, header_refusal_, picker.bounds().cx());
    }

    void update_browse(const InputFrame &input, app::Feedback &feedback)
    {
        // An open sort or view list takes everything.
        if (sort_.is_open() || view_pick_.is_open())
        {
            update_header(input, feedback);
            return;
        }
        // L1 / R1 change shelf; L2 / R2 do too, which is also what the tour
        // uses, since L1 / R1 belong to the shell wherever it holds several
        // designs (the PC tools).
        if (active_key() == "all" && !header_focus_ && !arranging_ && !selecting_ &&
            grid_.count() > 0 && input.is_pressed(Action::jump_prev))
        {
            ask_direct_delete(focused(), feedback);
            return;
        }
        const bool next =
            input.is_pressed(Action::page_next) || input.is_pressed(Action::jump_next);
        const bool previous =
            input.is_pressed(Action::page_prev) || input.is_pressed(Action::jump_prev);
        // Under a tab with a row (Emulators' systems, a tab's sub-tabs), L2
        // and R2 move along that row instead.
        const bool sub_next = input.is_pressed(Action::jump_next);
        const bool sub_previous = input.is_pressed(Action::jump_prev);
        if (has_subrow() && (sub_next || sub_previous))
        {
            if (subtabs_.step(sub_next ? 1 : -1, input, feedback) == ui::Event::changed)
            {
                prefs_.last_tab = active_key();
                save_prefs();
                restyle();
                rebuild();
            }
            return;
        }
        if (next || previous)
        {
            if (tabs_.step(next ? 1 : -1, input, feedback) == ui::Event::changed)
            {
                fill_subrow(bar_key());
                prefs_.last_tab = active_key();
                save_prefs();
                restyle();
                rebuild();
            }
            return;
        }
        if (input.is_pressed(Action::north))
        {
            start_typing(Typing::search, query_);
            feedback.play(audio::Cue::modal_open);
            return;
        }
        if (input.is_pressed(Action::r3) || (input.is_pressed(Action::menu) && grid_.count() == 0))
        {
            open_settings(feedback);
            return;
        }
        if (header_focus_)
        {
            update_header(input, feedback);
            return;
        }
        if (arranging_)
        {
            update_arrange(input, feedback);
            return;
        }
        if (selecting_ && grid_.count() > 0 && !continue_focus_)
        {
            if (input.is_pressed(Action::back))
            {
                stop_selecting();
                feedback.play(audio::Cue::back);
                return;
            }
            if (input.is_pressed(Action::confirm))
            {
                const std::string id = focused().id;
                if (!selected_.erase(id))
                    selected_.insert(id);
                feedback.play(audio::Cue::toggle);
                rebuild();
                return;
            }
            if (input.is_pressed(Action::west))
            {
                tick_all(feedback);
                return;
            }
            if (input.is_pressed(Action::menu))
            {
                open_selection_menu(feedback);
                return;
            }
        }
        if (input.is_pressed(Action::back) && !query_.empty())
        {
            query_.clear();
            feedback.play(audio::Cue::erase);
            rebuild();
            return;
        }
        // The Continue playing row: left and right in it, down to the covers,
        // up to the sort picker; the buttons act on its title.
        if (continue_focus_ && continue_shown())
        {
            if (input.nav == Direction::down && grid_.count() > 0)
            {
                continue_focus_ = false;
                feedback.play(audio::Cue::focus);
                return;
            }
            if (input.nav == Direction::up)
            {
                continue_focus_ = false;
                focus_header(feedback);
                return;
            }
            if (input.nav == Direction::left || input.nav == Direction::right)
            {
                continue_.handle(input, feedback);
                return;
            }
        }
        // Up from the first row (or from an empty tab) reaches the row above
        // it: Continue playing, else the sort picker.
        if (grid_.count() == 0 && !continue_focus_)
        {
            if (input.nav == Direction::up)
                focus_above_grid(feedback);
            return;
        }
        if (input.is_pressed(Action::west))
        {
            toggle_favourite(focused().id, feedback);
            return;
        }
        if (input.is_pressed(Action::confirm))
        {
            launch(focused().id, feedback);
            return;
        }
        if (input.is_pressed(Action::menu))
        {
            open_title_menu(feedback);
            return;
        }
        if (continue_focus_)
            return; // the row's other input is above
        if (view() == View::cases)
        {
            // The shelf turns left and right; up leaves it, down has nowhere to go.
            if (input.nav == Direction::up)
                focus_above_grid(feedback);
            else if (input.nav == Direction::down)
                ui::refuse(feedback, cases_.style, input, header_refusal_,
                           cases_.item_rect(cases_.focus()).cx());
            else
            {
                cases_.handle(input, feedback);
                grid_.set_focus(cases_.focus(), false);
            }
            return;
        }
        grid_.handle(input, feedback);
        if (grid_.exit() == Direction::up)
            focus_above_grid(feedback);
    }

    void focus_above_grid(app::Feedback &feedback)
    {
        if (!continue_shown())
        {
            focus_header(feedback);
            return;
        }
        continue_focus_ = true;
        feedback.play(audio::Cue::focus);
    }

    void focus_header(app::Feedback &feedback)
    {
        header_focus_ = true;
        header_on_view_ = false;
        sync_sort();
        feedback.play(audio::Cue::focus);
    }

    // ---- network drives found on the network (orion/shares.hpp) ----

    // The drive menus open over Settings when it is open (they belong to
    // it, and the menu is drawn over it), in the middle; else at the focus.
    Rect drive_menu_anchor() const
    {
        return settings_.is_open() ? Rect{gfx::kVirtualWidth * 0.5f - 300.0f, 300.0f, 600.0f, 60.0f}
                                   : grid_.cell_rect(grid_.focus());
    }

    // A menu that says what is being waited for.
    void waiting_menu(std::string text, app::Feedback &feedback)
    {
        ui::MenuItem waiting = menu_item(std::move(text));
        waiting.disabled = true;
        menu_.set_items({waiting});
        menu_.open(drive_menu_anchor(), feedback);
    }

    // The machines found, then the folders one shares.
    void follow_finder(app::Feedback &feedback)
    {
        orion::DriveFinder::Result found;
        if (!finder_.take_finished(&found))
            return;
        const std::string &state = context_.library.state_dir;
        std::vector<ui::MenuItem> items;
        const auto title = [&](std::string text)
        {
            ui::MenuItem item = menu_item(std::move(text));
            item.disabled = true;
            items.push_back(item);
        };
        if (found.servers_asked)
        {
            found_servers_ = std::move(found.servers);
            orion::log_share(state, "search " + found.trace);
            std::string names;
            for (const sys::SmbServer &server : found_servers_)
                names += " " + server.address + (server.name.empty() ? "" : "=" + server.name);
            orion::log_share(state, "found " + std::to_string(found_servers_.size()) +
                                        " SMB servers:" + names);
            if (found_servers_.empty())
            {
                if (menu_.is_open())
                    menu_.close(feedback);
                show_note(false, tr("No drive answered on this network. On a Windows PC, set the "
                                    "network to Private and share a folder"));
                feedback.play(audio::Cue::error);
                return;
            }
            title(tr("Drives on your network"));
            for (std::size_t i = 0; i < found_servers_.size(); ++i)
            {
                const sys::SmbServer &server = found_servers_[i];
                ui::MenuItem item = menu_item(server.name.empty() ? server.address : server.name);
                item.shortcut = server.name.empty() ? std::string() : server.address;
                item.tag = kItemFoundServer + static_cast<int>(i);
                items.push_back(item);
            }
        }
        else
        {
            found_shares_ = std::move(found.shares);
            orion::log_share(
                state,
                "shares of " + pending_share_.server + " as " +
                    (pending_share_.user.empty() ? std::string("guest") : pending_share_.user) +
                    ": " +
                    (found.error.empty() ? std::to_string(found_shares_.size()) + " folders"
                                         : found.error));
            if (!found.error.empty() || found_shares_.empty())
            {
                finding_shares_ = false;
                pending_password_.clear();
                if (menu_.is_open())
                    menu_.close(feedback);
                const std::string hint = tr(orion::share_hint(found.error));
                show_note(false,
                          found.error.empty()
                              ? trf("{0} shares no folders with this user", {pending_share_.server})
                              : trf("Could not open {0}: {1}",
                                    {pending_share_.server,
                                     found.error + (hint.empty() ? "" : ". " + hint)}));
                feedback.play(audio::Cue::error);
                return;
            }
            title(trf("Folders {0} shares", {pending_share_.server}));
            for (std::size_t i = 0; i < found_shares_.size(); ++i)
            {
                ui::MenuItem item = menu_item(found_shares_[i]);
                item.tag = kItemFoundShare + static_cast<int>(i);
                items.push_back(item);
            }
        }
        menu_.set_items(std::move(items));
        if (!menu_.is_open())
            menu_.open(drive_menu_anchor(), feedback);
    }

    // A tag of those menus: true when it was one.
    bool found_item(int tag, app::Feedback &feedback)
    {
        if (tag >= kItemFoundServer &&
            tag - kItemFoundServer < static_cast<int>(found_servers_.size()))
        {
            // Its address is kept (a name the console may not find again);
            // then who signs in.
            pending_share_ = orion::Share();
            pending_share_.server =
                found_servers_[static_cast<std::size_t>(tag - kItemFoundServer)].address;
            finding_shares_ = true;
            start_typing(Typing::share_user, "");
            feedback.play(audio::Cue::modal_open);
            return true;
        }
        if (tag >= kItemFoundShare &&
            tag - kItemFoundShare < static_cast<int>(found_shares_.size()))
        {
            finding_shares_ = false;
            pending_share_.share = found_shares_[static_cast<std::size_t>(tag - kItemFoundShare)];
            const sys::SmbLogin login = orion::share_login_with(pending_share_, pending_password_);
            share_check_.start(login, "");
            show_note(true, trf("Checking {0}…", {orion::share_address(pending_share_)}));
            return true;
        }
        return false;
    }

    // ---- PS5 games installed off a network drive (orion/game_install.hpp) ----

    // Install a PS5 game…: the drive's folders, from the one its games are in.
    void browse_share(const std::string &id, app::Feedback &feedback)
    {
        const std::vector<orion::Share> shares = orion::load_shares(context_.library.state_dir);
        const auto share = std::find_if(shares.begin(), shares.end(),
                                        [&](const orion::Share &s) { return s.id == id; });
        if (share == shares.end())
            return;
        if (game_install_.running())
        {
            show_note(false, trf("Still installing {0}", {game_install_.name()}));
            feedback.play(audio::Cue::error);
            return;
        }
        install_share_ = *share;
        install_dir_ = share->folder;
        list_share_folder(feedback);
    }

    void list_share_folder(app::Feedback &feedback)
    {
        install_browsing_ = true;
        install_page_ = 0;
        install_entries_.clear();
        install_listing_.start(orion::share_login(install_share_, context_.library.state_dir),
                               install_dir_);
        std::vector<ui::MenuItem> items;
        ui::MenuItem looking = menu_item(tr("Looking on the network drive…"));
        looking.disabled = true;
        items.push_back(looking);
        menu_.set_items(std::move(items));
        menu_.open(drive_menu_anchor(), feedback);
    }

    std::string install_folder_name() const
    {
        const std::string &folder = install_dir_.empty() ? install_share_.share : install_dir_;
        const std::size_t slash = folder.find_last_of('/');
        return slash == std::string::npos ? folder : folder.substr(slash + 1);
    }

    // The folder listed: up, the folder itself when it is a game, then a
    // page of its folders and of what can be installed.
    void open_install_menu(app::Feedback &feedback)
    {
        std::vector<ui::MenuItem> items;
        const auto add = [&](std::string label, int tag, std::string shortcut = {})
        {
            ui::MenuItem item = menu_item(std::move(label));
            item.tag = tag;
            item.disabled = tag == 0;
            item.shortcut = std::move(shortcut);
            items.push_back(item);
        };
        add(orion::share_address(install_share_) + (install_dir_.empty() ? "" : "/" + install_dir_),
            0);
        if (!install_dir_.empty())
            add(tr("Up one folder"), kItemInstallUp);
        std::vector<int> shown;
        bool game = false;
        for (std::size_t i = 0; i < install_entries_.size(); ++i)
        {
            const sys::SmbEntry &entry = install_entries_[i];
            if (entry.directory && entry.path == "sce_sys")
                game = true;
            else if (entry.directory ||
                     orion::install_kind(entry.path) != sys::GameSourceKind::none ||
                     install_listing_.packages().count(entry.path) != 0)
                shown.push_back(static_cast<int>(i));
        }
        if (game)
            add(trf("Install {0}", {install_folder_name()}), kItemInstallHere);
        const int missing = static_cast<int>(missing_packages().size());
        if (missing > 0)
            add(trf("Install all not installed ({0})", {std::to_string(missing)}),
                kItemInstallMissing);
        const int total = static_cast<int>(shown.size());
        install_page_ = std::clamp(install_page_, 0, std::max(0, (total - 1) / kPickPage));
        if (install_page_ > 0)
            add(tr("Back…"), kItemInstallLess);
        for (int i = install_page_ * kPickPage;
             i < std::min(total, (install_page_ + 1) * kPickPage); ++i)
        {
            const int at = shown[static_cast<std::size_t>(i)];
            const sys::SmbEntry &entry = install_entries_[static_cast<std::size_t>(at)];
            if (entry.directory)
                add(entry.path + "/", kItemInstallItem + at);
            else
                add(entry.path, kItemInstallItem + at, item_note(entry));
        }
        if ((install_page_ + 1) * kPickPage < total)
            add(tr("More…"), kItemInstallMore);
        if (total == 0 && !game)
            add(tr("Nothing to install here"), 0);
        menu_.set_items(std::move(items));
        menu_.open(drive_menu_anchor(), feedback);
    }

    // Where it goes: each drive ORION may install to, with its free space;
    // one with too little for what is copied cannot be chosen.
    void open_place_menu(app::Feedback &feedback)
    {
        std::string report;
        save::read_file(context_.library.state_dir + "/drives-space.txt", &report, 64u << 10);
        install_places_ = orion::install_places(sys::on_console() ? orion::space_from_report(report)
                                                                  : orion::SpaceOf(preview_space));
        orion::log_share(context_.library.state_dir,
                         "install: " + std::to_string(install_places_.size()) + " place(s)");
        if (install_places_.empty())
        {
            show_note(false, tr("No drive to install to"));
            feedback.play(audio::Cue::error);
            return;
        }
        std::vector<ui::MenuItem> items;
        ui::MenuItem title = menu_item(trf("Install {0} to", {install_name_}));
        title.disabled = true;
        items.push_back(title);
        for (std::size_t i = 0; i < install_places_.size(); ++i)
        {
            const orion::InstallPlace &place = install_places_[i];
            ui::MenuItem item = menu_item(drive_name(place.drive));
            item.shortcut = trf("{0} free", {size_text(place.free)});
            item.tag = kItemInstallPlace + static_cast<int>(i);
            item.disabled = install_size_ > 0 && place.free < install_size_;
            items.push_back(item);
        }
        menu_.set_items(std::move(items));
        menu_.open(drive_menu_anchor(), feedback);
    }

    std::string drive_name(const std::string &drive) const
    {
        if (drive == "/data")
            return tr("The console's storage");
        if (drive == "/mnt/ext0")
            return tr("Extended storage");
        if (drive == "/mnt/ext1")
            return trf("Extended storage {0}", {"2"});
        if (drive.rfind("/mnt/usb", 0) == 0)
            return trf("USB drive {0}", {std::to_string(std::atoi(drive.c_str() + 8) + 1)});
        return drive;
    }

    // A tag of the install menus: true when it was one.
    bool install_item(int tag, app::Feedback &feedback)
    {
        const auto on_share = [&](const std::string &name)
        { return install_dir_.empty() ? name : install_dir_ + "/" + name; };
        if (tag == kItemInstallUp)
        {
            const std::size_t slash = install_dir_.find_last_of('/');
            install_dir_ =
                slash == std::string::npos ? std::string() : install_dir_.substr(0, slash);
            list_share_folder(feedback);
            return true;
        }
        if (tag == kItemInstallMore || tag == kItemInstallLess)
        {
            install_page_ += tag == kItemInstallMore ? 1 : -1;
            open_install_menu(feedback);
            return true;
        }
        if (tag == kItemInstallMissing)
        {
            const std::vector<std::size_t> missing = missing_packages();
            for (const std::size_t at : missing)
            {
                const sys::SmbEntry &entry = install_entries_[at];
                install_package(package_job(entry), feedback, true);
            }
            install_browsing_ = false;
            if (settings_.is_open())
                settings_.close(feedback);
            show_note(true, i18n::plural(static_cast<int>(missing.size()),
                                         "{0} package queued: Activity (L3) shows them",
                                         "{0} packages queued: Activity (L3) shows them"));
            feedback.play(audio::Cue::select);
            return true;
        }
        if (tag == kItemInstallHere)
        {
            install_source_ = sys::GameSource();
            install_source_.kind = sys::GameSourceKind::folder;
            install_source_.paths = {install_dir_};
            install_name_ = install_folder_name();
            install_size_ = 0;
            open_place_menu(feedback);
            return true;
        }
        if (tag >= kItemInstallItem &&
            tag - kItemInstallItem < static_cast<int>(install_entries_.size()))
        {
            const sys::SmbEntry entry =
                install_entries_[static_cast<std::size_t>(tag - kItemInstallItem)];
            if (entry.directory)
            {
                install_dir_ = on_share(entry.path);
                list_share_folder(feedback);
                return true;
            }
            if (install_listing_.packages().count(entry.path) != 0)
            {
                install_package(package_job(entry), feedback);
                return true;
            }
            // Each step to shares.txt: an install that ends ORION says how far it got.
            orion::log_share(context_.library.state_dir, "install: chose " + on_share(entry.path));
            install_source_ = sys::GameSource();
            install_source_.kind = orion::install_kind(entry.path);
            // An archive is named for its game; an image keeps its file's name.
            install_name_ = install_source_.kind == sys::GameSourceKind::archive
                                ? orion::install_name(entry.path)
                                : entry.path;
            install_size_ = 0;
            std::vector<std::string> names;
            for (const sys::SmbEntry &other : install_entries_)
            {
                if (!other.directory)
                    names.push_back(other.path);
            }
            const std::vector<std::string> volumes =
                install_source_.kind == sys::GameSourceKind::archive
                    ? orion::archive_volumes(names, entry.path)
                    : std::vector<std::string>{entry.path};
            for (const std::string &volume : volumes)
            {
                install_source_.paths.push_back(on_share(volume));
                for (const sys::SmbEntry &other : install_entries_)
                    install_size_ += other.path == volume ? other.size : 0;
            }
            orion::log_share(context_.library.state_dir,
                             "install: " + std::to_string(volumes.size()) + " volume(s), " +
                                 std::to_string(install_size_) + " bytes, as " + install_name_);
            open_place_menu(feedback);
            return true;
        }
        if (tag >= kItemInstallPlace &&
            tag - kItemInstallPlace < static_cast<int>(install_places_.size()))
        {
            const orion::InstallPlace &place =
                install_places_[static_cast<std::size_t>(tag - kItemInstallPlace)];
            install_browsing_ = false;
            install_source_.login = orion::share_login(install_share_, context_.library.state_dir);
            orion::log_share(context_.library.state_dir, "install: starting into " + place.path);
            if (!game_install_.start(install_source_, install_name_, place.path))
            {
                show_note(false, trf("Still installing {0}", {game_install_.name()}));
                feedback.play(audio::Cue::error);
                return true;
            }
            if (settings_.is_open())
                settings_.close(feedback); // the status line shows the progress
            show_note(true, trf("Installing {0}…", {install_name_}));
            feedback.play(audio::Cue::select);
            return true;
        }
        return false;
    }

    // ---- the console's own drives, shared with PCs (payload/smbshare) ----

    void set_console_share_rows()
    {
        const std::string &state = context_.library.state_dir;
        settings_.set_console_share(orion::read_console_share(state),
                                    orion::console_share_problem(state), orion::local_address());
    }

    void show_console_share()
    {
        set_console_share_rows();
        if (settings_.is_open())
            settings_.refresh(look_, prefs_);
    }

    void send_console_share()
    {
        std::string elf;
        if (!sys::on_console() || !save::read_file(kSmbSharePath, &elf, 8u << 20) || elf.empty())
            return;
        console_share_sent_ = clock_;
        std::thread([elf = std::move(elf)]() { sys::send_payload(elf, kLoaderPort); }).detach();
    }

    // On asks for a password first when there is none; then the payload's
    // file is written and the payload sent (one running reads the file
    // again by itself, and ends when it says off).
    void console_share_changed(bool on, app::Feedback &feedback)
    {
        orion::ConsoleShare share = orion::read_console_share(context_.library.state_dir);
        if (on && share.password.empty())
        {
            console_share_waiting_ = true;
            start_typing(Typing::console_password, "");
            show_note(true, tr("Choose a password: Windows asks for it, with the user name"));
            feedback.play(audio::Cue::modal_open);
            return;
        }
        share.on = on;
        save_console_share(share, feedback);
    }

    void save_console_share(const orion::ConsoleShare &share, app::Feedback &feedback)
    {
        if (!orion::write_console_share(context_.library.state_dir, share))
        {
            show_note(false, tr("Could not save the sharing settings"));
            feedback.play(audio::Cue::error);
            show_console_share();
            return;
        }
        if (share.on && !share.password.empty())
        {
            send_console_share();
            const std::string address = orion::local_address();
            show_note(true,
                      address.empty()
                          ? tr("Sharing this console's drives")
                          : trf("Sharing this console's drives: on a PC, open \\\\{0}", {address}));
        }
        else if (!share.on)
            show_note(true, tr("This console's drives are no longer shared"));
        feedback.play(audio::Cue::saved);
        show_console_share();
    }

    // Shared at the last start: shared again, a little after the play time
    // reader (the loader takes one at a time); and what the payload says,
    // shown when it says it.
    void follow_console_share()
    {
        if (!sys::on_console() || data_missing_)
            return;
        if (!console_share_checked_ && clock_ > 8.0f && launch_pending_ <= 0.0f)
        {
            console_share_checked_ = true;
            if (orion::read_console_share(context_.library.state_dir).on)
                send_console_share();
        }
        if (console_share_sent_ > 0.0f && clock_ - console_share_sent_ > 3.0f)
        {
            console_share_sent_ = 0.0f;
            if (settings_.is_open())
                show_console_share();
        }
    }

    // A network drive typed in: kept once it opened, else what went wrong.
    void follow_share_check(app::Feedback &feedback)
    {
        std::vector<sys::SmbEntry> seen;
        std::string trouble;
        if (!share_check_.take_finished(&seen, &trouble))
            return;
        const std::string password = std::exchange(pending_password_, std::string());
        orion::log_share(
            context_.library.state_dir,
            "console: " + orion::share_address(pending_share_) + " as " +
                (pending_share_.user.empty() ? std::string("guest") : pending_share_.user) +
                (trouble.empty() ? ": opened" : ": " + trouble));
        if (!trouble.empty())
        {
            const std::string hint = tr(orion::share_hint(trouble));
            show_note(false, trf("Could not open {0}: {1}",
                                 {orion::share_address(pending_share_),
                                  trouble + (hint.empty() ? "" : ". " + hint)}));
            feedback.play(audio::Cue::error);
            return;
        }
        const std::string &state = context_.library.state_dir;
        std::vector<orion::Share> shares = orion::load_shares(state);
        const std::string id = orion::add_share(shares, pending_share_).id;
        if (!orion::save_shares(state, shares))
        {
            show_note(false, tr("Could not save the network drive"));
            feedback.play(audio::Cue::error);
            return;
        }
        orion::write_service_key(state, orion::share_password_key(id), password);
        refresh_shares();
        scan_shares(feedback, true);
    }

    // ---- packages (.pkg) handed to the console's installer ----

    // A package to hand to the console's installer.
    struct PackageJob
    {
        orion::Share share;
        std::string path; // on the share
        sys::SmbEntry entry;
        orion::PackageId id;
        orion::PackageOpener local;
        bool use_etahen = false;
    };

    enum LocalAction : int
    {
        local_up = 1,
        local_prev,
        local_next,
        local_refresh,
        local_paste,
        local_clear,
        local_browse,
        local_copy,
        local_move,
        local_delete,
        local_confirm_delete,
        local_install,
        local_install_etahen,
        local_extract,
        local_background,
        local_startup_video,
        local_launch_video,
        local_return,
        local_new_folder,
        local_rename,
        local_entry = 100
    };

    struct LocalResult
    {
        std::atomic<bool> done{false};
        std::vector<save::DirectoryEntry> entries;
        PackageJob package;
        std::string error;
        std::string moved_from;
        std::string moved_to;
    };

    std::string local_root(const std::string &path) const
    {
        for (const auto &root : local_roots_)
            if (path == root || path.starts_with(root + "/"))
                return root;
        return {};
    }

    enum class PackageSource { any, internal, usb };

    void open_local_files(app::Feedback &feedback, bool packages_only = false,
                          PackageSource source = PackageSource::any)
    {
        local_packages_only_ = packages_only;
        local_package_source_ = source;
        local_roots_.clear();
        local_dir_.clear();
        local_page_ = 0;
        local_open_ = true;
        menu_.style.width = 690.0f;
        if (sys::on_console())
        {
            if (source != PackageSource::usb)
                local_roots_.push_back("/data");
            struct stat mounts = {};
            if (source != PackageSource::internal && ::stat("/mnt", &mounts) == 0)
            {
                for (const char *kind : {"ext", "usb"})
                {
                    if (source == PackageSource::usb && std::string_view(kind) != "usb")
                        continue;
                    const int slots = std::strcmp(kind, "ext") == 0 ? 2 : 8;
                    for (int i = 0; i < slots; ++i)
                    {
                        std::string path = "/mnt/" + std::string(kind) + std::to_string(i);
                        struct stat disk = {};
                        if (::lstat(path.c_str(), &disk) == 0 && S_ISDIR(disk.st_mode) &&
                            (disk.st_dev != mounts.st_dev ||
                             std::any_of(hub_drives_.begin(), hub_drives_.end(),
                                         [&](const auto &drive) { return drive.path == path; })))
                            local_roots_.push_back(std::move(path));
                    }
                }
            }
        }
        else if (!context_.library.state_dir.empty())
            local_roots_.push_back(context_.library.state_dir);
        show_local_files(feedback);
    }

    bool local_packages_only_ = false;
    PackageSource local_package_source_ = PackageSource::any;
    static constexpr int kLocalPage = 8;

    void show_local_menu(std::string header, std::vector<ui::MenuItem> items,
                         app::Feedback &feedback)
    {
        auto title = menu_item(std::move(header));
        title.disabled = true;
        items.insert(items.begin(), std::move(title));
        menu_.set_items(std::move(items));
        if (!menu_.is_open())
            menu_.open(drive_menu_anchor(), feedback);
        menu_.set_focus(1);
    }

    static ui::MenuItem local_item(std::string name, int tag)
    {
        ui::MenuItem item;
        item.label = std::move(name);
        item.tag = tag;
        return item;
    }

    void show_local_files(app::Feedback &feedback)
    {
        local_actions_ = false;
        std::vector<ui::MenuItem> items;
        if (local_dir_.empty())
        {
            for (std::size_t i = 0; i < local_roots_.size(); ++i)
            {
                const auto &root = local_roots_[i];
                const auto name =
                    root == "/data" ? tr("Internal storage") : orion::drive_name(root);
                auto item =
                    local_item(name.empty() ? root : name, local_entry + static_cast<int>(i));
                item.shortcut = name.empty() ? "" : root;
                items.push_back(std::move(item));
            }
            items.push_back(local_item(tr("Refresh drives"), local_refresh));
        }
        else
        {
            items.push_back(local_item(tr("Up one folder"), local_up));
            if (!local_clipboard_.empty())
            {
                items.push_back(
                    local_item(local_cut_ ? tr("Move here") : tr("Paste here"), local_paste));
                items.push_back(local_item(tr("Clear selection"), local_clear));
            }
            if (local_page_ > 0)
                items.push_back(local_item(tr("Previous page"), local_prev));
            const int count = static_cast<int>(local_entries_.size());
            for (int i = local_page_; i < std::min(count, local_page_ + kLocalPage); ++i)
            {
                const auto &entry = local_entries_[static_cast<std::size_t>(i)];
                auto item = local_item(entry.name + (entry.directory ? "/" : ""), local_entry + i);
                item.shortcut = tr("Square · Actions");
                items.push_back(std::move(item));
            }
            if (local_page_ + kLocalPage < count)
                items.push_back(local_item(tr("Next page"), local_next));
            items.push_back(local_item(tr("New folder…"), local_new_folder));
            items.push_back(local_item(tr("Refresh folder"), local_refresh));
        }
        show_local_menu(local_dir_.empty()
                            ? (local_packages_only_ ? "Install local PKG" : tr("File Manager"))
                            : local_dir_,
                        std::move(items), feedback);
    }

    template <typename Work>
    void start_local_work(int action, std::string label, Work work, app::Feedback &feedback)
    {
        local_pending_ = action;
        auto result = std::make_shared<LocalResult>();
        local_work_ = result;
        show_local_menu(std::move(label), {}, feedback);
        std::thread(
            [result, work = std::move(work)]
            {
                work(*result);
                result->done.store(true);
            })
            .detach();
    }

    void list_local_files(app::Feedback &feedback)
    {
        local_entries_.clear();
        if (local_dir_.empty())
        {
            open_local_files(feedback, local_packages_only_, local_package_source_);
            return;
        }
        start_local_work(
            local_browse, tr("Reading folder…"),
            [root = local_root(local_dir_), path = local_dir_,
             packages_only = local_packages_only_](LocalResult &result)
            {
                save::ListingStats stats;
                if (orion::local_path(root, path))
                    result.entries = save::list_directory(path, &stats, false);
                else
                    stats.open_error = ENOENT;
                if (stats.open_error || stats.read_error || stats.stat_failures)
                    result.error = "Could not read everything in this folder.";
                if (packages_only)
                    std::erase_if(
                        result.entries, [](const auto &entry)
                        { return !entry.directory && !folded(entry.name).ends_with(".pkg"); });
                std::stable_partition(result.entries.begin(), result.entries.end(),
                                      [](const auto &entry) { return entry.directory; });
            },
            feedback);
    }

    void follow_local_files(app::Feedback &feedback)
    {
        if (!local_work_ || !local_work_->done.load())
            return;
        const auto result = std::exchange(local_work_, nullptr);
        const int action = std::exchange(local_pending_, 0);
        if (action == local_browse)
        {
            local_entries_ = std::move(result->entries);
            if (local_page_ >= static_cast<int>(local_entries_.size()))
                local_page_ = 0;
        }
        if ((action == local_background || action == local_startup_video ||
             action == local_launch_video) &&
            result->error.empty())
        {
            failed_background_path_.clear();
            context_.background_video_path.clear();
            background_video_check_ = 0.1f;
            show_note(true, action == local_startup_video  ? "Startup video selected."
                            : action == local_launch_video ? "Launch and return video selected."
                                                           : "Background video selected.");
            feedback.play(audio::Cue::saved);
            show_local_files(feedback);
            return;
        }
        if ((action == local_install || action == local_install_etahen) && result->error.empty())
        {
            local_open_ = false;
            menu_.close(feedback);
            menu_.style.width = 420.0f;
            install_package(std::move(result->package), feedback);
            return;
        }
        if (!result->error.empty())
        {
            show_note(false, tr(result->error));
            feedback.play(audio::Cue::error);
        }
        if (action == local_browse || action == local_install || action == local_install_etahen)
        {
            show_local_files(feedback);
            return;
        }
        if (result->error.empty())
        {
            if (action == local_paste && !result->moved_from.empty())
            {
                local_clipboard_.clear();
                bool changed = false;
                for (auto &folder : prefs_.rom_folders)
                {
                    if (folder.path == result->moved_from ||
                        folder.path.starts_with(result->moved_from + "/"))
                    {
                        folder.path = result->moved_to +
                                      folder.path.substr(result->moved_from.size());
                        changed = true;
                    }
                }
                if (changed && !orion::save_prefs(context_.library.state_dir, prefs_))
                {
                    context_.rescan_requested = true;
                    show_note(false, "The folder moved, but the library could not save its new path.");
                    feedback.play(audio::Cue::error);
                    list_local_files(feedback);
                    return;
                }
            }
            if (action == local_confirm_delete && local_clipboard_ == local_target_)
                local_clipboard_.clear();
            context_.rescan_requested = true;
            show_note(true, tr("File operation complete"));
            feedback.play(audio::Cue::select);
        }
        list_local_files(feedback);
    }

    bool local_mutable(const std::string &path) const
    {
        const auto contains = [&](const std::string &other)
        { return other == path || other.starts_with(path + "/"); };
        return !contains(context_.library.state_dir) && !contains(context_.library.self_path) &&
               !contains("/data/homebrew/PPSA99062") &&
               !(package_server_.running() && package_job_.local && contains(package_job_.path)) &&
               std::none_of(package_queue_.begin(), package_queue_.end(),
                            [&](const auto &job) { return job.local && contains(job.path); });
    }

    void local_entry_actions(int index, app::Feedback &feedback)
    {
        const auto &entry = local_entries_[static_cast<std::size_t>(index)];
        local_target_ = local_dir_ + "/" + entry.name;
        local_actions_ = true;
        std::vector<ui::MenuItem> items;
        std::string extension =
            entry.name.size() >= 4 ? entry.name.substr(entry.name.size() - 4) : "";
        for (char &ch : extension)
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (extension == ".pkg" && !entry.directory)
        {
            items.push_back(local_item(tr("Install package"), local_install));
            items.push_back(local_item("Install with etaHEN", local_install_etahen));
        }
        const auto name = folded(entry.name);
        if (!entry.directory &&
            (extension == ".zip" || extension == ".rar" || extension == ".tar" ||
             name.ends_with(".7z") || name.ends_with(".tar.gz") || name.ends_with(".tar.xz")))
            items.push_back(local_item("Extract archive", local_extract));
        if (!entry.directory && name.ends_with(".mp4"))
        {
            items.push_back(local_item("Use as background video", local_background));
            items.push_back(local_item("Use as startup video", local_startup_video));
            items.push_back(local_item("Use as launch and return video", local_launch_video));
        }
        items.push_back(local_item(tr("Select for copy"), local_copy));
        if (local_mutable(local_target_))
        {
            items.push_back(local_item(tr("Select for move"), local_move));
            items.push_back(local_item(tr("Rename…"), local_rename));
            auto erase = local_item(tr("Delete…"), local_delete);
            erase.danger = true;
            items.push_back(std::move(erase));
        }
        items.push_back(local_item(tr("Back"), local_return));
        show_local_menu(entry.name, std::move(items), feedback);
    }

    void save_local_name(app::Feedback &feedback)
    {
        const bool invalid = name_.empty() || name_ == "." || name_ == ".." ||
                             name_.find_first_of("/\\:*?\"<>|") != std::string::npos ||
                             std::any_of(name_.begin(), name_.end(),
                                         [](unsigned char ch) { return ch < 32 || ch == 127; });
        if (invalid || (local_renaming_ && !local_mutable(local_target_)))
        {
            show_note(false, tr("Choose a valid name for an available entry."));
            show_local_files(feedback);
            return;
        }
        start_local_work(
            local_renaming_ ? local_rename : local_new_folder, tr("Saving…"),
            [root = local_root(local_dir_), dir = local_dir_,
             old = local_renaming_ ? local_target_ : "", name = name_](LocalResult &result)
            {
                const std::string target = dir + "/" + name;
                struct stat info = {};
                if (!orion::local_path(root, dir) ||
                    (!old.empty() && !orion::local_path(root, old)))
                    result.error = "The folder or file is unavailable.";
                else if (target != old && (::lstat(target.c_str(), &info) == 0 || errno != ENOENT))
                    result.error = "An entry with that name already exists.";
                else if (target != old &&
                         (old.empty() ? ::mkdir(target.c_str(), 0777)
                                      : ::rename(old.c_str(), target.c_str())) != 0)
                    result.error = "Could not save the new name.";
            },
            feedback);
    }

    void activate_local_item(int tag, app::Feedback &feedback)
    {
        switch (tag)
        {
        case local_new_folder:
        case local_rename:
            local_renaming_ = tag == local_rename;
            menu_.close(feedback);
            start_typing(Typing::local_name,
                         local_renaming_ ? local_target_.substr(local_target_.rfind('/') + 1) : "");
            feedback.play(audio::Cue::modal_open);
            return;
        case local_return:
        case local_clear:
            if (tag == local_clear)
                local_clipboard_.clear();
            show_local_files(feedback);
            return;
        case local_prev:
        case local_next:
            local_page_ += tag == local_next ? kLocalPage : -kLocalPage;
            show_local_files(feedback);
            return;
        case local_up:
            local_dir_ = local_root(local_dir_) == local_dir_
                             ? ""
                             : local_dir_.substr(0, local_dir_.rfind('/'));
            local_page_ = 0;
            [[fallthrough]];
        case local_refresh:
            list_local_files(feedback);
            return;
        case local_copy:
        case local_move:
            local_clipboard_ = local_target_;
            local_cut_ = tag == local_move;
            show_note(true, tr("Open the destination folder and choose Paste here or Move here."));
            show_local_files(feedback);
            return;
        case local_paste:
            if (local_cut_ && !local_mutable(local_clipboard_))
                break;
            start_local_work(
                local_paste, local_cut_ ? tr("Moving…") : tr("Copying…"),
                [from = local_clipboard_, from_root = local_root(local_clipboard_), to = local_dir_,
                 to_root = local_root(local_dir_), move = local_cut_](LocalResult &result)
                {
                    if (from == from_root || !orion::local_path(from_root, from) ||
                        !orion::local_path(to_root, to))
                        result.error = "The source or destination is unavailable.";
                    else
                    {
                        result.error = orion::transfer_local(from, to, move);
                        if (move && result.error.empty())
                        {
                            result.moved_from = from;
                            result.moved_to = to + "/" + from.substr(from.rfind('/') + 1);
                        }
                    }
                },
                feedback);
            return;
        case local_delete:
        {
            auto erase = local_item(tr("Delete permanently"), local_confirm_delete);
            erase.danger = true;
            show_local_menu(local_target_, {local_item(tr("Cancel"), local_return), erase},
                            feedback);
            return;
        }
        case local_confirm_delete:
            if (!local_mutable(local_target_))
                break;
            start_local_work(
                local_confirm_delete, tr("Deleting…"),
                [root = local_root(local_target_), path = local_target_](LocalResult &result)
                {
                    result.error = root != path && orion::local_path(root, path)
                                       ? orion::erase_local(path)
                                       : "The entry is unavailable.";
                },
                feedback);
            return;
        case local_background:
        case local_startup_video:
        case local_launch_video:
            start_local_work(
                tag, "Selecting video…",
                [root = local_root(local_target_), path = local_target_,
                 state = context_.library.state_dir, tag](LocalResult &result)
                {
                    if (state.empty() || path.find_first_of("\r\n") != std::string::npos ||
                        !orion::local_path(root, path))
                        result.error = "The selected video is unavailable.";
                    else
                    {
                        const char *role = tag == local_startup_video  ? "startup"
                                           : tag == local_launch_video ? "launch"
                                                                       : "background";
                        result.error =
                            save::write_atomic(state + "/" + role + "-video-path.txt", path);
                    }
                },
                feedback);
            return;
        case local_extract:
            start_local_work(
                local_extract, "Extracting archive…",
                [root = local_root(local_target_), path = local_target_](LocalResult &result)
                {
                    if (!orion::local_path(root, path))
                    {
                        result.error = "The archive is unavailable.";
                        return;
                    }
                    auto stem = path.substr(0, path.rfind('.'));
                    if (folded(stem).ends_with(".tar"))
                        stem.resize(stem.size() - 4);
                    sys::unpack_local_archive(path, stem, &result.error);
                },
                feedback);
            return;
        case local_install:
        case local_install_etahen:
            start_local_work(
                tag, tr("Reading package…"),
                [root = local_root(local_target_), path = local_target_,
                 use_etahen = tag == local_install_etahen](LocalResult &result)
                {
                    auto &job = result.package;
                    job.use_etahen = use_etahen;
                    job.path = path;
                    job.entry.path = path.substr(path.rfind('/') + 1);
                    if (orion::local_path(root, path))
                        job.local = orion::local_package(path, &job.entry.size);
                    if (job.local)
                    {
                        auto file = job.local(nullptr);
                        std::string head(orion::kPackageHead, '\0');
                        const auto bytes = file ? file->read(0, head.data(), head.size()) : -1;
                        if (bytes > 0)
                        {
                            head.resize(static_cast<std::size_t>(bytes));
                            if (!orion::read_package(head, &job.id) && orion::is_ps5_package(head))
                            {
                                head.resize(orion::kPs5HeaderSize);
                                const auto n =
                                    file->read(orion::kPs5Header, head.data(), head.size());
                                if (n > 0)
                                    orion::read_ps5_header(std::string_view(head).substr(0, n),
                                                           &job.id);
                            }
                        }
                    }
                    if (job.id.kind != orion::PackageKind::ps4 &&
                        job.id.kind != orion::PackageKind::ps5)
                        result.error = "Choose a readable, single-file PS4 or PS5 PKG.";
                },
                feedback);
            return;
        default:
            if (tag < local_entry)
                break;
            const auto index = static_cast<std::size_t>(tag - local_entry);
            if (local_dir_.empty() && index < local_roots_.size())
                local_dir_ = local_roots_[index];
            else if (index < local_entries_.size() && local_entries_[index].directory)
                local_dir_ += "/" + local_entries_[index].name;
            else
            {
                if (index < local_entries_.size())
                    local_entry_actions(static_cast<int>(index), feedback);
                return;
            }
            local_page_ = 0;
            list_local_files(feedback);
            return;
        }
        show_note(false, tr("The entry is in use."));
        show_local_files(feedback);
    }

    PackageJob package_job(const sys::SmbEntry &entry) const
    {
        PackageJob job;
        job.share = install_share_;
        job.path = install_dir_.empty() ? entry.path : install_dir_ + "/" + entry.path;
        job.entry = entry;
        const auto package = install_listing_.packages().find(entry.path);
        if (package != install_listing_.packages().end())
            job.id = package->second;
        return job;
    }

    // Going to the installer now, or waiting its turn.
    bool package_busy(const PackageJob &job) const
    {
        const auto same = [&](const PackageJob &other)
        { return other.share.id == job.share.id && other.path == job.path; };
        return (package_server_.running() && same(package_job_)) ||
               std::any_of(package_queue_.begin(), package_queue_.end(), same);
    }

    // The packages in the folder listed whose game is here and they are not:
    // indexes in install_entries_.
    std::vector<std::size_t> missing_packages() const
    {
        std::vector<std::size_t> out;
        for (std::size_t i = 0; i < install_entries_.size(); ++i)
        {
            const sys::SmbEntry &entry = install_entries_[i];
            const auto package = install_listing_.packages().find(entry.path);
            if (entry.directory || package == install_listing_.packages().end() ||
                orion::package_state(package->second, installed_content_) !=
                    orion::PackageState::not_installed ||
                package_busy(package_job(entry)))
                continue;
            out.push_back(i);
        }
        return out;
    }

    // What the helper listed as ORION started, and the packages the
    // installer took since (the helper lists them at the next start).
    void refresh_installed()
    {
        installed_content_ = orion::read_installed(context_.library.state_dir);
        for (const orion::PackageId &id : packages_taken_)
            orion::mark_installed(id, &installed_content_);
    }

    // A file in the install browser: a package says whether it is in.
    std::string item_note(const sys::SmbEntry &entry) const
    {
        const auto package = install_listing_.packages().find(entry.path);
        if (package == install_listing_.packages().end())
            return size_text(entry.size);
        if (package_busy(package_job(entry)))
            return package_server_.running() && package_job_.entry.path == entry.path
                       ? tr("Installing")
                       : tr("Waiting to install");
        switch (orion::package_state(package->second, installed_content_))
        {
        case orion::PackageState::installed:
            return tr("Installed");
        case orion::PackageState::not_installed:
            return trf("Not installed  ·  {0}", {size_text(entry.size)});
        case orion::PackageState::no_game:
            return trf("Its game is not here  ·  {0}", {size_text(entry.size)});
        case orion::PackageState::unknown:
            break;
        }
        return trf("Not a package Limitless can read  ·  {0}", {size_text(entry.size)});
    }

    // A package for the installer: now when nothing else is going to it,
    // else after the ones before it (quietly, when a whole folder is queued).
    void install_package(PackageJob job, app::Feedback &feedback, bool quiet = false)
    {
        const auto refuse = [&](std::string why)
        {
            if (quiet)
                return;
            show_note(false, std::move(why));
            feedback.play(audio::Cue::error);
        };
        const std::string name = job.entry.path;
        if (job.id.kind == orion::PackageKind::none)
            return refuse(trf("{0} is not a PS4 or PS5 package Limitless can read", {name}));
        if (orion::package_state(job.id, installed_content_) == orion::PackageState::installed)
            return refuse(trf("{0} is already installed", {name}));
        if (package_busy(job))
            return refuse(trf("{0} is already on its way to the installer", {name}));
        if (package_server_.running() || !uninstall_token_.empty())
        {
            package_queue_.push_back(std::move(job));
            if (quiet)
                return;
            install_browsing_ = false;
            if (settings_.is_open())
                settings_.close(feedback);
            show_note(true, trf("{0} waits its turn: Activity (L3) shows the queue", {name}));
            feedback.play(audio::Cue::select);
            return;
        }
        if (!start_package(job, feedback))
            remember(trf("Could not install {0}", {name}), false);
    }

    // The package served from the drive, the job written, the go-between
    // sent to the ELF loader; follow_package does the rest.
    bool start_package(const PackageJob &job, app::Feedback &feedback)
    {
        const auto refuse = [&](std::string why)
        {
            show_note(false, std::move(why));
            feedback.play(audio::Cue::error);
            return false;
        };
        const sys::SmbEntry &entry = job.entry;
        std::string elf;
        if (!sys::on_console() ||
            (!job.use_etahen && (!save::read_file(kPkgInstallPath, &elf, 8u << 20) || elf.empty())))
            return refuse(tr("Packages are installed on the console"));
        auto source = job.local;
        if (!source)
        {
            const sys::SmbLogin login = orion::share_login(job.share, context_.library.state_dir);
            source = [login, path = job.path](std::string *error)
            { return orion::open_share_package(login, path, error); };
        }
        const std::string token = "p" + std::to_string(static_cast<long long>(std::time(nullptr)));
        if (!package_server_.start(token, entry.size, std::move(source)))
            return refuse(tr("Could not start the package server"));
        install_browsing_ = false;
        package_job_ = job;
        package_token_ = token;
        package_name_ = entry.path;
        package_asked_ = clock_;
        package_answered_ = false;
        if (job.use_etahen)
        {
            package_etahen_ = std::make_shared<EtaHenPackage>();
            std::thread(
                [result = package_etahen_, url = package_server_.url(), name = package_name_,
                 content_id = job.id.content_id]
                {
                    result->error = orion::submit_etahen_package(url, name, content_id);
                    result->done.store(true);
                })
                .detach();
            show_note(true, "Sending " + package_name_ + " to etaHEN…");
            feedback.play(audio::Cue::select);
            return true;
        }
        const std::string &state = context_.library.state_dir;
        std::remove((state + "/pkg-install-result.txt").c_str());
        std::string name = entry.path;
        for (char &ch : name)
            if (ch == '\t' || ch == '\n' || ch == '\r')
                ch = ' ';
        if (!save::write_atomic(state + "/pkg-install.txt",
                                token + "\t" + package_server_.url() + "\t" + name + "\n")
                 .empty())
        {
            package_server_.stop();
            package_job_ = {};
            return refuse(tr("Could not save the installation request"));
        }
        orion::log_share(state, "package " + entry.path + " (" + job.id.content_id + "): asked");
        std::thread([elf = std::move(elf)]() { sys::send_payload(elf, kLoaderPort); }).detach();
        // The status line under the header shows how far it is: Settings,
        // drawn over it, steps aside.
        if (settings_.is_open())
            settings_.close(feedback);
        show_note(true, trf("Asking the console's installer for {0}…", {entry.path}));
        feedback.play(audio::Cue::select);
        return true;
    }

    // An installed app taken away by the system's own uninstall: the
    // package go-between asks for it (payload/pkginstall, "uninstall:"), as
    // ORION's sandbox may not; follow_uninstall reads the answer.
    void start_uninstall(const Title &title, app::Feedback &feedback)
    {
        const auto refuse = [&](std::string why)
        {
            show_note(false, std::move(why));
            feedback.play(audio::Cue::error);
        };
        std::string elf;
        if (!sys::on_console() || !save::read_file(kPkgInstallPath, &elf, 8u << 20) || elf.empty())
            return refuse(tr("Removing works on the console only"));
        // One job file serves both: an install going on goes first.
        if (package_server_.running() || !uninstall_token_.empty())
            return refuse(trf("{0} waits: something is being installed or removed", {title.name}));
        const std::string &state = context_.library.state_dir;
        uninstall_token_ = "u" + std::to_string(static_cast<long long>(std::time(nullptr)));
        uninstall_id_ = title.id;
        uninstall_name_ = title.name;
        uninstall_asked_ = clock_;
        std::remove((state + "/pkg-install-result.txt").c_str());
        save::write_atomic(state + "/pkg-install.txt", uninstall_token_ +
                                                           "\tuninstall:" + title.id + "\t" +
                                                           one_line(title.name) + "\n");
        orion::log_share(state, "uninstall " + title.id + " (" + title.name + "): asked");
        std::thread([elf = std::move(elf)]() { sys::send_payload(elf, kLoaderPort); }).detach();
        show_note(true, trf("Asking the console to uninstall {0}…", {title.name}));
        feedback.play(audio::Cue::select);
    }

    void follow_uninstall(app::Feedback &feedback)
    {
        if (uninstall_token_.empty())
            return;
        const std::string &state = context_.library.state_dir;
        std::string text;
        const bool answered = save::read_file(state + "/pkg-install-result.txt", &text, 4096) &&
                              text.rfind(uninstall_token_ + "\t", 0) == 0;
        if (!answered && clock_ - uninstall_asked_ < 30.0f)
            return;
        const std::string code = answered ? text.substr(uninstall_token_.size() + 1, 8) : "";
        std::remove((state + "/pkg-install.txt").c_str());
        const bool ok = code == "00000000";
        const std::string note =
            ok ? trf("Deleted {0}", {uninstall_name_})
            : answered
                ? trf("The console would not uninstall {0} (error {1})", {uninstall_name_, code})
                : tr("The installer did not answer: is the ELF loader running?");
        orion::log_share(state, "uninstall " + uninstall_id_ + ": " + (ok ? "done" : note));
        if (ok)
        {
            removed_ids_.insert(uninstall_id_);
            tabs_changed();
        }
        remember(note, ok);
        show_note(ok, note);
        feedback.play(ok ? audio::Cue::erase : audio::Cue::error);
        uninstall_token_.clear();
        next_uninstall(feedback);
        next_package(feedback);
    }

    // The next package waiting, if one can start.
    void next_package(app::Feedback &feedback)
    {
        while (!package_queue_.empty() && !package_server_.running() && uninstall_token_.empty())
        {
            const PackageJob job = std::move(package_queue_.front());
            package_queue_.pop_front();
            if (orion::package_state(job.id, installed_content_) == orion::PackageState::installed)
                continue;
            if (!start_package(job, feedback))
                remember(trf("Could not install {0}", {job.entry.path}), false);
        }
    }

    // The installer's answer, then the package read whole (or abandoned).
    void follow_package(app::Feedback &feedback)
    {
        if (!package_server_.running())
            return;
        const std::string &state = context_.library.state_dir;
        const auto finish = [&](bool ok, std::string note)
        {
            package_server_.stop();
            package_job_.local = {};
            const std::vector<std::string> requests = package_server_.requests();
            if (requests.empty())
                orion::log_share(state, "  package server: nothing was asked for");
            for (const std::string &request : requests)
                orion::log_share(state, "  package server: " + request);
            std::remove((state + "/pkg-install.txt").c_str()); // the go-between ends
            orion::log_share(state, "package " + package_name_ + ": " + note);
            remember(ok ? trf("Installed {0}", {package_name_}) : note, ok);
            show_note(ok, std::move(note));
            feedback.play(ok ? audio::Cue::saved : audio::Cue::error);
            next_package(feedback);
        };
        if (package_etahen_ && !package_answered_)
        {
            if (package_etahen_->done.load())
            {
                auto result = std::exchange(package_etahen_, {});
                if (!result->error.empty())
                    return finish(false, result->error);
                package_answered_ = true;
                show_note(true, package_name_ + " was accepted by etaHEN. Check Downloads.");
            }
            else if (clock_ - package_asked_ > 30.0f)
            {
                package_etahen_.reset();
                return finish(false, "etaHEN did not answer in time.");
            }
            return;
        }
        if (!package_answered_)
        {
            std::string text;
            if (save::read_file(state + "/pkg-install-result.txt", &text, 4096) &&
                text.rfind(package_token_ + "\t", 0) == 0)
            {
                package_answered_ = true;
                const std::string code = text.substr(package_token_.size() + 1, 8);
                if (code != "00000000")
                    return finish(false, trf("The console's installer refused {0} (error {1})",
                                             {package_name_, code}));
                show_note(true, trf("The console is installing {0}: it shows in Downloads",
                                    {package_name_}));
                return;
            }
            if (clock_ - package_asked_ > 30.0f)
                return finish(false,
                              tr("The installer did not answer: is the ELF loader running?"));
            return;
        }
        // Read whole and let go of, or nothing asked for ten minutes.
        if (package_server_.sent() >= package_server_.size() &&
            package_server_.connections() == 0 && package_server_.quiet_seconds() >= 20)
        {
            packages_taken_.push_back(package_job_.id);
            refresh_installed();
            return finish(true, trf("{0} went to the console whole: it finishes installing there",
                                    {package_name_}));
        }
        if (package_server_.quiet_seconds() >= 600)
            finish(false, trf("The installer stopped reading {0}", {package_name_}));
    }

    // The folder listed, then the install as it ends.
    void follow_install(app::Feedback &feedback)
    {
        std::vector<sys::SmbEntry> entries;
        std::string error;
        if (install_listing_.take_finished(&entries, &error) && install_browsing_)
        {
            if (!error.empty())
            {
                install_browsing_ = false;
                if (menu_.is_open())
                    menu_.close(feedback);
                show_note(false, trf("Network drive: {0}", {error}));
                feedback.play(audio::Cue::error);
            }
            else
            {
                install_entries_ = std::move(entries);
                refresh_installed();
                open_install_menu(feedback);
            }
        }
        orion::GameInstall::Result done;
        if (!game_install_.take_finished(&done))
            return;
        const std::string &name = game_install_.name();
        using Problem = orion::GameInstall::Problem;
        orion::log_share(context_.library.state_dir,
                         "install " + name + ": " +
                             (done.ok
                                  ? "into " + done.installed
                                  : "problem " + std::to_string(static_cast<int>(done.problem)) +
                                        " " + done.detail));
        remember(done.ok                            ? trf("Installed {0}", {name})
                 : done.problem == Problem::stopped ? trf("Stopped installing {0}", {name})
                                                    : trf("Could not install {0}", {name}),
                 done.ok);
        if (done.ok)
        {
            show_note(true, trf("Installed {0}", {name}));
            feedback.play(audio::Cue::saved);
            context_.rescan_requested = true; // ORION's scan finds it in its homebrew folder
        }
        else if (done.problem == Problem::stopped)
            show_note(true, trf("Stopped installing {0}", {name}));
        else
        {
            show_note(false, done.problem == Problem::no_game
                                 ? trf("{0} has no PS5 game in it (no sce_sys/param.json)", {name})
                             : done.problem == Problem::already_there
                                 ? trf("{0} is already there: {1}", {name, done.detail})
                             : done.problem == Problem::cannot_write
                                 ? trf("Could not write {0}", {done.detail})
                                 : trf("Could not install {0}: {1}", {name, done.detail}));
            feedback.play(audio::Cue::error);
        }
        if (settings_.is_open())
        {
            settings_.set_installing("");
            settings_.refresh(look_, prefs_);
        }
    }

    void
    open_settings(app::Feedback &feedback,
                  orion::SettingsPanel::Section section = orion::SettingsPanel::Section::library,
                  const std::string &emulator = {})
    {
        settings_.set_hub_navigation(hub_mode_ != -2 &&
                                     section != orion::SettingsPanel::Section::network);
        settings_.set_theme(theme_, reduced_);
        std::vector<orion::TabEntry> platforms;
        for (const auto &tile : kHubTiles)
            platforms.push_back({std::string("hub:") + tile.logo, tile.label, tile.system});
        settings_.set_home_platforms(std::move(platforms));
        settings_.set_installing(game_install_.running() ? game_install_.name() : std::string());
        settings_.set_background(!background_file().empty());
        setup_.set_background(!background_file().empty());
        settings_.set_shares(orion::load_shares(context_.library.state_dir), share_status_);
        set_console_share_rows();
        settings_.set_tabs(every_tab());
        settings_.set_labels(every_label());
        settings_.set_version(context_.version);
        settings_.set_storage(context_.library.self_path,
                              orion::count_files(backdrop_folder(), ".png"));
        // How full each drive is: the helper's last answer now, a fresh one
        // asked for (follow_drive_space shows it when it comes).
        show_drive_space();
        ask_drive_space();
        settings_.set_current_tab(active_key());
        if (emulator.empty())
            settings_.open(look_, prefs_, feedback, section);
        else
            settings_.open_emulator(emulator, look_, prefs_, feedback);
    }

    // The drives as the launch helper last saw them (drives-space.txt); on a
    // PC, the invented ones.
    void show_drive_space()
    {
        std::string report;
        struct stat info = {};
        const std::string file = context_.library.state_dir + "/drives-space.txt";
        if (sys::on_console() && ::stat(file.c_str(), &info) == 0)
        {
            drive_space_time_ = info.st_mtime;
            save::read_file(file, &report, 64u << 10);
        }
        const std::vector<orion::Drive> drives =
            orion::find_drives(titles(), sys::on_console() ? orion::space_from_report(report)
                                                           : orion::SpaceOf(preview_space));
        home_space_.clear();
        if (!drives.empty() && drives.front().kind == orion::DriveKind::console &&
            drives.front().space.capacity > 0)
            home_space_ =
                orion::drive_name(drives.front().path) + ": " +
                trf("{0} free of {1}", {orion::format_bytes(drives.front().space.free),
                                        orion::format_bytes(drives.front().space.capacity)});
        hub_drives_ = drives;
        settings_.set_drives(drives);
    }

    // The helper (payload/launcher, "@space") asks the system, which refuses
    // ORION: on a thread of its own, so a busy loader never holds Settings.
    void ask_drive_space()
    {
        const std::string &dir = context_.library.state_dir;
        std::string elf;
        if (!sys::on_console() || data_missing_ || dir.empty() || launch_pending_ > 0.0f ||
            !save::read_file(kLauncherPath, &elf, 4u << 20) || elf.empty() ||
            !save::write_atomic(dir + "/launch-request.txt", "@space\n").empty())
            return;
        drive_space_asked_ = clock_;
        std::thread([elf = std::move(elf)]() { sys::send_payload(elf, kLoaderPort); }).detach();
    }

    // The helper's answer, once it is written: Storage shows it.
    void follow_drive_space()
    {
        if (drive_space_asked_ < 0.0f || clock_ - drive_space_asked_ > 15.0f ||
            static_cast<int>(clock_ * 2.0f) == static_cast<int>((clock_ - last_dt_) * 2.0f))
            return;
        struct stat info = {};
        const std::string file = context_.library.state_dir + "/drives-space.txt";
        if (::stat(file.c_str(), &info) != 0 || info.st_mtime == drive_space_time_)
            return;
        drive_space_asked_ = -1.0f;
        show_drive_space();
        if (settings_.is_open() && settings_.section() == orion::SettingsPanel::Section::storage)
            settings_.refresh(look_, prefs_);
    }

    // The PC preview has no console drives: two invented ones, so its
    // pictures show the Drives rows.
    static bool preview_space(const std::string &path, orion::DriveSpace *space)
    {
        constexpr std::uint64_t kGb = 1000ull * 1000ull * 1000ull;
        if (path == "/data")
            *space = {825 * kGb, 312 * kGb};
        else if (path == "/mnt/usb1")
            *space = {2000 * kGb, 1460 * kGb};
        else
            return false;
        return true;
    }

    // Every tab ORION can show, in tab bar order, hidden ones included.
    std::vector<orion::TabEntry> every_tab() const
    {
        std::vector<orion::TabEntry> tabs;
        for (const Shelf &shelf : kShelves)
            tabs.push_back({shelf.key, tab_label(shelf.key, tr(shelf.name))});
        if (prefs_.group_systems &&
            (!context_.library.emulator.systems.empty() || !context_.library.emulator.apps.empty()))
            tabs.push_back({kEmulatorsTab, tab_label(kEmulatorsTab, tr("Emulators"))});
        for (const library::System &system : context_.library.emulator.systems)
            tabs.push_back(
                {"sys:" + system.name, tab_label("sys:" + system.name, system.short_name)});
        for (const orion::CustomTab &tab : prefs_.tabs)
            tabs.push_back({"tab:" + tab.id, tab.name});
        // Hidden too, while there is something on it: renamed or hidden like
        // the others.
        if (any_hidden())
            tabs.push_back({kHiddenTab, tab_label(kHiddenTab, tr("Hidden"))});
        std::vector<std::string> keys;
        for (const orion::TabEntry &tab : tabs)
            keys.push_back(tab.key);
        std::vector<orion::TabEntry> ordered;
        for (const std::string &key : prefs_.ordered_tabs(keys))
        {
            for (const orion::TabEntry &tab : tabs)
            {
                if (tab.key == key)
                    ordered.push_back(tab);
            }
        }
        return ordered;
    }

    bool any_hidden() const
    {
        return std::any_of(titles().begin(), titles().end(),
                           [&](const Title &t) { return prefs_.title_hidden(t.id); });
    }

    // Scan for emulators: the app does it between frames (it owns the
    // titles and their pictures), then update() sees a new generation.
    void scan_emulators(app::Feedback &feedback)
    {
        context_.rescan_requested = true;
        scan_asked_ = true;
        settings_.set_scan_status(tr("Looking for emulators and their games…"));
        if (settings_.is_open())
            settings_.refresh(look_, prefs_);
        setup_.set_scan_status(tr("Looking for emulators and their games…"));
        if (setup_.is_open())
            setup_.refresh(look_, prefs_);
        feedback.play(audio::Cue::select);
    }

    void add_rom_folder(std::string path, std::string emulator, app::Feedback &feedback)
    {
        while (path.size() > 1 && path.back() == '/')
            path.pop_back();
        struct stat info = {};
        if (!orion::valid_art_dir(path) || ::stat(path.c_str(), &info) != 0 ||
            !S_ISDIR(info.st_mode))
        {
            show_note(false, trf("No accessible game folder at {0}", {path}));
            feedback.play(audio::Cue::error);
            return;
        }
        save::ListingStats listing;
        save::list_directory(path, &listing);
        if (listing.open_error || listing.read_error)
        {
            show_note(false, trf("Could not read {0}: {1}",
                                 {path, std::strerror(listing.open_error ? listing.open_error
                                                                         : listing.read_error)}));
            feedback.play(audio::Cue::error);
            return;
        }
        if (emulator.empty())
            emulator = "retroarch";
        const auto existing = std::find_if(
            prefs_.rom_folders.begin(), prefs_.rom_folders.end(), [&](const auto &folder)
            {
                return folder.path == path &&
                       (folder.emulator.empty() ? "retroarch" : folder.emulator) == emulator;
            });
        if (existing == prefs_.rom_folders.end())
        {
            if (prefs_.rom_folders.size() >= orion::kMaxRomFolders)
            {
                show_note(false, "The game folder list is full.");
                feedback.play(audio::Cue::error);
                return;
            }
            prefs_.rom_folders.push_back({path, "", std::move(emulator)});
            if (!orion::save_prefs(context_.library.state_dir, prefs_))
            {
                prefs_.rom_folders.pop_back();
                show_note(false, "Could not save the game folder.");
                feedback.play(audio::Cue::error);
                return;
            }
        }
        scanned_rom_folder_ = std::move(path);
        scan_emulators(feedback);
    }

    void emulators_scanned(app::Feedback &feedback)
    {
        const library::Emulator &emulator = context_.library.emulator;
        int games = 0;
        for (const library::EmulatorApp &app : emulator.apps)
            games += app.games;
        std::string found =
            trf("Found {0}, {1}", {i18n::plural(static_cast<long long>(emulator.apps.size()),
                                                "{0} emulator", "{0} emulators"),
                                   i18n::plural(games, "{0} game", "{0} games")});
        if (!scanned_rom_folder_.empty())
        {
            const auto folder = std::exchange(scanned_rom_folder_, {}) + "/";
            const auto matches = std::count_if(titles().begin(), titles().end(), [&](const Title &title)
            {
                return title.is_rom() && title.path.starts_with(folder);
            });
            found = matches == 0
                ? tr("No compatible games in this folder. Check its System setting and file formats.")
                : trf("{0} in the selected folder",
                      {i18n::plural(matches, "{0} game", "{0} games")});
        }
        settings_.set_scan_status(found);
        setup_.set_scan_status(found);
        rebuild_tabs(active_key());
        restyle();
        rebuild();
        settings_.set_tabs(every_tab());
        settings_.set_labels(every_label());
        settings_.set_version(context_.version);
        if (settings_.is_open())
            settings_.rebuild_nav(look_, prefs_);
        if (setup_.is_open())
            setup_.refresh(look_, prefs_);
        show_note(true, found);
        feedback.play(audio::Cue::complete);
        // New games look for their box art, as at start-up.
        if (prefs_.auto_art && sys::on_console())
            start_art(false);
    }

    // While Settings previews a tab's page, the library shows that tab (its
    // own theme, view and covers, as they are being chosen), then goes back
    // to the tab it was on. A hidden tab has nothing to show. A sub-tab is
    // found in every tab's row, not only the open one (issue #28).
    void follow_preview()
    {
        const std::string want = settings_.preview_tab();
        bool shown = std::find(tab_keys_.begin(), tab_keys_.end(), want) != tab_keys_.end() ||
                     std::find(sub_keys_.begin(), sub_keys_.end(), want) != sub_keys_.end();
        for (const auto &[parent, row] : child_rows_)
        {
            for (const auto &entry : row)
                shown = shown || entry.first == want;
        }
        if (!want.empty() && shown && want != active_key())
        {
            if (preview_return_.empty())
                preview_return_ = active_key();
            show_tab(want);
        }
        else if (want.empty() && !preview_return_.empty())
        {
            show_tab(preview_return_);
            preview_return_.clear();
        }
    }

    void show_tab(const std::string &key)
    {
        rebuild_tabs(key);
        restyle();
        rebuild();
    }

    // Titles joined while ORION runs (the system's registered ones): every
    // index into them is rebuilt, quietly.
    void library_changed()
    {
        // Keep completed folder totals and an in-flight traversal across metadata-only refreshes.
        std::erase_if(
            file_bytes_, [](const auto &entry)
            { return orion::ps3_game_directory(entry.first).empty() || entry.second == 0; });
        rebuild_tabs(active_key());
        restyle();
        rebuild();
        settings_.set_tabs(every_tab());
        settings_.set_labels(every_label());
        if (hub_mode_ == -1)
            restore_hub_selection();
        else if (hub_mode_ >= 0 && hub_mode_ != kHubManage)
            hub_installed_ = orion::read_installed(context_.library.state_dir);
        // Titles that joined (installed while ORION ran) get their pictures.
        if (prefs_.game_backgrounds && sys::on_console())
            request_backdrops();
    }

    // After the tabs changed: the tab bar, the covers and Settings follow.
    void tabs_changed()
    {
        save_prefs();
        rebuild_tabs(active_key());
        restyle();
        rebuild();
        settings_.set_tabs(every_tab());
        settings_.set_labels(every_label());
        settings_.set_version(context_.version);
        if (settings_.is_open())
            settings_.refresh(look_, prefs_);
        setup_.set_tabs(every_tab());
        setup_.set_games(setup_games());
        if (setup_.is_open())
            setup_.refresh(look_, prefs_);
    }

    // The console's titles, by name, as the setup's Your games and Labels
    // list them; games for an emulator stay on their system's tab.
    std::vector<orion::SetupPanel::Game> setup_games() const
    {
        std::vector<orion::SetupPanel::Game> games;
        for (const Title &title : titles())
        {
            if (!title.is_rom())
                games.push_back({title.id, title.name, shelf_key_of(title)});
        }
        std::sort(games.begin(), games.end(),
                  [](const orion::SetupPanel::Game &a, const orion::SetupPanel::Game &b)
                  { return a.name < b.name; });
        return games;
    }

    // The language the prefs ask for, everywhere: the text built ahead of
    // time (tabs, rows, the keyboard's keys) is built again in it.
    void use_language()
    {
        i18n::use(languages_.pick(prefs_.language, sys::system_language()));
        const std::vector<orion::LanguageChoice> choices =
            languages_.choices(sys::system_language());
        settings_.set_languages(choices);
        setup_.set_languages(choices);
        keys_.style.space_label = i18n::tr("Space");
        keys_.style.done_label = i18n::tr("Done");
        // The hint bar holds pointers: its words live in hint_words_.
        hint_words_ = {tr("System"), tr("Shelf"), tr("Launch"),  tr("Favourite"),
                       tr("Search"), tr("More"),  tr("Settings")};
        hints_ = {ui::Hint{ui::Button::l2, hint_words_[0].c_str(), ui::Button::r2},
                  ui::Hint{ui::Button::l1, hint_words_[1].c_str(), ui::Button::r1},
                  ui::Hint{ui::Button::cross, hint_words_[2].c_str()},
                  ui::Hint{ui::Button::square, hint_words_[3].c_str()},
                  ui::Hint{ui::Button::triangle, hint_words_[4].c_str()},
                  ui::Hint{ui::Button::options, hint_words_[5].c_str()},
                  ui::Hint{ui::Button::right_stick, hint_words_[6].c_str()}};
        // Under a tab with tabs inside it, L2 and R2 step through them.
        nested_word_ = tr("Sub-tab");
        nested_hints_ = hints_;
        nested_hints_[0] = ui::Hint{ui::Button::l2, nested_word_.c_str(), ui::Button::r2};
        // While selecting, and while arranging a tab: what the buttons do then.
        mode_words_ = {tr("Tick"),      tr("Actions"),  tr("Done"),    tr("Move"),
                       tr("Keep here"), tr("Put back"), tr("Tick all")};
        select_hints_ = {ui::Hint{ui::Button::cross, mode_words_[0].c_str()},
                         ui::Hint{ui::Button::square, mode_words_[6].c_str()},
                         ui::Hint{ui::Button::options, mode_words_[1].c_str()},
                         ui::Hint{ui::Button::circle, mode_words_[2].c_str()}};
        arrange_hints_ = {ui::Hint{ui::Button::dpad, mode_words_[3].c_str()},
                          ui::Hint{ui::Button::cross, mode_words_[4].c_str()},
                          ui::Hint{ui::Button::circle, mode_words_[5].c_str()}};
    }

    // Where the folder browser starts; the ones not plugged in are left out.
    void set_browse_places()
    {
        std::vector<std::pair<std::string, std::string>> places;
        for (int i = 0; i < 8; ++i)
            places.emplace_back(trf("USB drive {0}", {std::to_string(i + 1)}),
                                "/mnt/usb" + std::to_string(i));
        places.emplace_back(tr("Extended storage"), "/mnt/ext0");
        places.emplace_back(trf("Extended storage {0}", {"2"}), "/mnt/ext1");
        places.emplace_back(tr("The console's storage"), "/data");
        if (!sys::on_console())
            places.emplace_back(tr("This folder (PC preview)"), ".");
        settings_.set_browse_places(std::move(places));
    }

    void language_changed(app::Feedback &feedback)
    {
        set_browse_places();
        save_prefs();
        use_language();
        settings_.set_tabs(every_tab());
        settings_.set_labels(every_label());
        rebuild_tabs(active_key());
        restyle();
        rebuild();
        if (settings_.is_open())
            settings_.rebuild_nav(look_, prefs_);
        if (setup_.is_open())
            setup_.refresh(look_, prefs_);
        feedback.play(audio::Cue::select);
    }

    void update_setup(const InputFrame &input, app::Feedback &feedback)
    {
        switch (setup_.handle(input, feedback, &look_, &prefs_))
        {
        case orion::SetupPanel::Change::language:
            language_changed(feedback);
            break;
        case orion::SetupPanel::Change::look:
            restyle();
            orion::save_look(context_.library.state_dir, look_);
            break;
        case orion::SetupPanel::Change::prefs:
            tabs_changed();
            break;
        case orion::SetupPanel::Change::art_folder:
            art_folder_changed();
            break;
        case orion::SetupPanel::Change::scan_emulators:
            scan_emulators(feedback);
            break;
        case orion::SetupPanel::Change::finished:
            tabs_changed();
            break;
        case orion::SetupPanel::Change::new_tab:
            new_tab_parent_.clear();
            new_tab_ask_ = false; // the setup's tabs step places tabs itself
            start_typing(Typing::new_tab, "");
            break;
        case orion::SetupPanel::Change::new_label:
            start_typing(Typing::new_label, "");
            break;
        case orion::SetupPanel::Change::choose_background:
            pick_background(feedback);
            break;
        case orion::SetupPanel::Change::clear_background:
            clear_background();
            break;
        case orion::SetupPanel::Change::none:
            break;
        }
    }

    // The autostart payload, where the jailbreak's autoloader finds it.
    std::string autostart_payload() const
    {
        const std::string &self = context_.library.self_path;
        return (self.empty() ? "/data/homebrew/" + own_title_id() : self) +
               "/assets/payloads/orion-autostart.elf";
    }

    struct EmulatorReleaseCheck
    {
        std::atomic<bool> done{false};
        std::string message;
        std::string title_id;
        std::string runtime;
        orion::Release release;
        bool success = false;
    };

    void check_emulator_release(app::Feedback &feedback, const std::string &key = {})
    {
        if (emulator_release_check_)
            return;
        const auto *app = context_.library.emulator.app(key.empty() ? settings_.emulator_page() : key);
        if (app == nullptr)
            return;
        const bool bundled = app->title_id == "PPSA99062";
        const std::string runtime(orion::bundled_update_runtime(app->key));
        const bool overlay = bundled && !runtime.empty();
        if (!overlay && (app->key != "ps5sx2" && app->key != "swanstationps5"))
            return;
        if (overlay && context_.version.empty())
        {
            show_note(false, "Limitless could not determine its installed version.");
            return;
        }
        const std::string endpoint = overlay
            ? std::string(orion::kReleasesApi) + "tags/" + context_.version
            : app->key == "ps5sx2" ? "https://api.github.com/repos/Swordpdf/PS5SX2/releases/latest"
                                  : "https://api.github.com/repos/darkxex/SwanStationPS5/releases/latest";
        auto result = std::make_shared<EmulatorReleaseCheck>();
        if (overlay && sys::on_console() && own_title_id() == "PPSA99062" &&
            context_.library.self_path == "/data/homebrew/PPSA99062" &&
            context_.library.state_dir == "/data/orion")
        {
            result->title_id = "PPSA99062";
            result->runtime = runtime;
        }
        const std::string expected_id = app->key == "ps5sx2" ? "PPSA99203" : "PPSA98510";
        if (sys::on_console() && app->title_id == expected_id &&
            app->root == "/data/homebrew/" + expected_id &&
            context_.library.state_dir == "/data/orion")
            result->title_id = expected_id;
        emulator_release_check_ = result;
        show_note(true, "Checking " + app->name + " releases…");
        feedback.play(audio::Cue::select);
        std::thread([result, endpoint, name = app->name]
        {
            std::string body, error;
            json::Value data;
            if (sys::http_get(endpoint, 1u << 20, &body, &error) && json::parse(body, &data))
            {
                const auto tag = data["tag_name"].string_or("");
                if (!tag.empty() && tag.size() <= 80 &&
                    tag.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
                                          "0123456789.-_") == std::string::npos)
                {
                    result->success = true;
                    result->message = name + " latest release: " + tag;
                    result->release.version = tag;
                    for (const auto &asset : data["assets"].elements())
                    {
                        const auto filename = asset["name"].string_or("");
                        const auto url = asset["browser_download_url"].string_or("");
                        if (!url.starts_with("https://github.com/"))
                            continue;
                        const std::string ps5sx2_folder = "PS5SX2-" + tag;
                        if (result->title_id == "PPSA99203" &&
                            filename == ps5sx2_folder + ".zip" &&
                            url == "https://github.com/Swordpdf/PS5SX2/releases/download/" +
                                       tag + "/" + filename)
                        {
                            const auto digest = asset["digest"].string_or("");
                            if (digest.starts_with("sha256:") && digest.size() == 71 &&
                                digest.substr(7).find_first_not_of("0123456789abcdef") == std::string::npos)
                            {
                                result->release.zip = url;
                                result->release.asset_sha256 = digest.substr(7);
                                result->release.archive_wrapper = ps5sx2_folder;
                            }
                        }
                        else if (filename == "SHA256SUMS")
                            result->release.sums = url;
                        else if (filename == (result->runtime.empty() ? result->title_id + ".zip"
                                                          : "limitless-" + result->runtime + "-runtime.zip"))
                        {
                            result->release.zip = url;
                            result->release.asset_sha256.clear();
                            result->release.archive_wrapper.clear();
                        }
                    }
                    if (!result->title_id.empty() && (result->release.zip.empty() ||
                        (result->release.sums.empty() && result->release.asset_sha256.empty())))
                        result->message += result->runtime == "ps5sx2"
                            ? " (no PS5SX2 runtime package for this Limitless version)"
                            : " (no title ZIP with published checksums)";
                }
            }
            if (!result->success)
                result->message = "Could not check releases for " + name + ".";
            result->done.store(true);
        }).detach();
    }

    void follow_emulator_release(app::Feedback &feedback)
    {
        if (emulator_release_check_ && emulator_release_check_->done.load())
        {
            const auto result = std::exchange(emulator_release_check_, {});
            show_note(result->success, result->message);
            if (!result->title_id.empty() && !result->release.zip.empty() &&
                (!result->release.sums.empty() || !result->release.asset_sha256.empty()) &&
                !emulator_update_ready_ && !emulator_update_dialog_)
            {
                const auto directory = result->runtime.empty()
                    ? "/data/orion/update/emulators/" + result->title_id
                    : "/data/orion/update/runtimes/" + result->runtime;
                if (emulator_installer_.start(result->release, result->title_id, directory))
                {
                    emulator_update_title_ = result->title_id;
                    emulator_update_runtime_ = result->runtime;
                    emulator_update_directory_ = directory;
                    show_note(true, "Downloading the verified emulator update…");
                }
            }
        }
        if (emulator_installer_.take_finished())
        {
            emulator_update_ready_ = emulator_installer_.state() == orion::UpdateInstaller::State::ready;
            if (!emulator_update_ready_)
                show_note(false, emulator_installer_.error());
            else if (!emulator_update_runtime_.empty())
            {
                const auto stage = emulator_update_directory_ + "/stage";
                const auto binary = emulator_update_runtime_ + ".bin\n";
                std::string param;
                json::Value metadata;
                const bool compatible =
                    !context_.version.empty() &&
                    save::read_file(stage + "/sce_sys/param.json", &param, 64u << 10) &&
                    json::parse(param, &metadata) &&
                    metadata["contentVersion"].string_or("") == context_.version;
                std::string entries;
                emulator_update_ready_ = compatible &&
                    save::read_file(stage + "/files.txt", &entries, 1024) &&
                    (entries == "sce_sys/param.json\n" + binary ||
                     entries == binary + "sce_sys/param.json\n") &&
                    save::write_atomic(stage + "/files.txt", binary).empty();
                if (!emulator_update_ready_)
                    show_note(false, compatible ? "The runtime package has an unexpected file list."
                                                : "The runtime package targets a different Limitless version.");
            }
        }
        if (emulator_update_ready_ && !dialog_.is_open() && typing_ == Typing::none)
        {
            emulator_update_ready_ = false;
            emulator_update_dialog_ = true;
            ui::DialogContent content;
            content.title = "Install emulator update";
            content.body = emulator_update_title_ + " " + emulator_installer_.release().version +
                           " is verified and ready. Limitless will reopen after installation.";
            content.buttons = {{"Cancel"}, {"Install", ui::ButtonKind::primary}};
            dialog_.open(std::move(content), feedback);
        }
    }

    std::shared_ptr<EmulatorReleaseCheck> emulator_release_check_;
    orion::UpdateInstaller emulator_installer_{
        [](const std::string &url, std::size_t limit, std::string *body, std::string *error)
        { return sys::http_get(url, limit, body, error); },
        [](const std::string &url, const std::string &path, std::size_t limit, std::string *error)
        { return sys::http_download(url, path, limit, error); }};
    std::string emulator_update_title_, emulator_update_runtime_, emulator_update_directory_;
    bool emulator_update_ready_ = false;
    bool emulator_update_dialog_ = false;

    void update_settings(const InputFrame &input, app::Feedback &feedback)
    {
        switch (settings_.handle(input, feedback, &look_, &prefs_))
        {
        case orion::SettingsPanel::Change::language:
            language_changed(feedback);
            break;
        case orion::SettingsPanel::Change::look:
            restyle();
            orion::save_look(context_.library.state_dir, look_);
            break;
        case orion::SettingsPanel::Change::prefs:
            if (prefs_.reopen_after_rest && !std::exchange(watcher_sent_, true))
                start_resume_watcher();
            watcher_sent_ = prefs_.reopen_after_rest;
            tabs_changed();
            break;
        case orion::SettingsPanel::Change::new_tab:
            // Named first, then asked where it goes (ask_tab_place).
            new_tab_parent_.clear();
            new_tab_ask_ = true;
            start_typing(Typing::new_tab, "");
            feedback.play(audio::Cue::modal_open);
            break;
        case orion::SettingsPanel::Change::new_sub_tab:
            new_tab_parent_ = settings_.tab_id();
            new_tab_ask_ = false;
            start_typing(Typing::new_tab, "");
            feedback.play(audio::Cue::modal_open);
            break;
        case orion::SettingsPanel::Change::new_label:
            start_typing(Typing::new_label, "");
            feedback.play(audio::Cue::modal_open);
            break;
        case orion::SettingsPanel::Change::console_share:
            console_share_changed(settings_.console_share().on, feedback);
            break;
        case orion::SettingsPanel::Change::type_console_user:
            start_typing(Typing::console_user,
                         orion::read_console_share(context_.library.state_dir).user);
            feedback.play(audio::Cue::modal_open);
            break;
        case orion::SettingsPanel::Change::type_console_password:
            start_typing(Typing::console_password, "");
            feedback.play(audio::Cue::modal_open);
            break;
        case orion::SettingsPanel::Change::add_share:
            pending_share_ = orion::Share();
            start_typing(Typing::share_address, "");
            feedback.play(audio::Cue::modal_open);
            break;
        case orion::SettingsPanel::Change::find_shares:
        {
            const std::string own = orion::local_address();
            if (own.empty())
            {
                show_note(false, tr("The console is not on a network"));
                feedback.play(audio::Cue::error);
                break;
            }
            finder_.find(own, context_.library.state_dir);
            waiting_menu(tr("Looking for drives on your network…"), feedback);
            break;
        }
        case orion::SettingsPanel::Change::install_game:
            browse_share(settings_.share_id(), feedback);
            break;
        case orion::SettingsPanel::Change::file_manager:
            open_local_files(feedback);
            break;
        case orion::SettingsPanel::Change::install_internal_pkg:
            open_local_files(feedback, true, PackageSource::internal);
            break;
        case orion::SettingsPanel::Change::install_usb_pkg:
            open_local_files(feedback, true, PackageSource::usb);
            break;
        case orion::SettingsPanel::Change::chiral_ftp:
            launch_settings_utility(0, feedback);
            break;
        case orion::SettingsPanel::Change::art_swap:
            launch_settings_utility(1, feedback);
            break;
        case orion::SettingsPanel::Change::garlic_saves:
            launch_settings_utility(2, feedback);
            break;
        case orion::SettingsPanel::Change::torrent_dl:
            launch_settings_utility(3, feedback);
            break;
        case orion::SettingsPanel::Change::stop_install:
            game_install_.cancel();
            settings_.set_installing("");
            settings_.refresh(look_, prefs_);
            feedback.play(audio::Cue::select);
            break;
        case orion::SettingsPanel::Change::scan_shares:
            scan_shares(feedback, true);
            break;
        case orion::SettingsPanel::Change::remove_share:
        {
            const std::string &state = context_.library.state_dir;
            const std::string id = settings_.share_id();
            std::vector<orion::Share> shares = orion::load_shares(state);
            for (const orion::Share &share : shares)
            {
                if (share.id == id)
                    orion::log_share(state, "removed " + orion::share_address(share) +
                                                " (Settings, Network drives)");
            }
            std::erase_if(shares, [&](const orion::Share &s) { return s.id == id; });
            orion::save_shares(state, shares);
            orion::write_service_key(state, orion::share_password_key(id), "");
            refresh_shares();
            context_.rescan_requested = true; // its games leave the library
            show_note(true, tr("Network drive removed"));
            feedback.play(audio::Cue::saved);
            break;
        }
        case orion::SettingsPanel::Change::rename_label:
        {
            menu_label_ = settings_.label_id();
            const orion::Label *label = prefs_.label(menu_label_);
            start_typing(Typing::rename_label, label != nullptr ? label->text : std::string());
            feedback.play(audio::Cue::modal_open);
            break;
        }
        case orion::SettingsPanel::Change::save_theme:
            start_typing(Typing::theme_name, "");
            feedback.play(audio::Cue::modal_open);
            break;
        case orion::SettingsPanel::Change::rename_tab:
        {
            menu_tab_ = settings_.tab_id();
            const orion::CustomTab *tab = prefs_.tab(menu_tab_);
            start_typing(Typing::rename_tab,
                         tab != nullptr ? tab->name : prefs_.tab_name(menu_tab_));
            feedback.play(audio::Cue::modal_open);
            break;
        }
        case orion::SettingsPanel::Change::art_folder:
            art_folder_changed();
            break;
        case orion::SettingsPanel::Change::type_romm_url:
            start_typing(Typing::romm_url,
                         orion::read_service_key(context_.library.state_dir, orion::kRommUrl));
            feedback.play(audio::Cue::modal_open);
            break;
        case orion::SettingsPanel::Change::type_romm_code:
            start_typing(Typing::romm_code, "");
            feedback.play(audio::Cue::modal_open);
            break;
        case orion::SettingsPanel::Change::romm_sync:
            sync_romm(feedback, true);
            break;
        case orion::SettingsPanel::Change::romm_browse:
            open_romm_browser(feedback);
            break;
        case orion::SettingsPanel::Change::choose_background_video:
            settings_.close(feedback);
            pick_background(feedback, true);
            background_from_settings_ = true;
            break;
        case orion::SettingsPanel::Change::choose_background:
            settings_.close(feedback);
            pick_background(feedback);
            background_from_settings_ = true;
            break;
        case orion::SettingsPanel::Change::clear_background:
            clear_background();
            feedback.play(audio::Cue::saved);
            break;
        case orion::SettingsPanel::Change::restore_look:
            restyle();
            orion::save_look(context_.library.state_dir, look_);
            save_prefs();
            clear_background();
            feedback.play(audio::Cue::saved);
            break;
        case orion::SettingsPanel::Change::type_grid_key:
            start_typing(Typing::grid_key, grid_key());
            feedback.play(audio::Cue::modal_open);
            break;
        case orion::SettingsPanel::Change::type_art_folder:
            start_typing(Typing::art_folder, orion::art_folder(prefs_, context_.library.state_dir));
            feedback.play(audio::Cue::modal_open);
            break;
        case orion::SettingsPanel::Change::move_rom_folder:
        {
            const auto *folder = settings_.selected_rom_folder(prefs_);
            if (folder == nullptr)
                break;
            std::string path = folder->path;
            while (path.size() > 1 && path.back() == '/')
                path.pop_back();
            const bool contains_emulator =
                std::any_of(context_.library.emulator.apps.begin(),
                            context_.library.emulator.apps.end(), [&](const auto &app)
                            { return app.root == path || app.root.starts_with(path + "/"); });
            if (contains_emulator || !local_mutable(path))
            {
                show_note(false, "This folder contains application or system files.");
                feedback.play(audio::Cue::error);
                break;
            }
            settings_.close(feedback);
            local_clipboard_ = std::move(path);
            local_cut_ = true;
            open_local_files(feedback);
            const auto root = local_root(local_clipboard_);
            if (root.empty() || root == local_clipboard_ ||
                !orion::local_path(root, local_clipboard_))
            {
                local_clipboard_.clear();
                show_local_files(feedback);
                show_note(false, "The source game folder is unavailable.");
                feedback.play(audio::Cue::error);
                break;
            }
            show_note(true, "Open the destination and select Move here.");
            break;
        }
        case orion::SettingsPanel::Change::add_rom_folder:
            folder_emulator_ = settings_.emulator_page();
            start_typing(Typing::rom_folder, folder_emulator_ == "porpoise" ? "/mnt/usb0/games"
                                             : folder_emulator_ == "ps5sx2" ? "/mnt/usb0/PS2"
                                             : folder_emulator_ == "ecam"   ? "/mnt/usb0/switch"
                                             : folder_emulator_ == "eden"   ? "/mnt/usb0/switch"
                                             : folder_emulator_ == "psswanstation" ? "/mnt/usb0/psx"
                                             : folder_emulator_ == "ps5x360" ? "/mnt/usb0/xbox360"
                                             : folder_emulator_ == "vita3k" ? "/mnt/usb0/Vita3K"
                                                                             : "/mnt/usb0/roms");
            feedback.play(audio::Cue::modal_open);
            break;
        case orion::SettingsPanel::Change::add_folder:
            add_rom_folder(settings_.browse_result(), settings_.emulator_page(), feedback);
            break;
        case orion::SettingsPanel::Change::folders:
            save_prefs();
            scan_emulators(feedback);
            break;
        case orion::SettingsPanel::Change::swanstation_settings:
        {
            const auto *app = context_.library.emulator.app("swanstationps5");
            const std::string data = app && app->root != "/app0/swanstation"
                                         ? app->root : "/data/SwanStationPS5";
            auto user = orion::GameProfile::swanstation_user(data);
            if (user.empty())
                user = orion::GameProfile::swanstation_user("/data/SwanStationPS5");
            if (user.empty() || !game_profile_.open_swanstation(user, "", ""))
            {
                show_note(false, "Open SwanStationPS5 once to initialize its settings profile.");
                feedback.play(audio::Cue::error);
                break;
            }
            settings_.close(feedback);
            game_profile_id_ = "swanstation-defaults";
            game_profile_serial_.clear();
            game_profile_crc_.clear();
            game_profile_emulator_version_.clear();
            game_profile_category_ = 0;
            game_profile_row_ = 0;
            game_profile_edit_ = true;
            game_profile_confirm_ = false;
            game_profile_age_ = 0.0f;
            game_profile_message_.clear();
            feedback.play(audio::Cue::modal_open);
            break;
        }
        case orion::SettingsPanel::Change::check_emulator_update:
            check_emulator_release(feedback);
            break;
        case orion::SettingsPanel::Change::scan_emulators:
            // The scan reads the prefs from disk (Every version of a game).
            save_prefs();
            scan_emulators(feedback);
            break;
        case orion::SettingsPanel::Change::sound:
            // The app applies the volumes and saves them (Context::settings).
            context_.settings_changed = true;
            settings_.refresh(look_, prefs_);
            break;
        case orion::SettingsPanel::Change::skip_song:
            context_.skip_song = true;
            feedback.play(audio::Cue::select);
            break;
        case orion::SettingsPanel::Change::install_update:
            settings_.close(feedback);
            install_update(feedback);
            break;
        case orion::SettingsPanel::Change::whats_new:
        {
            const orion::WhatsNewNotes notes = whats_new_notes();
            if (notes.items.empty())
            {
                show_note(false, tr("This version has no notes"));
                feedback.play(audio::Cue::error);
                break;
            }
            settings_.close(feedback);
            whats_new_.open(notes, feedback);
            break;
        }
        case orion::SettingsPanel::Change::check_updates:
            check_for_updates(true);
            feedback.play(audio::Cue::select);
            break;
        case orion::SettingsPanel::Change::run_setup:
            settings_.close(feedback);
            setup_.open(look_, prefs_, feedback);
            break;
        case orion::SettingsPanel::Change::copy_backdrops:
        {
            // Every copy goes, and every title without a picture is asked about again.
            const int gone = orion::remove_files(backdrop_folder(), ".png") +
                             orion::remove_files(backdrop_folder(), ".none");
            request_backdrops();
            settings_.set_storage(context_.library.self_path, 0);
            settings_.refresh(look_, prefs_);
            show_note(true, trf("Copying the game backgrounds again ({0} cleared)",
                                {std::to_string(gone)}));
            feedback.play(audio::Cue::select);
            break;
        }
        case orion::SettingsPanel::Change::fetch_art:
            start_art(true);
            feedback.play(art_.running() ? audio::Cue::select : audio::Cue::error);
            break;
        case orion::SettingsPanel::Change::none:
            break;
        }
    }

    // ---- the keyboard ----

    void start_typing(Typing typing, std::string text)
    {
        typing_ = typing;
        if (typing == Typing::search)
            query_ = std::move(text);
        else
            name_ = std::move(text);
        keys_.style.max_length = static_cast<int>(limit_of(typing));
        keys_.set_length(static_cast<int>(buffer().size()));
    }

    static std::size_t limit_of(Typing typing)
    {
        return typing == Typing::search || typing == Typing::payload_catalog_search ? kMaxQuery
               : typing == Typing::art_folder || typing == Typing::rom_folder ||
                       typing == Typing::grid_key || typing == Typing::romm_url ||
                       typing == Typing::romm_code || typing == Typing::share_address ||
                       typing == Typing::share_user || typing == Typing::share_password ||
                       typing == Typing::console_user || typing == Typing::console_password ||
                       typing == Typing::local_name || typing == Typing::payload_catalog_url
                   ? kMaxPath
               : typing == Typing::rename_title || typing == Typing::art_name ? orion::kMaxTitleName
                                                                              : kMaxName;
    }

    std::string &buffer()
    {
        return typing_ == Typing::search ? query_ : name_;
    }

    void type(std::string_view utf8)
    {
        const std::size_t limit = limit_of(typing_);
        if (buffer().size() + utf8.size() > limit)
            return;
        buffer() += utf8;
        if (typing_ == Typing::search)
            rebuild();
    }

    void erase()
    {
        // Drop one whole UTF-8 character: continuation bytes, then its lead.
        std::string &text = buffer();
        while (!text.empty() && (static_cast<unsigned char>(text.back()) & 0xc0) == 0x80)
            text.pop_back();
        if (!text.empty())
            text.pop_back();
        if (typing_ == Typing::search)
            rebuild();
    }

    void update_typing(const InputFrame &input, app::Feedback &feedback)
    {
        keys_.set_length(static_cast<int>(buffer().size()));
        const ui::Event event = keys_.handle(input, feedback);
        if (event != ui::Event::activated && event != ui::Event::cancelled)
            return;
        const Typing typing = typing_;
        typing_ = Typing::none;
        feedback.play(audio::Cue::modal_close);
        if (typing == Typing::local_name)
        {
            if (event == ui::Event::activated)
                save_local_name(feedback);
            else
                show_local_files(feedback);
            return;
        }
        // Back keeps a search but abandons a name.
        if (event == ui::Event::cancelled || typing == Typing::search)
        {
            // Switched on, then no password given: the switch goes back off.
            if (std::exchange(console_share_waiting_, false))
                show_console_share();
            return;
        }

        if (typing == Typing::theme_name)
        {
            save_theme(feedback);
            return;
        }
        if (typing == Typing::rename_title)
        {
            rename_title(feedback);
            return;
        }
        if (typing == Typing::art_name)
        {
            find_other_art(feedback, name_);
            return;
        }
        if (typing == Typing::payload_catalog_search)
        {
            payload_catalog_query_ = name_;
            payload_catalog_row_ = 0;
            feedback.play(audio::Cue::tab);
            return;
        }
        if (typing == Typing::payload_catalog_url)
        {
            const auto path = context_.library.state_dir + "/payload-catalog-source.txt";
            if (payload_catalog_refresh_ || context_.library.state_dir.empty() ||
                (!name_.empty() && !valid_payload_catalog_url(name_)) ||
                !save::write_atomic(path, name_).empty())
            {
                show_note(false, "Could not change the catalog. Use an HTTPS URL or leave it empty.");
                feedback.play(audio::Cue::error);
                return;
            }
            std::remove((context_.library.state_dir + "/payload-catalog-custom.json").c_str());
            refresh_payload_catalog(feedback);
            return;
        }
        if (typing == Typing::romm_url)
        {
            set_romm_address(name_, feedback);
            return;
        }
        if (typing == Typing::romm_code)
        {
            pair_romm(name_, feedback);
            return;
        }
        if (typing == Typing::romm_search)
        {
            romm_browser_.set_query(name_);
            return;
        }
        if (typing == Typing::grid_key)
        {
            const std::string failed =
                orion::write_service_key(context_.library.state_dir, orion::kSteamGridDb, name_);
            grid_key_ = orion::read_service_key(context_.library.state_dir, orion::kSteamGridDb);
            const bool given = !grid_key_.empty();
            settings_.set_grid_key(given);
            settings_.refresh(look_, prefs_);
            if (!failed.empty())
                show_note(false, trf("Could not save the key: {0}", {failed}));
            else
                show_note(true,
                          given ? tr("SteamGridDB key saved") : tr("SteamGridDB key removed"));
            feedback.play(failed.empty() ? audio::Cue::saved : audio::Cue::error);
            return;
        }
        if (typing == Typing::rom_folder)
        {
            add_rom_folder(name_, folder_emulator_, feedback);
            return;
        }
        if (typing == Typing::art_folder)
        {
            if (!orion::valid_art_dir(name_))
            {
                show_note(
                    false,
                    tr("A box art folder goes under /data or /mnt, like /mnt/usb0/Limitless/art"));
                feedback.play(audio::Cue::error);
                settings_.refresh(look_, prefs_); // the row goes back to where it was
                return;
            }
            prefs_.art_dir = name_;
            art_folder_changed();
            feedback.play(audio::Cue::saved);
            return;
        }
        if (typing == Typing::share_address)
        {
            if (!orion::parse_share_address(name_, &pending_share_))
            {
                show_note(false, tr("That is not a share's address: \\\\server\\share"));
                feedback.play(audio::Cue::error);
                return;
            }
            start_typing(Typing::share_user, "");
            return;
        }
        if (typing == Typing::share_user)
        {
            orion::set_share_user(&pending_share_, name_);
            start_typing(Typing::share_password, "");
            return;
        }
        if (typing == Typing::share_password)
        {
            // Tried first (follow_share_check keeps it once it opens).
            pending_password_ = name_;
            name_.clear();
            // A drive found on the network: its shared folders are asked
            // for, to choose from.
            if (finding_shares_)
            {
                const sys::SmbLogin ask =
                    orion::share_login_with(pending_share_, pending_password_);
                finder_.list(ask);
                waiting_menu(trf("Asking {0} for its shared folders…", {pending_share_.server}),
                             feedback);
                return;
            }
            const sys::SmbLogin login = orion::share_login_with(pending_share_, pending_password_);
            share_check_.start(login, pending_share_.folder);
            show_note(true, trf("Checking {0}…", {orion::share_address(pending_share_)}));
            return;
        }
        if (typing == Typing::console_user || typing == Typing::console_password)
        {
            orion::ConsoleShare share = orion::read_console_share(context_.library.state_dir);
            if (typing == Typing::console_user)
                share.user = name_.empty() ? std::string("ps5") : name_;
            else
                share.password = name_;
            name_.clear();
            // Switched on before there was a password: on now that there is.
            if (typing == Typing::console_password && std::exchange(console_share_waiting_, false))
                share.on = !share.password.empty();
            save_console_share(share, feedback);
            return;
        }
        if (typing == Typing::new_label || typing == Typing::new_label_for_title)
        {
            // A light colour of the palette, a different one each time, with
            // dark text: readable on any cover.
            const std::span<const orion::Swatch> colours = orion::label_colours();
            const std::size_t light = std::min<std::size_t>(10, colours.size());
            const std::string id =
                prefs_.add_label(name_, colours[prefs_.labels.size() % light].first, 0x08101c).id;
            if (typing == Typing::new_label_for_title)
            {
                for (const std::string &title : menu_targets())
                    prefs_.set_title_label(title, id);
                if (selecting_)
                    finish_selection(tr("Label changed"));
            }
            tabs_changed();
            feedback.play(audio::Cue::saved);
            return;
        }
        if (typing == Typing::rename_label)
        {
            orion::Label label;
            if (const orion::Label *own = prefs_.label(menu_label_))
                label = *own;
            else
                label.id = menu_label_;
            label.text = name_; // a built-in label's: empty gives ORION's back
            prefs_.set_label(label);
            tabs_changed();
            feedback.play(audio::Cue::saved);
            return;
        }
        if (typing == Typing::rename_tab)
        {
            if (prefs_.tab(menu_tab_) != nullptr)
                prefs_.rename_tab(menu_tab_, name_);
            else
                prefs_.set_tab_name(menu_tab_, name_); // a built-in tab; empty: its own name
            settings_.set_tabs(every_tab());
            settings_.set_labels(every_label());
        }
        else
        {
            const std::string id = prefs_.add_tab(name_).id;
            if (typing == Typing::new_tab_for_title && selecting_ && !selected_.empty())
            {
                for (const std::string &title : selected_)
                    prefs_.place(title, id);
                selecting_ = false;
                selected_.clear();
            }
            else if (typing == Typing::new_tab_for_title)
                prefs_.place(menu_title_, id);
            else if (typing == Typing::new_tab && !new_tab_parent_.empty())
                prefs_.set_tab_parent("tab:" + id, std::exchange(new_tab_parent_, {}));
            else if (typing == Typing::new_tab && std::exchange(new_tab_ask_, false))
            {
                tabs_changed();
                ask_tab_place("tab:" + id, feedback);
                return;
            }
        }
        tabs_changed();
        feedback.play(audio::Cue::saved);
    }

    // A new tab, named: on the tab bar (Circle leaves it there), or inside
    // one of the tabs that can hold others.
    void ask_tab_place(const std::string &key, app::Feedback &feedback, bool turning = false)
    {
        if (!turning)
            menu_page_ = 0;
        new_tab_key_ = key;
        place_keys_.clear();
        std::vector<ui::MenuItem> items;
        const orion::CustomTab *tab = prefs_.tab(key.substr(4));
        ui::MenuItem heading =
            menu_item(trf("Where does {0} go?", {tab != nullptr ? tab->name : key}));
        heading.disabled = true;
        items.push_back(heading);
        ui::MenuItem bar = menu_item(tr("On the tab bar"));
        bar.tag = kItemTabPlace;
        items.push_back(bar);
        std::vector<std::string> names;
        for (std::size_t i = 0; i < tab_keys_.size(); ++i)
        {
            const std::string &place = tab_keys_[i];
            if (place == key || !orion::LibraryPrefs::can_hold_tabs(place) ||
                !prefs_.tab_parent(place).empty())
                continue;
            place_keys_.push_back(place);
            names.push_back(tabs_.tab(static_cast<int>(i)).label);
        }
        const int total = static_cast<int>(place_keys_.size());
        const auto [begin, end] = page_begin(items, PagedMenu::place, total);
        for (int i = begin; i < end; ++i)
        {
            ui::MenuItem item = menu_item(trf("Inside {0}", {names[static_cast<std::size_t>(i)]}));
            item.tag = kItemTabPlace + 1 + i;
            items.push_back(item);
        }
        page_end(items, end, total);
        menu_.set_items(std::move(items));
        menu_.open(drive_menu_anchor(), feedback);
        menu_.set_focus(turning ? page_focus_ : 1);
        if (!turning)
            feedback.play(audio::Cue::saved);
    }

    // The name typed for the title whose menu was open: the player's name for
    // it from now on, or with nothing typed, its own name back. The app
    // renames it (Context::new_names) and the screen rebuilds.
    void rename_title(app::Feedback &feedback)
    {
        const Title *title = find_title(menu_title_);
        if (title == nullptr)
            return;
        std::string name = name_;
        while (!name.empty() && name.back() == ' ')
            name.pop_back();
        while (!name.empty() && name.front() == ' ')
            name.erase(0, 1);
        const std::string own = title->own_name.empty() ? title->name : title->own_name;
        if (name == own)
            name.clear();
        prefs_.set_title_name(title->id, name);
        save_prefs();
        context_.new_names.emplace_back(title->id, name);
        show_note(true, name.empty() ? trf("{0} has its own name again: {1}", {title->id, own})
                                     : trf("Renamed to {0}", {name}));
        feedback.play(audio::Cue::saved);
    }

    // ---- menus ----

    // ---- the player's own picture for a title ----

    // ---- Find other art: SteamGridDB's covers, looked through on the tile ----

    bool previewing() const
    {
        return !preview_id_.empty() && !preview_files_.empty();
    }

    // query: the name to look for; empty, the title's own.
    void find_other_art(app::Feedback &feedback, const std::string &query = {})
    {
        const Title *title = find_title(menu_title_);
        std::string why;
        if (title == nullptr)
            return;
        if (!sys::on_console())
            why = tr("Pictures are downloaded on the console");
        else if (grid_key().empty())
            why = tr("Add your SteamGridDB key first: Settings, Box art");
        else if (!preview_id_.empty())
            why = tr("Still looking: try again in a moment");
        if (!why.empty())
        {
            show_note(false, why);
            feedback.play(audio::Cue::error);
            return;
        }
        preview_id_ = title->id;
        preview_name_ = title->name;
        preview_query_ = !orion::grid_query(query).empty() ? query
                         : title->own_name.empty()         ? title->name
                                                           : title->own_name;
        preview_was_ = title->icon;
        preview_files_.clear();
        preview_index_ = 0;
        // A search put back with Circle may still be ending its download:
        // this one starts as soon as it has (poll_preview).
        preview_asked_ =
            picker_.search(grid_key_, preview_query_, context_.library.state_dir + "/art/picks",
                           title->id, prefs_.square_covers);
        show_note(true, trf("Looking on SteamGridDB for {0}…", {preview_query_}));
        feedback.play(audio::Cue::select);
    }

    // The notes ORION ships for its version (assets/whats-new.txt).
    static orion::WhatsNewNotes whats_new_notes()
    {
        std::string text;
        orion::WhatsNewNotes notes;
        // The PC preview has no /app0: it runs in the repository.
        if (save::read_file("/app0/assets/whats-new.txt", &text, 256u << 10) ||
            save::read_file("assets/whats-new.txt", &text, 256u << 10))
            orion::parse_whats_new(text, &notes);
        return notes;
    }

    // ---- RomM (orion/romm.hpp) ----

    std::string romm_base() const
    {
        return orion::romm_base(
            orion::read_service_key(context_.library.state_dir, orion::kRommUrl));
    }

    std::string romm_token() const
    {
        return orion::read_service_key(context_.library.state_dir, orion::kRommToken);
    }

    static bool file_exists(const std::string &path)
    {
        struct stat info = {};
        return !path.empty() && ::stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode);
    }

    void show_romm_state()
    {
        settings_.set_romm(romm_base(), !romm_token().empty(), romm_status_);
        if (settings_.is_open())
            settings_.refresh(look_, prefs_);
    }

    void set_romm_address(const std::string &typed, app::Feedback &feedback)
    {
        const std::string base = orion::romm_base(typed);
        if (!typed.empty() && base.empty())
        {
            show_note(false, trf("{0} is not an address RomM can be reached at", {typed}));
            feedback.play(audio::Cue::error);
            return;
        }
        const std::string &state = context_.library.state_dir;
        // Another server: the old one's token means nothing there.
        if (base != romm_base())
            orion::write_service_key(state, orion::kRommToken, "");
        const std::string failed = orion::write_service_key(state, orion::kRommUrl, base);
        show_romm_state();
        show_note(failed.empty(), !failed.empty() ? trf("Could not save it: {0}", {failed})
                                  : base.empty()
                                      ? tr("RomM server removed")
                                      : trf("RomM server: {0}. Now pair with it", {base}));
        feedback.play(failed.empty() ? audio::Cue::saved : audio::Cue::error);
    }

    // The code exchanged for a token beside the screen; follow_romm takes the answer.
    void pair_romm(const std::string &code, app::Feedback &feedback)
    {
        const std::string base = romm_base();
        if (base.empty() || !sys::on_console() || romm_pairing_ != nullptr)
        {
            show_note(false, base.empty()         ? tr("Set the RomM server first")
                             : !sys::on_console() ? tr("Pairing is done on the console")
                                                  : tr("Still pairing: a moment"));
            feedback.play(audio::Cue::error);
            return;
        }
        auto pairing = std::make_shared<RommPairing>();
        romm_pairing_ = pairing;
        std::thread(
            [pairing, base, code]()
            {
                std::string token;
                std::string error = orion::romm_pair(
                    [](const std::string &url, const std::vector<std::string> &headers,
                       const std::string &body, std::size_t limit, std::string *answer,
                       std::string *why)
                    { return sys::http_post(url, headers, body, limit, answer, why); },
                    base, code, &token);
                {
                    std::lock_guard<std::mutex> lock(pairing->mutex);
                    pairing->token = std::move(token);
                    pairing->error = std::move(error);
                }
                pairing->done = true;
            })
            .detach();
        show_note(true, tr("Pairing with RomM…"));
        feedback.play(audio::Cue::select);
    }

    void sync_romm(app::Feedback &feedback, bool asked)
    {
        const std::string base = romm_base();
        const std::string token = romm_token();
        if (!sys::on_console() || base.empty() || token.empty() || romm_sync_.running())
        {
            if (asked)
            {
                show_note(false, base.empty()           ? tr("Set the RomM server first")
                                 : token.empty()        ? tr("Pair with RomM first")
                                 : romm_sync_.running() ? tr("Already syncing RomM")
                                                        : tr("RomM is synced on the console"));
                feedback.play(audio::Cue::error);
            }
            return;
        }
        romm_sync_.start(base, token, context_.library.state_dir);
        romm_status_ = tr("Asking RomM for its games…");
        show_romm_state();
        if (asked)
        {
            show_note(true, tr("Syncing RomM games…"));
            feedback.play(audio::Cue::select);
        }
    }

    void download_romm_game(const Title &title, app::Feedback &feedback)
    {
        if (romm_download_.running())
        {
            show_note(false, trf("Still downloading {0}", {romm_downloading_name_}));
            feedback.play(audio::Cue::error);
            return;
        }
        pause_art_for_romm();
        if (!sys::on_console() ||
            !romm_download_.start(title.remote, orion::romm_headers(romm_token()), title.path))
        {
            show_note(false, trf("Could not download {0}", {title.name}));
            feedback.play(audio::Cue::error);
            return;
        }
        romm_downloading_id_ = title.id;
        romm_downloading_name_ = title.name;
        romm_launch_after_ = true;
        show_note(true, title.remote.rfind(orion::kShareScheme, 0) == 0
                            ? trf("Copying {0} from the network drive…", {title.name})
                            : trf("Downloading {0} from RomM…", {title.name}));
        feedback.play(audio::Cue::select);
    }

    // The RomM Games screen (orion/romm_browser.hpp), from what the last
    // sync listed and what the console has.
    void open_romm_browser(app::Feedback &feedback)
    {
        const std::string &state = context_.library.state_dir;
        std::string games;
        std::string saves;
        save::read_file(state + "/romm-games.tsv", &games, 32u << 20);
        save::read_file(state + "/romm-saves.tsv", &saves, 8u << 20);
        const library::OwnedGames owned(titles());
        settings_.close(feedback);
        romm_browser_.open(orion::romm_entries(orion::read_romm_catalogue(games),
                                               orion::read_romm_saves(saves),
                                               context_.library.emulator, owned, romm_base(),
                                               orion::romm_folder(state) + "/games"),
                           !saves.empty(), feedback);
    }

    void update_romm_browser(const InputFrame &input, app::Feedback &feedback)
    {
        switch (romm_browser_.handle(input, feedback))
        {
        case orion::RommBrowser::Choice::closed:
            romm_browser_.close(feedback);
            break;
        case orion::RommBrowser::Choice::download:
        {
            std::vector<orion::RommEntry> picked = romm_browser_.take_picked();
            show_note(true, i18n::plural(static_cast<long long>(picked.size()),
                                         "Downloading {0} game from RomM",
                                         "Downloading {0} games from RomM"));
            feedback.play(audio::Cue::select);
            for (orion::RommEntry &entry : picked)
            {
                if (find_title(library::rom_id(entry.path)) == nullptr)
                    romm_unlisted_.emplace_back(entry.path, entry.game.name);
                romm_queue_.push_back(std::move(entry));
            }
            break;
        }
        case orion::RommBrowser::Choice::search:
            start_typing(Typing::romm_search, romm_browser_.query());
            feedback.play(audio::Cue::modal_open);
            break;
        case orion::RommBrowser::Choice::none:
            break;
        }
    }

    // A game from RomM comes before box art: a box art run stops for it (a
    // few hundred covers would share the line with it) and starts again when
    // the downloads are done, from the games still without a picture.
    void pause_art_for_romm()
    {
        if (!art_.running())
            return;
        art_.stop();
        art_paused_for_romm_ = true;
        // The run starts again from the games still without a picture.
        art_asked_.clear();
        art_more_ = false;
    }

    // ---- saves between RomM and RetroArch (orion/romm_saves.hpp) ----

    // RetroArch's folder for a core's saves or states ("savefiles/mGBA"), or
    // empty when the core is not known.
    std::string retroarch_folder(const library::Player &player, const char *kind) const
    {
        if (player.app == nullptr)
            return {};
        for (const library::Core &core : context_.library.emulator.cores)
        {
            if (core.file == player.core && !core.name.empty())
                return player.app->root + "/" + kind + "/" + core.name;
        }
        return {};
    }

    // RomM's id for a game: a RomM game's own, else the one of the same file.
    long long romm_id_of(const Title &title)
    {
        if (const long long id = orion::romm_id_from_url(title.remote); id > 0)
            return id;
        if (romm_ids_.empty())
        {
            std::string text;
            save::read_file(context_.library.state_dir + "/romm-games.tsv", &text, 32u << 20);
            romm_ids_ = orion::romm_ids_by_file(orion::read_romm_catalogue(text));
        }
        std::string file = title.path.substr(title.path.rfind('/') + 1);
        for (char &c : file)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const auto found = romm_ids_.find(file);
        return found == romm_ids_.end() ? 0 : found->second;
    }

    // Before RetroArch starts a game: when RomM has a newer save of it than
    // the console (another device played on), that one is brought first and
    // the game starts after it; the save it replaces is kept beside it
    // (<save>.orion-backup). Once per game per run of ORION. True when a
    // download started (the launch comes back when it ends).
    bool pull_romm_save(const Title &title, const library::Player &player, app::Feedback &feedback)
    {
        if (!sys::on_console() || !romm_save_checked_.insert(title.id).second ||
            romm_download_.running())
            return false;
        const std::string base = romm_base();
        const std::string token = romm_token();
        const std::string folder = retroarch_folder(player, "savefiles");
        if (base.empty() || token.empty() || folder.empty())
            return false;
        const long long id = romm_id_of(title);
        std::string text;
        if (id <= 0 ||
            !save::read_file(context_.library.state_dir + "/romm-saves.tsv", &text, 8u << 20))
            return false;
        const std::vector<orion::RommSave> saves = orion::read_romm_saves(text);
        const orion::RommSave *save =
            orion::latest_romm_save(saves, id, orion::retroarch_core_key(player.core), false);
        if (save == nullptr)
            return false;
        const std::string target = folder + "/" + orion::retroarch_stem(player.rom) + ".srm";
        struct stat info = {};
        const bool here = ::stat(target.c_str(), &info) == 0;
        // The console's is as new (a minute either way): nothing to bring.
        if (here &&
            static_cast<std::int64_t>(info.st_mtime) + 60 >= orion::parse_date_time(save->updated))
            return false;
        if (here)
            std::rename(target.c_str(), (target + ".orion-backup").c_str());
        pause_art_for_romm();
        if (!romm_download_.start(orion::romm_save_content_url(base, *save),
                                  orion::romm_headers(token), target))
        {
            if (here)
                std::rename((target + ".orion-backup").c_str(), target.c_str());
            return false;
        }
        romm_downloading_id_ = title.id;
        romm_downloading_name_ = title.name;
        romm_launch_after_ = true;
        romm_save_target_ = target;
        show_note(true, trf("Bringing {0}'s save from RomM…", {title.name}));
        feedback.play(audio::Cue::select);
        return true;
    }

    // The launch a download was for, a Continue still a Continue.
    void launch_after_romm(app::Feedback &feedback)
    {
        continue_next_ = std::exchange(romm_continue_after_, false);
        launch(romm_downloading_id_, feedback);
        continue_next_ = false;
    }

    // RomM's newest save state of a game made by the core that plays it here
    // (a state of another core does not load), from the last sync's list.
    std::optional<orion::RommSave> romm_state_of(const Title &title, const library::Player &player)
    {
        const long long id = romm_id_of(title);
        std::string text;
        if (id <= 0 ||
            !save::read_file(context_.library.state_dir + "/romm-saves.tsv", &text, 8u << 20))
            return std::nullopt;
        const std::string core = orion::retroarch_core_key(player.core);
        const std::vector<orion::RommSave> saves = orion::read_romm_saves(text);
        const orion::RommSave *state = orion::latest_romm_save(saves, id, core, true);
        if (state == nullptr)
            return std::nullopt;
        std::string made_by = state->emulator;
        for (char &c : made_by)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (made_by != core)
            return std::nullopt;
        return *state;
    }

    // Continue, when RomM keeps a newer state than the console's newest (it
    // was played on another device): that state comes in as the one
    // RetroArch loads by itself, then the game starts from it. True when a
    // download started.
    bool pull_romm_state(const std::string &id, app::Feedback &feedback)
    {
        const Title *title = find_title(id);
        if (title == nullptr || !title->is_rom() || !sys::on_console() || romm_download_.running())
            return false;
        const library::Player player = player_of(*title);
        const std::string base = romm_base();
        const std::string token = romm_token();
        const std::string folder = retroarch_folder(player, "savestates");
        if (player.app == nullptr || player.app->key != "retroarch" || base.empty() ||
            token.empty() || folder.empty() || !save::ensure_directory(folder))
            return false;
        const std::optional<orion::RommSave> state = romm_state_of(*title, player);
        if (!state)
            return false;
        const std::string stem = orion::retroarch_stem(player.rom);
        const std::string newest = orion::newest_state(folder, stem);
        struct stat info = {};
        if (!newest.empty() && ::stat(newest.c_str(), &info) == 0 &&
            static_cast<std::int64_t>(info.st_mtime) + 60 >= orion::parse_date_time(state->updated))
            return false;
        pause_art_for_romm();
        if (!romm_download_.start(orion::romm_save_content_url(base, *state),
                                  orion::romm_headers(token), folder + "/" + stem + ".state.auto"))
            return false;
        romm_downloading_id_ = title->id;
        romm_downloading_name_ = title->name;
        romm_launch_after_ = true;
        romm_continue_after_ = true;
        show_note(true, trf("Bringing {0}'s save state from RomM…", {title->name}));
        feedback.play(audio::Cue::select);
        return true;
    }

    // The game's newest save state, for Continue; empty when it has none.
    std::string continue_state(const Title &title)
    {
        if (!title.is_rom())
            return {};
        const library::Player player = player_of(title);
        if (player.app == nullptr || player.app->key != "retroarch")
            return {};
        const std::string folder = retroarch_folder(player, "savestates");
        return folder.empty() ? std::string()
                              : orion::newest_state(folder, orion::retroarch_stem(player.rom));
    }

    // Continue: the newest state as the one RetroArch loads by itself at the
    // start (<stem>.state.auto, written where it stays), and a config for
    // this start only that turns that loading on (put in place by the helper).
    bool prepare_continue(const library::Player &player)
    {
        const std::string folder = retroarch_folder(player, "savestates");
        const std::string stem = orion::retroarch_stem(player.rom);
        const std::string newest =
            folder.empty() ? std::string() : orion::newest_state(folder, stem);
        if (newest.empty())
            return false;
        const std::string automatic = folder + "/" + stem + ".state.auto";
        if (newest != automatic)
        {
            std::string bytes;
            if (!save::read_file(newest, &bytes, 256u << 20) ||
                !save::write_atomic(automatic, bytes).empty())
                return false;
        }
        return true;
    }

    bool stage_retroarch_config(const library::Player &player, bool continuing,
                                std::string_view options, std::string *request)
    {
        std::string config;
        if (continuing)
            config = "savestate_auto_load = \"true\"\n";
        if (prefs_.retroarch_shortcuts)
        {
            // RetroArch's input_combo_type: L3+R3 opens the menu. The
            // four-button quit combo avoids dropping out while using L/R.
            config += "input_menu_toggle_gamepad_combo = \"2\"\n"
                      "input_quit_gamepad_combo = \"3\"\n"
                      "config_save_on_exit = \"false\"\n";
        }
        for (std::size_t i = 0; i < options.size(); ++i)
            if (options[i] != '-')
                config += std::string(kRetroOptions[i].key) +
                          (options[i] == '1' ? " = \"true\"\n" : " = \"false\"\n");
        if (options.find_first_of("01") != std::string_view::npos && !prefs_.retroarch_shortcuts)
            config += "config_save_on_exit = \"false\"\n";
        const std::string staged = context_.library.state_dir + "/retroarch-continue.cfg";
        if (!write_shared(staged, config))
            return false;
        *request += "@install " + staged + "\t" + player.app->root + "/orion-continue.cfg\n";
        return true;
    }

    // ---- network drives (orion/shares.hpp) ----

    // Looks for the drives' games again; at start, a little after the rest.
    void refresh_shares()
    {
        settings_.set_shares(orion::load_shares(context_.library.state_dir), share_status_);
        if (settings_.is_open())
            settings_.refresh(look_, prefs_);
    }

    void scan_shares(app::Feedback &feedback, bool asked)
    {
        const std::vector<orion::Share> shares = orion::load_shares(context_.library.state_dir);
        if (shares.empty() || !sys::on_console() || share_scan_.running())
        {
            if (asked)
            {
                show_note(false, shares.empty() ? tr("No network drive is set up")
                                                : tr("Still looking on the network drives"));
                feedback.play(audio::Cue::error);
            }
            return;
        }
        share_scan_.start(shares, context_.library.state_dir);
        share_status_ = tr("Looking for games on the network drives…");
        refresh_shares();
        if (asked)
        {
            show_note(true, share_status_);
            feedback.play(audio::Cue::select);
        }
    }

    void follow_shares(app::Feedback &feedback)
    {
        if (!shares_scanned_ && clock_ > 14.0f && launch_pending_ <= 0.0f)
        {
            shares_scanned_ = true;
            scan_shares(feedback, false);
        }
        orion::ShareScan::Result result;
        if (!share_scan_.take_finished(&result))
            return;
        share_status_ =
            result.error.empty()
                ? i18n::plural(result.files, "{0} file found", "{0} files found")
                : trf("{0} ({1})", {i18n::plural(result.files, "{0} file found", "{0} files found"),
                                    result.error});
        if (!result.error.empty())
        {
            orion::log_share(context_.library.state_dir, "games scan: " + result.error);
            show_note(false, trf("Network drive: {0}", {result.error}));
        }
        refresh_shares();
        context_.rescan_requested = true; // the library lists what was found
    }

    // The picked games, one after another (a launch's download first).
    void follow_romm_queue()
    {
        if (romm_queue_.empty() || romm_download_.running() || !sys::on_console())
            return;
        const orion::RommEntry entry = romm_queue_.front();
        romm_queue_.pop_front();
        pause_art_for_romm();
        if (romm_download_.start(entry.url, orion::romm_headers(romm_token()), entry.path))
        {
            romm_downloading_id_.clear();
            romm_downloading_name_ = entry.game.name;
            romm_launch_after_ = false;
            ++romm_queued_done_;
        }
    }

    // Pairing's answer, the sync's progress and a download's end.
    void follow_romm(app::Feedback &feedback)
    {
        // At start, a little after the rest, while paired: a sync left
        // unfinished goes on (orion/romm.hpp keeps its progress), and a list
        // a day old is read again. A large library is not read on every start.
        if (!romm_auto_synced_ && clock_ > 12.0f && launch_pending_ <= 0.0f)
        {
            romm_auto_synced_ = true;
            const std::string &state = context_.library.state_dir;
            struct stat info = {};
            const bool unfinished = ::stat((state + "/romm-sync-done.txt").c_str(), &info) == 0;
            const bool stale = ::stat((state + "/romm-games.tsv").c_str(), &info) != 0 ||
                               std::time(nullptr) - info.st_mtime > 24 * 3600;
            if (unfinished || stale)
                sync_romm(feedback, false);
            // Else the saves alone: a save made on another device shows today.
            else if (!romm_base().empty() && !romm_token().empty() && sys::on_console())
                romm_sync_.start(romm_base(), romm_token(), state, true);
        }
        if (romm_pairing_ != nullptr && romm_pairing_->done.load())
        {
            std::string token;
            std::string error;
            {
                std::lock_guard<std::mutex> lock(romm_pairing_->mutex);
                token = romm_pairing_->token;
                error = romm_pairing_->error;
            }
            romm_pairing_.reset();
            if (error.empty())
                error =
                    orion::write_service_key(context_.library.state_dir, orion::kRommToken, token);
            show_romm_state();
            show_note(error.empty(), error.empty() ? tr("Paired with RomM")
                                                   : trf("Could not pair with RomM: {0}", {error}));
            feedback.play(error.empty() ? audio::Cue::saved : audio::Cue::error);
            if (error.empty())
                sync_romm(feedback, false);
        }
        if (romm_sync_.running() && !romm_sync_.progress().saves_only)
        {
            const orion::RommSync::Progress now = romm_sync_.progress();
            romm_status_ =
                now.resumed > 0
                    ? trf("{0} games on {1} systems so far, going on from {2} read before…",
                          {std::to_string(now.games), std::to_string(now.platforms),
                           std::to_string(now.resumed)})
                    : trf("{0} games on {1} systems so far…",
                          {std::to_string(now.games), std::to_string(now.platforms)});
            if (settings_.is_open() &&
                static_cast<int>(clock_ * 2.0f) != static_cast<int>((clock_ - last_dt_) * 2.0f))
                show_romm_state();
        }
        if (romm_sync_.take_finished())
        {
            const orion::RommSync::Progress done = romm_sync_.progress();
            // A token without the right to read saves gets 401 or 403.
            const bool refused = done.error.find("HTTP 401") != std::string::npos ||
                                 done.error.find("HTTP 403") != std::string::npos;
            const std::string saves =
                done.saves >= 0 ? i18n::plural(done.saves, "{0} save", "{0} saves") : std::string();
            if (done.saves_only)
                romm_status_ = !done.error.empty()
                                   ? trf("RomM saves could not be read: {0}", {done.error})
                                   : trf("{0} on RomM", {saves});
            else
                romm_status_ =
                    done.error.empty()
                        ? trf("Last sync: {0} games on {1} systems, {2}",
                              {std::to_string(done.games), std::to_string(done.platforms), saves})
                        : trf("Last sync failed: {0}", {done.error});
            if (refused)
                romm_status_ += "  ·  " + tr("Pair again with a token that may read saves "
                                             "(RomM: Client tokens, the assets.read permission)");
            show_romm_state();
            if (done.error.empty() && !done.saves_only)
                context_.rescan_requested = true; // the library lists them again
            else if (!done.error.empty())
                show_note(false, trf("RomM: {0}", {done.error}));
        }
        if (romm_download_.running() &&
            static_cast<int>(clock_ * 2.0f) != static_cast<int>((clock_ - last_dt_) * 2.0f))
            show_note(true,
                      trf("Downloading {0} from RomM: {1}",
                          {romm_downloading_name_, orion::format_bytes(romm_download_.written())}));
        if (romm_download_.take_finished())
        {
            const std::string error = romm_download_.error();
            const std::string save = std::exchange(romm_save_target_, std::string());
            remember(error.empty()
                         ? trf("Downloaded {0} from RomM", {romm_downloading_name_})
                         : trf("Could not download {0}: {1}", {romm_downloading_name_, error}),
                     error.empty());
            if (!error.empty())
            {
                show_note(false,
                          trf("Could not download {0}: {1}", {romm_downloading_name_, error}));
                feedback.play(audio::Cue::error);
                // A save that did not come: the console's own is put back,
                // and the game starts with it.
                if (!save.empty())
                {
                    std::rename((save + ".orion-backup").c_str(), save.c_str());
                    launch_after_romm(feedback);
                }
                else
                    romm_continue_after_ = false;
            }
            else if (romm_launch_after_)
                launch_after_romm(feedback);
            // The last picked game in. A game the library lists already plays
            // from where it landed (its file is there now): no rebuild, which
            // on a large library was heavy enough to end ORION. One it does
            // not list yet (past its cap) needs one.
            if (romm_queue_.empty() && romm_queued_done_ > 0)
            {
                show_note(true, i18n::plural(romm_queued_done_, "{0} game downloaded from RomM",
                                             "{0} games downloaded from RomM"));
                feedback.play(audio::Cue::saved);
                romm_queued_done_ = 0;
                for (auto &game : std::exchange(romm_unlisted_, {}))
                {
                    struct stat info = {};
                    if (::stat(game.first.c_str(), &info) == 0)
                        context_.downloaded_games.push_back(std::move(game));
                }
                rebuild(); // their subtitles: no longer "On RomM"
            }
        }
        follow_romm_queue();
        if (art_paused_for_romm_ && romm_queue_.empty() && !romm_download_.running() &&
            !art_.running())
        {
            art_paused_for_romm_ = false;
            if (prefs_.auto_art)
                start_art(false);
        }
    }

    struct RommPairing
    {
        std::atomic<bool> done{false};
        std::mutex mutex;
        std::string token;
        std::string error;
    };

    // The console's FTP server: where the last look for installed titles
    // found one (orion/registered_titles.hpp), else the usual 2121.
    int ftp_port() const
    {
        return orion::ftp_port_of(context_.library.state_dir, kFtpPort);
    }

    // The player's SteamGridDB key, as keys.txt last gave it.
    std::string grid_key()
    {
        const std::string read =
            orion::read_service_key(context_.library.state_dir, orion::kSteamGridDb);
        if (!read.empty())
            grid_key_ = read;
        return grid_key_;
    }

    // The covers as they arrive; the first one shows on the tile at once.
    void poll_preview(app::Feedback &feedback)
    {
        if (preview_id_.empty())
            return;
        if (!preview_asked_)
        {
            if (!picker_.busy())
                preview_asked_ = picker_.search(grid_key_, preview_query_,
                                                context_.library.state_dir + "/art/picks",
                                                preview_id_, prefs_.square_covers);
            return;
        }
        for (auto &[index, path] : picker_.take_ready())
        {
            (void)index;
            preview_files_.push_back(path);
            if (preview_files_.size() == 1)
                context_.new_icons.emplace_back(preview_id_, path);
        }
        if (!picker_.take_finished())
        {
            if (previewing())
                keep_preview_note();
            return;
        }
        if (keeping_)
        {
            // A cover kept (or its download failed): the preview ends.
            const std::string kept = picker_.kept();
            context_.new_icons.emplace_back(preview_id_, preview_was_);
            if (!kept.empty())
            {
                context_.custom_art_changed = true;
                show_note(true, trf("New picture for {0}", {preview_name_}));
                feedback.play(audio::Cue::saved);
            }
            else
            {
                show_note(false, trf("Could not get box art: {0}", {picker_.error()}));
                feedback.play(audio::Cue::error);
            }
            end_preview();
            return;
        }
        if (preview_files_.empty())
        {
            show_note(false, picker_.error().empty()
                                 ? trf("SteamGridDB has no covers for {0}: try Find art by name…",
                                       {preview_query_})
                                 : trf("Could not get box art: {0}", {picker_.error()}));
            feedback.play(audio::Cue::error);
            end_preview();
        }
    }

    void keep_preview_note()
    {
        launch_ok_ = true;
        launch_message_ =
            keeping_
                ? tr("Downloading the cover…")
                : trf("Cover {0} of {1}  ·  Left and Right to look, Cross keeps "
                      "it, Circle puts the old one back",
                      {std::to_string(preview_index_ + 1), std::to_string(preview_files_.size())});
        launch_shown_ = 2.0f;
    }

    void update_preview(const InputFrame &input, app::Feedback &feedback)
    {
        if (keeping_)
            return;
        if (input.nav == Direction::left || input.nav == Direction::right)
        {
            const int step = input.nav == Direction::right ? 1 : -1;
            const int count = static_cast<int>(preview_files_.size());
            const int next = preview_index_ + step;
            if (next < 0 || next >= count)
            {
                if (!input.nav_repeat)
                    feedback.play(audio::Cue::error);
                return;
            }
            preview_index_ = next;
            context_.new_icons.emplace_back(preview_id_,
                                            preview_files_[static_cast<std::size_t>(next)]);
            feedback.play(audio::Cue::focus);
            keep_preview_note();
            return;
        }
        if (input.is_pressed(Action::confirm))
        {
            // The full cover, under the title's ID in the player's pictures.
            const std::string folder = custom_art_folder();
            save::ensure_directory(folder);
            for (const char *old : {".png", ".jpg", ".jpeg"})
                std::remove((folder + "/" + preview_id_ + old).c_str());
            const std::string file = preview_files_[static_cast<std::size_t>(preview_index_)];
            const std::size_t dash = file.rfind('-');
            const std::size_t cover = static_cast<std::size_t>(std::atoi(file.c_str() + dash + 1));
            if (picker_.keep(cover, folder + "/" + preview_id_))
            {
                keeping_ = true;
                keep_preview_note();
                feedback.play(audio::Cue::select);
            }
            return;
        }
        if (input.is_pressed(Action::back))
        {
            context_.new_icons.emplace_back(preview_id_, preview_was_);
            picker_.cancel();
            end_preview();
            feedback.play(audio::Cue::back);
        }
    }

    void end_preview()
    {
        preview_id_.clear();
        preview_files_.clear();
        preview_asked_ = false;
        keeping_ = false;
        launch_shown_ = std::min(launch_shown_, 4.0f);
    }

    // SteamGridDB for the box art downloader: the player's key, as it is now.
    void arm_grid()
    {
        art_.set_grid_source(grid_key(), grid_http(), prefs_.square_covers);
    }

    static orion::HttpGetWith grid_http()
    {
        return [](const std::string &url, const std::vector<std::string> &headers,
                  std::size_t limit, std::string *body, std::string *error)
        { return sys::http_get(url, headers, limit, body, error); };
    }

    std::string custom_art_folder() const
    {
        return context_.library.state_dir + "/custom-art";
    }

    // Choose picture…: the places, then folders and pictures, a page at a
    // time in the title's menu (pick_dir_ empty: the places).
    void open_picture_menu(app::Feedback &feedback)
    {
        std::vector<ui::MenuItem> items;
        const auto add = [&](std::string label, int tag, bool disabled = false)
        {
            ui::MenuItem item = menu_item(std::move(label));
            item.tag = tag;
            item.disabled = disabled;
            items.push_back(item);
        };
        pick_dirs_.clear();
        pick_files_.clear();
        if (pick_dir_.empty())
        {
            save::ensure_directory(custom_art_folder());
            pick_places_.clear();
            if (picking_music_)
            {
                save::ensure_directory(hover_music_folder());
                pick_places_.emplace_back(tr("Your music"), hover_music_folder());
                pick_places_.emplace_back(tr("Your songs"), context_.library.state_dir + "/music");
            }
            else
                pick_places_.emplace_back(tr("Your pictures"), custom_art_folder());
            // The console's screenshots: those ORION's helper copied (JPG and
            // PNG ones), and those the Media Gallery copied to a USB drive.
            if (picking_background_)
            {
                pick_places_.emplace_back(tr("Your screenshots"),
                                          context_.library.state_dir + "/screenshots");
                for (int i = 0; i < 8; ++i)
                    pick_places_.emplace_back(
                        trf("Screenshots on USB drive {0}", {std::to_string(i + 1)}),
                        "/mnt/usb" + std::to_string(i) + "/PS5/CREATE/Screenshots");
            }
            for (int i = 0; i < 8; ++i)
                pick_places_.emplace_back(trf("USB drive {0}", {std::to_string(i + 1)}),
                                          "/mnt/usb" + std::to_string(i));
            pick_places_.emplace_back(tr("Extended storage"), "/mnt/ext0");
            pick_places_.emplace_back(tr("The console's storage"), "/data");
            if (!sys::on_console())
                pick_places_.emplace_back(tr("This folder (PC preview)"), ".");
            add(picking_music_ ? tr("Choose music")
                  : picking_background_ && picking_background_video_ ? "Choose an MP4"
                                                                    : tr("Choose a picture"), 0, true);
            for (std::size_t i = 0; i < pick_places_.size(); ++i)
            {
                struct stat info = {};
                if (::stat(pick_places_[i].second.c_str(), &info) == 0 && S_ISDIR(info.st_mode))
                    add(pick_places_[i].first, kItemPickPlace + static_cast<int>(i));
            }
        }
        else
        {
            for (const save::DirectoryEntry &entry : save::list_directory(pick_dir_))
            {
                if (entry.name.empty() || entry.name.front() == '.' ||
                    pick_dirs_.size() + pick_files_.size() >= kPickMost)
                    continue;
                std::string lower = entry.name;
                for (char &c : lower)
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                const auto ends = [&](std::string_view end)
                {
                    return lower.size() > end.size() &&
                           lower.compare(lower.size() - end.size(), end.size(), end) == 0;
                };
                if (entry.directory)
                    pick_dirs_.push_back(entry.name);
                else if (picking_music_
                             ? ends(".ogg") || ends(".at9")
                             : picking_background_ && picking_background_video_ ? ends(".mp4")
                             : ends(".png") || ends(".jpg") || ends(".jpeg") ||
                                   (picking_background_ && (ends(".webp") || ends(".gif"))))
                    pick_files_.push_back(entry.name);
            }
            std::sort(pick_dirs_.begin(), pick_dirs_.end());
            std::sort(pick_files_.begin(), pick_files_.end());
            add(pick_dir_, 0, true);
            add(tr("Up one folder"), kItemPickUp);
            const int total = static_cast<int>(pick_dirs_.size() + pick_files_.size());
            pick_page_ = std::clamp(pick_page_, 0, std::max(0, (total - 1) / kPickPage));
            if (pick_page_ > 0)
                add(tr("Back…"), kItemPickLess);
            for (int i = pick_page_ * kPickPage; i < std::min(total, (pick_page_ + 1) * kPickPage);
                 ++i)
            {
                const std::size_t index = static_cast<std::size_t>(i);
                if (index < pick_dirs_.size())
                    add(pick_dirs_[index] + "/", kItemPickDir + i);
                else
                {
                    const int file = i - static_cast<int>(pick_dirs_.size());
                    add(pick_files_[static_cast<std::size_t>(file)], kItemPickFile + file);
                }
            }
            if ((pick_page_ + 1) * kPickPage < total)
                add(tr("More…"), kItemPickMore);
            if (total == 0)
                add(picking_music_ ? tr("No music or folders here")
                                   : tr("No pictures or folders here"),
                    0, true);
        }
        menu_.set_items(std::move(items));
        menu_.open(grid_.cell_rect(grid_.focus()), feedback);
    }

    // ---- a title's music, as it plays while the title is focused ----

    std::string hover_music_folder() const
    {
        return context_.library.state_dir + "/hover-music";
    }

    // The player's music for a title: <ID>.ogg/.at9 in hover-music, else one
    // named after it (art_key folding, as custom art). Empty when none.
    std::string custom_music(const Title &title) const
    {
        const std::string folder = hover_music_folder();
        for (const char *extension : {".ogg", ".at9"})
        {
            struct stat info = {};
            const std::string path = folder + "/" + title.id + extension;
            if (::stat(path.c_str(), &info) == 0)
                return path;
        }
        const std::string key = library::art_key(title.name);
        const auto found = hover_names_.find(key);
        return key.empty() || found == hover_names_.end() ? std::string() : found->second;
    }

    // The player's songs by their folded names, read when the folder changes.
    void read_hover_music()
    {
        hover_names_.clear();
        for (const save::DirectoryEntry &entry : save::list_directory(hover_music_folder()))
        {
            const std::size_t dot = entry.name.rfind('.');
            if (entry.directory || dot == std::string::npos)
                continue;
            std::string extension = entry.name.substr(dot);
            for (char &c : extension)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (extension == ".ogg" || extension == ".at9")
                hover_names_.emplace(library::art_key(entry.name.substr(0, dot)),
                                     hover_music_folder() + "/" + entry.name);
        }
        music_paths_.clear();
    }

    // What a title plays when focused: the player's music, else its own
    // (snd0.at9: in its folder, or the system's copy fetched over FTP into
    // <state>/sounds). Empty when it has none yet.
    std::string title_music_for(const Title &title)
    {
        if (const auto known = music_paths_.find(title.id); known != music_paths_.end())
            return known->second;
        std::string path = custom_music(title);
        if (path.empty() && !title.is_rom())
        {
            const std::string folder = context_.library.state_dir + "/sounds";
            struct stat info = {};
            const auto exists = [&](const std::string &file)
            { return ::stat(file.c_str(), &info) == 0; };
            if (exists(folder + "/" + title.id + ".at9"))
                path = folder + "/" + title.id + ".at9";
            else if (exists(title.path + "/sce_sys/snd0.at9"))
                path = title.path + "/sce_sys/snd0.at9";
            else if (!still_none(folder + "/" + title.id + ".none"))
            {
                // Asked of the system once; the answer comes on a later frame.
                if (sys::on_console() && !sound_copies_.running() &&
                    sound_copies_.start({title.id}, folder, ftp_port(), {"/snd0.at9"}, ".at9"))
                    orion::update_log(context_.library.state_dir + "/title-music.txt",
                                      "asking the system for " + title.id + "'s music");
                return {};
            }
        }
        if (path.empty())
            orion::update_log(context_.library.state_dir + "/title-music.txt",
                              "no music for " + title.id + " (" + title.path + ")");
        music_paths_[title.id] = path;
        return path;
    }

    // The focused title's music, once the focus has rested on it a moment.
    void update_title_music(float dt)
    {
        // Over Settings (R3 on a title), a menu or the keyboard the song
        // playing goes on: they are about that title. The setup and the
        // cover preview have their own sound.
        if (prefs_.title_music && (settings_.is_open() || menu_.is_open() || dialog_.is_open() ||
                                   details_.is_open() || typing_ != Typing::none))
            return;
        std::string want;
        const Title *current =
            hub_mode_ == -2 ? (view_.empty() ? nullptr : &focused()) : hub_title();
        if (prefs_.title_music && current != nullptr && !setup_.is_open() && !previewing())
        {
            const Title &title = *current;
            if (title.id != music_focus_)
            {
                music_focus_ = title.id;
                music_dwell_ = 0.0f;
            }
            music_dwell_ += dt;
            if (music_dwell_ > 0.8f)
                want = title_music_for(title);
        }
        else
            music_focus_.clear();
        context_.title_music = want;
    }

    void choose_music(const std::string &file, app::Feedback &feedback)
    {
        const Title *title = find_title(menu_title_);
        std::string bytes;
        if (title == nullptr || !save::read_file(file, &bytes, 32u << 20) || bytes.empty())
        {
            show_note(false, trf("Could not read {0}", {file}));
            feedback.play(audio::Cue::error);
            return;
        }
        std::string extension = file.substr(file.rfind('.'));
        for (char &c : extension)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const std::string folder = hover_music_folder();
        save::ensure_directory(folder);
        for (const char *old : {".ogg", ".at9"})
            std::remove((folder + "/" + title->id + old).c_str());
        const std::string failed = save::write_atomic(folder + "/" + title->id + extension, bytes);
        if (!failed.empty())
        {
            show_note(false, trf("Could not save the music: {0}", {failed}));
            feedback.play(audio::Cue::error);
            return;
        }
        read_hover_music();
        show_note(true, trf("New music for {0}", {title->name}));
        feedback.play(audio::Cue::saved);
    }

    void use_own_music(app::Feedback &feedback)
    {
        const Title *title = find_title(menu_title_);
        if (title == nullptr)
            return;
        for (const char *old : {".ogg", ".at9"})
            std::remove((hover_music_folder() + "/" + title->id + old).c_str());
        read_hover_music();
        const std::string left = custom_music(*title);
        if (!left.empty())
        {
            show_note(false, trf("{0} plays {1}: remove that file to hear its own music",
                                 {title->name, left}));
            feedback.play(audio::Cue::error);
            return;
        }
        show_note(true, trf("{0} has its own music again", {title->name}));
        feedback.play(audio::Cue::select);
    }

    // The chosen file becomes the title's picture: copied into the player's
    // pictures as <ID>.<its extension>, which wins over a picture named after
    // the title (library::apply_custom_art).
    // The player's own background: <state>/background.<kind>, put there from
    // Settings or by hand (FTP). The first kind found is the one shown.
    // A GIF (or a WebP) that moves plays over and over (library/animation.hpp).
    static constexpr const char *kBackgroundKinds[] = {".png", ".jpg", ".jpeg", ".webp", ".gif"};

    std::string background_file() const
    {
        const std::string &state = context_.library.state_dir;
        if (state.empty())
            return "";
        for (const char *kind : kBackgroundKinds)
        {
            const std::string file = state + "/background" + kind;
            struct stat info = {};
            if (::stat(file.c_str(), &info) == 0 && S_ISREG(info.st_mode) && info.st_size > 0)
                return file;
        }
        return "";
    }

    // A copy, so the picture stays when its drive is taken out; it must be
    // a picture Limitless can read, or the sky would vanish for nothing.
    // The picture browser, for a background: over Settings' place, or over
    // the setup, which stays open under it.
    void pick_background(app::Feedback &feedback, bool video = false)
    {
        picking_background_video_ = video;
        picking_music_ = false;
        picking_background_ = true;
        background_from_settings_ = false;
        pick_dir_.clear();
        pick_page_ = 0;
        open_picture_menu(feedback);
    }

    // The folder above the browser's, or the places when it is one of them.
    std::string parent_pick_dir() const
    {
        const bool place = std::any_of(pick_places_.begin(), pick_places_.end(),
                                       [&](const auto &p) { return p.second == pick_dir_; });
        const std::size_t slash = pick_dir_.rfind('/');
        return place || slash == std::string::npos || slash == 0 ? std::string()
                                                                 : pick_dir_.substr(0, slash);
    }

    // Settings again, on the row the picture browser was opened from.
    void back_to_settings(app::Feedback &feedback)
    {
        if (!std::exchange(background_from_settings_, false))
            return;
        picking_background_ = false;
        picking_background_video_ = false;
        settings_.open_at_background(look_, prefs_, feedback);
    }

    void clear_background()
    {
        for (const char *kind : kBackgroundKinds)
            std::remove((context_.library.state_dir + "/background" + kind).c_str());
        context_.wallpaper_path.clear();
        settings_.set_background(false);
        setup_.set_background(false);
        settings_.refresh(look_, prefs_);
        if (setup_.is_open())
            setup_.refresh(look_, prefs_);
        show_note(true, tr("The sky is back"));
    }

    void choose_background(const std::string &file, app::Feedback &feedback)
    {
        const auto refuse = [&](const std::string &why)
        {
            show_note(false, why);
            feedback.play(audio::Cue::error);
        };
        struct stat info = {};
        if (::stat(file.c_str(), &info) == 0 &&
            static_cast<std::size_t>(info.st_size) > library::kAnimationFile)
        {
            refuse(trf("{0} is over 32 MB: too large for a background", {file}));
            return;
        }
        std::string bytes;
        if (!save::read_file(file, &bytes, library::kAnimationFile) || bytes.empty())
        {
            refuse(trf("Could not read {0}", {file}));
            return;
        }
        // One that moves must fit the frame caps, and its first frame must
        // decode (a WebP that moves needs the console's libwebp).
        library::AnimationInfo moving;
        library::AnimationPlan plan;
        library::Image probe;
        int delay = 0;
        if (library::probe_animation(bytes, &moving))
        {
            switch (library::plan_animation(moving, &plan))
            {
            case library::AnimationRefusal::canvas:
                refuse(trf("{0} is too large to move: at most 1920 x 1080", {file}));
                return;
            case library::AnimationRefusal::length:
                refuse(trf("{0} has too many frames to keep: make it shorter or smaller", {file}));
                return;
            case library::AnimationRefusal::none:
                break;
            }
            library::AnimationDecoder decoder;
            if (!decoder.open(bytes, plan.factor) || !decoder.next(&probe, &delay))
            {
                refuse(trf("Could not read {0}", {file}));
                return;
            }
        }
        else if (!library::decode_png(bytes, 64, &probe))
        {
            refuse(trf("Could not read {0}", {file}));
            return;
        }
        std::string extension = file.substr(file.rfind('.'));
        for (char &c : extension)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const std::string &state = context_.library.state_dir;
        for (const char *kind : kBackgroundKinds)
            std::remove((state + "/background" + kind).c_str());
        const std::string failed = save::write_atomic(state + "/background" + extension, bytes);
        if (!failed.empty())
        {
            show_note(false, trf("Could not save the picture: {0}", {failed}));
            feedback.play(audio::Cue::error);
            return;
        }
        context_.wallpaper_path = background_file();
        prefs_.background_video = false;
        save_prefs();
        context_.background_video_path.clear();
        ++context_.wallpaper_version;
        settings_.set_background(true);
        setup_.set_background(true);
        if (setup_.is_open())
            setup_.refresh(look_, prefs_);
        show_note(true, moving.frames > 0 ? tr("Your moving picture is the background now")
                                          : tr("Your picture is the background now"));
        feedback.play(audio::Cue::saved);
    }

    void choose_picture(const std::string &file, app::Feedback &feedback)
    {
        const Title *title = find_title(menu_title_);
        std::string bytes;
        if (title == nullptr || !save::read_file(file, &bytes, 32u << 20) || bytes.empty())
        {
            show_note(false, trf("Could not read {0}", {file}));
            feedback.play(audio::Cue::error);
            return;
        }
        std::string extension = file.substr(file.rfind('.'));
        for (char &c : extension)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const std::string folder = custom_art_folder();
        save::ensure_directory(folder);
        for (const char *old : {".png", ".jpg", ".jpeg"})
            std::remove((folder + "/" + title->id + old).c_str());
        const std::string failed = save::write_atomic(folder + "/" + title->id + extension, bytes);
        if (!failed.empty())
        {
            show_note(false, trf("Could not save the picture: {0}", {failed}));
            feedback.play(audio::Cue::error);
            return;
        }
        context_.custom_art_changed = true;
        show_note(true, trf("New picture for {0}", {title->name}));
        feedback.play(audio::Cue::saved);
    }

    // Use its own picture: the title's file in the player's pictures goes. A
    // picture named after the game (not its ID) is the player's file: said,
    // not deleted.
    void use_own_picture(app::Feedback &feedback)
    {
        const Title *title = find_title(menu_title_);
        if (title == nullptr)
            return;
        const std::string folder = custom_art_folder();
        for (const char *old : {".png", ".jpg", ".jpeg"})
            std::remove((folder + "/" + title->id + old).c_str());
        const std::string shown = title->icon;
        context_.custom_art_changed = true;
        if (shown.compare(0, folder.size() + 1, folder + "/") == 0 &&
            shown.compare(folder.size() + 1, title->id.size() + 1, title->id + ".") != 0)
        {
            show_note(false, trf("{0} shows {1}: remove that file to see its own picture",
                                 {title->name, shown}));
            feedback.play(audio::Cue::error);
            return;
        }
        show_note(true, trf("{0} has its own picture again", {title->name}));
        feedback.play(audio::Cue::select);
    }

    void open_title_menu(app::Feedback &feedback)
    {
        const Title &title = focused();
        menu_title_ = title.id;
        const orion::CustomTab *placed = prefs_.placement(title.id);

        std::vector<ui::MenuItem> items;
        ui::MenuItem launch = menu_item(tr("Launch"));
        launch.tag = kItemLaunch;
        launch.disabled = launch_pending_ > 0.0f;
        items.push_back(launch);
        if (!continue_state(title).empty() ||
            (title.is_rom() && romm_state_of(title, player_of(title)).has_value()))
        {
            ui::MenuItem resume = menu_item(tr("Continue from the last save state"));
            resume.tag = kItemContinue;
            items.push_back(resume);
        }
        ui::MenuItem details = menu_item(tr("Details…"));
        details.tag = kItemDetails;
        items.push_back(details);
        ui::MenuItem gap;
        gap.separator = true;
        items.push_back(gap);
        ui::MenuItem favourite = menu_item(favourite_of(title.id) ? tr("Remove from Favourites")
                                                                  : tr("Add to Favourites"));
        favourite.shortcut = tr("Square");
        favourite.tag = kItemFavourite;
        items.push_back(favourite);
        // A game more than one emulator plays: which one, for this game.
        if (library::players_for(context_.library.emulator, title).size() >= 2)
        {
            ui::MenuItem with = menu_item(tr("Play with…"));
            with.shortcut = player_label(title);
            with.tag = kItemPlayWith;
            items.push_back(with);
        }
        const bool hidden = prefs_.title_hidden(title.id);
        ui::MenuItem hide = menu_item(hidden ? tr("Show this title") : tr("Hide this title"));
        hide.tag = kItemHide;
        items.push_back(hide);
        ui::MenuItem rename = menu_item(tr("Rename…"));
        rename.tag = kItemRename;
        items.push_back(rename);
        ui::MenuItem label = menu_item(tr("Label…"));
        label.tag = kItemLabelMenu;
        items.push_back(label);
        ui::MenuItem picture = menu_item(tr("Choose picture…"));
        picture.tag = kItemPicture;
        items.push_back(picture);
        ui::MenuItem other = menu_item(tr("Find other art…"));
        other.tag = kItemFindArt;
        other.shortcut = "SteamGridDB";
        items.push_back(other);
        ui::MenuItem by_name = menu_item(tr("Find art by name…"));
        by_name.tag = kItemFindArtName;
        items.push_back(by_name);
        if (!title.own_icon.empty())
        {
            ui::MenuItem own = menu_item(tr("Use its own picture"));
            own.tag = kItemOwnPicture;
            items.push_back(own);
        }
        ui::MenuItem music = menu_item(tr("Choose music…"));
        music.tag = kItemMusic;
        items.push_back(music);
        if (!custom_music(title).empty())
        {
            ui::MenuItem own = menu_item(tr("Use its own music"));
            own.tag = kItemOwnMusic;
            items.push_back(own);
        }
        // A sharper picture: the home screen's for a console title shown from
        // ShadowMountPlus's small copy, box art again for a game.
        if (title.is_rom() || title.icon.find("/icon-cache/") != std::string::npos ||
            title.icon.find("/icons/") != std::string::npos)
        {
            ui::MenuItem art = menu_item(title.is_rom() ? tr("Download box art again")
                                                        : tr("Download HD picture"));
            art.tag = kItemHdArt;
            items.push_back(art);
        }
        ui::MenuItem line;
        line.separator = true;
        items.push_back(line);
        // One item, whatever the number of tabs: the menu does not scroll, and
        // an item per tab pushed the list off the screen. It opens them.
        ui::MenuItem move =
            menu_item(prefs_.tabs.empty() ? tr("Move to a new tab…") : tr("Move to tab…"));
        move.tag = prefs_.tabs.empty() ? kItemNewTab : kItemMoveMenu;
        move.shortcut = placed != nullptr ? placed->name : "";
        items.push_back(move);
        if (!prefs_.tabs.empty())
        {
            ui::MenuItem copy = menu_item(tr("Also show in…"));
            copy.tag = kItemCopyMenu;
            items.push_back(copy);
        }
        ui::MenuItem select = menu_item(tr("Select several…"));
        select.tag = kItemSelect;
        items.push_back(select);
        if (view() != View::cases && query_.empty())
        {
            ui::MenuItem arrange = menu_item(tr("Move within this tab"));
            arrange.tag = kItemArrange;
            items.push_back(arrange);
        }
        // On a tab it is shown on as a copy, Remove takes that copy away.
        if (const orion::CustomTab *shown = copy_tab_here(title.id))
        {
            ui::MenuItem uncopy = menu_item(trf("Remove from {0}", {shown->name}));
            uncopy.tag = kItemUncopy;
            uncopy.danger = true;
            items.push_back(uncopy);
        }
        else if (placed != nullptr)
        {
            ui::MenuItem unplace = menu_item(trf("Remove from {0}", {placed->name}));
            unplace.tag = kItemUnplace;
            unplace.danger = true;
            items.push_back(unplace);
        }
        // Sorting is the picker over the covers and Settings is R3, both in
        // view all the time: the menu keeps to the title.
        ui::MenuItem rule;
        rule.separator = true;
        items.push_back(rule);
        if (removable(title))
        {
            ui::MenuItem remove = menu_item(tr("Remove…"));
            remove.tag = kItemRemove;
            remove.danger = true;
            items.push_back(remove);
        }
        menu_.set_items(std::move(items));
        menu_.open(grid_.cell_rect(grid_.focus()), feedback);
    }

    // The orders for the active tab: its own choice, or the Library's.
    // ---- removing ----

    // What Remove… is offered for: a game for an emulator or an ELF program
    // (its file), or a console title ShadowMountPlus registered from a
    // folder or an image. An emulator other games play with is not, while
    // it has them.
    bool removable(const Title &title) const
    {
        if (title.is_rom() || title.source == library::Source::payload)
            return !title.path.empty();
        // An installed app goes through the system's own uninstall; never
        // ORION itself, which is open.
        if (title.id == own_title_id())
            return false;
        if (title.path.empty() && title.source != library::Source::installed)
            return false;
        for (const library::EmulatorApp &app : context_.library.emulator.apps)
        {
            if (app.title_id == title.id && app.games > 0)
                return false;
        }
        return true;
    }

    // Only a verified, dedicated game directory can be removed as a unit.
    // A file that shares its directory with other titles stays a file deletion.
    std::string game_folder_to_delete(const Title &title) const
    {
        if (!title.is_rom() || !title.path.starts_with('/') ||
            title.path.find("..") != std::string::npos ||
            title.path.find("//") != std::string::npos ||
            title.path.find("/./") != std::string::npos)
            return {};
        const auto &path = title.path;
        std::string folder;
        constexpr std::string_view ps3_boot = "/USRDIR/EBOOT.BIN";
        if (title.system == "Sony - PlayStation 3" && path.ends_with(ps3_boot))
        {
            folder = path.substr(0, path.size() - ps3_boot.size());
            std::string sfo;
            Title game;
            if (title.serial.empty() || !save::read_file(folder + "/PARAM.SFO", &sfo, 64u << 10) ||
                !library::read_param_sfo(sfo, &game) || game.id != title.serial)
                return {};
        }
        else if (title.system == "Sony - PlayStation Vita" && path.ends_with("/eboot.bin"))
        {
            folder = path.substr(0, path.rfind('/'));
            std::string metadata;
            Title info;
            if (title.serial.empty() || !folder.ends_with("/ux0/app/" + title.serial) ||
                !save::read_file(folder + "/sce_sys/param.sfo", &metadata, 64u << 10) ||
                !library::read_param_sfo(metadata, &info) || info.id != title.serial)
                return {};
        }
        else if ((title.system == "Nintendo - Wii U" && path.ends_with("/title.tmd")) ||
                 (title.system == "Microsoft - Xbox 360" && path.ends_with("/default.xex")))
            folder = path.substr(0, path.rfind('/'));
        else
            return {};

        if (folder.empty())
            return {};
        if (sys::on_console())
        {
            const std::string drive = orion::drive_of(folder);
            if (!folder.starts_with("/data/") &&
                !(drive.starts_with("/mnt/") && folder.size() > drive.size()))
                return {};
        }
        bool below_library_root =
            title.system == "Sony - PlayStation Vita" &&
            title.content_folder == folder && folder.ends_with("/Vita3K/ux0/app/" + title.serial);
        const auto check_root = [&](std::string_view root)
        {
            while (root.size() > 1 && root.ends_with('/'))
                root.remove_suffix(1);
            if (root.empty())
                return true;
            if (folder == root || (root.starts_with(folder) && root[folder.size()] == '/'))
                return false;
            if (folder.starts_with(root) && folder[root.size()] == '/')
                below_library_root = true;
            return true;
        };
        for (const auto &configured : prefs_.rom_folders)
            if (!check_root(configured.path))
                return {};
        for (const auto &app : context_.library.emulator.apps)
        {
            const bool plays_system = std::find(app.systems.begin(), app.systems.end(),
                                                title.system) != app.systems.end();
            for (const auto &root : app.folders)
                if (plays_system ? !check_root(root)
                                 : root == folder || root.starts_with(folder + "/"))
                    return {};
        }
        if (!below_library_root)
            return {};
        const std::string prefix = folder + "/";
        const auto includes_folder = [&](std::string_view item)
        { return item == folder || item.starts_with(prefix); };
        if (includes_folder(context_.library.state_dir) ||
            includes_folder(context_.library.self_path))
            return {};
        for (const auto &app : context_.library.emulator.apps)
            if (includes_folder(app.root))
                return {};
        for (const auto &other : titles())
            if (other.id != title.id && includes_folder(other.path))
                return {};

        // A configured path may traverse a link. Never recurse through it.
        for (std::size_t end = folder.find('/', 1);; end = folder.find('/', end + 1))
        {
            struct stat info = {};
            const auto prefix = folder.substr(0, end);
            if (::lstat(prefix.c_str(), &info) != 0 || !S_ISDIR(info.st_mode))
                return {};
            if (end == std::string::npos)
                break;
        }
        const auto parent = folder.substr(0, folder.rfind('/'));
        struct stat scope = {}, above = {}, boot = {};
        if (::lstat(folder.c_str(), &scope) != 0 || ::lstat(parent.c_str(), &above) != 0 ||
            scope.st_dev != above.st_dev || ::lstat(path.c_str(), &boot) != 0 ||
            !S_ISREG(boot.st_mode) || boot.st_dev != scope.st_dev)
            return {};
        return folder;
    }

    void ask_direct_delete(const Title &title, app::Feedback &feedback)
    {
        if (!removable(title) || !title.remote.empty() || folder_delete_ ||
            (title.is_rom() &&
             (title.path.ends_with("/USRDIR/EBOOT.BIN") ||
              title.system == "Sony - PlayStation Vita" ||
              (title.system == "Nintendo - Wii U" && title.path.ends_with("/title.tmd")) ||
              (title.system == "Microsoft - Xbox 360" && title.path.ends_with("/default.xex"))) &&
             game_folder_to_delete(title).empty()))
        {
            show_note(false, "Direct delete is unavailable for this entry");
            feedback.play(audio::Cue::error);
            return;
        }
        menu_title_ = title.id;
        ask_remove(title.is_rom() || title.source == library::Source::payload ? kItemRemoveRom
                                                                              : kItemRemoveErase,
                   feedback);
    }

    void open_remove_menu(app::Feedback &feedback)
    {
        const Title *title = find_title(menu_title_);
        if (title == nullptr)
            return;
        std::vector<ui::MenuItem> items;
        if (title->is_rom() || title->source == library::Source::payload)
        {
            // Both are one file, which ORION erases itself.
            ui::MenuItem erase = menu_item(title->is_rom() ? tr("Delete the game file…")
                                                           : tr("Delete the ELF file…"));
            erase.tag = kItemRemoveRom;
            erase.danger = true;
            items.push_back(erase);
        }
        else if (title->source == library::Source::installed)
        {
            ui::MenuItem erase = menu_item(tr("Delete from the console…"));
            erase.tag = kItemRemoveErase;
            erase.danger = true;
            items.push_back(erase);
        }
        else
        {
            ui::MenuItem home = menu_item(tr("Remove from home screen…"));
            home.tag = kItemRemoveHome;
            items.push_back(home);
            ui::MenuItem erase = menu_item(tr("Delete from the console…"));
            erase.tag = kItemRemoveErase;
            erase.danger = true;
            items.push_back(erase);
        }
        menu_.set_items(std::move(items));
        menu_.open(grid_.cell_rect(grid_.focus()), feedback);
    }

    // The question before a removal. A delete asks for Cross held down on
    // its button, so a stray press never erases anything.
    void ask_remove(int kind, app::Feedback &feedback)
    {
        const Title *title = find_title(menu_title_);
        if (title == nullptr)
            return;
        remove_kind_ = kind;
        remove_id_ = title->id;
        remove_folder_ = kind == kItemRemoveRom ? game_folder_to_delete(*title) : std::string();
        if (kind == kItemRemoveRom && title->path.ends_with("/USRDIR/EBOOT.BIN") &&
            remove_folder_.empty())
        {
            show_note(false, "Limitless could not verify a dedicated folder for this game.");
            feedback.play(audio::Cue::error);
            return;
        }
        remove_hold_ = 0.0f;
        ui::DialogContent content;
        if (kind == kItemRemoveHome)
        {
            content.icon = ui::StatusKind::warning;
            content.title = trf("Remove {0} from the home screen?", {title->name});
            content.body =
                trf("Its files stay where they are:\n{0}\nLimitless moves it to the Hidden tab.",
                    {title->path});
            content.buttons = {{tr("Cancel")}, {tr("Remove"), ui::ButtonKind::primary, false}};
        }
        else
        {
            content.icon = ui::StatusKind::danger;
            content.title = trf("Delete {0}?", {title->name});
            content.body =
                title->source == library::Source::installed
                    ? tr("The console uninstalls it, as Delete on its home screen does. Its "
                         "saved data stays.\nThis cannot be undone.")
                : !remove_folder_.empty() ? "This game folder and its contents will be erased:\n" +
                                                remove_folder_ + "\nThis cannot be undone."
                : kind == kItemRemoveRom && title->source == library::Source::payload
                    ? trf("The ELF file is erased for good:\n{0}\nThis cannot be undone.",
                          {title->path})
                : kind == kItemRemoveRom
                    ? trf("Its game file is erased for good:\n{0}\nThis cannot be undone.",
                          {title->path})
                    : trf("Its files are erased for good:\n{0}\nIt leaves the home screen "
                          "too.\nThis cannot be undone.",
                          {title->path});
            content.buttons = {{tr("Cancel")}, {delete_label(0.0f), ui::ButtonKind::primary, true}};
        }
        content.default_button = 0;
        dialog_.open(std::move(content), feedback);
    }

    static std::string delete_label(float held)
    {
        if (held <= 0.0f)
            return tr("Hold Cross to delete"); // the fonts have no ✕
        return trf("Keep holding… {0}%",
                   {std::to_string(static_cast<int>(held / kHoldToDelete * 100.0f))});
    }

    void update_dialog(const InputFrame &input, float dt, app::Feedback &feedback)
    {
        if (emulator_update_dialog_)
        {
            const auto event = dialog_.handle(input, feedback);
            if (event == ui::Event::activated && dialog_.choice() == 1)
            {
                const auto &directory = emulator_update_directory_;
                const auto target = "/data/homebrew/" + emulator_update_title_;
                const auto error = send_helper(own_title_id() + "\n@update " + directory +
                                               "/stage\t" + target + "\n");
                if (error.empty())
                {
                    launch_ok_ = true;
                    launch_message_ = "Installing the emulator update…";
                    launch_shown_ = 6.0f;
                    launch_exit_ = 1.6f;
                    launch_pending_ = 30.0f;
                }
                else
                    show_note(false, error);
            }
            if (!dialog_.is_open())
                emulator_update_dialog_ = false;
            return;
        }
        if (!payload_update_path_.empty())
        {
            const ui::Event event = dialog_.handle(input, feedback);
            if (event == ui::Event::activated && dialog_.choice() == 1)
                import_usb_payloads(feedback, std::exchange(payload_update_path_, {}));
            if (!dialog_.is_open())
                payload_update_path_.clear();
            return;
        }
        if (dialog_update_)
        {
            const ui::Event event = dialog_.handle(input, feedback);
            if (event == ui::Event::activated && dialog_.choice() == 1)
                install_update(feedback);
            if (!dialog_.is_open())
                dialog_update_ = false;
            return;
        }
        if (dialog_info_)
        {
            dialog_.handle(input, feedback);
            if (!dialog_.is_open())
                dialog_info_ = false;
            return;
        }
        const bool hold = remove_kind_ != kItemRemoveHome && dialog_.focus() == 1;
        if (hold &&
            (input.is_pressed(Action::confirm) || (input.held & action_bit(Action::confirm)) != 0))
        {
            const float was = remove_hold_;
            remove_hold_ += dt;
            if (remove_hold_ >= kHoldToDelete)
            {
                dialog_.close(feedback);
                remove_hold_ = 0.0f;
                do_remove(feedback);
                return;
            }
            // The label counts up in tenths, so it changes as you hold.
            if (static_cast<int>(was * 10.0f) != static_cast<int>(remove_hold_ * 10.0f) ||
                was == 0.0f)
            {
                ui::DialogContent content = dialog_.content();
                content.buttons[1].label = delete_label(remove_hold_);
                dialog_.set_content(std::move(content));
            }
            return;
        }
        if (remove_hold_ > 0.0f)
        {
            // Let go too soon: nothing happens.
            remove_hold_ = 0.0f;
            ui::DialogContent content = dialog_.content();
            content.buttons[1].label = delete_label(0.0f);
            dialog_.set_content(std::move(content));
        }
        const ui::Event event = dialog_.handle(input, feedback);
        if (event == ui::Event::activated && dialog_.choice() == 1 &&
            remove_kind_ == kItemRemoveHome)
            do_remove(feedback);
    }

    void do_remove(app::Feedback &feedback)
    {
        if (remove_kind_ == kItemSelDelete)
        {
            remove_selected(feedback);
            return;
        }
        const Title *title = find_title(remove_id_);
        if (title == nullptr)
            return;
        if (remove_kind_ == kItemRemoveRom)
        {
            if (!remove_folder_.empty())
            {
                if (folder_delete_ || game_folder_to_delete(*title) != remove_folder_)
                {
                    show_note(false, "The game folder changed. Review the selection again.");
                    feedback.play(audio::Cue::error);
                    return;
                }
                auto request = std::make_shared<FolderDelete>();
                request->id = title->id;
                request->name = title->name;
                folder_delete_ = request;
                std::thread(
                    [request, path = remove_folder_]
                    {
                        request->ok = save::remove_tree(path);
                        request->done.store(true);
                    })
                    .detach();
                show_note(true, "Deleting " + title->name + "…");
                return;
            }
            // A game's file: ORION erases it itself, then looks again.
            struct stat info = {};
            if (::lstat(title->path.c_str(), &info) != 0 || !S_ISREG(info.st_mode) ||
                ::unlink(title->path.c_str()) != 0)
            {
                const int error = errno;
                if (title->source == library::Source::payload &&
                    (error == EPERM || error == EACCES || error == EROFS))
                    show_note(false, "The console denied deletion on this drive. The payload file "
                                     "is still there.");
                else
                    show_note(false, trf("Could not delete {0} ({1})",
                                         {title->path, std::strerror(error)}));
                feedback.play(audio::Cue::error);
                return;
            }
            removed_ids_.insert(title->id);
            tabs_changed();
            show_note(true, trf("Deleted {0}", {title->name}));
            feedback.play(audio::Cue::erase);
            return;
        }
        if (title->source == library::Source::installed)
        {
            start_uninstall(*title, feedback);
            return;
        }
        // ShadowMountPlus touches no game while one is open, and ORION is
        // one: the launch helper does it once ORION has closed, then opens
        // ORION again (payload/launcher, "@remove"). How it went comes back
        // in remove-result.txt, read when ORION starts (take_remove_result).
        const std::string self = own_title_id();
        const std::string &self_path = context_.library.self_path;
        std::string why;
        if (!sys::on_console())
            why = tr("not on a console");
        else if (self.empty() || self_path.empty())
            why = tr("Limitless could not identify its own folder");
        else
        {
            const std::string request = self + "\n@remove " +
                                        (remove_kind_ == kItemRemoveHome ? "home" : "erase") +
                                        "\t" + title->id + "\t" + one_line(title->name) +
                                        "\n@remove-result " + self_path + "/remove-result.txt\n";
            std::remove((self_path + "/remove-result.txt").c_str());
            why = send_helper(request);
        }
        if (!why.empty())
        {
            show_note(false, why == tr("not on a console")
                                 ? tr("Removing works on the console only")
                                 : trf("Could not remove {0}: {1}", {title->name, why}));
            feedback.play(audio::Cue::error);
            return;
        }
        launch_ok_ = true;
        launch_message_ =
            remove_kind_ == kItemRemoveHome
                ? trf("Removing {0}: Limitless closes now and opens again when it is done",
                      {title->name})
                : trf("Deleting {0}: Limitless closes now and opens again when it is done",
                      {title->name});
        launch_shown_ = 6.0f;
        launch_exit_ = 1.6f; // a moment longer: there is more to read
        launch_pending_ = 30.0f;
        feedback.play(audio::Cue::select);
    }

    struct FolderDelete
    {
        std::string id, name;
        std::atomic<bool> done{false};
        bool ok = false;
    };

    void follow_folder_delete(app::Feedback &feedback)
    {
        if (!folder_delete_ || !folder_delete_->done.load())
            return;
        const auto request = std::exchange(folder_delete_, nullptr);
        if (request->ok)
        {
            removed_ids_.insert(request->id);
            tabs_changed();
        }
        show_note(request->ok, request->ok ? "Deleted " + request->name
                                           : "Could not fully delete " + request->name);
        feedback.play(request->ok ? audio::Cue::erase : audio::Cue::error);
    }

    // What the launch helper did with a removal while ORION was closed: said
    // once, and the title taken off its tabs (a game left on the home screen
    // with its files waits on Hidden, or ORION would list it again).
    void take_remove_result()
    {
        const std::string &self_path = context_.library.self_path;
        std::string text;
        if (self_path.empty() || !save::read_file(self_path + "/remove-result.txt", &text, 4096) ||
            text.empty())
            return;
        std::remove((self_path + "/remove-result.txt").c_str());
        // "<home|erase> <0|1> <title ID>\t<message>"
        const std::size_t tab = text.find('\t');
        const std::string head = text.substr(0, tab);
        std::string message = tab == std::string::npos ? std::string() : text.substr(tab + 1);
        while (!message.empty() && (message.back() == '\n' || message.back() == '\r'))
            message.pop_back();
        const std::size_t first = head.find(' ');
        const std::size_t second = head.find(' ', first + 1);
        if (first == std::string::npos || second == std::string::npos)
            return;
        const std::string kind = head.substr(0, first);
        const bool ok = head.substr(first + 1, second - first - 1) == "1";
        const std::string id = head.substr(second + 1);
        const Title *title = find_title(id);
        const std::string name = title != nullptr ? title->name : id;
        if (!ok)
        {
            show_note(false, trf("Could not remove {0}: {1}", {name, message}));
            return;
        }
        if (kind == "home")
        {
            prefs_.set_title_hidden(id, true);
            save_prefs();
            show_note(true, trf("{0} left the home screen; it is on the Hidden tab", {name}));
        }
        else
        {
            removed_ids_.insert(id);
            show_note(true, trf("Deleted {0}", {name}));
        }
    }

    // What a game plays with, short: "Snes9x", "Porpoise".
    std::string player_label(const Title &title) const
    {
        const library::Player player = player_of(title);
        if (player.app == nullptr)
            return "";
        return player.core.empty() ? player.app->name : core_name(player.core);
    }

    // Play with…: Default (what it plays with when nothing is chosen), then
    // every emulator and core that can play it.
    // launch_after: the game is starting and has no emulator chosen yet; the
    // list is just the emulators, and the one picked is kept and started.
    // Move to tab…: the player's tabs (the one it is on marked Here), then
    // New tab…, in the place of the title's menu. At most a page of them: the
    // menu does not scroll.
    // While selecting, Options: where the ticked titles go, or stop.
    void open_selection_menu(app::Feedback &feedback)
    {
        menu_title_ = focused().id;
        if (selected_.empty())
        {
            show_note(false, tr("Tick titles with Cross first"));
            feedback.play(audio::Cue::error);
            return;
        }
        // What the ticked titles can do together (issue #30); Move to tab
        // keeps the tabs on a page of their own, as for one title.
        std::vector<ui::MenuItem> items;
        ui::MenuItem heading = menu_item(i18n::plural(static_cast<long long>(selected_.size()),
                                                      "{0} title ticked", "{0} titles ticked"));
        heading.disabled = true;
        items.push_back(heading);
        ui::MenuItem move =
            menu_item(prefs_.tabs.empty() ? tr("Move to a new tab…") : tr("Move to tab…"));
        move.tag = prefs_.tabs.empty() ? kItemNewTab : kItemMoveMenu;
        items.push_back(move);
        if (!prefs_.tabs.empty())
        {
            ui::MenuItem copy = menu_item(tr("Also show in…"));
            copy.tag = kItemCopyMenu;
            items.push_back(copy);
        }
        ui::MenuItem star = menu_item(all_favourites(selected_) ? tr("Remove from Favourites")
                                                                : tr("Add to Favourites"));
        star.tag = kItemSelFavourite;
        items.push_back(star);
        ui::MenuItem hide =
            menu_item(active_key() == kHiddenTab ? tr("Show titles") : tr("Hide titles"));
        hide.tag = kItemSelHide;
        items.push_back(hide);
        ui::MenuItem label = menu_item(tr("Label…"));
        label.tag = kItemLabelMenu;
        items.push_back(label);
        ui::MenuItem all =
            menu_item(every_ticked() ? tr("Untick all") : tr("Tick all in this tab"));
        all.tag = kItemSelAll;
        items.push_back(all);
        ui::MenuItem line;
        line.separator = true;
        items.push_back(line);
        if (removable_count() > 0)
        {
            ui::MenuItem remove = menu_item(tr("Delete…"));
            remove.tag = kItemSelDelete;
            remove.danger = true;
            items.push_back(remove);
        }
        ui::MenuItem done = menu_item(tr("Stop selecting"));
        done.tag = kItemSelectDone;
        items.push_back(done);
        menu_.set_items(std::move(items));
        menu_.open(grid_.cell_rect(grid_.focus()), feedback);
        menu_.set_focus(1); // the first action, under the heading
    }

    // What a menu item acts on: the ticked titles while selecting, else the
    // one whose menu it is.
    std::vector<std::string> menu_targets() const
    {
        if (selecting_ && !selected_.empty())
            return {selected_.begin(), selected_.end()};
        return {menu_title_};
    }

    // Done with the ticked titles: the note says what became of them.
    void finish_selection(const std::string &note)
    {
        show_note(true, note);
        selecting_ = false;
        selected_.clear();
    }

    bool all_favourites(const std::unordered_set<std::string> &ids) const
    {
        return std::all_of(ids.begin(), ids.end(),
                           [&](const std::string &id) { return favourite_of(id); });
    }

    // Whether every title the tab shows is ticked.
    bool every_ticked() const
    {
        for (const int index : view_)
        {
            if (selected_.count(titles()[static_cast<std::size_t>(index)].id) == 0)
                return false;
        }
        return !view_.empty();
    }

    // Square while selecting: every title in the tab, or none again.
    void tick_all(app::Feedback &feedback)
    {
        if (every_ticked())
            selected_.clear();
        else
        {
            for (const int index : view_)
                selected_.insert(titles()[static_cast<std::size_t>(index)].id);
        }
        feedback.play(audio::Cue::toggle);
        rebuild();
    }

    // The ticked titles Delete… can take: the others are kept, and said so.
    int removable_count() const
    {
        int count = 0;
        for (const std::string &id : selected_)
        {
            const Title *title = find_title(id);
            if (title != nullptr && removable_together(*title))
                ++count;
        }
        return count;
    }

    // A game's file and an ELF are erased here, and an installed app goes to
    // the system's uninstall one after another. A ShadowMountPlus title is
    // removed while ORION is closed, one per close: it keeps Remove… of its own.
    bool removable_together(const Title &title) const
    {
        return removable(title) && (title.is_rom() || title.source == library::Source::payload ||
                                    title.source == library::Source::installed);
    }

    void ask_remove_selected(app::Feedback &feedback)
    {
        const int count = removable_count();
        if (count == 0)
            return;
        remove_kind_ = kItemSelDelete;
        remove_id_.clear();
        remove_hold_ = 0.0f;
        ui::DialogContent content;
        content.icon = ui::StatusKind::danger;
        content.title = i18n::plural(count, "Delete {0} title?", "Delete {0} titles?");
        std::string names;
        int listed = 0;
        for (const std::string &id : selected_)
        {
            const Title *title = find_title(id);
            if (title == nullptr || !removable_together(*title))
                continue;
            if (++listed > 6)
            {
                names += "…\n";
                break;
            }
            names += title->name + "\n";
        }
        const int kept = static_cast<int>(selected_.size()) - count;
        content.body =
            names + tr("Game files and ELF files are erased; installed apps are uninstalled by the "
                       "console. Saved data stays.\nThis cannot be undone.");
        if (kept > 0)
            content.body += "\n" + i18n::plural(kept,
                                                "{0} ticked title is not deleted here: it has "
                                                "Remove… in its own menu.",
                                                "{0} ticked titles are not deleted here: they "
                                                "have Remove… in their own menus.");
        content.buttons = {{tr("Cancel")}, {delete_label(0.0f), ui::ButtonKind::primary, true}};
        content.default_button = 0;
        dialog_.open(std::move(content), feedback);
    }

    void remove_selected(app::Feedback &feedback)
    {
        int erased = 0;
        int failed = 0;
        std::vector<std::string> uninstall;
        for (const std::string &id : selected_)
        {
            const Title *title = find_title(id);
            if (title == nullptr || !removable_together(*title))
                continue;
            if (title->source == library::Source::installed)
            {
                uninstall.push_back(title->id);
                continue;
            }
            struct stat info = {};
            if (::stat(title->path.c_str(), &info) != 0 || !S_ISREG(info.st_mode) ||
                std::remove(title->path.c_str()) != 0)
            {
                ++failed;
                continue;
            }
            removed_ids_.insert(title->id);
            ++erased;
        }
        selecting_ = false;
        selected_.clear();
        if (erased > 0)
            tabs_changed();
        // The system takes one uninstall at a time: the rest wait their turn
        // (follow_uninstall starts the next).
        uninstall_queue_.insert(uninstall_queue_.end(), uninstall.begin(), uninstall.end());
        next_uninstall(feedback);
        std::string note = i18n::plural(erased, "{0} file deleted", "{0} files deleted");
        if (!uninstall.empty())
            note += "   ·   " + i18n::plural(static_cast<long long>(uninstall.size()),
                                             "{0} app to uninstall", "{0} apps to uninstall");
        if (failed > 0)
            note += "   ·   " +
                    i18n::plural(failed, "{0} could not be deleted", "{0} could not be deleted");
        show_note(failed == 0, note);
        feedback.play(failed == 0 ? audio::Cue::erase : audio::Cue::error);
    }

    // The next app waiting to be uninstalled, once nothing else is going on.
    void next_uninstall(app::Feedback &feedback)
    {
        while (!uninstall_queue_.empty() && uninstall_token_.empty() && !package_server_.running())
        {
            const std::string id = std::move(uninstall_queue_.front());
            uninstall_queue_.pop_front();
            if (const Title *title = find_title(id))
            {
                start_uninstall(*title, feedback);
                return;
            }
        }
    }

    void stop_selecting()
    {
        selecting_ = false;
        selected_.clear();
        rebuild();
    }

    // Move within this tab: the tab takes its own order (the one showing
    // now, to begin with), and the direction buttons carry the title
    // through it. Cross keeps it there, Circle puts everything back.
    void start_arranging(app::Feedback &feedback)
    {
        const std::string key = active_key();
        arrange_sort_was_ = prefs_.tab_sort(key);
        const std::vector<std::string> *order = prefs_.title_order(key);
        arrange_order_was_ = order != nullptr ? *order : std::vector<std::string>();
        std::vector<std::string> ids;
        for (const int index : view_)
            ids.push_back(titles()[static_cast<std::size_t>(index)].id);
        prefs_.set_title_order(key, ids);
        prefs_.set_tab_sort(key, "custom");
        arranged_id_ = menu_title_;
        arranging_ = true;
        sync_sort();
        rebuild();
        show_note(true,
                  tr("The direction buttons move it, Cross keeps it there, Circle puts it back"));
        feedback.play(audio::Cue::select);
    }

    void update_arrange(const InputFrame &input, app::Feedback &feedback)
    {
        const std::string key = active_key();
        if (input.is_pressed(Action::confirm) || input.is_pressed(Action::back))
        {
            const bool keep = input.is_pressed(Action::confirm);
            if (!keep)
            {
                prefs_.set_title_order(key, arrange_order_was_);
                prefs_.set_tab_sort(key, arrange_sort_was_);
            }
            arranging_ = false;
            save_prefs();
            sync_sort();
            rebuild();
            feedback.play(keep ? audio::Cue::place : audio::Cue::back);
            return;
        }
        const std::vector<std::string> *order = prefs_.title_order(key);
        if (order == nullptr || input.nav == Direction::none)
            return;
        std::vector<std::string> ids = *order;
        const auto at = std::find(ids.begin(), ids.end(), arranged_id_);
        if (at == ids.end())
            return;
        const int columns = view() == View::grid ? std::max(1, grid_.columns()) : 1;
        const int step = input.nav == Direction::left    ? -1
                         : input.nav == Direction::right ? 1
                         : input.nav == Direction::up    ? -columns
                                                         : columns;
        const int from = static_cast<int>(at - ids.begin());
        const int to = from + step;
        if (to < 0 || to >= static_cast<int>(ids.size()))
        {
            ui::refuse(feedback, grid_.style, input, arrange_refusal_, 0.0f);
            return;
        }
        std::string carried = std::move(ids[static_cast<std::size_t>(from)]);
        ids.erase(ids.begin() + from);
        ids.insert(ids.begin() + to, std::move(carried));
        prefs_.set_title_order(key, std::move(ids));
        rebuild();
        feedback.play(audio::Cue::focus);
    }

    // ---- menus of tabs and labels, a page at a time ----

    // Back… first when this is not the first page, for the caller's entries
    // from .first to .second; page_end then adds More… when more follow.
    std::pair<int, int> page_begin(std::vector<ui::MenuItem> &items, PagedMenu which, int total)
    {
        paged_ = which;
        menu_page_ = std::clamp(menu_page_, 0, std::max(0, (total - 1) / kMenuPage));
        if (menu_page_ > 0)
        {
            ui::MenuItem less = menu_item(tr("Back…"));
            less.tag = kItemPageLess;
            items.push_back(less);
        }
        page_focus_ = static_cast<int>(items.size());
        const int begin = menu_page_ * kMenuPage;
        return {begin, std::min(total, begin + kMenuPage)};
    }

    static void page_end(std::vector<ui::MenuItem> &items, int end, int total)
    {
        if (end >= total)
            return;
        ui::MenuItem more = menu_item(tr("More…"));
        more.tag = kItemPageMore;
        items.push_back(more);
    }

    // A paged menu opened again on its next or previous page: the focus on
    // its first entry there.
    void show_page(bool turning, int focus, app::Feedback &feedback)
    {
        menu_.open(grid_.cell_rect(grid_.focus()), feedback);
        if (turning)
            menu_.set_focus(page_focus_);
        else if (focus > 0)
            menu_.set_focus(focus);
    }

    void turn_page(int tag, app::Feedback &feedback)
    {
        menu_page_ += tag == kItemPageMore ? 1 : -1;
        switch (paged_)
        {
        case PagedMenu::move:
            open_tab_menu(feedback, true);
            break;
        case PagedMenu::copy:
            open_copy_menu(feedback, true);
            break;
        case PagedMenu::label:
            open_label_menu(feedback, true);
            break;
        case PagedMenu::place:
            ask_tab_place(new_tab_key_, feedback, true);
            break;
        case PagedMenu::none:
            break;
        }
    }

    void open_tab_menu(app::Feedback &feedback, bool turning = false)
    {
        if (!turning)
            menu_page_ = 0;
        // Ticked titles: a tab one of them is already on is no reason to
        // refuse the others, so none is marked Here.
        const bool several = selecting_ && !selected_.empty();
        const orion::CustomTab *placed = several ? nullptr : prefs_.placement(menu_title_);
        std::vector<ui::MenuItem> items;
        if (several)
        {
            ui::MenuItem heading =
                menu_item(i18n::plural(static_cast<long long>(selected_.size()),
                                       "Move {0} title to", "Move {0} titles to"));
            heading.disabled = true;
            items.push_back(heading);
        }
        // The built-in shelves first: a homebrew app can sit with the games.
        const Title *title = find_title(menu_title_);
        std::string shelf_now = several ? std::string() : prefs_.placed_shelf(menu_title_);
        if (!several && shelf_now.empty() && placed == nullptr && title != nullptr)
            shelf_now = shelf_key_of(*title);
        for (std::size_t i = 0; i < std::size(kShelves); ++i)
        {
            const std::string key = kShelves[i].key;
            if (key != "games" && key != "homebrew" && key != "media")
                continue;
            const bool here = key == shelf_now;
            ui::MenuItem item = menu_item(tab_label(key, tr(kShelves[i].name)));
            item.tag = kItemShelf + static_cast<int>(i);
            item.disabled = here;
            item.shortcut = here ? tr("Here") : "";
            items.push_back(item);
        }
        const int total = static_cast<int>(prefs_.tabs.size());
        const auto [begin, end] = page_begin(items, PagedMenu::move, total);
        for (int i = begin; i < end; ++i)
        {
            const orion::CustomTab &tab = prefs_.tabs[static_cast<std::size_t>(i)];
            const bool here = placed != nullptr && placed->id == tab.id;
            ui::MenuItem item = menu_item(tab.name);
            item.tag = kItemMove + i;
            item.disabled = here;
            item.shortcut = here ? tr("Here") : "";
            items.push_back(item);
        }
        page_end(items, end, total);
        ui::MenuItem line;
        line.separator = true;
        items.push_back(line);
        ui::MenuItem fresh = menu_item(tr("New tab…"));
        fresh.tag = kItemNewTab;
        items.push_back(fresh);
        menu_.set_items(std::move(items));
        show_page(turning, several ? 1 : 0,
                  feedback); // several: the first place, under the heading
    }

    // The tab the library shows where this title is a copy (issue #24), or
    // nullptr: anywhere else, Remove is about where it was moved.
    const orion::CustomTab *copy_tab_here(const std::string &title) const
    {
        const std::string key = active_key();
        if (key.rfind("tab:", 0) != 0 || !prefs_.copied_to(title, key.substr(4)))
            return nullptr;
        return prefs_.tab(key.substr(4));
    }

    // Also show in…: the player's tabs. For one title, the tab it was moved
    // to is Here and the ones it shows on too are marked; choosing one of
    // those takes it off again. Ticked titles are all shown on the tab chosen.
    void open_copy_menu(app::Feedback &feedback, bool turning = false)
    {
        if (!turning)
            menu_page_ = 0;
        const bool several = selecting_ && !selected_.empty();
        const orion::CustomTab *placed = several ? nullptr : prefs_.placement(menu_title_);
        std::vector<ui::MenuItem> items;
        ui::MenuItem heading =
            menu_item(several ? i18n::plural(static_cast<long long>(selected_.size()),
                                             "Show {0} title in", "Show {0} titles in")
                              : tr("Also show in"));
        heading.disabled = true;
        items.push_back(heading);
        const int total = static_cast<int>(prefs_.tabs.size());
        const auto [begin, end] = page_begin(items, PagedMenu::copy, total);
        for (int i = begin; i < end; ++i)
        {
            const orion::CustomTab &tab = prefs_.tabs[static_cast<std::size_t>(i)];
            const bool here = placed != nullptr && placed->id == tab.id;
            const bool shown = !several && prefs_.copied_to(menu_title_, tab.id);
            ui::MenuItem item = menu_item(tab.name);
            item.tag = kItemCopy + i;
            item.disabled = here;
            item.shortcut = here ? tr("Here") : shown ? tr("Shown") : "";
            items.push_back(item);
        }
        page_end(items, end, total);
        menu_.set_items(std::move(items));
        show_page(turning, 1, feedback);
    }

    void copy_chosen(int index, app::Feedback &feedback)
    {
        if (index < 0 || index >= static_cast<int>(prefs_.tabs.size()))
            return;
        const orion::CustomTab tab = prefs_.tabs[static_cast<std::size_t>(index)];
        const bool several = selecting_ && !selected_.empty();
        if (!several && prefs_.copied_to(menu_title_, tab.id))
        {
            prefs_.uncopy(menu_title_, tab.id);
            show_note(true, trf("Not shown in {0} any more", {tab.name}));
        }
        else
        {
            int added = 0;
            for (const std::string &id : menu_targets())
                added += prefs_.copy_to(id, tab.id) ? 1 : 0;
            const std::string note = several ? i18n::plural(added, "{0} title is shown in {1} too",
                                                            "{0} titles are shown in {1} too")
                                             : trf("Shown in {0} too", {tab.name});
            if (several)
                finish_selection(i18n::fill(note, {std::to_string(added), tab.name}));
            else
                show_note(true, note);
        }
        save_prefs();
        tabs_changed();
        feedback.play(audio::Cue::place);
    }

    void open_player_menu(app::Feedback &feedback, bool launch_after = false)
    {
        const Title *title = find_title(menu_title_);
        if (title == nullptr)
            return;
        launch_after_pick_ = launch_after;
        const std::string chosen = prefs_.game_player(title->id);
        std::vector<ui::MenuItem> items;
        if (launch_after)
        {
            const std::vector<library::Player> players =
                library::players_for(context_.library.emulator, *title);
            for (std::size_t i = 0; i < players.size() && i < 60; ++i)
            {
                ui::MenuItem item = menu_item(players[i].label);
                item.tag = kItemPlayer + 1 + static_cast<int>(i);
                items.push_back(item);
            }
            menu_.set_items(std::move(items));
            menu_.open(hub_mode_ == -2 ? grid_.cell_rect(grid_.focus()) : Rect{728, 876, 300, 64},
                       feedback);
            show_note(
                true,
                trf("Which emulator for {0}? Limitless remembers; Options, Play with… changes it",
                    {title->name}));
            return;
        }
        // The default, as it would be without a choice.
        std::string usual;
        {
            const library::EmulatorApp *app = context_.library.emulator.app_of(*title);
            if (app != nullptr)
                usual = app->key == "retroarch" ? "RetroArch · " + core_name(core_for(*title))
                                                : app->name;
        }
        ui::MenuItem standard = menu_item(trf("Default ({0})", {usual}));
        standard.tag = kItemPlayer;
        standard.shortcut = chosen.empty() ? tr("Now") : "";
        items.push_back(standard);
        ui::MenuItem line;
        line.separator = true;
        items.push_back(line);
        const std::vector<library::Player> players =
            library::players_for(context_.library.emulator, *title);
        for (std::size_t i = 0; i < players.size() && i < 60; ++i)
        {
            ui::MenuItem item = menu_item(players[i].label);
            item.tag = kItemPlayer + 1 + static_cast<int>(i);
            item.shortcut = players[i].key == chosen ? tr("Now") : "";
            items.push_back(item);
        }
        menu_.set_items(std::move(items));
        menu_.open(grid_.cell_rect(grid_.focus()), feedback);
    }

    void update_menu(const InputFrame &input, app::Feedback &feedback)
    {
        if (local_open_)
        {
            if (local_work_)
                return;
            if (input.is_pressed(Action::back))
            {
                if (local_actions_)
                    show_local_files(feedback);
                else if (!local_dir_.empty())
                    activate_local_item(local_up, feedback);
                else
                {
                    local_open_ = false;
                    menu_.close(feedback);
                    menu_.style.width = 420.0f;
                }
                return;
            }
            const int tag = menu_.items()[static_cast<std::size_t>(menu_.focus())].tag;
            if (!local_actions_ && !local_dir_.empty() && tag >= local_entry &&
                input.is_pressed(Action::west))
            {
                local_entry_actions(tag - local_entry, feedback);
                return;
            }
            if (menu_.handle(input, feedback) == ui::Event::activated)
                activate_local_item(menu_.items()[static_cast<std::size_t>(menu_.focus())].tag,
                                    feedback);
            return;
        }
        if (menu_.handle(input, feedback) != ui::Event::activated)
        {
            // Backed out of the emulator question: the game does not start.
            if (!menu_.is_open())
            {
                launch_after_pick_ = false;
                install_browsing_ = false;
                // Backing out of a background's folder goes up a folder,
                // and out of the places, back to Settings that opened it.
                if (picking_background_ && background_from_settings_)
                {
                    if (!pick_dir_.empty())
                    {
                        pick_dir_ = parent_pick_dir();
                        pick_page_ = 0;
                        open_picture_menu(feedback);
                    }
                    else
                        back_to_settings(feedback);
                }
            }
            return;
        }
        const int tag = menu_.items()[static_cast<std::size_t>(menu_.focus())].tag;
        if (menu_.is_open())
            menu_.close(feedback);
        if (tag >= kItemRetroOption &&
            tag < kItemRetroOption + static_cast<int>(std::size(kRetroOptions)))
        {
            if (const auto *title = find_title(menu_title_))
            {
                auto values = retro_settings(*title);
                auto &option = values[tag - kItemRetroOption];
                option = option == '-' ? '1' : option == '1' ? '0' : '-';
                const auto path = retro_settings_path(*title);
                if (path.empty() || !save::ensure_directory(path.substr(0, path.rfind('/'))) ||
                    !save::write_atomic(path, values).empty())
                    show_note(false, "Could not save RetroArch game settings.");
                open_retro_settings(*title, feedback);
            }
            return;
        }
        if (tag >= kItemCopyGameSettings && !game_profile_id_.empty())
        {
            const auto index = static_cast<std::size_t>(tag - kItemCopyGameSettings);
            if (index < game_profile_copy_sources_.size())
            {
                game_profile_message_ = game_profile_.copy_from(game_profile_copy_sources_[index]);
                if (game_profile_message_.empty())
                {
                    game_profile_message_ =
                        "Settings copied. Select Save Game Settings to apply them.";
                    feedback.play(audio::Cue::select);
                }
                else
                    feedback.play(audio::Cue::error);
            }
            return;
        }
        if (install_item(tag, feedback) || found_item(tag, feedback))
            return;
        // Before the ranges below, which take any tag past theirs.
        if (tag >= kItemCopy && tag < kItemCopy + static_cast<int>(prefs_.tabs.size()))
        {
            copy_chosen(tag - kItemCopy, feedback);
            return;
        }
        if (tag == kItemPageMore || tag == kItemPageLess)
        {
            turn_page(tag, feedback);
            return;
        }
        if (tag == kItemCopyMenu)
        {
            open_copy_menu(feedback);
            return;
        }
        if (tag == kItemUncopy)
        {
            if (const orion::CustomTab *shown = copy_tab_here(menu_title_))
            {
                const std::string name = shown->name;
                prefs_.uncopy(menu_title_, shown->id);
                save_prefs();
                tabs_changed();
                show_note(true, trf("Not shown in {0} any more", {name}));
                feedback.play(audio::Cue::place);
            }
            return;
        }
        if (tag >= kItemTabPlace && tag <= kItemTabPlace + static_cast<int>(place_keys_.size()))
        {
            const int at = tag - kItemTabPlace;
            if (at > 0)
                prefs_.set_tab_parent(new_tab_key_, place_keys_[static_cast<std::size_t>(at - 1)]);
            tabs_changed();
            feedback.play(audio::Cue::place);
            return;
        }

        if (tag == kItemLaunch)
        {
            launch(menu_title_, feedback);
            return;
        }
        if (tag == kItemHubContent)
        {
            open_details(menu_title_, feedback, orion::TitleDetails::Page::content);
            return;
        }
        if (tag == kItemDetails)
        {
            open_details(menu_title_, feedback);
            return;
        }
        if (tag == kItemRemove)
        {
            open_remove_menu(feedback);
            return;
        }
        if (tag == kItemRemoveHome || tag == kItemRemoveErase || tag == kItemRemoveRom)
        {
            ask_remove(tag, feedback);
            return;
        }
        if (tag == kItemFavourite)
        {
            toggle_favourite(menu_title_, feedback);
            return;
        }
        if (tag == kItemPlayWith)
        {
            open_player_menu(feedback);
            return;
        }
        if (tag == kItemMoveMenu)
        {
            open_tab_menu(feedback);
            return;
        }
        if (tag == kItemLabelMenu)
        {
            open_label_menu(feedback);
            return;
        }
        if (tag == kItemNewLabel)
        {
            start_typing(Typing::new_label_for_title, "");
            feedback.play(audio::Cue::modal_open);
            return;
        }
        if (tag >= kItemLabelBuiltin &&
            tag - kItemLabelBuiltin < static_cast<int>(every_label().size()))
        {
            const std::string id =
                every_label()[static_cast<std::size_t>(tag - kItemLabelBuiltin)].id;
            for (const std::string &title : menu_targets())
                prefs_.set_title_label(title, id);
            if (selecting_)
                finish_selection(tr("Label changed"));
            save_prefs();
            context_.kinds_changed = true; // GAME makes it a game, HOMEBREW homebrew
            rebuild();
            feedback.play(audio::Cue::place);
            return;
        }
        if (tag == kItemLabelOwn ||
            (tag >= kItemLabel && tag - kItemLabel < static_cast<int>(custom_labels().size())))
        {
            const std::string id =
                tag == kItemLabelOwn
                    ? std::string()
                    : custom_labels()[static_cast<std::size_t>(tag - kItemLabel)]->id;
            for (const std::string &title : menu_targets())
                prefs_.set_title_label(title, id);
            if (selecting_)
                finish_selection(tr("Label changed"));
            save_prefs();
            context_.kinds_changed = true; // a built-in label's kind goes with it
            rebuild();
            feedback.play(audio::Cue::place);
            return;
        }
        if (tag >= kItemPlayer && tag < kItemPlayer + 100)
        {
            const Title *title = find_title(menu_title_);
            if (title == nullptr)
                return;
            const std::vector<library::Player> players =
                library::players_for(context_.library.emulator, *title);
            const int choice = tag - kItemPlayer - 1;
            prefs_.set_game_player(title->id,
                                   choice >= 0 && choice < static_cast<int>(players.size())
                                       ? players[static_cast<std::size_t>(choice)].key
                                       : std::string());
            tabs_changed();
            if (std::exchange(launch_after_pick_, false))
            {
                launch(title->id, feedback);
                return;
            }
            show_note(true, trf("{0} plays with {1}", {title->name, player_label(*title)}));
            feedback.play(audio::Cue::select);
            return;
        }
        if (tag == kItemPicture || tag == kItemMusic)
        {
            picking_music_ = tag == kItemMusic;
            picking_background_ = false;
            pick_dir_.clear();
            pick_page_ = 0;
            open_picture_menu(feedback);
            return;
        }
        if (tag == kItemOwnMusic)
        {
            use_own_music(feedback);
            return;
        }
        if (tag == kItemOwnPicture)
        {
            use_own_picture(feedback);
            return;
        }
        if (tag == kItemFindArt)
        {
            find_other_art(feedback);
            return;
        }
        if (tag == kItemContinue)
        {
            if (pull_romm_state(menu_title_, feedback))
                return;
            continue_next_ = true;
            launch(menu_title_, feedback);
            continue_next_ = false;
            return;
        }
        if (tag == kItemFindArtName)
        {
            const Title *title = find_title(menu_title_);
            if (title == nullptr)
                return;
            start_typing(Typing::art_name, title->own_name.empty() ? title->name : title->own_name);
            feedback.play(audio::Cue::modal_open);
            return;
        }
        if (tag == kItemPickUp || tag == kItemPickMore || tag == kItemPickLess ||
            (tag >= kItemPickPlace && tag < kItemPickDir) ||
            (tag >= kItemPickDir && tag < kItemPickFile))
        {
            if (tag == kItemPickMore)
                ++pick_page_;
            else if (tag == kItemPickLess)
                pick_page_ = std::max(0, pick_page_ - 1);
            else
            {
                pick_page_ = 0;
                if (tag == kItemPickUp)
                    pick_dir_ = parent_pick_dir();
                else if (tag < kItemPickDir)
                    pick_dir_ = pick_places_[static_cast<std::size_t>(tag - kItemPickPlace)].second;
                else
                    pick_dir_ += "/" + pick_dirs_[static_cast<std::size_t>(tag - kItemPickDir)];
            }
            open_picture_menu(feedback);
            return;
        }
        if (tag >= kItemPickFile)
        {
            const std::string file =
                pick_dir_ + "/" + pick_files_[static_cast<std::size_t>(tag - kItemPickFile)];
            if (picking_music_)
                choose_music(file, feedback);
            else if (picking_background_ && picking_background_video_)
            {
                const auto &state = context_.library.state_dir;
                if (!orion::valid_art_dir(file) || state.empty() ||
                    !save::write_atomic(state + "/background-video-path.txt", file).empty())
                {
                    show_note(false, "Could not save the video selection.");
                    open_picture_menu(feedback);
                }
                else
                {
                    prefs_.background_video = true;
                    save_prefs();
                    failed_background_path_.clear();
                    background_video_check_ = 0.0f;
                    update_background_video(0.0f);
                    back_to_settings(feedback);
                }
            }
            else if (picking_background_)
            {
                // Taken: back where the browser was opened from; refused (the
                // note says why): the same folder, to pick another.
                const int version = context_.wallpaper_version;
                choose_background(file, feedback);
                if (context_.wallpaper_version != version)
                    back_to_settings(feedback);
                else
                    open_picture_menu(feedback);
            }
            else
                choose_picture(file, feedback);
            return;
        }
        if (tag == kItemRename)
        {
            const Title *title = find_title(menu_title_);
            if (title == nullptr)
                return;
            start_typing(Typing::rename_title, title->name);
            feedback.play(audio::Cue::modal_open);
            return;
        }
        if (tag == kItemHdArt)
        {
            const Title *title = find_title(menu_title_);
            if (title == nullptr)
                return;
            if (!sys::on_console())
            {
                show_note(false, tr("Pictures are downloaded on the console"));
                feedback.play(audio::Cue::error);
                return;
            }
            if (title->is_rom())
            {
                if (!art_.running())
                    arm_grid();
                if (art_.running() ||
                    !art_.start({art_job(*title)}, context_.library.state_dir + "/art.txt"))
                {
                    show_note(false, tr("Box art is downloading; try again when it is done"));
                    feedback.play(audio::Cue::error);
                    return;
                }
                art_manual_ = true;
                show_note(true, trf("Looking for box art for {0}…", {title->name}));
            }
            else
            {
                const std::string folder = icon_folder();
                std::remove((folder + "/" + title->id + ".png").c_str());
                std::remove((folder + "/" + title->id + ".none").c_str());
                if (!start_icon_copies({title->id}))
                {
                    show_note(false, tr("Pictures are being copied; try again in a moment"));
                    feedback.play(audio::Cue::error);
                    return;
                }
                show_note(true, trf("Copying the home screen's picture of {0}…", {title->name}));
            }
            feedback.play(audio::Cue::select);
            return;
        }
        if (tag == kItemHide)
        {
            const bool hide = !prefs_.title_hidden(menu_title_);
            const Title *title = find_title(menu_title_);
            const std::string name = title != nullptr ? title->name : menu_title_;
            if (!prefs_.set_title_hidden(menu_title_, hide))
            {
                feedback.play(audio::Cue::error);
                return;
            }
            tabs_changed();
            show_note(true, hide ? trf("{0} is hidden: it is on the Hidden tab, at the end", {name})
                                 : trf("{0} is back on its shelves", {name}));
            feedback.play(audio::Cue::select);
            return;
        }
        if (tag == kItemSelect)
        {
            selecting_ = true;
            selected_ = {menu_title_};
            rebuild();
            show_note(true, tr("Cross ticks titles, Square ticks them all, Options acts on them, "
                               "Circle is done"));
            feedback.play(audio::Cue::select);
            return;
        }
        if (tag == kItemSelFavourite)
        {
            const bool star = !all_favourites(selected_);
            for (const std::string &id : selected_)
            {
                const auto found = std::find(favourites_.begin(), favourites_.end(), id);
                if (star && found == favourites_.end())
                    favourites_.push_back(id);
                else if (!star && found != favourites_.end())
                    favourites_.erase(found);
            }
            library::save_favourites(context_.library.state_dir, favourites_);
            const long long count = static_cast<long long>(selected_.size());
            finish_selection(
                star ? i18n::plural(count, "{0} title starred", "{0} titles starred")
                     : i18n::plural(count, "{0} title unstarred", "{0} titles unstarred"));
            rebuild();
            feedback.play(star ? audio::Cue::favorite_on : audio::Cue::favorite_off);
            return;
        }
        if (tag == kItemSelHide)
        {
            // On Hidden they go back where they were; anywhere else, to Hidden.
            const bool hide = active_key() != kHiddenTab;
            int changed = 0;
            for (const std::string &id : selected_)
                changed += prefs_.set_title_hidden(id, hide) ? 1 : 0;
            finish_selection(hide ? i18n::plural(changed, "{0} title hidden", "{0} titles hidden")
                                  : i18n::plural(changed, "{0} title is back on its shelves",
                                                 "{0} titles are back on their shelves"));
            tabs_changed();
            feedback.play(audio::Cue::select);
            return;
        }
        if (tag == kItemSelAll)
        {
            tick_all(feedback);
            return;
        }
        if (tag == kItemSelDelete)
        {
            ask_remove_selected(feedback);
            return;
        }
        if (tag == kItemSelectDone)
        {
            stop_selecting();
            feedback.play(audio::Cue::back);
            return;
        }
        if (tag == kItemArrange)
        {
            start_arranging(feedback);
            return;
        }
        if (tag == kItemNewTab)
        {
            start_typing(Typing::new_tab_for_title, "");
            feedback.play(audio::Cue::modal_open);
            return;
        }
        // The ticked titles move together; else the one whose menu it is.
        std::vector<std::string> moving = {menu_title_};
        if (selecting_ && !selected_.empty())
            moving.assign(selected_.begin(), selected_.end());
        for (const std::string &id : moving)
        {
            if (tag == kItemUnplace)
                prefs_.unplace(id);
            else if (tag >= kItemMove && tag - kItemMove < static_cast<int>(prefs_.tabs.size()))
                prefs_.place(id, prefs_.tabs[static_cast<std::size_t>(tag - kItemMove)].id);
            else if (tag >= kItemShelf && tag - kItemShelf < static_cast<int>(std::size(kShelves)))
            {
                // Its own shelf: back where it belongs, no move kept.
                const std::string key = kShelves[static_cast<std::size_t>(tag - kItemShelf)].key;
                const Title *title = find_title(id);
                if (title != nullptr && key == shelf_key_of(*title))
                    prefs_.unplace(id);
                else
                    prefs_.place(id, key);
            }
        }
        if (selecting_ && moving.size() > 1)
        {
            show_note(true, i18n::plural(static_cast<long long>(moving.size()), "{0} title moved",
                                         "{0} titles moved"));
            selecting_ = false;
            selected_.clear();
        }
        save_prefs();
        rebuild_tabs(active_key());
        rebuild();
        feedback.play(audio::Cue::place);
    }

    // An ELF program goes to the console's ELF loader, as a jailbreak's
    // payloads do; it runs beside ORION, which stays open.
    void send_program(const Title &title, app::Feedback &feedback)
    {
        std::string elf;
        if (!sys::on_console())
        {
            show_note(false, tr("Programs are sent on the console"));
            feedback.play(audio::Cue::error);
            return;
        }
        if (!save::read_file(title.path, &elf, 64u << 20) || elf.size() < 4 ||
            elf.compare(0, 4,
                        "\x7f"
                        "ELF") != 0)
        {
            show_note(false, trf("{0} is not an ELF program Limitless can read", {title.name}));
            feedback.play(audio::Cue::error);
            return;
        }
        // Whether the loader took it comes back (follow_program) and goes to
        // the log: a program that never starts is otherwise a mystery (#15).
        auto sent = std::make_shared<std::atomic<int>>(-1);
        program_sent_ = sent;
        program_name_ = title.name;
        program_id_ = title.id;
        log_launch(title, "program " + title.path + " (" + std::to_string(elf.size()) +
                              " bytes): sending it to the ELF loader on 127.0.0.1:" +
                              std::to_string(kLoaderPort));
        std::thread([elf = std::move(elf), sent]()
                    { sent->store(sys::send_payload(elf, kLoaderPort)); })
            .detach();
        show_note(true, trf("{0} is sent to the ELF loader", {title.name}));
        feedback.play(audio::Cue::select);
    }

    // The loader's answer to a program sent: said only when it refused.
    void follow_program(app::Feedback &feedback)
    {
        if (!program_sent_ || program_sent_->load() < 0)
            return;
        const int error = program_sent_->load();
        program_sent_.reset();
        // In launch.txt, which the logs ZIP on the key page carries.
        if (const Title *title = find_title(program_id_))
            log_launch(*title, error == 0 ? std::string("the ELF loader took it")
                                          : "the ELF loader did not take it: errno " +
                                                std::to_string(error));
        payload_activity_ =
            error == 0 ? "Loader accepted " + program_name_ : "Loader rejected " + program_name_;
        if (error == 0)
            return;
        show_note(false, trf("No ELF loader took {0} (errno {1}): is one running on port 9021?",
                             {program_name_, std::to_string(error)}));
        feedback.play(audio::Cue::error);
    }

    std::string return_selection(const Title &title) const
    {
        return title.id + "\nv8 " + std::to_string(hub_mode_) + " " + std::to_string(hub_storage_) +
               " " + (hub_reverse_ ? "1" : "0") + "\n" + query_;
    }

    // A title cannot start while ORION is in front (the system refuses with
    // 0x8094000f), so the launch is handed over: the title goes into
    // <state_dir>/launch-request.txt, the launch helper (payload/launcher)
    // goes to the console's ELF loader, and ORION closes itself a moment
    // later. The helper waits for that and starts the title. Every step is
    // appended to <state_dir>/launch.txt, by ORION and by the helper.
    void launch(const std::string &id, app::Feedback &feedback, bool swan_player_order = false)
    {
        const Title *title = nullptr;
        for (const Title &t : titles())
        {
            if (t.id == id)
                title = &t;
        }
        if (title == nullptr || launch_pending_ > 0.0f)
            return;
        for (std::size_t i = 0; i < std::size(library::kBundledUtilities); ++i)
            if (title->path == library::kBundledUtilities[i].path)
            {
                launch_settings_utility(i, feedback);
                return;
            }
        if (hub_category(*title) == kHubVita)
        {
            constexpr const char *runtime = "/app0/vita3k.bin";
            constexpr const char *request = "/data/Vita3K/launch-once.txt";
            if (!file_exists(runtime))
                show_note(false, "Vita3K playback on PS5 is unavailable in this build.");
            else
            {
                const bool package = title->content_folder.empty();
                const std::string suffix = "/ux0/app/" + title->serial + "/eboot.bin";
                const auto &state = context_.library.state_dir;
                const std::string checkpoint = state + "/return-selection.txt";
                const std::string root = package ? "/data/Vita3K"
                    : title->path.ends_with(suffix)
                        ? title->path.substr(0, title->path.size() - suffix.size()) : "";
                std::string selection = return_selection(*title);
                if (package)
                    selection.replace(0, title->id.size(), "vita:" + title->serial);
                const std::string launch_request = title->serial + "\n" + root + "\n" +
                                                   (package ? title->path + "\n" : "");
                if (!file_exists(title->path))
                    show_note(false, "The selected Vita game is no longer on its storage device.");
                else if (root.empty() || root.size() >= 1023 || state.empty() ||
                    !library::is_title_id(title->serial) ||
                    root.find_first_of("\r\n\\") != std::string::npos ||
                    (package && (title->path.size() >= 1023 ||
                                 title->path.find_first_of("\r\n") != std::string::npos)) ||
                    !orion::make_directories("/data/Vita3K") ||
                    !save::write_atomic(checkpoint, selection).empty() ||
                    !save::write_atomic(request, launch_request).empty())
                    show_note(false, "Could not prepare the Vita game and return selection.");
                else
                {
                    std::remove("/data/Vita3K/launch-status.txt");
                    const int result = sys::launch_bundled_emulator(runtime);
                    std::remove(request);
                    log_launch(*title, "Vita3K launch returned " + std::to_string(result));
                    show_note(false, "The PS5 refused to start Vita3K (" +
                                         std::to_string(result) + ").");
                }
                if (!state.empty())
                    std::remove(checkpoint.c_str());
            }
            feedback.play(audio::Cue::error);
            return;
        }
        const auto shortcut = ps5sx3_tiles_.find(title->id);
        const bool shortcut_launch = shortcut != ps5sx3_tiles_.end();
        // A game several emulators play, started for the first time: ask which.
        if (title->is_rom() && !shortcut_launch && !retro_platform(hub_mode_) &&
            prefs_.ask_player && prefs_.game_player(title->id).empty() &&
            library::players_for(context_.library.emulator, *title).size() >= 2)
        {
            menu_title_ = title->id;
            open_player_menu(feedback, true);
            return;
        }
        if (title->source == library::Source::payload)
        {
            send_program(*title, feedback);
            return;
        }
        // A RomM game not on the console yet: fetched first, then started.
        if (!title->remote.empty() && !file_exists(title->path))
        {
            download_romm_game(*title, feedback);
            return;
        }
        const std::string &dir = context_.library.state_dir;
        launch_ok_ = false;
        std::string why;
        // A game for an emulator starts in the app that plays it, each the
        // way it takes a game (library/emulators.hpp).
        // The emulator and core the player chose for it (Play with…), or the default.
        const library::Player player =
            title->is_rom() && !shortcut_launch ? player_of(*title) : library::Player();
        const library::EmulatorApp *app = player.app;
        const bool standalone_shelf = opens_standalone_shelf(app);
        const bool bundled_xbox360 = app && app->key == "ps5x360" && app->root == "/app0";
        const bool bundled_psp = app && app->key == "psp5" && app->root == "/app0/psp5";
        const bool bundled_ps1 =
            app && app->key == "swanstationps5" && app->root == "/app0/swanstation";
        const char *bundled_retro = library::retro_runtime(app);
        const std::string diagnostic =
            dir.empty() || !(bundled_psp || bundled_ps1 || bundled_retro)
                ? ""
                : dir + "/" + (bundled_ps1 ? "swanstation" : app->key) + "-launch.log";
        const auto record_launch = [&](const std::string &stage, bool reset = false)
        {
            if (diagnostic.empty())
                return;
            std::string log;
            if (!reset)
                save::read_file(diagnostic, &log, 16u << 10);
            save::write_atomic(diagnostic, log + "Limitless: " + stage + "\n");
        };
        record_launch("preparing game " + title->id, true);
        if ((bundled_psp || bundled_ps1) &&
            (player.rom.empty() || player.rom.front() != '/' ||
             player.rom.find_first_of("\r\n") != std::string::npos ||
             !file_exists(title->path)))
        {
            const char *emulator = bundled_psp ? "PSP5" : "SwanStationPS5";
            log_launch(*title, std::string(emulator) + ": game image is unavailable at " +
                                   title->path);
            record_launch("game image is unavailable before handoff");
            show_note(false, std::string(emulator) + " could not open the game image.");
            feedback.play(audio::Cue::error);
            return;
        }
        const bool bundled_porpoise =
            app && app->key == "porpoise" && app->root == "/app0/porpoise-runtime";
        const bool bundled_ps2 = app && app->key == "ps5sx2" && app->root == "/app0/ps5sx2";
        const bool bundled_xbox = app && app->key == "xpsemu" && app->root == "/app0/xpsemu";
        const bool bundled_switch =
            app && app->key == "eglantineps5" && app->root == "/app0/eglantine";
        const bool bundled_dreamcast =
            app && app->key == "psflycast" && app->root == "/app0/psflycast";
        const bool bundled_playtendoh = app && app->key == "ecam" && app->root == "/app0/playtendoh";
        if (bundled_xbox360 || bundled_psp || bundled_ps1 || bundled_porpoise || bundled_ps2 ||
            bundled_xbox || bundled_switch || bundled_dreamcast || bundled_playtendoh || bundled_retro)
        {
            const auto checkpoint = dir + "/return-selection.txt";
            const auto selection = return_selection(*title);
            const auto retro_request = bundled_retro ? library::retro_launch_request(*app, player.rom)
                                                     : std::string();
            if (dir.empty() || player.rom.empty() || player.rom.front() != '/' ||
                player.rom.find_first_of("\r\n") != std::string::npos ||
                (bundled_retro && retro_request.empty()) ||
                ((bundled_ps1 || bundled_xbox) && player.rom.size() >= 511) ||
                ((bundled_porpoise || bundled_ps2 || bundled_switch || bundled_dreamcast ||
                  bundled_playtendoh) &&
                 player.rom.size() >= 4095) ||
                !file_exists(player.rom) || !save::write_atomic(checkpoint, selection).empty())
            {
                record_launch("game validation or return checkpoint failed");
                show_note(false, "Could not prepare the game and return selection.");
                feedback.play(audio::Cue::error);
                return;
            }
            const char *data = bundled_porpoise    ? "/app0/porpoise-runtime"
                               : bundled_retro      ? app->root.c_str()
                               : bundled_playtendoh ? "/app0/playtendoh"
                               : bundled_dreamcast  ? "/app0/psflycast"
                               : bundled_switch    ? "/app0/eglantine"
                               : bundled_xbox      ? "/app0/xpsemu"
                               : bundled_ps2       ? "/app0/ps5sx2"
                               : bundled_ps1       ? "/app0/swanstation"
                               : bundled_psp       ? "/app0/psp5"
                                                   : "/download0/xbox360ps5";
            const auto disc = bundled_psp       ? (!title->serial.empty() ? title->serial : library::psp5_disc_id(title->path))
                              : bundled_xbox360 ? library::xbox360_title_id(title->path)
                              : bundled_playtendoh && title->system == "Nintendo - Wii U" ? "wiiu"
                              : bundled_playtendoh && title->system == "Nintendo - Nintendo DS" ? "ds"
                              : bundled_playtendoh && title->system == "Nintendo - Nintendo 3DS" ? "3ds"
                                                : std::string{};
            if (bundled_xbox360 && !disc.empty() &&
                !orion::GameProfile::apply_pending_ps5x360(data, disc, dir))
                record_launch("PS5X360 settings still pending; using the last saved settings");
            const std::string request = std::string(data) + "/launch-once.txt";
            const auto contents = bundled_retro ? retro_request : player.rom + "\n" +
                (bundled_ps1 && swan_player_order ? "player-order" : disc) + "\n";
            if ((bundled_playtendoh && disc.empty()) || !save::ensure_directory(data) ||
                !save::write_atomic(request, contents).empty())
            {
                std::remove(checkpoint.c_str());
                record_launch("could not write request at " + request);
                show_note(false, "Could not write the emulator launch request.");
                feedback.play(audio::Cue::error);
                return;
            }
            const char *runtime = bundled_porpoise    ? "/app0/porpoise.bin"
                                  : bundled_retro      ? bundled_retro
                                  : bundled_playtendoh ? "/app0/playtendoh.bin"
                                  : bundled_dreamcast  ? "/app0/psflycast.bin"
                                  : bundled_switch    ? "/app0/eglantine.bin"
                                  : bundled_xbox      ? "/app0/xpsemu.bin"
                                  : bundled_ps2       ? "/app0/ps5sx2.bin"
                                  : bundled_ps1       ? "/app0/swanstation.bin"
                                  : bundled_psp       ? "/app0/psp5.bin"
                                                      : "/app0/ps5x360.bin";
            if (bundled_psp || bundled_ps1)
                log_launch(*title, std::string(bundled_psp ? "PSP5" : "SwanStationPS5") +
                                       ": switching runtime with image " + player.rom);
            if (bundled_psp)
                std::remove("/app0/psp5/launch-status.txt");
            record_launch(std::string("request saved; switching to ") + runtime);
            const int result = sys::launch_bundled_emulator(runtime);
            record_launch("LoadExec returned " + std::to_string(result));
            std::remove(request.c_str());
            std::remove(checkpoint.c_str());
            log_launch(*title, "bundled emulator launch returned " + std::to_string(result));
            show_note(false, "The PS5 refused to start the bundled emulator.");
            feedback.play(audio::Cue::error);
            return;
        }
        if (title->is_rom() && app != nullptr && !app->starts_games && !standalone_shelf)
        {
            show_note(false, "Direct game launch unavailable for this emulator");
            feedback.play(audio::Cue::error);
            return;
        }
        const bool retroarch = app != nullptr && app->key == "retroarch";
        const bool continuing = retroarch && std::exchange(continue_next_, false);
        // RomM keeps a newer save of it: that one first, then the start (a
        // Continue still continues).
        if (retroarch && pull_romm_save(*title, player, feedback))
        {
            romm_continue_after_ = continuing;
            return;
        }
        // RetroArch, as its own ES-DE does: -L <core> <game>.
        const std::string core = retroarch ? player.core : std::string();
        const std::string launcher = app != nullptr ? app->title_id : std::string();
        // Its launcher is told through args.txt and test-run.txt. ORION
        // stages them in its own folder; the helper, outside any sandbox,
        // puts them in RetroArch's and the originals back afterwards
        // (payload/launcher). Files ORION writes there itself the launcher
        // cannot read before it decides.
        const std::string root = app != nullptr ? app->root : std::string();
        const std::string args = root + "/args.txt";
        const std::string test_run = root + "/test-run.txt";
        const std::string staged_args = dir + "/retroarch-args.txt";
        const std::string staged_test_run = dir + "/retroarch-test-run.txt";
        const bool ps5sx2 = app != nullptr && app->key == "ps5sx2";
        const std::string staged_note = dir + "/ps5sx2-launch.txt";
        const bool xpsemu = app != nullptr && app->key == "xpsemu";
        const std::string staged_xbox = dir + "/xpsemu-launch.txt";
        // Unique to this start: the helper tells its files from a later start's.
        const std::string token = std::to_string(std::time(nullptr)) + "-" +
                                  std::to_string(sys::monotonic_us() % 1000000);
        std::string request = title->id + "\n";
        if (shortcut_launch)
            request = shortcut->second + "\n";
        else if (retroarch)
            request = launcher + "\n@install " + staged_args + "\t" + args + "\n@install " +
                      staged_test_run + "\t" + test_run + "\n";
        else if (app != nullptr &&
                 (app->key == "porpoise" || app->key == "ecam" || app->key == "psswanstation" ||
                  app->key == "swanstationps5" || app->key == "eden" ||
                  app->key == "eglantineps5" || app->key == "psflycast" || app->key == "megastation"))
            // These start a game from their command line, as their own home-screen
            // tiles do, and close when it ends, so ORION comes back.
            request = launcher + "\n" +
                      library::porpoise_arguments(launcher, player.rom,
                                                  prefs_.return_on_close || prefs_.launcher_lock);
        else if (app != nullptr && (app->key == "ps5x360" || app->key == "genesisplusgx"))
        {
            if (app->key == "ps5x360" &&
                !orion::GameProfile::apply_pending_ps5x360(
                    "/mnt/sandbox/" + app->title_id + "_000/download0/xbox360ps5",
                    library::xbox360_title_id(title->path), dir))
                show_note(false, "PS5X360 launch will use its current settings. Saved changes are "
                                 "still pending.");
            request = launcher + "\n" + library::game_arguments(player.rom);
        }
        else if (xpsemu)
            // XPSemu reads and removes its dashboard's one-shot launch file.
            request = launcher + "\n@install " + staged_xbox + "\t/data/xpsemu/launch.txt\n";
        else if (ps5sx2)
            // The note PS5SX2's disc helper leaves it, written by the helper:
            // /data/PCSX2 is out of ORION's reach.
            request =
                launcher + "\n@install " + staged_note + "\t" + library::kPs5sx2LaunchNote + "\n";
        else if (standalone_shelf)
            request = launcher + "\n";
        else if (app != nullptr)
        {
            show_note(false, "Direct game launch unavailable for this emulator");
            feedback.play(audio::Cue::error);
            return;
        }
        // Coming back: the helper waits for the game to close, then starts ORION.
        const std::string self = own_title_id();
        if ((prefs_.return_on_close || prefs_.launcher_lock) && !self.empty())
            request += "@return " + self + "\n@notify Close " + one_line(title->name) +
                       " from the PS button menu to return to Limitless\n";
        // How long it is played goes in ORION's own folder, which the helper
        // can write to (orion/playtime.hpp).
        const std::string &self_path = context_.library.self_path;
        if (!self_path.empty())
            request += "@record " + title->id + "\t" + self_path + "/play-log.txt\n";
        const auto retro_options = retroarch ? retro_settings(*title) : std::string();
        const bool retroarch_config =
            retroarch && (continuing || prefs_.retroarch_shortcuts ||
                          retro_options.find_first_of("01") != std::string::npos);
        if (title->is_rom() && !shortcut_launch && app == nullptr)
            why = tr("the emulator for it is not installed (Settings, Emulators: Scan)");
        else if (retroarch && core.empty())
            why = trf("no core plays {0}", {library::short_system_name(title->system)});
        else if (!sys::on_console())
            why = tr("not on a console");
        else if (retroarch && player.rom.size() > library::kRetroArchArgMax)
            why = tr("its path is longer than RetroArch reads");
        else if (title->is_rom() && player.rom.size() > kMaxRequestPath)
            why = tr("its path is too long");
        else if (retroarch &&
                 !write_shared(staged_args,
                               library::retroarch_args(core, player.rom, token,
                                                       retroarch_config ? kContinueConfig : "",
                                                       !soft_patches_enabled(title->id))))
            why = trf("could not write {0}", {staged_args});
        else if (continuing && !prepare_continue(player))
            why = tr("its last save state could not be made ready");
        else if (retroarch_config &&
                 !stage_retroarch_config(player, continuing, retro_options, &request))
            why = trf("could not write {0}", {kContinueConfig});
        else if (retroarch && !write_shared(staged_test_run, "ORION " + token + "\n"))
            why = trf("could not write {0}", {staged_test_run});
        else if (xpsemu && (player.rom.empty() || player.rom.front() != '/' ||
                            player.rom.find_first_of("\r\n") != std::string::npos))
            why = tr("its path cannot be passed to XPSemu");
        else if (xpsemu && !write_shared(staged_xbox, player.rom + "\n"))
            why = trf("could not write {0}", {staged_xbox});
        else if (ps5sx2 && !write_shared(staged_note, library::ps5sx2_launch_note(player.rom)))
            why = trf("could not write {0}", {staged_note});
        else
        {
            const std::string checkpoint = dir + "/return-selection.txt";
            const bool returning =
                !dir.empty() && !self.empty() && (prefs_.return_on_close || prefs_.launcher_lock);
            if (returning)
            {
                const std::string saved = return_selection(*title);
                const std::string error = save::write_atomic(checkpoint, saved);
                if (!error.empty())
                    log_launch(*title, "could not save the library selection: " + error);
            }
            why = send_helper(request);
            launch_ok_ = why.empty();
            if (returning && !launch_ok_)
                std::remove(checkpoint.c_str());
        }

        if (launch_ok_)
        {
            log_launch(*title, "sent the helper to 127.0.0.1:" + std::to_string(kLoaderPort) +
                                   "; closing Limitless");
            launch_message_ = standalone_shelf
                                  ? "Opening " + app->name + ". Choose " + title->name + " there."
                                  : trf("Starting {0}…", {title->name});
            // Long enough to read the card, then ORION gets out of the way.
            launch_exit_ = 0.9f;
            launch_pending_ = 30.0f;
        }
        else
        {
            log_launch(*title, "not launched: " + why);
            std::remove((dir + "/launch-request.txt").c_str());
            launch_message_ = why == tr("not on a console")
                                  ? tr("Launching works on the console only")
                                  : trf("Could not start {0}: {1}", {title->name, why});
        }
        launch_shown_ = 6.0f;
        feedback.play(launch_ok_ ? audio::Cue::launch : audio::Cue::error);
    }

    // Hands a request to the launch helper: it goes into
    // <state_dir>/launch-request.txt and the helper to the console's ELF
    // loader. Empty when that worked, else why not ("not on a console").
    std::string send_helper(const std::string &request) const
    {
        const std::string &dir = context_.library.state_dir;
        std::string elf;
        if (data_missing_)
            return tr("Limitless cannot reach /data (see ShadowMountPlus)");
        if (dir.empty() || !save::write_atomic(dir + "/launch-request.txt", request).empty())
            return tr("could not write the launch request");
        if (!save::read_file(kLauncherPath, &elf, 4u << 20) || elf.empty())
            return trf("the launch helper is missing ({0})", {kLauncherPath});
        const int error = sys::send_payload(elf, kLoaderPort);
        if (error == 0)
            return "";
        std::remove((dir + "/launch-request.txt").c_str());
        if (error == sys::kLaunchUnsupported)
            return tr("not on a console");
        return trf("the ELF loader did not answer (errno {0})", {std::to_string(error)});
    }

    // What the box art downloader needs for one game: where it goes, and
    // what it is found by (its file, its name, its GameTDB ID).
    orion::ArtJob art_job(const Title &title) const
    {
        const std::size_t slash = title.rom.rfind('/');
        const std::string file =
            slash == std::string::npos ? title.rom : title.rom.substr(slash + 1);
        orion::ArtJob job;
        job.id = title.id;
        job.system = title.system;
        job.rom_file = file;
        job.name = title.name;
        job.serial = library::cover_id(title);
        job.target = orion::art_folder(prefs_, context_.library.state_dir) + "/" + title.system +
                     "/" + library::art_stem(title.rom) + ".png";
        if (!title.remote_cover.empty())
        {
            job.first_url = title.remote_cover;
            job.first_headers = orion::romm_headers(romm_token());
        }
        return job;
    }

    // Games for an emulator that have no box art yet. Without retry, games a
    // run already found nothing for are left alone (art/tried.txt).
    std::vector<orion::ArtJob> art_jobs(bool retry) const
    {
        const std::string &state = context_.library.state_dir;
        std::vector<orion::ArtJob> jobs;
        if (state.empty())
            return jobs;
        std::string tried;
        if (!retry)
            save::read_file(state + "/art/tried.txt", &tried, 1u << 20);
        // The tab in view first, then the rest; by itself (not asked for), a
        // run is a few hundred games, and the next run takes the next few
        // hundred, so the tab in view leads again each time.
        std::vector<int> order;
        if (hub_mode_ >= 0 && hub_mode_ != kHubManage)
        {
            const auto &all = titles();
            std::unordered_map<std::string_view, int> by_id;
            for (int i = 0; i < static_cast<int>(all.size()); ++i)
                by_id.emplace(all[static_cast<std::size_t>(i)].id, i);
            for (const std::string &id : hub_rows_)
                if (const auto at = by_id.find(id); at != by_id.end())
                    order.push_back(at->second);
        }
        else
            order.assign(view_.begin(), view_.end());
        std::unordered_set<int> seen(order.begin(), order.end());
        for (int i = 0; i < static_cast<int>(titles().size()); ++i)
        {
            if (seen.insert(i).second)
                order.push_back(i);
        }
        for (const int index : order)
        {
            const Title &title = titles()[static_cast<std::size_t>(index)];
            // A server's game (RomM) is not on the console: its cover comes
            // when it is about to be seen (want_icons), not with the rest.
            if (!title.is_rom() || !title.icon.empty() || !title.remote.empty() ||
                !prefs_.system_enabled(library::shelf_system(title.system)) ||
                tried.find(title.id + "\n") != std::string::npos ||
                (!retry && art_asked_.count(title.id) != 0))
                continue;
            jobs.push_back(art_job(title));
            if (!retry && jobs.size() >= kArtPerRun)
                break;
        }
        return jobs;
    }

    void start_art(bool manual)
    {
        if (art_.running())
            return;
        std::vector<orion::ArtJob> jobs = art_jobs(manual);
        const std::size_t count = jobs.size();
        if (count == 0)
        {
            if (manual)
                show_note(true, tr("Every game already has its box art"));
            return;
        }
        const std::string &state = context_.library.state_dir;
        // A run by itself takes a few hundred, then the next few hundred
        // (art_more_), each game once while ORION runs.
        art_more_ = !manual && count >= kArtPerRun;
        if (!manual)
        {
            for (const orion::ArtJob &job : jobs)
                art_asked_.insert(job.id);
        }
        sys::art_trace(("starting the art thread for " + std::to_string(count) + " games").c_str());
        arm_grid();
        if (!art_.start(std::move(jobs), state + "/art.txt"))
            return;
        sys::art_trace("art thread started");
        art_manual_ = manual;
        const std::string games =
            i18n::plural(static_cast<long long>(count), "{0} game", "{0} games");
        settings_.set_art_status(trf("Looking for box art for {0}…", {games}));
        if (manual)
            show_note(true, trf("Looking for box art for {0}…", {games}));
    }

    // Games' box art is uploaded only once it is about to be seen
    // (library/icon.hpp): the rows around the focus, a little ahead of a
    // held direction. Each picture is asked for once.
    void want_icons()
    {
        const int focus = focus_index();
        const int first = std::max(0, focus - focus % kColumns - 2 * kColumns);
        const int last = std::min(static_cast<int>(view_.size()), focus + 5 * kColumns);
        bool asked = false;
        std::vector<orion::ArtJob> remote;
        const auto want = [&](int index)
        {
            const Title &title = titles()[static_cast<std::size_t>(index)];
            // A server game in view with no picture: its cover is fetched now.
            if (title.is_rom() && title.icon.empty() && !title.remote.empty() && prefs_.auto_art &&
                !art_.running() && romm_art_asked_.insert(title.id).second)
                remote.push_back(art_job(title));
            if (!title.is_rom() || title.texture != 0 || title.icon.empty())
                return;
            std::string &wanted = wanted_icons_[title.id];
            if (wanted == title.icon)
                return;
            wanted = title.icon;
            context_.wanted_icons.push_back(title.id);
            asked = true;
        };
        if (hub_mode_ == -2)
        {
            for (int i = first; i < last; ++i)
                want(view_[static_cast<std::size_t>(i)]);
            if (continue_shown())
                for (int index : continue_view_)
                    want(index);
        }
        else if (hub_mode_ >= -1)
        {
            const int start = std::max(0, hub_row_ - 6);
            const int end = std::min(static_cast<int>(hub_rows_.size()), hub_row_ + 12);
            for (int i = start; i < end; ++i)
            {
                const auto &id = hub_rows_[static_cast<std::size_t>(i)];
                const Title *title = find_title(id);
                if (title != nullptr)
                    want(static_cast<int>(title - titles().data()));
            }
        }
        if (asked)
            art_sweep_ = std::max(art_sweep_, 2);
        if (!remote.empty() && sys::on_console())
        {
            arm_grid();
            art_.start(std::move(remote), context_.library.state_dir + "/art.txt");
        }
    }

    // Pictures found reach the shell, which uploads them; the covers pick the
    // textures up a frame later. A finished run is reported once.
    void poll_art(app::Feedback &feedback)
    {
        std::vector<orion::ArtFound> found = art_.take_found();
        for (orion::ArtFound &picture : found)
            context_.new_icons.emplace_back(std::move(picture.id), std::move(picture.path));
        if (!found.empty())
            art_sweep_ = 2;
        if (art_sweep_ > 0 && --art_sweep_ == 0)
            refresh_covers();
        // A picture loaded again (a newer copy of a home-screen icon) is a
        // new texture, and the old one's number goes to whatever loads next,
        // often a game's: a cover holding the old number showed that game's
        // picture until the tab was built again. Covers follow their titles.
        if (covers_stale())
            refresh_covers();
        if (art_.running())
        {
            if (const std::vector<std::string> missing = art_.take_missing(); !missing.empty())
                remember_tried(missing);
            const orion::ArtFetcher::Progress now = art_.progress();
            settings_.set_art_status(trf("Found {0} of {1} so far…",
                                         {std::to_string(now.found), std::to_string(now.total)}));
        }
        if (!art_.take_finished())
            return;
        const orion::ArtFetcher::Progress done = art_.progress();
        remember_tried(art_.take_missing());
        // More games without art: the next run goes on from them.
        if (std::exchange(art_more_, false) && prefs_.auto_art)
        {
            start_art(false);
            if (art_.running())
                return;
        }
        std::string summary =
            trf("Found {0} of {1}", {std::to_string(done.found), std::to_string(done.total)});
        if (done.missing > 0)
            summary += trf(", none for {0}", {std::to_string(done.missing)});
        if (done.failed > 0)
            summary += trf(", {0} failed ({1})", {std::to_string(done.failed), done.error});
        settings_.set_art_status(trf("Last run: {0}", {summary}));
        remember(trf("Box art: {0}", {summary}), done.found > 0 || done.failed == 0);
        if (done.found == 0 && done.failed > 0)
            show_note(false, trf("Could not get box art: {0}", {done.error}));
        else if (art_manual_ || done.found > 0)
            show_note(true, i18n::plural(done.found, "Found box art for {0} game",
                                         "Found box art for {0} games"));
        else
            return;
        feedback.play(done.found > 0 ? audio::Cue::saved : audio::Cue::error);
    }

    void remember_tried(const std::vector<std::string> &ids) const
    {
        const std::string &state = context_.library.state_dir;
        if (ids.empty() || state.empty() || !orion::make_directories(state + "/art"))
            return;
        std::string tried;
        save::read_file(state + "/art/tried.txt", &tried, 1u << 20);
        for (const std::string &id : ids)
        {
            if (tried.find(id + "\n") == std::string::npos)
                tried += id + "\n";
        }
        save::write_atomic(state + "/art/tried.txt", tried);
    }

    // A new box art folder: saved, and searched now for the games that have
    // no picture yet (the ones that have keep theirs until ORION restarts).
    void art_folder_changed()
    {
        // What the old folder holds comes along to the new one.
        const std::string now = orion::art_folder(prefs_, context_.library.state_dir);
        const int moved = orion::copy_tree(art_folder_was_, now);
        art_folder_was_ = now;
        if (moved > 0)
            sys::log("[Limitless] box art: %d pictures copied to %s", moved, now.c_str());
        save_prefs();
        if (settings_.is_open())
            settings_.refresh(look_, prefs_);
        std::vector<Title> roms;
        for (const Title &title : titles())
        {
            if (title.is_rom() && title.icon.empty())
                roms.push_back(title);
        }
        const library::EmulatorApp *retroarch = context_.library.emulator.app("retroarch");
        library::attach_rom_art(roms, retroarch != nullptr ? retroarch->root : std::string(),
                                orion::art_folder(prefs_, context_.library.state_dir));
        int found = 0;
        for (const Title &rom : roms)
        {
            if (rom.icon.empty())
                continue;
            context_.new_icons.emplace_back(rom.id, rom.icon);
            ++found;
        }
        if (found > 0)
            art_sweep_ = 2;
        show_note(true, found > 0 ? trf("Box art folder: {0}  ({1} found)",
                                        {orion::art_folder(prefs_, context_.library.state_dir),
                                         std::to_string(found)})
                                  : trf("Box art folder: {0}",
                                        {orion::art_folder(prefs_, context_.library.state_dir)}));
    }

    // The covers on screen take the textures the shell has uploaded since.
    // Whether a cover shows a texture its title no longer has.
    bool covers_stale() const
    {
        const bool wide = wide_tab();
        for (int i = 0; i < grid_.count(); ++i)
        {
            const ui::CardItem &item = grid_.items()[static_cast<std::size_t>(i)];
            const Title &title = titles()[static_cast<std::size_t>(item.tag)];
            if (item.texture != title.texture &&
                !(wide && title.wide_texture != 0 && item.texture == title.wide_texture))
                return true;
        }
        for (std::size_t i = 0; i < continue_view_.size(); ++i)
        {
            const ui::CardItem &item = continue_.items()[i];
            if (item.texture != titles()[static_cast<std::size_t>(item.tag)].texture)
                return true;
        }
        return false;
    }

    void refresh_covers()
    {
        const bool wide = wide_tab();
        for (int i = 0; i < grid_.count(); ++i)
        {
            ui::CardItem &item = grid_.item(i);
            const Title &title = titles()[static_cast<std::size_t>(item.tag)];
            // A wide tab's covers keep their wide pictures (update_wide).
            if (item.texture == title.texture ||
                (wide && title.wide_texture != 0 && item.texture == title.wide_texture))
                continue;
            item.texture = title.texture;
            if (title.icon_width > 0 && title.icon_height > 0)
                item.image_aspect =
                    static_cast<float>(title.icon_width) / static_cast<float>(title.icon_height);
        }
        for (std::size_t i = 0; i < continue_view_.size(); ++i)
        {
            ui::CardItem &item = continue_.item(static_cast<int>(i));
            const Title &title = titles()[static_cast<std::size_t>(item.tag)];
            if (item.texture == title.texture)
                continue;
            item.texture = title.texture;
            if (title.icon_width > 0 && title.icon_height > 0)
                item.image_aspect =
                    static_cast<float>(title.icon_width) / static_cast<float>(title.icon_height);
            item.bare = std::fabs(std::log(std::max(0.2f, item.image_aspect))) >= 0.18f;
        }
        const int columns = grid_.style.columns;
        apply_cover_shape();
        if (grid_.style.columns != columns)
            rebuild();
        else
            mark_bare_covers();
    }

    // The card above the hints, for a note that is not a launch.
    // Asks GitHub whether a newer ORION is out: by itself once a launch, a
    // few seconds in (the library first), or when Settings says Check now.
    static std::unique_ptr<orion::UpdateCheck> new_update_check()
    {
        return std::make_unique<orion::UpdateCheck>(
            [](const std::string &url, std::size_t limit, std::string *body, std::string *error)
            { return sys::http_get(url, limit, body, error); });
    }

    // The update log (orion/updates.hpp): every step, kept across starts.
    std::string update_log_path() const
    {
        const std::string &state = context_.library.state_dir;
        if (state.empty())
            return {};
        save::ensure_directory(state + "/update");
        return state + "/update/log.txt";
    }

    void check_for_updates(bool asked)
    {
        if (context_.version.empty() || !sys::on_console())
        {
            settings_.set_update_status(
                trf("Limitless {0}: checking works on the console only",
                    {context_.version.empty() ? tr("(no version)") : context_.version}));
            settings_.refresh(look_, prefs_);
            return;
        }
        const std::string log = update_log_path();
        if (updates_->state() == orion::UpdateCheck::State::checking)
        {
            const int waited = static_cast<int>(clock_ - check_started_);
            if (waited < 20)
            {
                settings_.set_update_status(trf("Limitless {0}: still checking ({1} s)",
                                                {context_.version, std::to_string(waited)}));
                settings_.refresh(look_, prefs_);
                return;
            }
            // No answer in 20 s: the request hangs. Its thread cannot be
            // stopped; the check is left to it, and a new one starts.
            orion::update_log(log, "check: no answer after " + std::to_string(waited) +
                                       " s; starting a new one");
            (void)updates_.release();
            updates_ = new_update_check();
        }
        updates_->set_log(log);
        updates_->set_source(orion::update_source(context_.library.state_dir));
        if (!updates_->start(context_.version))
            return;
        check_started_ = clock_;
        manual_update_check_ = asked;
        settings_.set_update_status(trf("Limitless {0}: checking…", {context_.version}));
        settings_.refresh(look_, prefs_);
    }

    void update_updates()
    {
        if (!update_asked_ && prefs_.check_updates && age_ > 4.0f)
        {
            update_asked_ = true;
            check_for_updates(false);
        }
        if (!updates_->take_finished())
            return;
        const orion::Release latest = updates_->latest();
        std::string status;
        switch (updates_->state())
        {
        case orion::UpdateCheck::State::available:
            status = trf("Limitless {0}. Limitless {1} is out", {context_.version, latest.version});
            if (!manual_update_check_ && failed_update().first == latest.version)
            {
                status += trf(". It could not be installed ({0}): Check now tries again",
                              {failed_update().second});
                orion::update_log(update_log_path(),
                                  "orion: " + latest.version + " failed before; not by itself");
            }
            else if (prefs_.auto_update || manual_update_check_)
            {
                orion::update_log(update_log_path(), "orion: downloading " + latest.version);
                download_update(latest);
                status += tr(": downloading it…");
            }
            else
                show_note(true, trf("Limitless {0} is out: Settings, About, Check now",
                                    {latest.version}));
            break;
        case orion::UpdateCheck::State::up_to_date:
            status = trf("Limitless {0} is the newest", {context_.version});
            if (manual_update_check_)
                show_note(true, status);
            break;
        default:
            status =
                trf("Limitless {0}. Could not check: {1}", {context_.version, updates_->error()});
            if (manual_update_check_)
                show_note(false, trf("Could not check for updates: {0}", {updates_->error()}));
            break;
        }
        settings_.set_update_status(std::move(status));
        settings_.refresh(look_, prefs_);
    }

    // The release, downloaded, checked and unpacked beside ORION on a thread
    // of its own (orion/updates.hpp); the player is asked once it is ready.
    void download_update(const orion::Release &release)
    {
        const std::string &state = context_.library.state_dir;
        if (state.empty() || own_title_id().empty())
            return;
        installer_.set_log(update_log_path());
        if (installer_.resume(release, state + "/update"))
            return; // downloaded before, never installed: asked again
        installer_.set_next_title(own_title_id() != kNextTitleId ? kNextTitleId : "");
        if (!installer_.start(release, own_title_id(), state + "/update"))
        {
            orion::update_log(update_log_path(), "orion: a download is already running");
            return;
        }
        // It is big: say so, so nobody closes ORION halfway; a system
        // notification too, which shows over Settings and anything else.
        const std::string note =
            release.zip_size > 0
                ? trf("Downloading Limitless {0} ({1}). Keep Limitless open; it asks before it "
                      "installs.",
                      {release.version, megabytes(release.zip_size)})
                : trf("Downloading Limitless {0}. Keep Limitless open; it asks before it installs.",
                      {release.version});
        show_note(true, note);
        sys::notify(note);
    }

    void update_installer()
    {
        if (!installer_.take_finished())
            return;
        const orion::Release release = installer_.release();
        if (installer_.state() == orion::UpdateInstaller::State::ready)
        {
            settings_.set_update_ready(release.version);
            settings_.set_update_status(trf("Limitless {0}. Limitless {1} is ready to install",
                                            {context_.version, release.version}));
            settings_.refresh(look_, prefs_);
            update_waiting_ = true; // asked as soon as nothing else is open
            sys::notify(trf("Limitless {0} is ready to install", {release.version}));
            return;
        }
        settings_.set_update_status(trf("Limitless {0}. The update could not be made ready: {1}",
                                        {context_.version, installer_.error()}));
        settings_.refresh(look_, prefs_);
        show_note(false, trf("Limitless {0} could not be downloaded: {1}",
                             {release.version, installer_.error()}));
    }

    // Asked once, over the library: now, or later from Settings.
    void ask_update(app::Feedback &feedback)
    {
        update_waiting_ = false;
        const orion::Release release = installer_.release();
        ui::DialogContent content;
        content.icon = ui::StatusKind::info;
        content.title = trf("Limitless {0} is ready", {release.version});
        content.body = trf("You have Limitless {0}. Limitless closes, updates itself and opens "
                           "again;\nyour settings, favourites and box art stay.",
                           {context_.version});
        content.buttons = {{tr("Later")}, {tr("Update now"), ui::ButtonKind::primary, false}};
        content.default_button = 1;
        dialog_update_ = true;
        dialog_.open(std::move(content), feedback);
    }

    // ---- ORION's next title ID ----

    std::string autoboot_payload_for(const std::string &id) const
    {
        return "/data/homebrew/" + id + "/assets/payloads/orion-autostart.elf";
    }

    // A release built for the next title ID: installed into its own folder
    // beside this one, which stays. The helper opens the new ORION, or this
    // one again when the system has not listed the new title yet; either
    // way move-pending.txt says what happened at the next start.
    std::string install_beside(const std::string &id, const std::string &update)
    {
        const std::string &self_path = context_.library.self_path;
        const std::string &state = context_.library.state_dir;
        const std::string target = self_path.substr(0, self_path.rfind('/') + 1) + id;
        // The console settings are in this title's own save area, which the
        // new one cannot read: they wait in the shared folder.
        std::string settings;
        save::ensure_directory(state + "/carry");
        if (save::read_file("/download0/hui/settings.bin", &settings, 1u << 20))
            save::write_atomic(state + "/carry/settings.bin", settings);
        save::write_atomic(state + "/move-pending.txt",
                           id + "\t" + own_title_id() + "\t" + self_path + "\n");
        orion::update_log(update_log_path(), "orion: installing " + id + " beside, in " + target);
        return send_helper(id + "\n@update " + update + "/stage\t" + target + "\n@fallback " +
                           own_title_id() + "\n");
    }

    // At start: the heads-up before the move, or what to do after it.
    void take_new_title_id()
    {
        const std::string &state = context_.library.state_dir;
        const std::string self = own_title_id();
        if (!sys::on_console() || state.empty() || self.empty())
            return;
        // "<new ID>\t<old ID>\t<old folder>", as install_beside writes it; a
        // file in any other shape (an older ORION's) says nothing.
        std::string pending;
        save::read_file(state + "/move-pending.txt", &pending, 1024);
        const std::size_t tab = pending.find('\t');
        const std::size_t second =
            tab == std::string::npos ? std::string::npos : pending.find('\t', tab + 1);
        const bool moved =
            second != std::string::npos && pending.compare(0, tab, kNextTitleId) == 0;
        const std::string old_id =
            tab == std::string::npos ? std::string() : pending.substr(tab + 1, second - tab - 1);
        std::string old_path =
            second == std::string::npos ? std::string() : pending.substr(second + 1);
        old_path = old_path.substr(0, old_path.find_first_of("\r\n"));
        if (moved && self == kNextTitleId)
        {
            // The new ORION, opened for the first time: the play times come
            // along (the old one kept them in its own folder), once.
            const std::string &self_path = context_.library.self_path;
            std::string log;
            struct stat info = {};
            if (!self_path.empty() && ::stat((self_path + "/play-log.txt").c_str(), &info) != 0 &&
                !old_path.empty() && save::read_file(old_path + "/play-log.txt", &log, 8u << 20))
                save::write_atomic(self_path + "/play-log.txt", log);
            std::remove((state + "/move-pending.txt").c_str());
            info_title_ = tr("This is the new Limitless");
            info_body_ = trf(
                "Delete the old Limitless ({0}) from the home screen: Options on its tile, "
                "Delete.\n"
                "Your settings, favourites, tabs, themes and box art are all here.\n"
                "Autoboot: point your autoloader at {1}",
                {old_id.empty() ? std::string("PPSA99061") : old_id, autoboot_payload_for(self)});
            return;
        }
        if (moved && self != kNextTitleId)
        {
            // This ORION installed the new one, and opened again because the
            // system had not listed it yet.
            info_title_ = tr("The new Limitless is installed");
            info_body_ = tr("It appears on the home screen in a moment, with its new icon.\n"
                            "Close this Limitless, delete its tile (Options on it, Delete),\n"
                            "then open the new Limitless. Everything comes along.");
            return;
        }
        // Before the move: said once.
        std::string told;
        if (self != kNextTitleId && !save::read_file(state + "/new-title-id.txt", &told, 64))
        {
            save::write_atomic(state + "/new-title-id.txt", std::string(kNextTitleId) + "\n");
            info_title_ = tr("A heads-up about the next update");
            info_body_ =
                trf("Limitless's next update installs it as a new tile ({0}), with a slightly\n"
                    "different icon. When it appears, delete the old Limitless and open the new\n"
                    "one: your settings, favourites, tabs, themes and box art come along.",
                    {kNextTitleId});
        }
    }

    // ORION cannot replace its own files while it runs: the launch helper
    // copies the staged ones over them once ORION has closed, then opens it
    // again (payload/launcher, "@update"). How it went is read at the next
    // start (take_update_result).
    void install_update(app::Feedback &feedback)
    {
        const std::string self = own_title_id();
        const std::string &self_path = context_.library.self_path;
        const std::string update = context_.library.state_dir + "/update";
        std::string why;
        if (!sys::on_console())
            why = tr("not on a console");
        else if (installer_.state() != orion::UpdateInstaller::State::ready)
            why = tr("no update is ready");
        else if (self.empty() || self_path.empty())
            why = tr("Limitless could not identify its own folder");
        else
        {
            std::remove((self_path + "/update-result.txt").c_str());
            // The helper keeps the old files here; it may not make folders in
            // the Limitless data folder, so the folder is made for it, open to it.
            save::ensure_directory(update + "/previous");
            save::set_mode(update + "/previous", 0777, true);
            // What is staged says what it is: its own param.json. A release
            // built for another title ID is never installed over this one.
            std::string staged_id;
            std::string staged;
            json::Value root;
            if (save::read_file(update + "/stage/sce_sys/param.json", &staged, 1u << 20) &&
                json::parse(staged, &root))
                staged_id = root["titleId"].string_or("");
            if (staged_id == kNextTitleId && self != kNextTitleId)
                why = install_beside(staged_id, update);
            else if (staged_id != self)
                why = tr("no update is ready");
            else
            {
                orion::update_log(update_log_path(), "orion: handing the install to the helper");
                why = send_helper(self + "\n@update " + update + "/stage\t" + self_path + "\n");
            }
        }
        if (!why.empty())
        {
            show_note(false, why == tr("not on a console")
                                 ? tr("Updating works on the console only")
                                 : trf("Could not update Limitless: {0}", {why}));
            feedback.play(audio::Cue::error);
            return;
        }
        launch_ok_ = true;
        launch_message_ = trf("Updating to Limitless {0}: Limitless opens again when done",
                              {installer_.release().version});
        launch_shown_ = 6.0f;
        launch_exit_ = 1.6f;
        launch_pending_ = 30.0f;
        feedback.play(audio::Cue::select);
    }

    // What the helper did with an update while ORION was closed, said once.
    void take_update_result()
    {
        const std::string update = context_.library.state_dir + "/update";
        const std::string result = context_.library.self_path + "/update-result.txt";
        std::string text;
        if (context_.library.state_dir.empty() || context_.library.self_path.empty() ||
            !save::read_file(result, &text, 4096) || text.empty())
            return;
        std::remove(result.c_str());
        std::remove((update + "/stage/files.txt").c_str()); // the stage is spent
        // "1 <version>" or "0 <version>\t<why>"
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
            text.pop_back();
        const bool ok = text.rfind("1 ", 0) == 0;
        const std::size_t tab = text.find('\t');
        const std::string version =
            text.size() > 2 ? text.substr(2, tab == std::string::npos ? std::string::npos : tab - 2)
                            : std::string();
        const std::string why = tab == std::string::npos ? std::string() : text.substr(tab + 1);
        orion::update_log(update_log_path(),
                          ok ? "helper: installed " + version
                             : "helper: could not install " + version + ": " + why);
        if (ok)
        {
            show_note(true, trf("Limitless is updated to {0}", {version}));
            std::remove((update + "/failed.txt").c_str());
            tidy_update_folder();
            return;
        }
        show_note(false, trf("Limitless could not update to {0}: {1}", {version, why}));
        // Not fetched again by itself, or it would ask on every start: Check
        // now (Settings, About) tries again.
        save::write_atomic(update + "/failed.txt", version + "\t" + why + "\n");
    }

    // A staged update this ORION is already as new as is spent: tens of MB,
    // removed. "previous" (the files the last update replaced) stays, as
    // the way back; the helper wrote it, and the next update overwrites it.
    void tidy_update_folder()
    {
        const std::string &state = context_.library.state_dir;
        if (state.empty() || context_.version.empty())
            return;
        const std::string stage = state + "/update/stage";
        std::string staged;
        struct stat info = {};
        if (::stat(stage.c_str(), &info) != 0)
            return;
        save::read_file(stage + "/version.txt", &staged, 64);
        while (!staged.empty() && (staged.back() == '\n' || staged.back() == '\r'))
            staged.pop_back();
        if (!staged.empty() && orion::compare_versions(staged, context_.version) > 0)
            return; // newer than this ORION: still to be installed
        const bool gone = save::remove_tree(stage);
        std::remove((state + "/update/" + own_title_id() + ".zip").c_str());
        orion::update_log(update_log_path(), gone ? "orion: removed the spent update files"
                                                  : "orion: could not remove " + stage);
    }

    // The version whose install failed, and why; empty when none did.
    std::pair<std::string, std::string> failed_update() const
    {
        std::string text;
        if (!save::read_file(context_.library.state_dir + "/update/failed.txt", &text, 4096))
            return {};
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
            text.pop_back();
        const std::size_t tab = text.find('\t');
        return {text.substr(0, tab), tab == std::string::npos ? "" : text.substr(tab + 1)};
    }

    void show_note(bool ok, std::string message)
    {
        launch_ok_ = ok;
        launch_message_ = std::move(message);
        launch_shown_ = 5.0f;
    }

    // A file another title reads: written, then readable by every app. ORION's
    // sandbox creates files for itself alone, and RetroArch's launcher, which
    // decides what to do before it repairs permissions in its folder, then
    // reads its defaults instead.
    static bool write_shared(const std::string &file, std::string_view bytes)
    {
        return save::write_atomic(file, bytes).empty(); // written open to every app
    }

    // The focused game's home-screen picture, once the focus has rested on it
    // a moment (as the home screen does); the shell loads it (app::Context).
    // What the focused game shows behind the library: "file:<png>" (its
    // home-screen picture, from its folder or the console's copy in
    // the copy of the system's one), else "icon:<id>" (its cover, blurred), else nothing.
    std::string backdrop_of(const Title &title) const
    {
        if (!prefs_.game_backgrounds)
            return "";
        const auto is_file = [](const std::string &file)
        {
            struct stat info = {};
            return ::stat(file.c_str(), &info) == 0 && S_ISREG(info.st_mode);
        };
        if (!title.is_rom())
        {
            std::vector<std::string> places;
            if (title.source == library::Source::folder)
            {
                places.push_back(title.path + "/sce_sys/pic0.png");
                places.push_back(title.path + "/sce_sys/pic1.png");
            }
            // The system keeps a copy of every registered title's pictures,
            // disc images included, out of ORION's sight; request_backdrops
            // fetches it through the console's FTP server.
            places.push_back(backdrop_folder() + "/" + title.id + ".png");
            for (const std::string &place : places)
            {
                if (is_file(place))
                    return "file:" + place;
            }
        }
        return prefs_.blurred_covers && title.texture != 0 ? "icon:" + title.id : std::string();
    }

    // Asks the shell for a picture once the focus has rested on a cover a
    // moment (as the home screen does), and cross-fades through the sky: the
    // old one fades out before the new one fades in.
    void follow_backdrop(float dt)
    {
        constexpr float kDwell = 0.45f; // seconds on a cover before its picture is asked for
        const Title *target = hub_mode_ == -1                     ? hub_title()
                              : hub_mode_ == -2 && !view_.empty() ? &focused()
                                                                  : nullptr;
        const std::string wanted =
            target == nullptr || typing_ == Typing::search ? std::string() : backdrop_of(*target);
        if (wanted != backdrop_candidate_)
        {
            backdrop_candidate_ = wanted;
            backdrop_dwell_ = 0.0f;
        }
        backdrop_dwell_ += dt;
        const bool rested = backdrop_dwell_ >= kDwell;
        const bool file = backdrop_candidate_.rfind("file:", 0) == 0;
        if (rested && file && (backdrop_drawn_ == backdrop_candidate_ || backdrop_alpha_ <= 0.0f))
            context_.backdrop_path = backdrop_candidate_.substr(5);
        const bool ready = rested && !backdrop_candidate_.empty() &&
                           (!file || (context_.backdrop_shown == backdrop_candidate_.substr(5) &&
                                      context_.backdrop_texture != 0));
        // Swap what is drawn only once the old one has gone.
        if (backdrop_drawn_ != backdrop_candidate_ && backdrop_alpha_ <= 0.0f && ready)
            backdrop_drawn_ = backdrop_candidate_;
        const bool in = ready && backdrop_drawn_ == backdrop_candidate_;
        const float speed = context_.settings.reduced_motion ? 10.0f : 2.2f;
        backdrop_alpha_ = std::clamp(backdrop_alpha_ + (in ? speed : -speed) * dt, 0.0f, 1.0f);
    }

    // The player's picture fills the screen (cropped to it) under a light
    // veil of the page colour, deeper at the bottom where the hints are.
    void draw_wallpaper(gfx::DrawList &scene) const
    {
        const Rect screen = {0.0f, 0.0f, gfx::kVirtualWidth, gfx::kVirtualHeight};
        scene.image(context_.wallpaper_texture, screen, fill_uv(context_.wallpaper_aspect),
                    Color::rgb(0xffffff), 0.0f, prefs_.wallpaper_blur * 16.0f);
        scene.gradient_rect(screen, 0.0f, theme_.page.with_alpha(0.25f),
                            theme_.page.with_alpha(0.6f));
    }

    // The part of a picture of this aspect that fills the screen.
    static Rect fill_uv(float picture, float screen = gfx::kVirtualWidth / gfx::kVirtualHeight)
    {
        Rect uv = gfx::kFullUv;
        picture = std::max(0.2f, picture);
        if (picture > screen)
        {
            const float keep = screen / picture;
            uv.x += (1.0f - keep) * 0.5f;
            uv.w = keep;
        }
        else
        {
            const float keep = picture / screen;
            uv.y += (1.0f - keep) * 0.5f;
            uv.h = keep;
        }
        return uv;
    }

    // The picture fills the screen (cropped to it), under a veil of the page
    // colour that deepens towards the covers, so text stays readable. A cover
    // icon is a few hundred pixels: stretched over the screen and drawn again
    // at small offsets around itself it becomes a soft blur of its colours.
    void draw_backdrop(gfx::DrawList &scene) const
    {
        if (backdrop_alpha_ <= 0.0f || backdrop_drawn_.empty())
            return;
        // Below full strength the sky and its clouds show through.
        const float a = tween::smoothstep(backdrop_alpha_) * prefs_.background_strength;
        const Rect screen = {0.0f, 0.0f, gfx::kVirtualWidth, gfx::kVirtualHeight};
        const Color page = theme_.page;
        if (backdrop_drawn_.rfind("file:", 0) == 0)
        {
            if (context_.backdrop_texture == 0)
                return;
            scene.image(context_.backdrop_texture, screen, fill_uv(context_.backdrop_aspect),
                        Color::rgb(0xffffff, a), 0.0f);
            scene.gradient_rect(screen, 0.0f, page.with_alpha(0.55f * a),
                                page.with_alpha(0.9f * a));
            return;
        }
        const Title *title = find_title(backdrop_drawn_.substr(5));
        if (title == nullptr || title->texture == 0)
            return;
        const float aspect =
            title->icon_width > 0 && title->icon_height > 0
                ? static_cast<float>(title->icon_width) / static_cast<float>(title->icon_height)
                : 1.0f;
        const Rect uv = fill_uv(aspect);
        // Grown a little, so the offset copies still cover the edges.
        const Rect big = {-60.0f, -60.0f, screen.w + 120.0f, screen.h + 120.0f};
        scene.image(title->texture, big, uv, Color::rgb(0xffffff, 0.55f * a), 0.0f);
        constexpr int kTaps = 8;
        for (int i = 0; i < kTaps; ++i)
        {
            const float angle = 6.2831853f * static_cast<float>(i) / kTaps;
            const Rect moved = {big.x + std::cos(angle) * 44.0f, big.y + std::sin(angle) * 44.0f,
                                big.w, big.h};
            scene.image(title->texture, moved, uv, Color::rgb(0xffffff, 0.16f * a), 0.0f);
        }
        scene.gradient_rect(screen, 0.0f, page.with_alpha(0.62f * a), page.with_alpha(0.93f * a));
    }

    // The play records: what the launch helper wrote in ORION's folder
    // (/app0/play-log.txt), and, for the PC preview, one in the state folder;
    // then the system's own time where it has more (system-playtime.txt).
    static orion::PlayLog load_plays(const std::string &state_dir)
    {
        std::string text;
        std::string more;
        save::read_file("/app0/play-log.txt", &text, 4u << 20);
        if (!state_dir.empty() && save::read_file(state_dir + "/play-log.txt", &more, 4u << 20))
            text += "\n" + more;
        orion::PlayLog log = orion::read_play_log(text);
        std::string system;
        if (!state_dir.empty() &&
            save::read_file(state_dir + "/system-playtime.txt", &system, 1u << 20))
            orion::merge_system_play_time(system, &log);
        return log;
    }

    // The system's play time, read by a payload (its database is outside
    // ORION's sandbox): sent once, a few seconds in, so it does not meet the
    // rest-mode watcher at the loader; its answer is read when it is written.
    void follow_system_play_time()
    {
        const std::string &state = context_.library.state_dir;
        if (!sys::on_console() || data_missing_ || state.empty())
            return;
        const std::string file = state + "/system-playtime.txt";
        if (playtime_asked_ < 0.0f)
        {
            std::string elf;
            if (clock_ < 5.0f || launch_pending_ > 0.0f)
                return;
            playtime_asked_ = clock_;
            struct stat info = {};
            if (::stat(file.c_str(), &info) == 0)
                playtime_time_ = info.st_mtime;
            const std::string apps = state + "/" + orion::kSystemApps + "/index.txt";
            if (::stat(apps.c_str(), &info) == 0)
                apps_time_ = info.st_mtime;
            if (!save::read_file(kPlaytimePath, &elf, 8u << 20) || elf.empty())
                return;
            // The loader may not be up yet (just after autoboot): twice more,
            // ten seconds apart. What the last try met is kept for the note.
            auto error = std::make_shared<std::atomic<int>>(-1);
            helper_error_ = error;
            std::thread(
                [elf = std::move(elf), error]()
                {
                    int failed = 0;
                    for (int attempt = 0; attempt < 3; ++attempt)
                    {
                        if (attempt > 0)
                            std::this_thread::sleep_for(std::chrono::seconds(10));
                        failed = sys::send_payload(elf, kLoaderPort);
                        if (failed == 0)
                            break;
                        sys::log("[HUI] helper: no ELF loader on port %d (errno %d), try %d",
                                 kLoaderPort, failed, attempt + 1);
                    }
                    error->store(failed);
                })
                .detach();
            return;
        }
        note_missing_installs();
        if (clock_ - playtime_asked_ > 30.0f ||
            static_cast<int>(clock_ * 2.0f) == static_cast<int>((clock_ - last_dt_) * 2.0f))
            return;
        struct stat info = {};
        // The installed apps it listed: the titles are looked for again,
        // and what is new joins the library.
        const std::string apps = state + "/" + orion::kSystemApps + "/index.txt";
        if (::stat(apps.c_str(), &info) == 0 && info.st_mtime != apps_time_)
        {
            apps_time_ = info.st_mtime;
            if (!registered_.running())
                registered_.start(state, ftp_port());
        }
        if (::stat(file.c_str(), &info) != 0 || info.st_mtime == playtime_time_)
            return;
        playtime_time_ = info.st_mtime;
        plays_ = load_plays(state);
        sizes_ = orion::read_sizes(state);
        sized_id_.clear();
        const Sort sort = sort_of(sort_key());
        if (sort == Sort::played || sort == Sort::most_played || sort == Sort::largest ||
            sort == Sort::smallest)
            rebuild();
        else if (hub_mode_ == kHubRecent)
            rebuild_hub();
    }

    // Installed packages are read by the helper, or else by an FTP server: with
    // neither, the library lacks them and says so, once.
    void note_missing_installs()
    {
        if (helper_noted_ || !helper_error_ || helper_error_->load() <= 0 ||
            registered_.running() || registered_.result().ftp_port != 0)
            return;
        helper_noted_ = true;
        show_note(false, trf("Installed games may be missing: no ELF loader answered on port {0}",
                             {std::to_string(kLoaderPort)}));
    }

    const orion::PlayRecord &played(const Title &title) const
    {
        static const orion::PlayRecord kNever;
        const auto at = plays_.find(title.id);
        return at == plays_.end() ? kNever : at->second;
    }

    void index_titles()
    {
        ps5sx3_tiles_ = library::ps5sx3_game_tiles(context_.library);
        title_index_.clear();
        title_index_.reserve(titles().size());
        for (std::size_t i = 0; i < titles().size(); ++i)
            title_index_.try_emplace(titles()[i].id, i);
    }

    const Title *find_title(const std::string &id) const
    {
        if (id.empty())
            return nullptr;
        const auto index = title_index_.find(id);
        if (index != title_index_.end() && index->second < titles().size() &&
            titles()[index->second].id == id)
            return &titles()[index->second];
        for (const Title &title : titles())
        {
            if (title.id == id)
                return &title;
        }
        return nullptr;
    }

    // ORION's own title ID, from its param.json; empty off the console.
    static std::string own_title_id()
    {
        static const std::string id = []
        {
            std::string text;
            json::Value root;
            if (!save::read_file("/app0/sce_sys/param.json", &text, 1u << 20) ||
                !json::parse(text, &root))
                return std::string();
            return root["titleId"].string_or("");
        }();
        return id;
    }

    // A name for one line of the launch request.
    static std::string one_line(std::string text)
    {
        for (char &c : text)
        {
            if (c == '\n' || c == '\r' || c == '\t')
                c = ' ';
        }
        return text;
    }

    // The undoing of what the launch helper does for a game of RetroArch's,
    // for when it could not: the original is <file>.orion-backup, or there
    // was none (<file>.orion-absent).
    static void put_back(const std::string &file)
    {
        const std::string backup = file + ".orion-backup";
        const std::string absent = file + ".orion-absent";
        std::string bytes;
        if (save::read_file(backup, &bytes, 1u << 20))
        {
            if (write_shared(file, bytes))
                std::remove(backup.c_str());
        }
        else if (save::read_file(absent, &bytes, 1u << 20))
        {
            std::remove(file.c_str());
            std::remove(absent.c_str());
        }
    }

    // The core a game for an emulator runs with: the player's choice for
    // its system, else the first core that plays it.
    std::string core_for(const Title &title) const
    {
        const std::string shelf = library::shelf_system(title.system);
        const std::string chosen = prefs_.system_core(shelf);
        for (const library::System &system : context_.library.emulator.systems)
        {
            if (system.name != shelf)
                continue;
            if (!chosen.empty() &&
                std::find(system.cores.begin(), system.cores.end(), chosen) != system.cores.end())
                return chosen;
            return system.cores.empty() ? std::string() : system.cores.front();
        }
        return chosen;
    }

    // How a game for an emulator is played: the player's choice for it (Play
    // with…), else the emulator that found it, RetroArch with the system's core.
    library::Player player_of(const Title &title) const
    {
        if (title.system == "Nintendo - Switch" || title.system == "Nintendo - Switch 2")
        {
            auto candidates = library::players_for(context_.library.emulator, title);
            const auto chosen = prefs_.game_player(title.id);
            auto match = [](const auto &player) { return player.key == "eglantineps5"; };
            auto match_saved = std::find_if(candidates.begin(), candidates.end(), [&](const auto &p)
                                            { return match(p) && p.key == chosen; });
            if (match_saved != candidates.end())
                return std::move(*match_saved);
            auto first = std::find_if(candidates.begin(), candidates.end(), match);
            return first == candidates.end() ? library::Player{} : std::move(*first);
        }
        if (title.system == "Nintendo - GameCube" || title.system == "Nintendo - Wii")
        {
            const auto *app = context_.library.emulator.app("porpoise");
            if (app && app->root == "/app0/porpoise-runtime")
                return library::Player{app->key, app->name, app, {}, title.path};
        }
        if (title.system == "Sony - PlayStation")
        {
            const auto *app = context_.library.emulator.app("swanstationps5");
            if (app && app->root == "/app0/swanstation")
                return library::Player{app->key, app->name, app, {}, title.path};
        }
        if (title.system == "Sony - PlayStation 2")
        {
            const auto *app = context_.library.emulator.app("ps5sx2");
            if (app && app->root == "/app0/ps5sx2")
                return library::Player{app->key, app->name, app, {}, title.path};
        }
        if (title.system == "Sony - PlayStation Portable")
        {
            const auto *app = context_.library.emulator.app("psp5");
            if (app && app->root == "/app0/psp5")
                return library::Player{app->key, app->name, app, {}, title.path};
        }
        if (title.system == "Microsoft - Xbox")
        {
            const auto *app = context_.library.emulator.app("xpsemu");
            if (app && app->root == "/app0/xpsemu")
                return library::Player{app->key, app->name, app, {}, title.path};
        }
        if (title.system == "Microsoft - Xbox 360")
        {
            const auto *app = context_.library.emulator.app("ps5x360");
            if (app && app->root == "/app0")
                return library::Player{app->key, app->name, app, {}, title.path};
            app = context_.library.emulator.app("trinity360");
            return app ? library::Player{app->key, app->name, app, {}, title.path}
                       : library::Player{};
        }
        if (title.system == "Nintendo - Wii U" || title.system == "Nintendo - Nintendo DS" ||
            title.system == "Nintendo - Nintendo 3DS")
        {
            auto players = library::players_for(context_.library.emulator, title);
            const auto bundled = std::find_if(players.begin(), players.end(), [](const auto &player)
                { return player.key == "ecam" && player.app->root == "/app0/playtendoh"; });
            if (bundled != players.end())
                return std::move(*bundled);
        }
        if (retro_platform(hub_category(title)))
        {
            const auto chosen = prefs_.game_player(title.id);
            constexpr std::string_view prefix = "retroarch:";
            const auto core = chosen.starts_with(prefix) ? chosen.substr(prefix.size()) : core_for(title);
            auto player = library::retro_player(context_.library.emulator, title, core);
            if (player.app)
                return player;
        }
        const auto *genesis = context_.library.emulator.app("genesisplusgx");
        if (genesis && genesis->root == "/app0/genplusgx" &&
            std::find(genesis->systems.begin(), genesis->systems.end(), title.system) !=
                genesis->systems.end())
        {
            for (const auto &player : library::players_for(context_.library.emulator, title))
                if (player.app == genesis)
                    return player;
        }
        if (title.system == "Sega - Dreamcast")
        {
            auto players = library::players_for(context_.library.emulator, title);
            const auto flycast = std::find_if(players.begin(), players.end(), [](const auto &player)
                                              { return player.key == "psflycast"; });
            if (flycast != players.end() && flycast->app->root == "/app0/psflycast")
                return std::move(*flycast);
        }
        const std::string chosen = prefs_.game_player(title.id);
        if (!chosen.empty())
        {
            for (library::Player &player : library::players_for(context_.library.emulator, title))
            {
                if (player.key == chosen)
                    return player;
            }
        }
        library::Player player;
        player.app = context_.library.emulator.app_of(title);
        player.rom = title.rom;
        if (player.app != nullptr && player.app->key == "retroarch")
        {
            player.core = core_for(title);
            player.key = "retroarch:" + player.core;
        }
        else if (player.app != nullptr)
            player.key = player.app->key;
        return player;
    }

    // The app a game for an emulator starts in, by name.
    std::string emulator_name(const Title &title) const
    {
        const library::Player player = player_of(title);
        return player.app != nullptr ? player.app->name : tr("not installed");
    }

    std::string core_name(const std::string &file) const
    {
        for (const library::Core &core : context_.library.emulator.cores)
        {
            if (core.file == file)
                return core.name;
        }
        return file.empty() ? tr("no core") : file;
    }

    void log_launch(const Title &title, const std::string &what) const
    {
        const std::string &dir = context_.library.state_dir;
        if (dir.empty() || !save::ensure_directory(dir))
            return;
        std::string text;
        save::read_file(dir + "/launch.txt", &text, 64u << 10);
        char stamp[32];
        std::snprintf(stamp, sizeof(stamp), "%lld", static_cast<long long>(std::time(nullptr)));
        text +=
            std::string(stamp) + "  orion   " + title.id + "  " + title.name + "  " + what + "\n";
        // The newest lines are the ones that matter; keep the file small.
        if (text.size() > 32u << 10)
            text.erase(0, text.find('\n', text.size() - (24u << 10)) + 1);
        save::write_atomic(dir + "/launch.txt", text);
    }

    // The look as it is now becomes a theme file of the player's, which the
    // look then wears, so further tweaks start from it.
    void save_theme(app::Feedback &feedback)
    {
        orion::ThemeFile file = orion::theme_of(look_, themes_);
        const std::string name = name_.empty() ? tr("My theme") : name_;
        std::string id = orion::theme_id_from_name(name);
        if (id.empty())
            id = "my-theme";
        // Never take a built-in theme's id; number the player's own instead.
        const std::string stem = id;
        for (int n = 2; themes_.find(id) != nullptr && !themes_.find(id)->user; ++n)
            id = stem + "-" + std::to_string(n);
        file.id = id;
        file.name = name;
        file.author = "";
        file.description = file.family.empty() ? tr("Made in Limitless from a theme")
                                               : trf("Made in Limitless from {0}", {file.family});
        std::string error;
        if (themes_.save_user_theme(std::move(file), &error))
        {
            look_.base = id;
            orion::save_look(context_.library.state_dir, look_);
            restyle();
            launch_ok_ = true;
            launch_message_ = trf("Saved the theme “{0}”", {name});
            feedback.play(audio::Cue::saved);
        }
        else
        {
            launch_ok_ = false;
            launch_message_ = trf("Could not save the theme: {0}", {error});
            feedback.play(audio::Cue::error);
        }
        launch_shown_ = 4.0f;
        if (settings_.is_open())
            settings_.refresh(look_, prefs_);
    }

    bool soft_patches_enabled(const std::string &id) const
    {
        const auto &disabled = prefs_.soft_patches_disabled;
        return std::find(disabled.begin(), disabled.end(), id) == disabled.end();
    }

    bool has_local_soft_patch(const Title &title) const
    {
        if (!title.is_rom() || player_of(title).key.rfind("retroarch:", 0) != 0)
            return false;
        const auto dot = title.path.rfind('.');
        if (dot == std::string::npos || dot < title.path.rfind('/'))
            return false;
        const std::string stem = title.path.substr(0, dot);
        for (const char *ext : {".ips", ".bps", ".ups"})
        {
            struct stat info = {};
            if (::stat((stem + ext).c_str(), &info) == 0 && S_ISREG(info.st_mode))
                return true;
        }
        return false;
    }

    // ---- details ----

    // A title's page (orion/title_details.hpp): what it is, where it lives,
    // its history; Play and Favourite from there.
    void open_details(const std::string &id, app::Feedback &feedback,
                      orion::TitleDetails::Page page = orion::TitleDetails::Page::details)
    {
        const Title *title = find_title(id);
        if (title == nullptr)
            return;
        details_id_ = id;
        orion::TitleFacts facts;
        facts.name = title->name;
        facts.platform = title->is_rom() ? library::short_system_name(title->system)
                                         : library::platform_name(title->platform);
        // Keep the installed patch version independent of the base version.
        facts.description = title->description;
        if (facts.description.empty() && description_id_ == id && !description_.text.empty())
        {
            facts.description = description_.text;
            facts.description_source = description_.source();
        }
        facts.show_installed_content = shows_installed_content(*title);
        if (facts.show_installed_content)
            facts.update_version = tr("Unknown");
        if (title->is_rom())
        {
            const std::size_t slash = title->path.rfind('/');
            facts.file = slash == std::string::npos ? title->path : title->path.substr(slash + 1);
            facts.kind = library::short_system_name(title->system);
            facts.plays_with = player_label(*title);
            if (facts.plays_with.empty())
                facts.plays_with = emulator_name(*title);
        }
        else
        {
            facts.id = title->id;
            facts.version = title->version;
            if (facts.show_installed_content && !title->id.empty())
            {
                const orion::Installed installed =
                    orion::read_installed(context_.library.state_dir);
                facts.dlc_known = installed.addcont_known;
                if (const auto version = installed.versions.find(title->id);
                    version != installed.versions.end())
                    facts.installed_version = version->second;
                const std::string prefix = title->id + "/";
                for (const std::string &entry : installed.addcont)
                {
                    if (entry.compare(0, prefix.size(), prefix) == 0)
                        facts.dlc.push_back(entry.substr(prefix.size()));
                }
            }
            facts.kind = tr(shelf_name(library::shelf_of(*title)));
            facts.plays_with = library::platform_name(title->platform);
            facts.kept_as = title->source == library::Source::image       ? tr("Image")
                            : title->source == library::Source::installed ? tr("Installed")
                            : title->source == library::Source::payload   ? tr("ELF program")
                                                                          : tr("Folder");
            facts.folder = title->source == library::Source::folder;
        }
        facts.path = title->path;
        facts.drive = hub_storage_name(hub_storage_of(*title));
        const orion::PlayRecord &record = played(*title);
        const std::int64_t now = static_cast<std::int64_t>(std::time(nullptr));
        if (record.sessions > 0)
        {
            facts.play_time = orion::play_time_text(record.seconds);
            facts.last_played = orion::ago_text(record.last, now);
        }
        if (title->added > 0)
            facts.added = orion::ago_text(title->added, now);
        facts.favourite = favourite_of(title->id);
        const auto *emulator = game_emulator(*title);
        details_emulator_.clear();
        if (emulator != nullptr)
        {
            details_emulator_ = emulator->key;
            facts.emulator_name = emulator->name;
        }
        details_psp_disc_.clear();
        details_psp_root_.clear();
        if (emulator != nullptr && emulator->key == "psp5")
        {
            details_psp_root_ = emulator->root;
            details_psp_disc_ = library::psp5_cheat_disc_id(title->path, details_psp_root_);
            facts.has_psp5_cheats = !details_psp_disc_.empty();
            facts.psp5_cheats_enabled =
                facts.has_psp5_cheats &&
                library::psp5_cheats_enabled(details_psp_root_, details_psp_disc_);
        }
        facts.has_soft_patch = has_local_soft_patch(*title);
        facts.soft_patches_enabled = soft_patches_enabled(title->id);
        facts.texture = title->sharp_texture != 0 ? title->sharp_texture : title->texture;
        const int w = title->sharp_texture != 0 ? title->sharp_width : title->icon_width;
        const int h = title->sharp_texture != 0 ? title->sharp_height : title->icon_height;
        facts.aspect = w > 0 && h > 0 ? static_cast<float>(w) / static_cast<float>(h) : 1.0f;
        details_.open(std::move(facts), feedback, page);
    }

    void update_details(const InputFrame &input, app::Feedback &feedback)
    {
        switch (details_.handle(input, feedback))
        {
        case orion::TitleDetails::Choice::play:
            details_.close(feedback);
            if (hub_mode_ == -2)
                launch(details_id_, feedback);
            else
                queue_hub_launch(details_id_, feedback);
            break;
        case orion::TitleDetails::Choice::favourite:
            toggle_favourite(details_id_, feedback);
            details_.set_favourite(favourite_of(details_id_));
            break;
        case orion::TitleDetails::Choice::soft_patch:
        {
            auto &disabled = prefs_.soft_patches_disabled;
            const bool was_enabled = soft_patches_enabled(details_id_);
            if (was_enabled)
                disabled.push_back(details_id_);
            else
                std::erase(disabled, details_id_);
            if (orion::save_prefs(context_.library.state_dir, prefs_))
            {
                details_.set_soft_patches_enabled(!was_enabled);
                hub_mods_id_.clear();
                feedback.play(audio::Cue::saved);
            }
            else
            {
                if (was_enabled)
                    disabled.pop_back();
                else
                    disabled.push_back(details_id_);
                feedback.play(audio::Cue::error);
            }
            break;
        }
        case orion::TitleDetails::Choice::psp_cheats:
        {
            const bool enabled =
                !library::psp5_cheats_enabled(details_psp_root_, details_psp_disc_);
            if (library::set_psp5_cheats(details_psp_root_, details_psp_disc_, enabled))
            {
                details_.set_psp5_cheats_enabled(enabled);
                hub_mods_id_.clear();
                feedback.play(audio::Cue::saved);
            }
            else
                feedback.play(audio::Cue::error);
            break;
        }
        case orion::TitleDetails::Choice::emulator_settings:
            details_.close(feedback);
            open_settings(feedback, orion::SettingsPanel::Section::emulators, details_emulator_);
            break;
        case orion::TitleDetails::Choice::resolution_scale:
        {
            const Title *title = find_title(details_id_);
            const auto *app = context_.library.emulator.app(details_emulator_);
            if (title == nullptr || app == nullptr)
                break;
            if (app->key != "ps5sx2")
                break;
            const int current = orion::ps5sx2_resolution_multiplier(title->path);
            const int value = current >= 6 ? 1 : current + 1;
            const bool saved =
                current > 0 && orion::set_ps5sx2_resolution_multiplier(title->path, value);
            if (saved)
            {
                details_.set_resolution_scale(value);
                feedback.play(audio::Cue::saved);
            }
            else
                feedback.play(audio::Cue::error);
            break;
        }
        case orion::TitleDetails::Choice::closed:
        case orion::TitleDetails::Choice::none:
            break;
        }
    }

    void toggle_favourite(const std::string &id, app::Feedback &feedback)
    {
        const auto found = std::find(favourites_.begin(), favourites_.end(), id);
        if (found == favourites_.end())
        {
            favourites_.push_back(id);
            feedback.play(audio::Cue::favorite_on);
        }
        else
        {
            favourites_.erase(found);
            feedback.play(audio::Cue::favorite_off);
        }
        library::save_favourites(context_.library.state_dir, favourites_);
        // On the Favourites shelf an unstarred title leaves the view.
        rebuild();
    }

    // ---- the view ----

    const std::vector<Title> &titles() const
    {
        return context_.library.titles;
    }

    // The title the buttons act on: the Continue playing row's while it has
    // the focus, else the grid's.
    const Title &focused() const
    {
        if (continue_focus_ && continue_shown())
            return titles()[static_cast<std::size_t>(
                continue_view_[static_cast<std::size_t>(continue_.focus())])];
        return grid_focused();
    }

    struct FolderMeasurement
    {
        std::string path;
        std::uint64_t bytes = 0;
        std::atomic<bool> done{false};
    };

    void follow_folder_measurement()
    {
        if (!folder_measurement_ || !folder_measurement_->done.load())
            return;
        file_bytes_[folder_measurement_->path] = folder_measurement_->bytes;
        sized_id_.clear();
        folder_measurement_.reset();
    }

    // A title's size: a single file's own (a game for an emulator, an ELF
    // program, an image), else the system's figure for what it registered;
    // 0 when neither is known. An image's file comes first: the system's
    // figure for a mounted image is what it installed, not the image, and
    // Details shows the file (issue #26).
    std::uint64_t size_of(const Title &title)
    {
        if (title.system == "Sony - PlayStation 3")
        {
            const auto folder = title.content_folder.empty() ? orion::ps3_game_directory(title.path)
                                                             : title.content_folder;
            if (!folder.empty())
            {
                if (const auto at = file_bytes_.find(title.path); at != file_bytes_.end())
                {
                    if (at->second > 0)
                        return at->second;
                    const auto saved = sizes_.find(title.id);
                    return saved != sizes_.end() ? saved->second : 0;
                }
                if (!folder_measurement_)
                {
                    auto request = std::make_shared<FolderMeasurement>();
                    request->path = title.path;
                    folder_measurement_ = request;
                    std::thread(
                        [request, folder]
                        {
                            request->bytes = orion::game_directory_bytes(folder);
                            request->done.store(true);
                        })
                        .detach();
                }
                if (const auto saved = sizes_.find(title.id); saved != sizes_.end())
                    return saved->second;
                return 0;
            }
        }
        const bool one_file = title.is_rom() || title.source == library::Source::payload ||
                              title.source == library::Source::image;
        if (one_file && !title.path.empty())
        {
            const auto [at, fresh] = file_bytes_.try_emplace(title.path, 0);
            struct stat info = {};
            if (fresh && ::stat(title.path.c_str(), &info) == 0 && S_ISREG(info.st_mode))
                at->second = static_cast<std::uint64_t>(info.st_size);
            if (at->second != 0 || title.is_rom())
                return at->second;
        }
        if (!title.is_rom())
        {
            if (const auto at = sizes_.find(title.id); at != sizes_.end())
                return at->second;
        }
        return 0;
    }

    // The focused title's size, for the line under the covers: worked out
    // here, as the focus moves, since draw() reads no files.
    void follow_focused_size()
    {
        if (view_.empty())
            return;
        const Title &title = focused();
        if (title.id == sized_id_)
            return;
        sized_id_ = title.id;
        focused_bytes_ = size_of(title);
    }

    const Title &grid_focused() const
    {
        return titles()[static_cast<std::size_t>(view_[focus_index()])];
    }

    // The row of what was played last, over the All tab's covers.
    bool continue_shown() const
    {
        // Cases want the whole height: the row stays away there.
        return !continue_view_.empty() && bar_key() == "all" && query_.empty() &&
               prefs_.continue_row && view() != View::cases;
    }

    bool favourite_of(const std::string &id) const
    {
        return std::find(favourites_.begin(), favourites_.end(), id) != favourites_.end();
    }

    // The tab whose covers show: on the Emulators tab, the system picked
    // under it, so each system keeps its own theme, sort and covers.
    std::string active_key() const
    {
        const std::string bar = bar_key();
        const int sub = subtabs_.active();
        if (sub >= 0 && sub < static_cast<int>(sub_keys_.size()))
            return sub_keys_[static_cast<std::size_t>(sub)];
        return bar;
    }

    // The tab active in the tab bar itself.
    std::string bar_key() const
    {
        const int active = tabs_.active();
        return active >= 0 && active < static_cast<int>(tab_keys_.size())
                   ? tab_keys_[static_cast<std::size_t>(active)]
                   : std::string("all");
    }

    bool on_emulators_tab() const
    {
        return bar_key() == kEmulatorsTab;
    }

    // A tab with tabs inside it holds theirs too: it is the All at the head
    // of its row of sub-tabs, and its count on the bar is all of them.
    bool on_tab(const Title &title, const std::string &key) const
    {
        if (on_tab_itself(title, key))
            return true;
        if (const auto row = child_rows_.find(key); row != child_rows_.end())
        {
            for (const auto &[child, item] : row->second)
            {
                if (on_tab_itself(title, child))
                    return true;
            }
        }
        return false;
    }

    bool on_tab_itself(const Title &title, const std::string &key) const
    {
        // A title removed since the scan is on no tab.
        if (removed_ids_.count(title.id) != 0)
            return false;
        // A hidden title is on the Hidden tab and nowhere else.
        if (prefs_.title_hidden(title.id))
            return key == kHiddenTab;
        if (key == kHiddenTab)
            return false;
        // Games for an emulator live on their system's tab (and in
        // Favourites and the player's tabs), never on the console's shelves:
        // a few hundred ROMs would bury everything else.
        if (title.is_rom())
        {
            const std::string &shelf = library::shelf_of(title.system);
            if (!prefs_.system_enabled(shelf))
                return false;
            if (key == kEmulatorsTab)
                return true;
            if (key == "favourites")
                return favourite_of(title.id);
            if (key.rfind("sys:", 0) == 0)
                return key.compare(4, std::string::npos, shelf) == 0;
            if (key.rfind("tab:", 0) == 0)
            {
                const orion::CustomTab *placed = prefs_.placement(title.id);
                return (placed != nullptr && key.compare(4, std::string::npos, placed->id) == 0) ||
                       prefs_.copied_to(title.id, key.substr(4));
            }
            return false;
        }
        if (key.rfind("sys:", 0) == 0)
            return false;
        if (key == "all")
            return true;
        if (key == "favourites")
            return favourite_of(title.id);
        const orion::CustomTab *placed = prefs_.placement(title.id);
        if (key.rfind("tab:", 0) == 0)
            return (placed != nullptr && key.compare(4, std::string::npos, placed->id) == 0) ||
                   prefs_.copied_to(title.id, key.substr(4));
        // A built-in shelf; a moved title may have left it, or been moved
        // to another.
        if (const std::string shelf = prefs_.placed_shelf(title.id); !shelf.empty())
            return key == shelf;
        if (placed != nullptr && prefs_.moved_leave_shelf)
            return false;
        const library::Shelf shelf = library::shelf_of(title);
        return (key == "games" && shelf == library::Shelf::games) ||
               (key == "homebrew" && shelf == library::Shelf::homebrew) ||
               (key == "media" && shelf == library::Shelf::media);
    }

    // The built-in shelf a title belongs on by itself.
    static std::string shelf_key_of(const Title &title)
    {
        switch (library::shelf_of(title))
        {
        case library::Shelf::games:
            return "games";
        case library::Shelf::homebrew:
            return "homebrew";
        case library::Shelf::media:
            return "media";
        }
        return {};
    }

    int focus_index() const
    {
        return std::clamp(grid_.focus(), 0, std::max(0, static_cast<int>(view_.size()) - 1));
    }

    // A built-in tab's name on the tab bar: the player's, or its own.
    std::string tab_label(const std::string &key, std::string own) const
    {
        std::string name = prefs_.tab_name(key);
        return name.empty() ? own : name;
    }

    // The tab row: the built-in shelves, then the player's tabs. The active
    // tab is chosen by key, so it survives tabs being added, moved or removed.
    // A tab inside another (TabPrefs::parent) leaves the bar for that tab's
    // row of sub-tabs, while the other is on the bar.
    void rebuild_tabs(const std::string &active)
    {
        tab_keys_.clear();
        std::vector<ui::TabItem> tabs;
        const auto add = [&](std::string key, std::string name)
        {
            ui::TabItem item;
            item.label = std::move(name);
            item.badge = static_cast<int>(std::count_if(
                titles().begin(), titles().end(), [&](const Title &t) { return on_tab(t, key); }));
            tabs.push_back(std::move(item));
            tab_keys_.push_back(std::move(key));
        };
        for (const Shelf &shelf : kShelves)
        {
            if (!prefs_.tab_hidden(shelf.key))
                add(shelf.key, tab_label(shelf.key, tr(shelf.name)));
        }
        // The systems: a tab each, or one Emulators tab with a row of them.
        sub_keys_.clear();
        std::vector<ui::TabItem> systems;
        for (const library::System &system : context_.library.emulator.systems)
        {
            if (!prefs_.system_enabled(system.name))
                continue;
            ui::TabItem item;
            item.label = tab_label("sys:" + system.name, system.short_name);
            item.badge = system.games;
            systems.push_back(std::move(item));
            sub_keys_.push_back("sys:" + system.name);
        }
        // Emulators found and no games for them yet: the tab is there all the
        // same, and says where games go (draw_empty).
        const bool grouped =
            prefs_.group_systems && (!sub_keys_.empty() || !context_.library.emulator.apps.empty());
        if (grouped && !prefs_.tab_hidden(kEmulatorsTab))
            add(kEmulatorsTab, tab_label(kEmulatorsTab, tr("Emulators")));
        else
        {
            for (std::size_t i = 0; i < sub_keys_.size(); ++i)
                add(sub_keys_[i], systems[i].label);
            sub_keys_.clear();
            systems.clear();
        }
        for (const orion::CustomTab &tab : prefs_.tabs)
        {
            if (!prefs_.tab_hidden("tab:" + tab.id))
                add("tab:" + tab.id, tab.name);
        }
        // Hidden, last, while something is hidden, unless the player hid
        // the tab itself (Settings, Tabs, its page, brings it back).
        if (any_hidden() && !prefs_.tab_hidden(kHiddenTab))
            add(kHiddenTab, tab_label(kHiddenTab, tr("Hidden")));
        // Every tab hidden: All stays, or nothing could be reached (Settings
        // brings the others back).
        if (tab_keys_.empty())
            add("all", tab_label("all", tr("All")));
        // The player's order (Settings, Tabs, a tab's page, Move left/right).
        {
            const std::vector<std::string> order = prefs_.ordered_tabs(tab_keys_);
            std::vector<ui::TabItem> sorted;
            for (const std::string &key : order)
            {
                const auto at = std::find(tab_keys_.begin(), tab_keys_.end(), key);
                sorted.push_back(tabs[static_cast<std::size_t>(at - tab_keys_.begin())]);
            }
            tab_keys_ = order;
            tabs = std::move(sorted);
        }
        // Tabs inside another on the bar go to its row, in the bar's order.
        child_rows_.clear();
        {
            std::vector<std::string> keys;
            std::vector<ui::TabItem> items;
            for (std::size_t i = 0; i < tab_keys_.size(); ++i)
            {
                const std::string parent = prefs_.tab_parent(tab_keys_[i]);
                if (!parent.empty() && parent != tab_keys_[i] &&
                    std::find(tab_keys_.begin(), tab_keys_.end(), parent) != tab_keys_.end())
                    child_rows_[parent].push_back({tab_keys_[i], tabs[i]});
                else
                {
                    keys.push_back(tab_keys_[i]);
                    items.push_back(tabs[i]);
                }
            }
            tab_keys_ = std::move(keys);
            tabs = std::move(items);
        }
        tabs_.set_tabs(std::move(tabs));
        system_keys_ = std::move(sub_keys_);
        system_tabs_ = std::move(systems);
        // A system asked for while grouped is the Emulators tab and its row;
        // a tab inside another, that tab and its row.
        std::string bar =
            grouped && active.rfind("sys:", 0) == 0 ? std::string(kEmulatorsTab) : active;
        if (const std::string parent = prefs_.tab_parent(active); child_rows_.count(parent) != 0)
            bar = parent;
        int index = 0;
        for (std::size_t i = 0; i < tab_keys_.size(); ++i)
        {
            if (tab_keys_[i] == bar)
                index = static_cast<int>(i);
        }
        tabs_.set_active(index, true);
        fill_subrow(active);
    }

    // The row under the tab bar for the tab on it: Emulators' systems, or a
    // tab's own titles and then the tabs inside it; none for any other.
    // `want` is the one to show, when it is in the row.
    void fill_subrow(const std::string &want)
    {
        const std::string bar = bar_key();
        std::vector<ui::TabItem> items;
        sub_keys_.clear();
        if (bar == kEmulatorsTab)
        {
            sub_keys_ = system_keys_;
            items = system_tabs_;
        }
        else if (const auto row = child_rows_.find(bar); row != child_rows_.end())
        {
            // All first: the tab itself, which holds its sub-tabs' titles too.
            ui::TabItem all = tabs_.tab(tabs_.active());
            all.label = tr("All");
            sub_keys_.push_back(bar);
            items.push_back(all);
            for (const auto &[key, item] : row->second)
            {
                sub_keys_.push_back(key);
                items.push_back(item);
            }
        }
        subtabs_.set_tabs(std::move(items));
        int sub = 0;
        for (std::size_t i = 0; i < sub_keys_.size(); ++i)
        {
            if (sub_keys_[i] == want)
                sub = static_cast<int>(i);
        }
        subtabs_.set_active(sub, true);
    }

    // A row of sub-tabs shows under the bar: Emulators always, any tab with
    // tabs inside it.
    bool has_subrow() const
    {
        return on_emulators_tab() || !sub_keys_.empty();
    }

    // Recomputes what the grid shows from the tab, the query and the sort,
    // keeping the focus on the same title when it is still there.
    void rebuild()
    {
        sync_sort();
        std::string keep;
        if (!view_.empty())
            keep = grid_focused().id;
        // The counts follow favourites and placements.
        for (std::size_t i = 0; i < tab_keys_.size(); ++i)
            tabs_.tab(static_cast<int>(i)).badge =
                static_cast<int>(std::count_if(titles().begin(), titles().end(), [&](const Title &t)
                                               { return on_tab(t, tab_keys_[i]); }));
        for (std::size_t i = 0; i < sub_keys_.size(); ++i)
            subtabs_.tab(static_cast<int>(i)).badge =
                static_cast<int>(std::count_if(titles().begin(), titles().end(), [&](const Title &t)
                                               { return on_tab(t, sub_keys_[i]); }));
        rebuild_continue();
        // The covers make room for the systems' row on the Emulators tab, and
        // for Continue playing on All.
        const float top = has_subrow()       ? kGridTop + kSubRoom
                          : continue_shown() ? kGridTop + kContinueRoom
                                             : kGridTop;
        apply_view(top);

        const std::string key = active_key();
        const std::string needle = folded(query_);
        view_.clear();
        for (std::size_t i = 0; i < titles().size(); ++i)
        {
            const Title &title = titles()[i];
            if (!on_tab(title, key))
                continue;
            if (!needle.empty() && folded(title.name).find(needle) == std::string::npos &&
                folded(title.id).find(needle) == std::string::npos)
                continue;
            view_.push_back(static_cast<int>(i));
        }
        // By name first: the scan sorted the console's titles, but games for
        // an emulator come after them, and a tab (Favourites, your own) can
        // hold both. Every other order is a stable sort on top of it, so ties
        // stay alphabetical.
        {
            std::vector<std::pair<std::string, int>> keyed;
            keyed.reserve(view_.size());
            for (const int index : view_)
                keyed.emplace_back(folded(titles()[static_cast<std::size_t>(index)].name), index);
            std::stable_sort(keyed.begin(), keyed.end(),
                             [](const auto &a, const auto &b) { return a.first < b.first; });
            for (std::size_t i = 0; i < keyed.size(); ++i)
                view_[i] = keyed[i].second;
        }
        switch (sort_of(sort_key()))
        {
        case Sort::name_reversed:
            std::reverse(view_.begin(), view_.end());
            break;
        case Sort::recent:
            std::stable_sort(view_.begin(), view_.end(),
                             [&](int a, int b) { return titles()[a].added > titles()[b].added; });
            break;
        case Sort::platform:
            std::stable_sort(view_.begin(), view_.end(), [&](int a, int b)
                             { return titles()[a].platform < titles()[b].platform; });
            break;
        case Sort::tag:
            std::stable_sort(view_.begin(), view_.end(), [&](int a, int b)
                             { return tag_of(titles()[a]) < tag_of(titles()[b]); });
            break;
        case Sort::played:
            std::stable_sort(view_.begin(), view_.end(), [&](int a, int b)
                             { return played(titles()[a]).last > played(titles()[b]).last; });
            break;
        case Sort::most_played:
            std::stable_sort(view_.begin(), view_.end(), [&](int a, int b)
                             { return played(titles()[a]).seconds > played(titles()[b]).seconds; });
            break;
        case Sort::custom:
            if (const std::vector<std::string> *order = prefs_.title_order(key))
            {
                std::unordered_map<std::string, std::size_t> place;
                for (std::size_t i = 0; i < order->size(); ++i)
                    place.emplace((*order)[i], i);
                const auto at = [&](int index)
                {
                    const auto found = place.find(titles()[static_cast<std::size_t>(index)].id);
                    return found == place.end() ? order->size() : found->second;
                };
                std::stable_sort(view_.begin(), view_.end(),
                                 [&](int a, int b) { return at(a) < at(b); });
            }
            break;
        case Sort::largest:
        case Sort::smallest:
        {
            const bool largest = sort_of(sort_key()) == Sort::largest;
            std::unordered_map<int, std::uint64_t> bytes;
            for (const int index : view_)
                bytes[index] = size_of(titles()[static_cast<std::size_t>(index)]);
            std::stable_sort(view_.begin(), view_.end(),
                             [&](int a, int b)
                             {
                                 const std::uint64_t x = bytes[a];
                                 const std::uint64_t y = bytes[b];
                                 if ((x == 0) != (y == 0))
                                     return y == 0; // unknown last
                                 return largest ? x > y : x < y;
                             });
            break;
        }
        default:
            break;
        }

        std::vector<ui::CardItem> items;
        int focus = 0;
        for (std::size_t i = 0; i < view_.size(); ++i)
        {
            const Title &title = titles()[static_cast<std::size_t>(view_[i])];
            if (title.id == keep)
                focus = static_cast<int>(i);
            items.push_back(card_of(title, view_[i]));
        }
        grid_.set_items(std::move(items));
        // By tag, each tag is a section of its own with its name over it.
        if (sort_of(sort_key()) == Sort::tag)
        {
            std::vector<ui::GridSection> sections;
            for (std::size_t i = 0; i < view_.size(); ++i)
            {
                std::string label = tag_of(titles()[static_cast<std::size_t>(view_[i])]).second;
                if (sections.empty() || sections.back().label != label)
                {
                    ui::GridSection section;
                    section.first = static_cast<int>(i);
                    section.label = std::move(label);
                    sections.push_back(std::move(section));
                }
            }
            grid_.set_sections(std::move(sections));
        }
        rebuild_hub();
        mark_bare_covers();
        if (!view_.empty())
            grid_.set_focus(focus, true);
        if (view() == View::cases)
        {
            cases_.set_items(grid_.items());
            cases_.set_focus(grid_.focus(), true);
        }
    }

    // What a title is, in the order "Tag" sorts them: games (PS5, PS4 and
    // every emulated system together, by name), homebrew, media. Platform is
    // the order that splits games by system.
    std::pair<int, std::string> tag_of(const Title &title) const
    {
        if (title.is_rom())
            return {0, tr("Games")};
        if (library::shelf_of(title) == library::Shelf::media)
            return {2, tr("Media")};
        if (library::shelf_of(title) == library::Shelf::homebrew)
            return {1, tr("Homebrew")};
        return {0, tr("Games")};
    }

    // A title's cover, for the grid and the Continue playing row; index is
    // its place in titles().
    ui::CardItem card_of(const Title &title, int index) const
    {
        ui::CardItem item;
        item.title = title.name;
        item.subtitle = describe(title, emulator_name(title));
        item.badge.clear(); // the art slot draws the category banner
        item.texture = title.texture;
        if (title.icon_width > 0 && title.icon_height > 0)
            item.image_aspect =
                static_cast<float>(title.icon_width) / static_cast<float>(title.icon_height);
        item.top = hashed_color(title.id, 0.55f, 0.42f);
        item.bottom = hashed_color(title.id, 0.7f, 0.2f);
        item.accent = hashed_color(title.id, 0.6f, 1.0f);
        item.tag = index;
        // Ticked while selecting; the one being carried while arranging.
        item.selected = (selecting_ && selected_.count(title.id) > 0) ||
                        (arranging_ && title.id == arranged_id_);
        return item;
    }

    // What was played last through ORION, newest first: console titles and
    // emulators' games alike, for the row over the All tab.
    void rebuild_continue()
    {
        std::string kept;
        if (!continue_view_.empty() && continue_.focus() >= 0 &&
            continue_.focus() < static_cast<int>(continue_view_.size()))
            kept = titles()[static_cast<std::size_t>(
                                continue_view_[static_cast<std::size_t>(continue_.focus())])]
                       .id;
        continue_view_.clear();
        for (std::size_t i = 0; i < titles().size(); ++i)
        {
            const Title &title = titles()[i];
            if (played(title).sessions > 0 && !prefs_.title_hidden(title.id) &&
                (!title.is_rom() || prefs_.system_enabled(library::shelf_system(title.system))))
                continue_view_.push_back(static_cast<int>(i));
        }
        std::stable_sort(continue_view_.begin(), continue_view_.end(), [&](int a, int b)
                         { return played(titles()[a]).last > played(titles()[b]).last; });
        if (continue_view_.size() > kContinueCount)
            continue_view_.resize(kContinueCount);
        std::vector<ui::CardItem> items;
        int focus = 0;
        for (std::size_t i = 0; i < continue_view_.size(); ++i)
        {
            const Title &title = titles()[static_cast<std::size_t>(continue_view_[i])];
            items.push_back(card_of(title, continue_view_[i]));
            items.back().subtitle.clear(); // a short row: the name is enough
            items.back().bare =
                items.back().texture != 0 &&
                std::fabs(std::log(std::max(0.2f, items.back().image_aspect))) >= 0.18f;
            if (title.id == kept)
                focus = static_cast<int>(i);
        }
        continue_.set_items(std::move(items));
        if (!continue_view_.empty())
            continue_.set_focus(focus, true);
        if (!continue_shown())
            continue_focus_ = false;
    }

    // A picture of another shape than the tiles (a box among square icons)
    // lies on the page, with no plate in the game's colours behind it: every
    // tile stays the same size and every picture looks as on its own tab.
    void mark_bare_covers()
    {
        const float tile = std::max(0.2f, grid_.style.card.art_aspect);
        for (int i = 0; i < grid_.count(); ++i)
        {
            ui::CardItem &item = grid_.item(i);
            item.bare = item.texture != 0 &&
                        std::fabs(std::log(std::max(0.2f, item.image_aspect) / tile)) >= 0.18f;
        }
    }

    // ---- drawing ----

    // Nebula clouds: large, faint and slow. They are what the frosted glass
    // picks its colour up from. With ORION's own nebula they are the hues it
    // was designed with; any other nebula lends its colours to them.
    void draw_clouds(gfx::DrawList &scene, float drift) const
    {
        struct Cloud
        {
            float x, y, size, speed;
            std::uint32_t designed;
            bool far;
            float alpha;
        };
        constexpr Cloud kClouds[] = {
            {300.0f, 300.0f, 900.0f, 0.05f, 0x2448c8, false, 0.16f},
            {1520.0f, 240.0f, 820.0f, 0.04f, 0x1a9ad0, true, 0.15f},
            {1100.0f, 840.0f, 960.0f, 0.03f, 0x1f5f9a, true, 0.1f},
            {380.0f, 920.0f, 700.0f, 0.06f, 0x1c3a9c, false, 0.12f},
        };
        const orion::Look designed = orion::default_look(themes_);
        const bool own = orion::same_rgb(shown_.nebula, designed.nebula) &&
                         orion::same_rgb(shown_.nebula_far, designed.nebula_far);
        for (int i = 0; i < 4; ++i)
        {
            const Cloud &c = kClouds[i];
            const Color hue = own ? Color::rgb(c.designed)
                                  : lifted(c.far ? shown_.nebula_far : shown_.nebula, 2.0f);
            const float alpha = c.alpha * shown_.clouds;
            if (alpha <= 0.001f)
                continue;
            const float phase = drift * c.speed + static_cast<float>(i) * 1.9f;
            const float cx = c.x + std::sin(phase) * 120.0f;
            const float cy = c.y + std::cos(phase * 1.2f) * 80.0f;
            scene.shadow({cx - c.size * 0.5f, cy - c.size * 0.5f, c.size, c.size}, c.size * 0.5f,
                         c.size * 0.55f, hue.with_alpha(std::min(1.0f, alpha)));
        }
    }

    void draw_header(gfx::DrawList &list, const ui::Painter &paint) const
    {
        const ui::Fonts &fonts = context_.fonts;
        const float orbit = context_.settings.reduced_motion ? 0.8f : clock_ * 0.9f;
        list.glow({kMargin, 88.0f, 22.0f, 22.0f}, 11.0f, 14.0f, theme_.accent.with_alpha(0.45f));
        list.ring(kMargin + 11.0f, 99.0f, 11.0f, 2.0f, theme_.accent.with_alpha(0.85f));
        list.circle(kMargin + 11.0f + std::cos(orbit) * 11.0f, 99.0f + std::sin(orbit) * 11.0f,
                    3.5f, Color::rgb(0xffffff));
        ui::text(list, fonts.semibold, tr("Limitless").c_str(), kMargin + 36.0f, 105, 17,
                 theme_.accent, gfx::Align::left, 4.0f);
        ui::text(list, fonts.display, tr("Library").c_str(), kMargin, 172, 62, paint.page_text());
        // The count, then the sort picker (drawn with the components).
        const std::size_t count = view_.size();
        const std::string summary =
            i18n::plural(static_cast<long long>(count), "{0} title", "{0} titles");
        ui::text(list, fonts.regular, summary.c_str(), view_pick_.bounds().x - 22.0f, 165, 24,
                 paint.page_text_muted(), gfx::Align::right);
        const float busy = status_.empty() ? 0.0f : std::min(status_shown_.value, 1.0f);
        if (!home_space_.empty() && busy < 0.99f)
        {
            list.push_opacity(1.0f - busy);
            ui::text(list, fonts.semibold, home_space_.c_str(), gfx::kVirtualWidth - kMargin, 105,
                     17, paint.page_text_muted(), gfx::Align::right);
            list.pop_opacity();
        }
        draw_status(list, paint);
    }

    // What ORION is doing in the background, over the sort picker: a turning
    // dot, the words and, when it can be counted, how far along it is.
    void draw_status(gfx::DrawList &list, const ui::Painter &paint) const
    {
        const float shown = status_shown_.value;
        if (shown < 0.01f || status_.empty())
            return;
        const ui::Fonts &fonts = context_.fonts;
        const float right = gfx::kVirtualWidth - kMargin;
        list.push_opacity(std::min(shown, 1.0f));
        const float width = fonts.semibold.font->measure(status_, 17.0f);
        const float cx = right - width - 20.0f;
        const float turn = context_.settings.reduced_motion ? 0.8f : clock_ * 4.0f;
        list.ring(cx, 99.0f, 7.0f, 1.5f, theme_.accent.with_alpha(0.45f));
        list.circle(cx + std::cos(turn) * 7.0f, 99.0f + std::sin(turn) * 7.0f, 2.5f, theme_.accent);
        ui::text(list, fonts.semibold, status_.c_str(), right, 105, 17, paint.page_text_muted(),
                 gfx::Align::right);
        if (status_progress_ >= 0.0f)
        {
            const Rect track = {right - width, 114.0f, width, 3.0f};
            list.rounded_rect(track, 1.5f, paint.page_text_muted().with_alpha(0.25f));
            list.rounded_rect(
                {track.x, track.y, track.w * std::clamp(status_progress_, 0.0f, 1.0f), track.h},
                1.5f, theme_.accent);
        }
        list.pop_opacity();
    }

    // The buttons that turn a tab row, either side of it: bright, with how
    // many, where tabs are out of view on that side; faint where there are
    // none. The count on the left goes above the button, or below it
    // (below: the row under the main one).
    void draw_tab_edges(gfx::DrawList &list, const ui::Painter &paint, const ui::TabBar &row,
                        ui::Button previous, ui::Button next, float size, bool below) const
    {
        const ui::Fonts &fonts = context_.fonts;
        const Rect bar = row.bounds();
        int left = 0;
        int right = 0;
        for (int i = 0; i < static_cast<int>(row.tabs().size()); ++i)
        {
            const Rect tab = row.tab_rect(fonts, i);
            if (tab.cx() < bar.x)
                ++left;
            else if (tab.cx() > bar.x + bar.w)
                ++right;
        }
        const float cy = bar.y + bar.h * 0.5f; // draw_button centres on it
        const auto edge = [&](ui::Button button, float x, int hidden, bool after)
        {
            list.push_opacity(hidden > 0 ? 1.0f : 0.35f);
            ui::draw_button(list, fonts, glyphs(), button, x, cy, size);
            list.pop_opacity();
            if (hidden <= 0)
                return;
            const std::string more = "+" + std::to_string(hidden);
            const float w = ui::button_width(button, size);
            const float y = after ? cy + 7.0f : below ? cy + size * 0.95f : cy - size * 0.5f;
            ui::text(list, fonts.semibold, more.c_str(), after ? x + w + 10.0f : x + w * 0.5f, y,
                     after ? 20.0f : 16.0f, paint.page_text_muted(),
                     after ? gfx::Align::left : gfx::Align::center);
        };
        edge(previous, kMargin, left, false);
        edge(next, bar.x + bar.w + 12.0f, right, true);
    }

    // The active search, at the right of the tab row, with how to clear it.
    void draw_query(gfx::DrawList &list, const ui::Painter &paint) const
    {
        if (query_.empty())
            return;
        const ui::Fonts &fonts = context_.fonts;
        const float right = gfx::kVirtualWidth - kMargin;
        const float y = kTabsTop + 37.0f;
        float x = right;
        if (typing_ != Typing::search)
        {
            const float w = ui::button_width(ui::Button::circle, 30);
            ui::draw_button(list, fonts, glyphs(), ui::Button::circle, right - w, y - 9, 30);
            x -= w + 12.0f;
        }
        const std::string label = "“" + query_ + "”";
        ui::text(list, fonts.semibold, label.c_str(), x, y, 22, paint.page_text(),
                 gfx::Align::right);
    }

    // The category on a cover: a small coloured banner in its top-right corner.
    // ---- labels (orion/prefs.hpp, Label) ----

    // ORION's label for a kind of title: its id, what it is on, its text and
    // colour (the text is dark on every one).
    static constexpr std::uint32_t kLabelInk = 0x08101c;
    orion::LabelEntry builtin_label(const Title &title) const
    {
        if (title.is_rom())
        {
            const std::string name = library::short_system_name(title.system);
            std::string id;
            std::string text;
            for (const char c : name)
            {
                if (std::isalnum(static_cast<unsigned char>(c)) != 0)
                    id += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                text += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            }
            return {id, name, text, 0xcdb6ff, kLabelInk};
        }
        if (title.platform == library::Platform::ps4)
            return console_label("ps4");
        if (library::shelf_of(title) == library::Shelf::media)
            return console_label("media");
        if (library::shelf_of(title) == library::Shelf::homebrew)
            return console_label("homebrew");
        return console_label("ps5");
    }

    // ORION's label for one of the console's kinds of title; any other id
    // gives the PS5 games' one.
    static orion::LabelEntry console_label(std::string_view id)
    {
        if (id == "ps4")
            return {"ps4", tr("PS4 games"), "PS4", 0x8fb0ff, kLabelInk};
        if (id == "media")
            return {"media", tr("Media"), tr("MEDIA"), 0xffc94a, kLabelInk};
        if (id == "homebrew")
            return {"homebrew", tr("Homebrew"), tr("HOMEBREW"), 0x86efb4, kLabelInk};
        return {"ps5", tr("PS5 games"), tr("GAME"), 0x8fe3ff, kLabelInk};
    }

    // The tab a title belongs on: the one it was moved to, else its shelf
    // or its system's.
    std::string home_tab(const Title &title) const
    {
        if (const orion::CustomTab *placed = prefs_.placement(title.id))
            return "tab:" + placed->id;
        if (std::string shelf = prefs_.placed_shelf(title.id); !shelf.empty())
            return shelf;
        return title.is_rom() ? "sys:" + title.system : shelf_key_of(title);
    }

    // The label id a title wears: the one it was given, else its tab's
    // Default label; empty for ORION's own for it.
    std::string worn_label(const Title &title) const
    {
        if (std::string worn = prefs_.title_label(title.id); !worn.empty())
            return worn;
        return prefs_.tab_label(home_tab(title));
    }

    // One of ORION's labels by its id ("homebrew", "gba"); false for any
    // other. Covers ask for it every frame: no walk over the titles.
    bool builtin_by_id(const std::string &id, orion::LabelEntry *entry) const
    {
        if (id == "ps5" || id == "ps4" || id == "homebrew" || id == "media")
        {
            *entry = console_label(id);
            return true;
        }
        for (const library::System &system : context_.library.emulator.systems)
        {
            Title probe;
            probe.system = system.name;
            probe.rom = "x";
            if (const orion::LabelEntry known = builtin_label(probe); known.id == id)
            {
                *entry = known;
                return true;
            }
        }
        return false;
    }

    // The player's label on a title: one of their own it wears, else their
    // changes to the label of ORION's it wears; nullptr for ORION's as it is.
    // own_only: as if it wore nothing given (its tab's default still counts).
    const orion::Label *label_for(const Title &title, bool own_only = false) const
    {
        const std::string worn = own_only ? prefs_.tab_label(home_tab(title)) : worn_label(title);
        if (!worn.empty())
            if (const orion::Label *label = prefs_.label(worn); label != nullptr && label->custom)
                return label;
        return prefs_.label(base_label(title, own_only).id);
    }

    // ORION's label a title shows under any changes: another kind's when
    // given one (a homebrew app wearing GAME), else its own.
    orion::LabelEntry base_label(const Title &title, bool own_only = false) const
    {
        const std::string worn = own_only ? prefs_.tab_label(home_tab(title)) : worn_label(title);
        orion::LabelEntry entry;
        if (!worn.empty() && builtin_by_id(worn, &entry))
            return entry;
        return builtin_label(title);
    }

    // The label a cover wears: ORION's, with the player's text and colours over it.
    orion::LabelEntry banner_of(const Title &title, bool own_only = false) const
    {
        orion::LabelEntry banner = base_label(title, own_only);
        if (const orion::Label *label = label_for(title, own_only))
        {
            if (!label->text.empty())
                banner.text = label->text;
            if (label->fill != orion::kOwnColour)
                banner.fill = label->fill;
            if (label->ink != orion::kOwnColour)
                banner.ink = label->ink;
        }
        return banner;
    }

    // ORION's labels the library has titles for, for Settings: the console's
    // kinds first, then every system with games.
    std::vector<orion::LabelEntry> every_label() const
    {
        std::vector<orion::LabelEntry> out;
        const auto add = [&out](orion::LabelEntry entry)
        {
            for (const orion::LabelEntry &known : out)
            {
                if (known.id == entry.id)
                    return;
            }
            out.push_back(std::move(entry));
        };
        for (const Title &title : titles())
        {
            if (!title.is_rom())
                add(builtin_label(title));
        }
        std::sort(out.begin(), out.end(),
                  [](const orion::LabelEntry &a, const orion::LabelEntry &b)
                  {
                      const auto rank = [](const std::string &id) {
                          return id == "ps5" ? 0 : id == "ps4" ? 1 : id == "homebrew" ? 2 : 3;
                      };
                      return rank(a.id) < rank(b.id);
                  });
        for (const library::System &system : context_.library.emulator.systems)
        {
            if (system.games <= 0)
                continue;
            Title probe;
            probe.system = system.name;
            probe.rom = "x";
            if (probe.is_rom())
                add(builtin_label(probe));
        }
        return out;
    }

    std::vector<const orion::Label *> custom_labels() const
    {
        std::vector<const orion::Label *> out;
        for (const orion::Label &label : prefs_.labels)
        {
            if (label.custom)
                out.push_back(&label);
        }
        return out;
    }

    // Label…: ORION's label for it, then the player's (the one it wears
    // marked Here) a page at a time, then New label….
    void open_label_menu(app::Feedback &feedback, bool turning = false)
    {
        if (!turning)
            menu_page_ = 0;
        const Title *title = find_title(menu_title_);
        if (title == nullptr)
            return;
        const bool several = selecting_ && !selected_.empty();
        // Ticked titles wear different labels: none is marked Here.
        const std::string worn = several ? std::string(1, '\x01') : prefs_.title_label(menu_title_);
        std::vector<ui::MenuItem> items;
        // Automatic: its tab's Default label, or ORION's for it.
        ui::MenuItem own = menu_item(
            several ? tr("Automatic") : trf("Automatic ({0})", {banner_of(*title, true).text}));
        own.tag = kItemLabelOwn;
        own.disabled = worn.empty();
        own.shortcut = worn.empty() ? tr("Here") : "";
        items.push_back(own);
        // ORION's labels for the console's kinds of title (GAME, PS4,
        // HOMEBREW, MEDIA): a homebrew app can wear GAME. Systems' labels
        // are for their own games.
        std::vector<ui::MenuItem> entries;
        const std::vector<orion::LabelEntry> builtins = every_label();
        std::size_t shown = 0;
        for (std::size_t i = 0; i < builtins.size() && shown < 4; ++i)
        {
            const std::string &id = builtins[i].id;
            if (id != "ps5" && id != "ps4" && id != "homebrew" && id != "media")
                continue;
            ++shown;
            const bool here = id == worn;
            const orion::Label *changed = prefs_.label(id);
            ui::MenuItem item = menu_item(
                changed != nullptr && !changed->text.empty() ? changed->text : builtins[i].text);
            item.tag = kItemLabelBuiltin + static_cast<int>(i);
            item.disabled = here;
            item.shortcut = here ? tr("Here") : "";
            entries.push_back(item);
        }
        const std::vector<const orion::Label *> labels = custom_labels();
        for (std::size_t i = 0; i < labels.size(); ++i)
        {
            const bool here = labels[i]->id == worn;
            ui::MenuItem item = menu_item(labels[i]->text);
            item.tag = kItemLabel + static_cast<int>(i);
            item.disabled = here;
            item.shortcut = here ? tr("Here") : "";
            entries.push_back(item);
        }
        const int total = static_cast<int>(entries.size());
        const auto [begin, end] = page_begin(items, PagedMenu::label, total);
        for (int i = begin; i < end; ++i)
            items.push_back(entries[static_cast<std::size_t>(i)]);
        page_end(items, end, total);
        ui::MenuItem line;
        line.separator = true;
        items.push_back(line);
        ui::MenuItem fresh = menu_item(tr("New label…"));
        fresh.tag = kItemNewLabel;
        items.push_back(fresh);
        menu_.set_items(std::move(items));
        show_page(turning, 0, feedback);
    }

    void draw_banner(ui::Canvas &canvas, const Rect &art, const Title &title) const
    {
        const orion::LabelEntry banner = banner_of(title);
        const std::string &label = banner.text;
        const Color colour = Color::rgb(banner.fill);
        const ui::FontRef &font = canvas.fonts.semibold;
        constexpr float kSize = 14.0f;
        constexpr float kTracking = 1.6f;
        const float width =
            font.font->measure(label, kSize) + kTracking * static_cast<float>(label.size()) + 20.0f;
        const Rect pill{art.x + art.w - width - 10.0f, art.y + 10.0f, width, 26.0f};
        canvas.list.shadow({pill.x, pill.y + 3.0f, pill.w, pill.h}, 13.0f, 10.0f,
                           Color::rgb(0x000000, 0.35f));
        canvas.list.rounded_rect(pill, 13.0f, colour);
        ui::text(canvas.list, font, label.c_str(), pill.cx(), pill.y + 18.5f, kSize,
                 Color::rgb(banner.ink), gfx::Align::center, kTracking);
    }

    // The focused cover's ring: light whose colour drifts slowly through the
    // spectrum, with a second, shifted hue just inside it so the two blend.
    void draw_aurora_ring(gfx::DrawList &list, const Rect &art, float radius, float focus) const
    {
        const float time = context_.settings.reduced_motion ? 0.0f : clock_;
        const float hue = std::fmod(time * 0.05f, 1.0f);
        const Color outer = hsv(hue, 0.55f, 1.0f);
        const Color inner = hsv(std::fmod(hue + 0.22f, 1.0f), 0.5f, 1.0f);
        list.bordered_rect(art.inset(-5.0f), radius + 5.0f, Color::rgb(0x000000, 0.0f), 3.0f,
                           outer.with_alpha(0.95f * focus));
        list.bordered_rect(art.inset(-1.5f), radius + 1.5f, Color::rgb(0x000000, 0.0f), 1.5f,
                           inner.with_alpha(0.7f * focus));
    }

    // A case as its system's are made: the plastic's colour all round, a
    // header across the top of the sleeve with the system's name, the cover
    // under it. Drawn, not copied: plain type, no printed logos. Homebrew
    // wears ORION's own night sky and ring.
    struct CaseBand
    {
        Color rim;  // the plastic
        Color fill; // the sleeve's header
        Color ink;
        std::string label;
        bool orion = false;
        // A console case as it is moulded: a squarer shell, the clips along
        // its top and bottom edges, a rule under the header and the name set
        // wide, as the console's own cases print it.
        bool console = false;
        Color rule{0.0f, 0.0f, 0.0f, 0.0f}; // under the header; alpha 0: none
    };
    // The header as ORION draws it, with the player's label over it.
    CaseBand case_band(const Title &title) const
    {
        CaseBand band = case_band_own(title);
        // Another kind's label of ORION's: its text and colours on the band.
        if (orion::LabelEntry other = base_label(title); other.id != builtin_label(title).id)
        {
            band.label = other.text;
            band.fill = Color::rgb(other.fill);
            band.ink = Color::rgb(other.ink);
        }
        if (const orion::Label *label = label_for(title))
        {
            if (!label->text.empty())
                band.label = label->text;
            if (label->fill != orion::kOwnColour)
                band.fill = Color::rgb(label->fill);
            if (label->ink != orion::kOwnColour)
                band.ink = Color::rgb(label->ink);
        }
        return band;
    }
    CaseBand case_band_own(const Title &title) const
    {
        if (library::shelf_of(title) == library::Shelf::homebrew)
            return {Color::rgb(0x161a3d), Color::rgb(0x0b0e20), theme_.accent, tr("HOMEBREW"),
                    true};
        if (library::shelf_of(title) == library::Shelf::media)
            return {Color::rgb(0x202228), Color::rgb(0xffc94a), Color::rgb(0x1a1204), tr("MEDIA")};
        if (title.platform == library::Platform::ps4)
        {
            CaseBand band{Color::rgb(0x1f56c8), Color::rgb(0x003087), Color::rgb(0xffffff), "PS4"};
            band.console = true;
            band.rule = Color::rgb(0x001b52);
            return band;
        }
        if (!title.is_rom())
        {
            CaseBand band{Color::rgb(0x1d5fe0), Color::rgb(0xfbfbfc), Color::rgb(0x0a0b0d), "PS5"};
            band.console = true;
            band.rule = Color::rgb(0x0b2f8a);
            return band;
        }
        std::string name = library::short_system_name(title.system);
        for (char &c : name)
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        struct Known
        {
            const char *name;
            std::uint32_t rim;
            std::uint32_t fill;
            std::uint32_t ink;
        };
        constexpr Known kKnown[] = {
            {"PS2", 0x14161b, 0x0d0f14, 0xffffff},     {"PS1", 0x14161b, 0x22252b, 0xffffff},
            {"PSP", 0x14161b, 0x1b1d22, 0xffffff},     {"GAMECUBE", 0x16171c, 0x4a3b8c, 0xffffff},
            {"WII", 0xe9edf2, 0xeef1f5, 0x2a6fd6},     {"WII U", 0x1d7fd0, 0x1f8ad8, 0xffffff},
            {"SNES", 0x16171c, 0x5f6278, 0xffffff},    {"NES", 0x16171c, 0x9b1c1c, 0xffffff},
            {"N64", 0x16171c, 0x2b2b2b, 0xffffff},     {"GBA", 0x16171c, 0x3a3c9a, 0xffffff},
            {"GBC", 0x16171c, 0x5b6b2c, 0xffffff},     {"GB", 0x16171c, 0x6f7a3c, 0xffffff},
            {"DS", 0x16171c, 0xd9dce3, 0x111111},      {"3DS", 0xd8dbe1, 0xc8242b, 0xffffff},
            {"GENESIS", 0x16171c, 0x151515, 0xffffff},
        };
        for (const Known &known : kKnown)
        {
            if (name == known.name)
                return {Color::rgb(known.rim), Color::rgb(known.fill), Color::rgb(known.ink), name};
        }
        return {Color::rgb(0x16171c), Color::rgb(0x4b3fa6), Color::rgb(0xffffff), name};
    }

    // A cover filled into drawn (trimmed evenly at the edges that differ), or
    // its colours and monogram centred in cover when it has no picture yet.
    void draw_cover_art(ui::Canvas &canvas, const Rect &drawn, const Rect &cover,
                        const ui::CardItem &item, const Title &title, float radius) const
    {
        gfx::DrawList &list = canvas.list;
        const bool sharp = title.sharp_texture != 0 && title.sharp_height > 0;
        const std::uint32_t texture = sharp ? title.sharp_texture : item.texture;
        if (texture == 0)
        {
            list.gradient_rect(drawn, radius, item.top, item.bottom);
            const std::string letters = monogram(item.title);
            ui::text(list, canvas.fonts.display, letters.c_str(), cover.cx(),
                     cover.y + cover.h * 0.5f + cover.h * 0.12f, cover.h * 0.3f,
                     Color::rgb(0xffffff, 0.9f), gfx::Align::center);
            return;
        }
        const float picture =
            sharp ? static_cast<float>(title.sharp_width) / static_cast<float>(title.sharp_height)
                  : std::max(0.2f, item.image_aspect);
        const float shape = drawn.w / std::max(drawn.h, 1.0f);
        Rect uv = sharp ? Rect{0.0f, 0.0f, 1.0f, 1.0f} : item.uv;
        if (picture > shape)
        {
            const float keep = shape / picture;
            uv.x += uv.w * (1.0f - keep) * 0.5f;
            uv.w *= keep;
        }
        else
        {
            const float keep = picture / shape;
            uv.y += uv.h * (1.0f - keep) * 0.5f;
            uv.h *= keep;
        }
        list.image(texture, drawn, uv, Color::rgb(0xffffff), radius);
    }

    // The player's picture of this title's case (<state_dir>/cases), if any.
    const library::CaseTemplate *case_template(const Title &title) const
    {
        if (context_.library.cases.empty() || !prefs_.case_pictures)
            return nullptr;
        std::string alias;
        const std::string key = library::case_key(title, &alias);
        for (const library::CaseTemplate &shell : context_.library.cases)
        {
            if (shell.key == key || (!alias.empty() && shell.key == alias))
                return &shell;
        }
        return nullptr;
    }

    // A cover whole in a case's window, filling it as a printed sleeve fills
    // its case. Cropped, a cover of another shape lost what was near its
    // edges (a square PS5 icon its sides, a wide GBA box most of them),
    // often the game's title; fitted inside a dimmed copy, it read as two
    // pictures with a bar between them. So it is scaled to the window.
    // A scan of a whole box (a PS2 or Xbox 360 cover with its header band, a
    // PS1 one with its spine) has the case's shape rather than the window's:
    // of that, only the part the window frames shows, or its header would
    // show twice, the case's and its own.
    void draw_cover_fitted(ui::Canvas &canvas, const Rect &window, const ui::CardItem &item,
                           const Title &title, const library::CaseTemplate &shell) const
    {
        const bool sharp = title.sharp_texture != 0 && title.sharp_height > 0;
        const std::uint32_t texture = sharp ? title.sharp_texture : item.texture;
        if (texture == 0 || shell.width <= 0 || shell.height <= 0 || shell.window_h <= 0.0f)
        {
            draw_cover_art(canvas, window, window, item, title, 0.0f);
            return;
        }
        const float picture =
            sharp ? static_cast<float>(title.sharp_width) / static_cast<float>(title.sharp_height)
                  : std::max(0.2f, item.image_aspect);
        const float whole = static_cast<float>(shell.width) / static_cast<float>(shell.height);
        const float framed = whole * shell.window_w / shell.window_h;
        Rect uv = sharp ? Rect{0.0f, 0.0f, 1.0f, 1.0f} : item.uv;
        if (std::abs(std::log(picture / whole)) < std::abs(std::log(picture / framed)))
            uv = {uv.x + shell.window_x * uv.w, uv.y + shell.window_y * uv.h, shell.window_w * uv.w,
                  shell.window_h * uv.h};
        // An older Game Boy Advance box (libretro's scans, nearly square) has
        // its band down the left fifth instead: the case's header stands for it.
        else if (picture > 0.85f && picture < 1.2f && title.is_rom() &&
                 library::short_system_name(title.system) == "GBA")
        {
            uv.x += uv.w * kGbaBand;
            uv.w *= 1.0f - kGbaBand;
        }
        canvas.list.image(texture, window, uv, Color::rgb(0xffffff), 0.0f);
    }

    // A game in a case picture: the cover in its window, the picture over it
    // (or under it, for a flat window), both stretched to the case's cell.
    // A picture of another shape (a PS1 jewel case, near square) is drawn to
    // this one too, and a cell left partly empty would show the grid's
    // backing around it.
    void draw_case_template(ui::Canvas &canvas, const Rect &art, const ui::CardItem &item,
                            const Title &title, const library::CaseTemplate &shell,
                            float focus) const
    {
        gfx::DrawList &list = canvas.list;
        constexpr float kRadius = 7.0f;
        const bool aurora = shown_.chrome.focus == orion::FocusRing::aurora && focus > 0.01f;
        if (aurora)
        {
            const float time = context_.settings.reduced_motion ? 0.0f : clock_;
            const Color light = hsv(std::fmod(time * 0.05f, 1.0f), 0.55f, 1.0f);
            list.glow(art, kRadius, 30.0f * focus, light.with_alpha(0.5f * focus));
        }
        const Rect window{art.x + shell.window_x * art.w, art.y + shell.window_y * art.h,
                          shell.window_w * art.w, shell.window_h * art.h};
        // A clear window shows the cover through the picture; a flat one
        // (no transparency in the file) has it laid over the picture.
        if (shell.window_solid)
            list.image(shell.texture, art, gfx::kFullUv, Color::rgb(0xffffff));
        list.push_clip(window);
        draw_cover_fitted(canvas, window, item, title, shell);
        list.pop_clip();
        if (!shell.window_solid)
            list.image(shell.texture, art, gfx::kFullUv, Color::rgb(0xffffff));
        if (favourite_of(title.id))
        {
            const float r = std::max(16.0f, art.w * 0.06f);
            const float cx = window.x + window.w - r - 12.0f;
            const float cy = window.y + r + 12.0f;
            list.circle(cx, cy, r, Color::rgb(0x0b0e20, 0.72f));
            list.star(cx, cy, r * 0.72f, Color::rgb(0xffc94a));
        }
        if (aurora)
            draw_aurora_ring(list, art, kRadius, focus);
    }

    // A game in Cases view. The picture is the sharp copy when the app has
    // made one (Context::sharp_icons), else the grid's small one. With the
    // player's picture of its case, the cover goes in that instead.
    void draw_case(ui::Canvas &canvas, const Rect &art, const ui::CardItem &item, float focus) const
    {
        gfx::DrawList &list = canvas.list;
        const Title &title = titles()[static_cast<std::size_t>(item.tag)];
        if (const library::CaseTemplate *shell = case_template(title))
        {
            draw_case_template(canvas, art, item, title, *shell, focus);
            return;
        }
        const CaseBand band = case_band(title);
        // A console's case is squarer than the drawn ones for other systems.
        const float kRadius = band.console ? 7.0f : 14.0f;
        const float kInner = band.console ? 2.0f : 5.0f;
        const bool aurora = shown_.chrome.focus == orion::FocusRing::aurora && focus > 0.01f;
        if (aurora)
        {
            const float time = context_.settings.reduced_motion ? 0.0f : clock_;
            const Color light = hsv(std::fmod(time * 0.05f, 1.0f), 0.55f, 1.0f);
            list.glow(art, kRadius, 30.0f * focus, light.with_alpha(0.5f * focus));
        }
        // The plastic, lit from the top left.
        list.rounded_rect(art, kRadius, band.rim);
        list.gradient_rect(art, kRadius, Color::rgb(0xffffff, 0.22f), Color::rgb(0x000000, 0.18f));
        // The sleeve inside it: the header, then the cover. A console case's
        // shell is thin at the sides and a little deeper top and bottom,
        // where its clips are.
        const float side = std::round(art.w * (band.console ? 0.018f : 0.024f));
        const float ends = band.console ? std::round(art.h * 0.02f) : side;
        const Rect sleeve{art.x + side, art.y + ends, art.w - 2.0f * side, art.h - 2.0f * ends};
        // Category banners off: no header, the cover fills the whole sleeve.
        const bool header = shown_.chrome.badges;
        const float band_h =
            header ? std::round(sleeve.h * (band.console ? 0.125f : 0.115f)) : 0.0f;
        if (band.console)
        {
            // The clips: short lighter ridges along the top and bottom edge,
            // and the darker hinge line down the right side.
            const float clip_w = art.w * 0.09f;
            for (const float at : {0.12f, 0.36f, 0.62f, 0.86f})
            {
                const float cx = art.x + art.w * at;
                list.rounded_rect({cx - clip_w * 0.5f, art.y + 1.5f, clip_w, ends * 0.45f}, 1.0f,
                                  Color::rgb(0xffffff, 0.28f));
                list.rounded_rect(
                    {cx - clip_w * 0.5f, art.y + art.h - 1.5f - ends * 0.45f, clip_w, ends * 0.45f},
                    1.0f, Color::rgb(0xffffff, 0.18f));
            }
            list.rounded_rect(
                {art.x + art.w - side * 0.55f, art.y + art.h * 0.3f, 1.5f, art.h * 0.4f}, 0.0f,
                Color::rgb(0x000000, 0.25f));
        }
        list.rounded_rect(sleeve, kInner, band.fill);
        if (band.orion)
            list.gradient_rect(sleeve, kInner, Color::rgb(0x1b1450), Color::rgb(0x0b0e20));
        const Rect cover{sleeve.x, sleeve.y + band_h, sleeve.w, sleeve.h - band_h};
        // Drawn a corner taller and clipped flat: a straight edge under the
        // header, round corners at the bottom.
        const Rect drawn =
            header ? Rect{cover.x, cover.y - kInner, cover.w, cover.h + kInner} : cover;
        list.push_clip(cover);
        draw_cover_art(canvas, drawn, cover, item, title, kInner);
        list.pop_clip();
        if (header)
            draw_case_header(canvas, sleeve, cover, band, band_h);
        // The plastic over the sleeve: a faint sheen and the case's edge.
        list.gradient_rect(cover, kInner, Color::rgb(0xffffff, 0.1f), Color::rgb(0xffffff, 0.0f));
        list.bordered_rect(art, kRadius, Color::rgb(0x000000, 0.0f), 1.5f,
                           Color::rgb(0xffffff, 0.28f));
        if (favourite_of(title.id))
        {
            const float r = std::max(16.0f, art.w * 0.06f);
            const float cx = sleeve.x + sleeve.w - r - 12.0f;
            const float cy = cover.y + r + 12.0f;
            list.circle(cx, cy, r, Color::rgb(0x0b0e20, 0.72f));
            list.star(cx, cy, r * 0.72f, Color::rgb(0xffc94a));
        }
        if (aurora)
            draw_aurora_ring(list, art, kRadius, focus);
    }

    // A drawn case's header: the rule under it and the system's name, large
    // at its left, where a case prints its mark.
    void draw_case_header(ui::Canvas &canvas, const Rect &sleeve, const Rect &cover,
                          const CaseBand &band, float band_h) const
    {
        gfx::DrawList &list = canvas.list;
        if (band.rule.a > 0.0f)
            list.rounded_rect({sleeve.x, cover.y - 2.0f, sleeve.w, 3.0f}, 0.0f, band.rule);
        const float size = band_h * 0.6f;
        float x = sleeve.x + band_h * 0.32f;
        const float mid = sleeve.y + band_h * 0.5f;
        if (band.orion)
        {
            // ORION's ring before the word, as on its header.
            const float ring = band_h * 0.22f;
            list.ring(x + ring, mid, ring, ring * 0.22f, band.ink);
            list.circle(x + ring + std::cos(0.8f) * ring, mid + std::sin(0.8f) * ring, ring * 0.32f,
                        Color::rgb(0xffffff));
            x += ring * 2.0f + band_h * 0.25f;
        }
        const float label_size = band.orion ? size * 0.72f : size;
        if (band.console)
            // Set wide in the display face, as the console's own name is.
            ui::text(list, canvas.fonts.display, band.label.c_str(), x, mid + size * 0.38f,
                     size * 1.05f, band.ink, gfx::Align::left, size * 0.16f);
        else
            ui::text(list, canvas.fonts.semibold, band.label.c_str(), x, mid + label_size * 0.36f,
                     label_size, band.ink, gfx::Align::left, label_size * 0.06f);
    }

    // A title in List view: its cover small, its name, what it is and when
    // it was last played, on one wide row.
    void draw_row(ui::Canvas &canvas, const Rect &cell, const ui::CardItem &item, float focus) const
    {
        gfx::DrawList &list = canvas.list;
        const Title &title = titles()[static_cast<std::size_t>(item.tag)];
        const ui::Fonts &fonts = canvas.fonts;
        list.rounded_rect(cell, 18.0f, Color::rgb(0xffffff, 0.05f + 0.07f * focus));
        list.bordered_rect(cell, 18.0f, Color::rgb(0x000000, 0.0f), 1.0f,
                           Color::rgb(0xffffff, 0.1f + 0.2f * focus));
        const float pad = 12.0f;
        const Rect thumb{cell.x + pad, cell.y + pad, cell.h - 2.0f * pad, cell.h - 2.0f * pad};
        if (item.texture != 0)
        {
            Rect uv = item.uv;
            const float picture = std::max(0.2f, item.image_aspect);
            if (picture > 1.0f)
            {
                uv.x += uv.w * (1.0f - 1.0f / picture) * 0.5f;
                uv.w /= picture;
            }
            else
            {
                uv.y += uv.h * (1.0f - picture) * 0.5f;
                uv.h *= picture;
            }
            list.image(item.texture, thumb, uv, Color::rgb(0xffffff), 10.0f);
        }
        else
        {
            list.gradient_rect(thumb, 10.0f, item.top, item.bottom);
            const std::string letters = monogram(item.title);
            ui::text(list, fonts.display, letters.c_str(), thumb.cx(), thumb.cy() + 10.0f, 28.0f,
                     Color::rgb(0xffffff, 0.9f), gfx::Align::center);
        }
        const float x = thumb.x + thumb.w + 22.0f;
        const CaseBand band = case_band(title);
        // The tag at the right, in its band's colours: what kind, at a glance.
        const float tag_w = fonts.semibold.font->measure(band.label, 15.0f) + 28.0f;
        const Rect tag{cell.x + cell.w - tag_w - 24.0f, cell.cy() - 15.0f, tag_w, 30.0f};
        list.rounded_rect(tag, 15.0f, band.fill);
        ui::text(list, fonts.semibold, band.label.c_str(), tag.cx(), tag.y + 20.5f, 15.0f, band.ink,
                 gfx::Align::center, 1.2f);
        // The name, cut to the room left of the tag.
        const float room = tag.x - 24.0f - x;
        std::string name = title.name;
        const gfx::Font &font = *fonts.semibold.font;
        if (font.measure(name, 24.0f) > room)
        {
            while (!name.empty() && font.measure(name + "…", 24.0f) > room)
            {
                std::size_t at = name.size() - 1;
                while (at > 0 && (static_cast<unsigned char>(name[at]) & 0xC0) == 0x80)
                    --at;
                name.erase(at);
            }
            name += "…";
        }
        ui::text(list, fonts.semibold, name.c_str(), x, cell.y + 40.0f, 24.0f, theme_.text);
        std::string line = item.subtitle;
        const orion::PlayRecord &record = played(title);
        if (record.sessions > 0)
            line += "   ·   " +
                    trf("Played {0}, {1}", {orion::play_time_text(record.seconds),
                                            orion::ago_text(record.last, std::time(nullptr))});
        if (favourite_of(title.id))
            line += "   ·   " + tr("Favourite");
        ui::text(list, fonts.regular, line.c_str(), x, cell.y + 70.0f, 18.0f, theme_.text_muted);
    }

    void draw_art(ui::Canvas &canvas, const Rect &art, float radius, const ui::CardItem &item,
                  float focus) const
    {
        const bool aurora = shown_.chrome.focus == orion::FocusRing::aurora && focus > 0.01f;
        if (aurora)
        {
            // glow() fills its inside too: drawn first, the art covers that.
            const float time = context_.settings.reduced_motion ? 0.0f : clock_;
            const Color light = hsv(std::fmod(time * 0.05f, 1.0f), 0.55f, 1.0f);
            canvas.list.glow(art, radius, 26.0f * focus, light.with_alpha(0.5f * focus));
        }
        const Title &title = titles()[static_cast<std::size_t>(item.tag)];
        const float picture = std::max(0.2f, item.image_aspect);
        const float cover = art.w / std::max(art.h, 1.0f);
        // What the cover's dressing (sheen, rim, badge, star) goes on: the
        // tile, or a picture of another shape where it sits in the tile.
        Rect shown = art;
        if (item.texture != 0 && std::fabs(std::log(picture / cover)) < 0.18f)
        {
            // About the cover's own shape: it fills the cover, trimmed evenly
            // at the edges that differ.
            Rect uv = item.uv;
            if (picture > cover)
            {
                const float keep = cover / picture;
                uv.x += uv.w * (1.0f - keep) * 0.5f;
                uv.w *= keep;
            }
            else
            {
                const float keep = picture / cover;
                uv.y += uv.h * (1.0f - keep) * 0.5f;
                uv.h *= keep;
            }
            canvas.list.image(item.texture, art, uv, Color::rgb(0xffffff), radius);
        }
        else if (item.texture != 0)
        {
            // Another shape (a box on a tab of square icons, as Favourites
            // mixes them): the whole picture as large as the tile allows,
            // centred, with no plate behind it, so every tile is the same
            // size and every picture looks as it does on its own tab.
            const float aspect = std::max(0.2f, item.image_aspect);
            Rect fit = art;
            if (aspect > fit.w / fit.h)
            {
                const float h = fit.w / aspect;
                fit.y += fit.h - h; // on the tile's bottom edge, by the title
                fit.h = h;
            }
            else
            {
                const float w = fit.h * aspect;
                fit.x += (fit.w - w) * 0.5f;
                fit.w = w;
            }
            canvas.list.image(item.texture, fit, item.uv, Color::rgb(0xffffff), radius);
            shown = fit;
        }
        else
        {
            canvas.list.gradient_rect(art, radius, item.top, item.bottom);
            const std::string letters = monogram(item.title);
            ui::text(canvas.list, canvas.fonts.display, letters.c_str(), art.cx(),
                     art.y + art.h * 0.5f + art.h * 0.13f, art.h * 0.36f,
                     Color::rgb(0xffffff, 0.9f), gfx::Align::center);
        }
        canvas.list.gradient_rect(shown, radius, Color::rgb(0xffffff, 0.14f),
                                  Color::rgb(0xffffff, 0.0f));
        if (shown_.chrome.cover_rim)
            canvas.list.bordered_rect(shown, radius, Color::rgb(0x000000, 0.0f), 1.0f,
                                      Color::rgb(0xffffff, 0.16f));
        // Small covers (Continue playing) leave the banner out: it would cover them.
        if (shown_.chrome.badges && art.w >= 160.0f)
            draw_banner(canvas, shown, title);
        if (aurora)
            draw_aurora_ring(canvas.list, shown, radius, focus);
        if (favourite_of(title.id))
        {
            // A gold star on a dark disc in the corner the badge leaves free.
            const float r = std::max(14.0f, art.w * 0.075f);
            const float cx = shown.x + r + 8.0f;
            const float cy = shown.y + r + 8.0f;
            canvas.list.circle(cx, cy, r, Color::rgb(0x0b0e20, 0.72f));
            canvas.list.star(cx, cy, r * 0.72f, Color::rgb(0xffc94a));
        }
    }

    // The kind of file a game is kept in, for the line under the covers
    // (issue #31): a game for an emulator or a PS5 game image, by its
    // extension. Empty for anything else, or a file with none.
    static std::string file_type(const Title &title)
    {
        if (!title.is_rom() && title.source != library::Source::image)
            return "";
        const std::size_t slash = title.path.find_last_of('/');
        const std::size_t dot = title.path.find_last_of('.');
        if (dot == std::string::npos || (slash != std::string::npos && dot < slash) ||
            dot + 1 >= title.path.size() || title.path.size() - dot > 8)
            return "";
        std::string type = title.path.substr(dot + 1);
        for (char &c : type)
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        // A cue sheet is how a BIN/CUE game is listed.
        return type == "CUE" ? std::string("BIN/CUE") : type;
    }

    void draw_details(gfx::DrawList &list, ui::Painter &paint) const
    {
        const Title &title = focused();
        std::string line = title.id;
        const library::Player player = title.is_rom() ? player_of(title) : library::Player();
        const std::string type = file_type(title);
        const std::string system =
            library::short_system_name(title.system) + (type.empty() ? "" : "   " + type);
        if (player.app != nullptr && player.app->key == "retroarch")
            line = system + "   " + trf("RetroArch, {0}", {core_name(player.core)});
        else if (title.is_rom())
            line = system + "   " + emulator_name(title);
        else
        {
            if (!title.version.empty())
                line += "   v" + title.version;
            line += "   " + tr(shelf_name(library::shelf_of(title)));
            if (!type.empty())
                line += "   " + type;
        }
        if (focused_bytes_ > 0 && title.id == sized_id_)
            line += "   " + orion::format_bytes(focused_bytes_);
        // What it is goes on the first line, its history on a second: one
        // line beside the buttons left too little room for both.
        std::string history;
        const auto add = [&](const std::string &part)
        { history += (history.empty() ? "" : "   ·   ") + part; };
        const orion::PlayRecord &record = played(title);
        if (record.sessions > 0)
            add(trf("Played {0}, {1}", {orion::play_time_text(record.seconds),
                                        orion::ago_text(record.last, std::time(nullptr))}));
        if (favourite_of(title.id))
            add(tr("Favourite"));
        if (const orion::CustomTab *placed = prefs_.placement(title.id))
            add(placed->name);
        // Never under the buttons: what does not fit ends in "…".
        const gfx::Font &font = *context_.fonts.regular.font;
        const float room = gfx::kVirtualWidth - kMargin - hint_row().width - 30.0f - 24.0f -
                           kMargin - 24.0f - 20.0f;
        const auto fit = [&](std::string text, float size)
        {
            if (font.measure(text, size) <= room)
                return text;
            const std::string dots = "…";
            while (!text.empty() && font.measure(text + dots, size) > room)
            {
                // Back off one UTF-8 character: to the byte its last one starts at.
                std::size_t at = text.size() - 1;
                while (at > 0 && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80)
                    --at;
                text.erase(at);
            }
            // No separator left dangling before the dots.
            while (text.ends_with(" ") || text.ends_with("·"))
                text.resize(text.size() - (text.back() == ' ' ? 1 : 2));
            return text + dots;
        };
        constexpr float kSize = 20.0f;
        constexpr float kSmall = 18.0f;
        line = fit(line, kSize);
        history = fit(history, kSmall);
        const float width = std::max(font.measure(line, kSize),
                                     history.empty() ? 0.0f : font.measure(history, kSmall));
        plate(list, paint, {kMargin - 24.0f, 972.0f, width + 48.0f, 76.0f}, 38.0f);
        if (history.empty())
        {
            ui::text(list, context_.fonts.regular, line.c_str(), kMargin, 1017, kSize,
                     paint.page_text_muted());
            return;
        }
        ui::text(list, context_.fonts.regular, line.c_str(), kMargin, 1004, kSize,
                 paint.page_text());
        ui::text(list, context_.fonts.regular, history.c_str(), kMargin, 1031, kSmall,
                 paint.page_text_muted());
    }

    void draw_empty(gfx::DrawList &list, const ui::Painter &paint) const
    {
        const ui::Fonts &fonts = context_.fonts;
        const float cx = gfx::kVirtualWidth * 0.5f;
        const std::string key = active_key();
        std::string title = tr("No titles yet");
        std::string first =
            tr("Limitless shows what ShadowMountPlus can mount from /data/homebrew,");
        std::string second = tr("/mnt/ext0/homebrew and USB drives.");
        if (!titles().empty() && !query_.empty())
        {
            title = trf("Nothing matches “{0}”", {query_});
            first = tr("Try fewer letters, or press Circle to clear the search.");
            second.clear();
        }
        else if (!titles().empty() && key == "favourites")
        {
            title = tr("No favourites yet");
            first = tr("Press Square on any title to star it.");
            second = tr("Starred titles collect here and keep their star.");
        }
        else if (key == kEmulatorsTab)
        {
            title = tr("No games for your emulators yet");
            first = tr("Put games in the folders Settings, Emulators lists for each emulator,");
            second = tr("or add a folder of your own there; then Scan for emulators.");
        }
        else if (!titles().empty() && key.rfind("tab:", 0) == 0)
        {
            title = tr("Nothing here yet");
            first = tr("Press Cross on any title and choose where to move it.");
            second = tr("Titles you move here stay here.");
        }
        else if (!titles().empty())
        {
            title = tr("Nothing on this shelf");
            first = tr("Press L1 or R1 to look at another one.");
            second.clear();
        }
        ui::text(list, fonts.display, title.c_str(), cx, 560, 46, paint.page_text(),
                 gfx::Align::center);
        ui::text(list, fonts.regular, first.c_str(), cx, 616, 24, paint.page_text_muted(),
                 gfx::Align::center);
        ui::text(list, fonts.regular, second.c_str(), cx, 650, 24, paint.page_text_muted(),
                 gfx::Align::center);
    }

    // The buttons along the bottom: on the Emulators tab L2 / R2 change
    // system, said first, and seven hints take a little less room each.
    struct HintRow
    {
        const ui::Hint *hints;
        int count;
        ui::HintLayout layout;
        float width;
    };
    HintRow hint_row() const
    {
        if (selecting_ || arranging_)
        {
            HintRow row{selecting_ ? select_hints_.data() : arrange_hints_.data(),
                        selecting_ ? 4 : 3,
                        {},
                        0.0f};
            row.layout.size = 38.0f;
            row.layout.text_size = 21.0f;
            row.layout.cy = 1010.0f;
            row.width = ui::measure_hints(context_.fonts, row.hints, row.count, row.layout);
            return row;
        }
        const bool systems = has_subrow();
        const ui::Hint *all = on_emulators_tab() ? hints_.data() : nested_hints_.data();
        HintRow row{systems ? all : hints_.data() + 1, systems ? 7 : 6, {}, 0.0f};
        row.layout.size = systems ? 36.0f : 38.0f;
        row.layout.text_size = systems ? 20.0f : 21.0f;
        row.layout.cy = 1010.0f;
        row.width = ui::measure_hints(context_.fonts, row.hints, row.count, row.layout);
        return row;
    }

    void draw_hints(gfx::DrawList &list, ui::Painter &paint) const
    {
        const HintRow row = hint_row();
        const float right = gfx::kVirtualWidth - kMargin;
        plate(list, paint, {right - row.width - 30.0f, 972.0f, row.width + 60.0f, 76.0f}, 38.0f);
        ui::draw_hints(list, context_.fonts, glyphs(), row.hints, row.count, right, true,
                       row.layout);
    }

    // A bar at the bottom of the screen, as the look asks: glass, or its rim.
    void plate(gfx::DrawList &list, ui::Painter &paint, const Rect &r, float radius) const
    {
        if (shown_.chrome.plates == orion::Plates::none)
            return;
        if (shown_.chrome.plates == orion::Plates::outline)
        {
            list.bordered_rect(r, radius, Color::rgb(0x000000, 0.0f), 1.5f,
                               Color::rgb(0xffffff, 0.3f));
            return;
        }
        glass_panel(list, paint, r, radius);
    }

    // While Circle is held: how long is left before ORION closes.
    void draw_hold_to_exit(gfx::DrawList &list, ui::Painter &paint) const
    {
        constexpr float kShowAfter = 0.2f;
        if (hold_back_ <= kShowAfter)
            return;
        const float progress =
            std::clamp((hold_back_ - kShowAfter) / (kHoldToExit - kShowAfter), 0.0f, 1.0f);
        const ui::Fonts &fonts = context_.fonts;
        const std::string words = tr("Keep holding to close Limitless");
        const char *label = words.c_str();
        const float width = fonts.semibold.font->measure(label, 22.0f) + 110.0f;
        const Rect r{gfx::kVirtualWidth - kMargin - width, 72.0f, width, 64.0f};
        list.push_opacity(std::min(1.0f, (hold_back_ - kShowAfter) * 6.0f));
        glass_panel(list, paint, r, 32.0f);
        const float cx = r.x + 40.0f;
        const float cy = r.y + 32.0f;
        list.ring(cx, cy, 14.0f, 3.0f, Color::rgb(0xffffff, 0.2f));
        list.arc(cx, cy, 14.0f, 3.0f, -1.5707963f, -1.5707963f + 6.2831853f * progress,
                 theme_.accent);
        ui::text(list, fonts.semibold, label, r.x + 70.0f, r.y + 40.0f, 22, paint.page_text());
        list.pop_opacity();
    }

    // A frosted panel with a glossy sheen and a polished rim: the glass ORION's
    // menus are made of.
    void glass_panel(gfx::DrawList &list, ui::Painter &paint, const Rect &r, float radius) const
    {
        glass_panel(list, paint, r, radius, theme_.surface, 0.38f);
    }
    void glass_panel(gfx::DrawList &list, ui::Painter &paint, const Rect &r, float radius,
                     Color tint, float shadow) const
    {
        list.shadow({r.x, r.y + 12.0f, r.w, r.h}, radius, 34.0f, Color::rgb(0x000000, shadow));
        paint.surface(r, radius, tint, theme_.light, 1.0f);
        sheen(list, r, radius);
    }

    // Light falling on glass from above: brightest at the top edge and gone
    // by the bottom, inside a faint rim.
    static void sheen(gfx::DrawList &list, const Rect &r, float radius, bool rim = true)
    {
        list.gradient_rect(r, radius, Color::rgb(0xffffff, 0.14f), Color::rgb(0xffffff, 0.0f));
        if (rim)
            list.bordered_rect(r, radius, Color::rgb(0x000000, 0.0f), 1.0f,
                               Color::rgb(0xffffff, 0.14f));
    }

    // Controller glyphs as frosted caps lettered in the theme's text: no grey
    // outline to fight the glass they sit on. Bare on the page, they take the
    // page's text; on a bar, the bar's.
    ui::GlyphStyle glyphs() const
    {
        const bool bare = shown_.chrome.plates == orion::Plates::none;
        Color ink = bare && theme_.page_text.a > 0.0f ? theme_.page_text : theme_.text;
        ui::GlyphStyle style = ui::GlyphStyle::dark();
        style.body = ink;
        style.body.a = 0.14f;
        style.edge = ink;
        style.edge.a = 0.0f;
        style.ink = ink;
        style.label = ink;
        style.label.a = 0.92f;
        return style;
    }

    // The tab bar draws its own frosted track; this adds the same gloss.
    void draw_tab_sheen(gfx::DrawList &list) const
    {
        const int count = static_cast<int>(tabs_.tabs().size());
        if (count == 0 || shown_.chrome.tabs != orion::TabStyle::pills)
            return;
        const Rect first = tabs_.tab_rect(context_.fonts, 0);
        const Rect last = tabs_.tab_rect(context_.fonts, count - 1);
        const float inset = tabs_.style.track_inset;
        const Rect track{first.x - inset, first.y - inset, last.x + last.w - first.x + 2.0f * inset,
                         first.h + 2.0f * inset};
        sheen(list, track, track.h * 0.5f, false); // the bar has a rim of its own
    }

    // What the system said to a launch: a glass card rising above the hints.
    void draw_launch_card(gfx::DrawList &list, ui::Painter &paint) const
    {
        const float shown = tween::cubic_out(launch_card_.value);
        if (shown <= 0.01f)
            return;
        const ui::Fonts &fonts = context_.fonts;
        // Long messages (an errno, a path) are shortened to fit the screen.
        const std::string message = fonts.semibold.font->fit(launch_message_, 24.0f, 1400.0f);
        const float width = fonts.semibold.font->measure(message, 24.0f) + 96.0f;
        const Rect card{gfx::kVirtualWidth * 0.5f - width * 0.5f, 880.0f + 24.0f * (1.0f - shown),
                        width, 68.0f};
        list.push_opacity(shown);
        glass_panel(list, paint, card, 34.0f);
        const Color dot = launch_ok_ ? theme_.success : theme_.warning;
        list.glow({card.x + 28.0f, card.y + 27.0f, 14.0f, 14.0f}, 7.0f, 10.0f,
                  dot.with_alpha(0.6f));
        list.circle(card.x + 35.0f, card.y + 34.0f, 7.0f, dot);
        ui::text(list, fonts.semibold, message.c_str(), card.x + 60.0f, card.y + 43.0f, 24,
                 paint.page_text());
        list.pop_opacity();
    }

    // The keyboard overlay: a veil, what is being typed in a field, the keys.
    void draw_keyboard(ui::Canvas &canvas, ui::Painter &paint) const
    {
        gfx::DrawList &list = canvas.list;
        const float shown = tween::cubic_out(keyboard_shown_.value);
        // A light veil: the filtered covers above the panel are the point.
        list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0,
                          Color::rgb(0x000000, 0.22f * shown));
        list.push_opacity(shown);
        list.push_transform(1.0f, 0.0f, 0.0f, 0.0f, 40.0f * (1.0f - shown));
        // Frosted glass from the sky and covers behind; it is opaque to the
        // overlay, so nothing drawn above the glass capture shows through.
        glass_panel(list, paint, kSearchPanel, theme_.radius_card, Color::rgb(0xffffff, 0.05f),
                    0.25f);
        const Rect field = kSearchField;
        list.rounded_rect(field, field.h * 0.5f, Color::rgb(0xffffff, 0.08f));
        list.bordered_rect(field, field.h * 0.5f, Color::rgb(0x000000, 0.0f), 1.0f,
                           Color::rgb(0xffffff, 0.18f));
        const ui::Fonts &fonts = context_.fonts;
        const bool search = typing_ == Typing::search || typing_ == Typing::none;
        // A password shows as stars, a character each.
        std::string text = search ? query_ : name_;
        if (typing_ == Typing::share_password || typing_ == Typing::console_password)
        {
            const auto count =
                std::count_if(text.begin(), text.end(), [](char c)
                              { return (static_cast<unsigned char>(c) & 0xc0) != 0x80; });
            text.assign(static_cast<std::size_t>(count), '*');
        }
        const std::string placeholder =
            search                            ? tr("Search titles or IDs")
            : typing_ == Typing::rename_tab   ? tr("Rename the tab")
            : typing_ == Typing::rename_title ? tr("A new name; empty gives it its own back")
            : typing_ == Typing::theme_name   ? tr("Name the new theme")
            : typing_ == Typing::art_folder   ? tr("A folder under /data or /mnt")
            : typing_ == Typing::rom_folder   ? tr("A folder of games, like /mnt/usb0/roms")
            : typing_ == Typing::grid_key     ? tr("Your SteamGridDB API key; empty removes it")
            : typing_ == Typing::art_name     ? tr("The name to look for on SteamGridDB")
            : typing_ == Typing::romm_url  ? tr("Its address with the port, like 192.168.1.20:8080")
            : typing_ == Typing::romm_code ? tr("The pairing code RomM shows")
            : typing_ == Typing::payload_catalog_search ? tr("Search payloads, or empty to clear")
            : typing_ == Typing::romm_search ? tr("A game's name, or part of it")
            : typing_ == Typing::rename_label
                ? tr("The label's text; empty gives it Limitless's back")
            : typing_ == Typing::share_address
                ? tr("The share's address, like \\\\192.168.1.20\\games\\roms")
            : typing_ == Typing::share_user       ? tr("Its user name; empty signs in as a guest")
            : typing_ == Typing::share_password   ? tr("Its password")
            : typing_ == Typing::console_user     ? tr("The user name Windows will ask for")
            : typing_ == Typing::console_password ? tr("A password Windows will ask for")
            : typing_ == Typing::local_name       ? tr("Enter a file or folder name")
            : typing_ == Typing::new_label || typing_ == Typing::new_label_for_title
                ? tr("Name the new label")
                : tr("Name the new tab");
        const bool empty = text.empty();
        ui::text(list, fonts.regular, empty ? placeholder.c_str() : text.c_str(), field.x + 28,
                 field.y + 37, 25, empty ? Color::rgb(0xffffff, 0.66f) : Color::rgb(0xffffff));
        if (!empty || std::fmod(clock_, 1.0f) < 0.5f)
        {
            const float caret =
                empty ? field.x + 26 : field.x + 30 + fonts.regular.font->measure(text, 25.0f);
            list.rounded_rect({caret, field.y + 13, 2.5f, 30}, 1.0f, theme_.accent);
        }
        keys_.draw(canvas);
        list.pop_transform();
        list.pop_opacity();
    }

    app::Context &context_;
    orion::ThemeLibrary themes_; // before the look, which is read through it
    orion::LanguageLibrary languages_;
    std::shared_ptr<PayloadImport> payload_import_;
    std::string payload_activity_, payload_update_path_;
    std::vector<PayloadRelease> payload_catalog_;
    std::shared_ptr<CatalogRefresh> payload_catalog_refresh_;
    std::string payload_catalog_query_;
    int payload_catalog_row_ = 0;
    bool payload_catalog_focused_ = false;
    bool payload_catalog_installed_only_ = false;
    std::string payload_autoload_list_;
    bool payload_autoload_checked_ = false;
    bool payload_favourites_only_ = false;
    std::string hub_launch_id_;
    bool hub_launch_video_ = false;
    float hub_launch_time_ = 0.0f;
    int hub_mode_ = -1; // home; -2 is the existing management library
    bool home_shortcuts_focused_ = false;
    int home_shortcut_ = 0;
    int hub_row_ = 0;
    HubPane hub_pane_ = HubPane::platforms;
    int hub_platform_ = 0;
    int hub_moving_tile_ = -1;
    bool hub_confirm_pending_ = false;
    float hub_confirm_time_ = 0.0f;
    std::vector<int> hub_move_order_;
    int manage_focus_ = 0;
    int hub_storage_ = 0;
    bool hub_reverse_ = false;
    float hub_open_ = 1.0f;
    float hub_focus_age_ = 0.3f;
    bool hub_video_fullscreen_ = false;
    orion::game_description::Synopsis description_;
    std::string description_id_, description_key_, description_platform_;
    float description_due_ = 0.0f;
    std::unordered_set<std::string> description_attempts_;
    std::shared_ptr<DescriptionRequest> description_request_;
    orion::GameProfile game_profile_;
    std::shared_ptr<Ps2ContentRequest> ps2_content_;
    std::string game_profile_crc_, game_profile_serial_, game_profile_emulator_version_;
    std::string game_profile_ps2_root_;
    bool game_profile_ps2_identity_checked_ = false;
    std::vector<std::string> game_profile_content_, game_profile_copy_sources_, ps2_group_names_;
    int ps2_expanded_row_ = -1;
    std::string game_profile_id_;
    std::string game_profile_message_;
    float game_profile_age_ = 0.0f;
    int game_profile_category_ = 0;
    int game_profile_row_ = 0;
    bool game_profile_edit_ = false;
    bool game_profile_confirm_ = false;
    std::string gameplay_focus_;
    float gameplay_dwell_ = 0.0f;
    std::string hub_time_;
    std::string hub_ftp_;
    sys::NetworkStatus hub_network_ = sys::NetworkStatus::unknown;
    float next_network_check_ = 0.0f;
    std::uint64_t hub_title_bytes_ = 0;
    std::shared_ptr<FolderMeasurement> folder_measurement_;
    std::unordered_set<std::string> recomp_ids_;
    std::array<int, kHubTiles.size()> hub_counts_{};
    std::vector<std::string> hub_rows_;
    std::vector<orion::Drive> hub_drives_;
    orion::Installed hub_installed_;
    std::array<std::string, 7> hint_words_; // the hint bar's words (use_language)
    std::array<ui::Hint, 7> hints_{};
    std::array<std::string, 7> mode_words_;
    std::string nested_word_;
    std::array<ui::Hint, 7> nested_hints_{};
    std::array<ui::Hint, 4> select_hints_{};
    std::array<ui::Hint, 3> arrange_hints_{};
    orion::Look look_;  // the main look, as Settings edits it
    orion::Look shown_; // what the active tab wears (its own theme, or look_)
    orion::LibraryPrefs prefs_;
    ui::Theme theme_;
    bool reduced_ = false;
    std::vector<std::string> favourites_;
    orion::PlayLog plays_;
    // Titles' sizes: the system's (orion/sizes.hpp), and single files' own,
    // looked at once each (size_of).
    std::unordered_map<std::string, std::string> ps5sx3_tiles_;
    std::unordered_map<std::string, std::size_t> title_index_;
    std::unordered_map<std::string, std::uint64_t> sizes_;
    std::unordered_map<std::string, std::uint64_t> file_bytes_;
    std::string sized_id_; // the focused title focused_bytes_ is for
    std::uint64_t focused_bytes_ = 0;
    std::string home_space_;     // the console's free space, over the covers
    bool space_asked_ = false;   // the helper was asked once since ORION opened
    std::string art_folder_was_; // where box art was before the folder last changed
    orion::BackdropCopies backdrop_copies_;
    orion::RegisteredTitles registered_;     // the system's titles beyond the homebrew folders
    std::string scanned_rom_folder_;
    bool scan_asked_ = false;                // the next generation is a scan someone asked for
    orion::BackdropCopies icon_copies_;      // the home screen's icon0.png (request_icons)
    std::vector<std::string> icons_waiting_; // to copy once the FTP server is free
    std::vector<std::string> icon_ids_;      // what the running copy is for
    std::string backdrop_candidate_;         // what the focused game shows (backdrop_of)
    std::string backdrop_drawn_;             // what is drawn now; it changes once faded out
    float backdrop_dwell_ = 0.0f;            // seconds the focus has rested on it
    float backdrop_alpha_ = 0.0f;
    std::vector<std::string> tab_keys_; // the key of each tab, in tab order
    std::string preview_return_;        // the tab to go back to after a tab's preview
    std::vector<int> view_;             // indices into the library, in display order
    std::string query_;
    std::string name_; // a tab name being typed
    Typing typing_ = Typing::none;
    std::string menu_title_; // the title a menu is about
    std::string menu_tab_;   // the tab a menu (or a rename) is about
    ui::TabBar tabs_;
    ui::TabBar subtabs_;                // the systems, under the Emulators tab (grouped)
    std::vector<std::string> sub_keys_; // the row under the bar: "sys:..." or a tab and its own
    // Emulators' systems, kept for when that tab is on the bar (fill_subrow).
    std::vector<std::string> system_keys_;
    std::vector<ui::TabItem> system_tabs_;
    // The tabs inside each tab on the bar, by that tab's key.
    std::map<std::string, std::vector<std::pair<std::string, ui::TabItem>>> child_rows_;
    ui::GridView grid_;
    ui::Carousel continue_;          // what was played last, over the All tab
    ui::Carousel cases_;             // Cases view: the grid's items as a shelf of cases
    std::vector<int> continue_view_; // indices into the library, newest first
    bool continue_focus_ = false;    // the row has the focus
    ui::Select sort_;                // the tab's order, in the header (Up from the top row)
    ui::Select view_pick_;           // the tab's view (Grid, Cases, List), left of the sort
    bool header_on_view_ = false;    // of the two, the view picker has the focus
    ui::CardLook grid_card_;         // the grid's card as Grid view wears it
    bool header_focus_ = false;      // the sort picker has the focus
    ui::Pulse header_refusal_;
    std::string status_;            // what ORION is doing in the background, or empty
    float status_progress_ = -1.0f; // 0..1 when it can be measured
    tween::Spring status_shown_;
    ui::Keyboard keys_;
    ui::Menu menu_;
    // Remove: the question and what it is about.
    ui::Dialog dialog_;
    int remove_kind_ = 0; // the menu tag that asked (kItemRemoveHome, ...)
    std::string remove_folder_;
    std::shared_ptr<FolderDelete> folder_delete_;
    std::string remove_id_;                       // the title or game it is about
    float remove_hold_ = 0.0f;                    // seconds Cross has been held on a delete
    std::unordered_set<std::string> removed_ids_; // gone since the scan: on no tab
    orion::SettingsPanel settings_;
    orion::SetupPanel setup_;
    bool setup_pending_ = false;     // the setup opens on the first frame (it needs feedback)
    bool launch_after_pick_ = false; // the emulator menu opened because a game was started
    std::string now_playing_;        // the song Settings, Sound was last told of
    tween::Spring keyboard_shown_;
    std::string launch_message_;
    bool launch_ok_ = false;
    float launch_shown_ = 0.0f;   // seconds the card stays
    float launch_pending_ = 0.0f; // seconds before another launch is taken
    float launch_exit_ = 0.0f;    // seconds until ORION closes for a launch
    bool hold_armed_ = false;     // Circle went down while browsing
    float hold_back_ = 0.0f;      // seconds it has been held since
    tween::Spring launch_card_;
    bool startup_returning_ = false;
    float age_ = 0.0f;
    float clock_ = 0.0f;
    orion::Weather weather_;  // over the player's own picture (prefs_.picture_effect)
    bool art_manual_ = false; // the run was asked for in Settings: report it
    int art_sweep_ = 0;       // frames until the covers take new textures
    int generation_ = 0;      // the library's, as last rebuilt for
    // Games whose box art was asked for, and which picture (want_icons).
    std::unordered_map<std::string, std::string> wanted_icons_;
    std::string folder_emulator_; // the emulator a game folder being typed is for
    // Last, so it is destroyed first: its thread stops before what it uses.
    orion::ArtFetcher art_{
        [](const std::string &url, std::size_t limit, std::string *body, std::string *error)
        { return sys::http_get(url, limit, body, error); }};
    // A check whose request never returns cannot be stopped, only left
    // behind: Check now starts a new one (check_for_updates).
    std::unique_ptr<orion::UpdateCheck> updates_ = new_update_check();
    bool data_missing_ = false;          // no /data in ORION's sandbox (ShadowMountPlus)
    bool console_share_checked_ = false; // the sharing payload sent at start, if it was on
    bool console_share_waiting_ = false; // switched on: the password is being asked for
    float console_share_sent_ = 0.0f;    // clock_ when it was last sent; 0 when it has answered
    // Title music: the player's songs by name, what each title plays (empty:
    // none), the title the focus rests on and for how long, and the copier
    // of the system's snd0.at9 files.
    std::unordered_map<std::string, std::string> hover_names_;
    std::unordered_map<std::string, std::string> music_paths_;
    std::string music_focus_;
    float music_dwell_ = 0.0f;
    orion::BackdropCopies sound_copies_;
    // Wide covers: the copies being made, and the titles already asked for.
    orion::WideCopies wide_copies_;
    std::unordered_set<std::string> wide_asked_;
    bool picking_music_ = false;            // the browser lists music, not pictures
    bool picking_background_video_ = false;
    bool picking_background_ = false;       // ... a picture for behind the library, not a title
    bool background_from_settings_ = false; // ... opened from Settings, which it returns to
    // Select several: the ticked titles' ids.
    // A new tab: inside which tab it goes (New tab inside this one), or
    // whether to ask once it is named (Settings' New tab), and the asking.
    std::string new_tab_parent_;
    bool new_tab_ask_ = false;
    std::string new_tab_key_;
    std::vector<std::string> place_keys_;
    bool selecting_ = false;
    std::unordered_set<std::string> selected_;
    // Move within this tab: the title carried, and what to go back to.
    bool arranging_ = false;
    std::string arranged_id_;
    std::string arrange_sort_was_;
    std::vector<std::string> arrange_order_was_;
    ui::Pulse arrange_refusal_;
    bool watcher_sent_ = false; // the rest-mode watcher went out while its setting was on
    // Find other art: the title looked through, its picture before, the
    // covers so far, the one shown, and whether the full one is coming.
    orion::GridPicker picker_{grid_http()};
    std::string preview_id_;
    std::string preview_name_;
    std::string preview_query_; // the name searched for
    std::string preview_was_;
    bool preview_asked_ = false;    // false: waiting for the picker to be free
    std::string grid_key_;          // keys.txt's, as last read
    orion::KeyPage key_page_;       // the key typed on a phone or PC (http://<console>:9062)
    orion::WhatsNew whats_new_;     // this version's notes, once after an update
    orion::ActivityPanel activity_; // L3: every install and download, with its progress
    bool whats_new_checked_ = false;
    // RomM: the sync, a game being downloaded, a pairing under way.
    orion::RommSync romm_sync_{[](const std::string &url, const std::vector<std::string> &headers,
                                  std::size_t limit, std::string *body, std::string *error)
                               { return sys::http_get(url, headers, limit, body, error); }};
    // A game from RomM, or from a network drive (smb://, orion/shares.hpp).
    orion::FileDownload romm_download_{
        [this](const std::string &url, const std::vector<std::string> &headers,
               const std::string &path, std::size_t limit, std::string *error)
        {
            if (url.rfind(orion::kShareScheme, 0) == 0)
                return orion::download_share_file(context_.library.state_dir, url, path, error);
            return sys::http_download(url, headers, path, limit, error);
        }};
    // The network drives' games, looked for at start and from Settings.
    orion::ShareScan share_scan_{
        [](const sys::SmbLogin &login, const std::string &folder, int depth, std::size_t most,
           std::vector<sys::SmbEntry> *entries, std::string *error)
        { return sys::smb_list(login, folder, depth, most, entries, error); }};
    bool shares_scanned_ = false;
    orion::Share pending_share_;   // a drive being typed in: its address, then its user
    std::string pending_password_; // ... and its password, while it is tried
    bool finding_shares_ = false;  // the drive was found: its folders are asked for next
    orion::DriveFinder finder_{sys::smb_find_servers, sys::smb_shares};
    std::vector<sys::SmbServer> found_servers_;
    std::vector<std::string> found_shares_;
    orion::ShareListing share_check_{sys::smb_list};
    std::string share_status_;
    std::string romm_downloading_id_;
    std::string romm_downloading_name_;
    std::shared_ptr<RommPairing> romm_pairing_;
    std::string romm_status_;
    bool romm_auto_synced_ = false;
    std::unordered_set<std::string> romm_art_asked_; // RomM games whose cover was asked for
    orion::RommBrowser romm_browser_;
    std::deque<orion::RommEntry> romm_queue_;   // picked games waiting their turn
    bool romm_continue_after_ = false;          // that launch is a Continue
    bool romm_launch_after_ = false;            // the download is a launch's: start it after
    std::unordered_set<std::string> art_asked_; // games a run by itself took
    bool art_more_ = false;                     // that run was full: another follows
    bool art_paused_for_romm_ = false;          // a box art run stopped for a RomM game
    std::unordered_set<std::string> romm_save_checked_;   // games whose RomM save was looked at
    std::unordered_map<std::string, long long> romm_ids_; // RomM's ids by file name
    std::string romm_save_target_; // a save being brought from RomM: where it goes
    std::string menu_label_;       // the label a rename is for
    bool continue_next_ = false;   // the next launch continues from the last state
    int romm_queued_done_ = 0;     // picked games fetched in this run of the queue
    // Picked games the library does not list yet (file, name): added once in.
    std::vector<std::pair<std::string, std::string>> romm_unlisted_;
    std::vector<std::string> preview_files_;
    int preview_index_ = 0;
    bool keeping_ = false;
    // Choose picture…: where the browser is (empty: the places), what is
    // there, and the page shown.
    std::string pick_dir_;
    std::vector<std::pair<std::string, std::string>> pick_places_;
    std::vector<std::string> pick_dirs_;
    std::vector<std::string> pick_files_;
    // Install a PS5 game…: the drive and folder browsed, what it holds, the
    // game chosen, where it may go, and the job.
    orion::Share install_share_;
    std::string install_dir_;
    bool install_browsing_ = false;
    int install_page_ = 0;
    std::vector<sys::SmbEntry> install_entries_;
    orion::ShareListing install_listing_{sys::smb_list, orion::read_share_head};
    sys::GameSource install_source_;
    std::string install_name_;
    std::uint64_t install_size_ = 0;
    std::vector<orion::InstallPlace> install_places_;
    orion::GameInstall game_install_{sys::copy_game};
    // A package going to the console's installer, streamed from its drive.
    orion::PackageServer package_server_;
    bool local_open_ = false;
    std::string failed_background_path_;
    float background_video_check_ = 0.0f;
    bool local_actions_ = false;
    bool local_cut_ = false;
    bool local_renaming_ = false;
    int local_page_ = 0;
    int local_pending_ = 0;
    std::string local_dir_, local_target_, local_clipboard_;
    std::vector<std::string> local_roots_;
    std::vector<save::DirectoryEntry> local_entries_;
    std::shared_ptr<LocalResult> local_work_;
    std::string package_token_;
    std::string package_name_;
    float package_asked_ = 0.0f;
    // An ELF program sent (send_program): the loader's answer, -1 until it comes.
    std::shared_ptr<std::atomic<int>> program_sent_;
    std::string program_name_;
    std::string program_id_;
    // The installed app the system is asked to uninstall (start_uninstall).
    std::string uninstall_token_;
    std::deque<std::string> uninstall_queue_; // ticked apps waiting for the system's uninstall
    std::string uninstall_id_;
    std::string uninstall_name_;
    float uninstall_asked_ = 0.0f;
    struct EtaHenPackage
    {
        std::atomic<bool> done{false};
        std::string error;
    };
    std::shared_ptr<EtaHenPackage> package_etahen_;
    bool package_answered_ = false;
    orion::Installed installed_content_;           // what the console has, for the browser
    PackageJob package_job_;                       // the one going to the installer now
    std::deque<PackageJob> package_queue_;         // the ones waiting their turn
    std::vector<orion::PackageId> packages_taken_; // read whole by the installer this session
    std::vector<orion::ActivityJob> finished_;     // ended this session, the latest first
    int pick_page_ = 0;
    // The page a menu of tabs or labels shows, which one, and where its
    // first entry on the page is.
    int menu_page_ = 0;
    PagedMenu paged_ = PagedMenu::none;
    int page_focus_ = 0;
    float check_started_ = 0.0f;       // clock_ when the running check began
    bool update_asked_ = false;        // the check this launch makes by itself has started
    bool manual_update_check_ = false; // the running check was asked for: say how it went
    orion::UpdateInstaller installer_{
        [](const std::string &url, std::size_t limit, std::string *body, std::string *error)
        { return sys::http_get(url, limit, body, error); },
        [](const std::string &url, const std::string &path, std::size_t limit, std::string *error)
        { return sys::http_download(url, path, limit, error); }};
    bool update_waiting_ = false;      // an update is ready: ask when nothing else is open
    bool dialog_update_ = false;       // the dialog asks about the update, not a removal
    bool dialog_info_ = false;         // the dialog only tells something (OK)
    orion::TitleDetails details_;      // a title's page (Details… in its menu)
    float drive_space_asked_ = -1.0f;  // clock_ when the helper was sent for the drives' space
    std::time_t drive_space_time_ = 0; // when the answer shown was written
    float playtime_asked_ = -1.0f;     // clock_ when the play time reader was sent
    // The helper's send: -1 while trying, 0 sent, else the errno of the last try.
    std::shared_ptr<std::atomic<int>> helper_error_;
    bool helper_noted_ = false;
    std::time_t playtime_time_ = 0; // when the system's play time read was written
    std::time_t apps_time_ = 0;     // when the payload's list of installed apps was
    float last_dt_ = 0.0f;
    std::string details_id_; // the title it shows
    std::string details_emulator_;
    std::string hub_mods_id_;
    std::shared_ptr<CheatRunnerRequest> cheat_runner_request_;
    std::deque<std::pair<std::string, int>> cheat_runner_queue_;
    std::vector<orion::cheatrunner::Entry> cheat_page_entries_[2];
    std::string cheat_page_title_, cheat_page_message_;
    int cheat_page_column_ = 0;
    int cheat_page_cursor_[2]{};

    std::shared_ptr<CheatRunnerStatus> cheat_runner_status_request_;
    orion::cheatrunner::ModStatus hub_native_mods_;
    float cheat_runner_status_due_ = 0.0f;
    std::string details_psp_disc_;
    std::string details_psp_root_;
    std::string info_title_; // a message waiting to be shown
    std::string info_body_;
};

} // namespace

std::unique_ptr<app::Concept> make_library(app::Context &context)
{
    return std::make_unique<Library>(context);
}

#if defined(HUI_SOURCE_DIR)
// Exercise the existing grid and management handlers without a production route.
std::unique_ptr<app::Concept> make_library_grid_fixture(app::Context &context)
{
    return std::make_unique<Library>(context, true);
}
#endif

} // namespace hui::concepts

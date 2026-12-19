// ORION Media Center - Native title links and download requests for CheatRunner.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "library/art_match.hpp"
#include "library/json.hpp"
#include "library/library.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>

namespace hui::orion::cheatrunner
{

inline constexpr std::string_view kLocal = "http://127.0.0.1:9999";

enum class Action
{
    cheats,
    patches,
    sources,
    download_cheats,
    download_patches,
    download_extra_cheats,
    download_extra_patches,
};

inline bool supports(const library::Title &title)
{
    return !title.is_rom() && library::shelf_of(title) == library::Shelf::games &&
           library::is_title_id(title.id) &&
           ((title.platform == library::Platform::ps4 && title.id.starts_with("CUSA")) ||
            (title.platform == library::Platform::ps5 && title.id.starts_with("PPSA")));
}

inline std::string download_path(Action action, const library::Title &title)
{
    if (!supports(title))
        return {};
    const char *source = action == Action::download_cheats
                             ? (title.platform == library::Platform::ps4 ? "goldhen" : "henppsa")
                         : action == Action::download_patches       ? "psgamepatch"
                         : action == Action::download_extra_patches ? "crpatches"
                         : action == Action::download_extra_cheats  ? "ps5cheats"
                                                                    : nullptr;
    if (source == nullptr)
        return {};
    return std::string("/api/cheats/repo/download?source=") + source + "&overwrite=0";
}

inline bool service_ready(std::string_view body)
{
    json::Value state;
    return json::parse(body, &state) && state["ok"].bool_or(false) &&
           state["cheatSource"].string_or("") == "local" &&
           !state["version"].string_or("").empty() && state["httpPort"].number_or(0) == 9999 &&
           state["cheats"].is_object();
}

inline bool download_started(std::string_view body)
{
    json::Value result;
    return json::parse(body, &result) && result["ok"].bool_or(false) &&
           result["state"].string_or("") == "running";
}

enum class ModState
{
    unknown,
    disabled,
    autoload,
    enabled,
};

struct ModStatus
{
    ModState cheats = ModState::unknown;
    ModState patches = ModState::unknown;
};

inline bool title_response(const json::Value &value, std::string_view id)
{
    return value["ok"].bool_or(false) && value["titleId"].string_or("") == id;
}

inline ModState mod_state(std::string_view live, std::string_view profile, std::string_view id,
                          bool is_patch, bool running)
{
    json::Value response;
    const char *live_key = is_patch ? "entries" : "mods";
    const bool known_live = running && json::parse(live, &response) &&
                            title_response(response, id) && response[live_key].is_array() &&
                            (!is_patch || response["gameRunning"].bool_or(false));
    if (known_live)
        for (const auto &row : response[live_key].elements())
            if (is_patch ? row["applied"].bool_or(false) : row["state"].string_or("") == "on")
                return ModState::enabled;

    const char *profile_key = is_patch ? "entryIds" : "mods";
    if (json::parse(profile, &response) && title_response(response, id) &&
        response[profile_key].is_array())
    {
        for (const auto &name : response[profile_key].elements())
            if (!name.string_or("").empty())
                return ModState::autoload;
        if (!running || known_live)
            return ModState::disabled;
    }
    return ModState::unknown;
}

struct Entry
{
    std::string name;
    std::string key;
    bool active = false;
    bool available = false;
    bool autoload = false;
    bool profile_editable = false;
};

inline bool success(std::string_view body)
{
    json::Value result;
    return json::parse(body, &result) && result["ok"].bool_or(false);
}

inline bool running_title(std::string_view body, std::string_view id)
{
    json::Value result;
    return json::parse(body, &result) && result["running"]["running"].bool_or(false) &&
           result["running"]["titleId"].string_or("") == id;
}

inline std::vector<Entry> read_entries(std::string_view body, std::string_view id, bool patches,
                                       bool running)
{
    json::Value result;
    if (!json::parse(body, &result) || !title_response(result, id))
        return {};
    std::vector<Entry> entries;
    for (const auto &row : result[patches ? "entries" : "mods"].elements())
    {
        Entry entry;
        entry.name = row["name"].string_or("");
        if (entry.name.empty())
            continue;
        if (patches)
        {
            const auto version = row["versionStatus"].string_or("");
            if (running && version != "match" && version != "mask")
                continue;
            entry.key = row["entryId"].string_or("");
            entry.active =
                running && result["gameRunning"].bool_or(false) && row["applied"].bool_or(false);
            entry.available = running && result["gameRunning"].bool_or(false) &&
                              (entry.active || row["canApply"].bool_or(false));
        }
        else
        {
            if (running && !result["versionMatch"].bool_or(false))
                continue;
            const auto index = row["index"].number_or(-1);
            if (index < 0 || index > 10000 || static_cast<int>(index) != index)
                continue;
            entry.key = std::to_string(static_cast<int>(index));
            entry.active = running && row["state"].string_or("") == "on";
            entry.available = running &&
                              row[entry.active ? "canDisable" : "canEnable"].bool_or(false) &&
                              row["state"].string_or("") != "crash_suspect";
        }
        if (!entry.key.empty())
            entries.push_back(std::move(entry));
        if (entries.size() >= 64)
            break;
    }
    return entries;
}

// The standalone frontend reads the saved document independently of live state.
inline std::vector<Entry> saved_cheats(std::string_view body, std::string_view id)
{
    json::Value doc;
    if (!json::parse(body, &doc) || doc["titleId"].string_or(id) != id)
        return {};
    std::vector<Entry> entries;
    for (const auto &row : doc["mods"].elements())
    {
        const auto name = row["name"].string_or("");
        if (!name.empty())
            entries.push_back({name, {}, false, false});
        if (entries.size() == 64)
            break;
    }
    return entries;
}

inline std::optional<std::vector<std::string>> profile_entries(std::string_view body,
                                                               std::string_view id, bool patches)
{
    json::Value result;
    if (!json::parse(body, &result) || !title_response(result, id))
        return std::nullopt;
    const auto &rows = result[patches ? "entryIds" : "mods"];
    if (!rows.is_array())
        return std::nullopt;
    std::vector<std::string> entries;
    for (const auto &row : rows.elements())
    {
        auto name = row.string_or("");
        if (name.empty())
            return std::nullopt;
        entries.push_back(std::move(name));
    }
    return entries;
}

inline std::string profile_body(const std::vector<std::string> &entries)
{
    std::string body = "[";
    for (const auto &entry : entries)
    {
        if (body.size() > 1)
            body += ',';
        body += json::quote(entry);
    }
    return body + "]";
}

struct DownloadProgress
{
    std::string state, source, error;
    int percent = -1;
    int saved = 0, unchanged = 0, failed = 0;
};

inline DownloadProgress read_download(std::string_view body)
{
    json::Value result;
    if (!json::parse(body, &result))
        return {};
    const auto count = [&](const char *key)
    { return static_cast<int>(std::clamp(result[key].number_or(0), 0.0, 1000000.0)); };
    const auto percent = result["pct"].number_or(-1);
    return {result["state"].string_or(""),
            result["source"].string_or(""),
            result["error"].string_or(""),
            result["phase"].string_or("") == "archive"
                ? -1
                : static_cast<int>(std::clamp(percent, -1.0, 100.0)),
            count("downloaded"),
            count("skipped") + count("unchanged"),
            count("failed")};
}

inline std::string entry_path(std::string_view id, bool patches, const Entry &entry)
{
    if (!library::is_title_id(id) || !entry.available || entry.key.empty())
        return {};
    const std::string query = "?titleId=" + std::string(id);
    if (patches)
        return std::string(entry.active ? "/api/patches/restore" : "/api/patches/apply") + query +
               "&entryId=" + library::url_encode(entry.key);
    return "/api/cheats/toggle" + query + "&index=" + library::url_encode(entry.key) +
           (entry.active ? "&on=0" : "&on=1");
}

inline std::string active_profile(const std::vector<Entry> &entries, bool patches)
{
    std::string body = "[";
    for (const auto &entry : entries)
        if (entry.active)
        {
            if (body.size() > 1)
                body += ',';
            body += json::quote(patches ? entry.key : entry.name);
        }
    return body + "]";
}

inline std::string download_status(std::string_view body)
{
    json::Value result;
    if (!json::parse(body, &result))
        return "Download status unavailable.";
    const auto state = result["state"].string_or("");
    if (state == "running")
    {
        const auto source = result["source"].string_or("");
        return source.empty() ? "Download in progress." : "Downloading " + source;
    }
    if (state == "done")
        return "CheatRunner download finished.";
    if (state == "error" || state == "failed")
        return "CheatRunner reports a download failure.";
    return "No active CheatRunner download.";
}

inline const char *state_label(ModState state)
{
    switch (state)
    {
    case ModState::enabled:
        return "Enabled";
    case ModState::autoload:
        return "Autoload saved";
    case ModState::disabled:
        return "Disabled";
    default:
        return "Unavailable";
    }
}

} // namespace hui::orion::cheatrunner

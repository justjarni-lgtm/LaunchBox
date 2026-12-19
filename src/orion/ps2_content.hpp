// ORION Media Center - PS5SX2 per-disc patch, cheat, and texture downloads.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "core/save_file.hpp"
#include "library/art_match.hpp"
#include "library/json.hpp"
#include "orion/emulator_game_settings.hpp"
#include "platform/ps5/game_copy.hpp"
#include "platform/ps5/system.hpp"

#include <algorithm>
#include <cstdio>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace hui::orion::ps2_content
{

inline bool valid_serial(std::string_view serial)
{
    return serial.size() == 10 && serial[4] == '-' &&
           serial.substr(0, 4).find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ") ==
               std::string_view::npos &&
           serial.substr(5).find_first_not_of("0123456789") == std::string_view::npos;
}

inline std::string canonical_serial(std::string_view value)
{
    std::string serial;
    for (char c : value)
    {
        if (c == '-' || c == '_' || c == '.' || c == ' ')
            continue;
        serial += c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
    }
    if (serial.size() != 9)
        return {};
    serial.insert(4, "-");
    return valid_serial(serial) ? serial : std::string{};
}

using Result = std::pair<bool, std::string>;

inline bool exists(const std::string &path)
{
    struct stat info
    {
    };
    return ::lstat(path.c_str(), &info) == 0 || ::stat(path.c_str(), &info) == 0;
}

// Keep loose patch lines opt-in and give the second provider its own group names.
inline std::string named_pnach(std::string_view body, std::string_view provider)
{
    if (body.find('\0') != std::string_view::npos)
        return {};
    if (body.starts_with("\xef\xbb\xbf"))
        body.remove_prefix(3);
    bool grouped = false, has_patch = false;
    int unnamed = 0;
    const std::string label = provider.empty() ? "Downloaded codes" : std::string(provider);
    std::string out;
    while (!body.empty())
    {
        const auto end = body.find('\n');
        auto line = body.substr(0, end);
        body.remove_prefix(end == std::string_view::npos ? body.size() : end + 1);
        line = line.substr(0, line.find("//"));
        const auto first = line.find_first_not_of(" \t\r");
        if (first == std::string_view::npos)
        {
            out += '\n';
            continue;
        }
        line = line.substr(first, line.find_last_not_of(" \t\r") - first + 1);
        if (line.starts_with('[') && line.ends_with(']'))
        {
            grouped = true;
            if (line.substr(1, line.size() - 2).find_first_not_of(" \t") == std::string_view::npos)
            {
                ++unnamed;
                out += "[" + label + " " + std::to_string(unnamed) + "]\n";
                continue;
            }
            if (!provider.empty())
            {
                out += std::string(line.substr(0, line.size() - 1)) + " (" + std::string(provider) +
                       ")]\n";
                continue;
            }
        }
        if (line.starts_with("patch="))
        {
            has_patch = true;
            if (!grouped)
            {
                out += "[" + label + "]\n";
                grouped = true;
            }
        }
        out.append(line);
        out += '\n';
    }
    return has_patch ? out : std::string();
}

inline Result download_codes(const std::string &root, const std::string &serial,
                             const std::string &crc, bool cheats)
{
    if (crc.size() != 8 || crc.find_first_not_of("0123456789ABCDEF") != std::string::npos ||
        crc == "00000000")
        return {false, "No verified disc CRC."};
    const std::string directory = root + (cheats ? "/cheats" : "/patches");
    if (!save::ensure_directory(directory))
        return {false, "Could not open the PS5SX2 content folder."};
    constexpr const char *sources[] = {
        "https://raw.githubusercontent.com/PCSX2/pcsx2_patches/main/patches/",
        "https://raw.githubusercontent.com/Gabominated/PCSX2/main/PCSX2%20Patches/",
        "https://raw.githubusercontent.com/xs1l3n7x/pcsx2_cheats_collection/main/cheats/"};
    int installed = 0, preserved = 0;
    std::string failure;
    const std::string key = serial + "_" + crc;
    for (int i = cheats ? 2 : 0; i < (cheats ? 3 : 2); ++i)
    {
        const std::string path = directory + "/" + key + (i == 1 ? "_gabominated" : "") + ".pnach";
        if (exists(path))
        {
            ++preserved;
            continue;
        }
        std::string body, error;
        if (!sys::http_get(sources[i] + key + ".pnach", 1u << 20, &body, &error))
        {
            if (error != "HTTP 404")
                failure = error;
            continue;
        }
        const auto codes = named_pnach(body, i == 1 ? "Gabominated" : "");
        if (codes.empty())
            continue;
        const auto staged = path + ".orion-download";
        error = save::write_atomic(staged, codes);
        if (error.empty() && ::link(staged.c_str(), path.c_str()) == 0)
            ++installed;
        else if (exists(path))
            ++preserved;
        else
            failure = "Could not install the PNACH file.";
        std::remove(staged.c_str());
    }
    if (installed)
        return {true, std::to_string(installed) +
                          " PNACH file(s) installed. Select a file here to enable named codes." +
                          (failure.empty() ? "" : " One source failed: " + failure)};
    if (!failure.empty())
        return {false, failure};
    if (preserved)
        return {true, "Compatible PNACH files are already present."};
    return {false, "No compatible PNACH codes were found for this disc revision."};
}

inline Result download_textures(const std::string &root, const std::string &serial)
{
    const std::string textures = root + "/textures";
    const std::string target = textures + "/" + serial;
    if (exists(target + "/replacements") || exists(target + "/replacements.pak"))
        return {true, "Replacement textures are already installed for this disc."};
    constexpr const char *catalog = "https://archive.org/metadata/pcsx2-hd-texture-packs";
    constexpr const char *base = "https://archive.org/download/pcsx2-hd-texture-packs/";
    std::string body, error;
    if (!sys::http_get(catalog, 4u << 20, &body, &error))
        return {false, "Texture catalogue: " + error};
    json::Value metadata;
    if (!json::parse(body, &metadata) || !metadata["files"].is_array())
        return {false, "The texture catalogue returned an unexpected format."};
    std::string pack;
    for (const auto &entry : metadata["files"].elements())
    {
        const auto name = entry["name"].string_or("");
        if (entry["source"].string_or("") == "original" &&
            name.find_first_of("/\\") == std::string::npos &&
            (name.ends_with(".rar") || name.ends_with(".zip")) &&
            name.find("[" + serial + "]") != std::string::npos && (pack.empty() || name < pack))
            pack = name;
    }
    if (pack.empty())
        return {false, "No matching RAR or ZIP texture pack was found in the catalogue."};
    if (!save::ensure_directory(textures))
        return {false, "Could not open the PS5SX2 textures folder."};
    const std::string work = textures + "/.orion-textures-" + std::to_string(sys::monotonic_us());
    if (::mkdir(work.c_str(), 0700) != 0)
        return {false, "Could not stage the texture download."};
    const std::string archive = work + "/pack";
    const auto replacements = work + "/replacements";
    const bool extracted =
        sys::http_download(base + library::url_encode(pack), archive, 8ull << 30, &error) &&
        save::ensure_directory(replacements) &&
        sys::unpack_ps2_textures(archive, serial, replacements, &error);
    const bool installed =
        extracted && save::ensure_directory(target) && !exists(target + "/replacements") &&
        !exists(target + "/replacements.pak") &&
        std::rename(replacements.c_str(), (target + "/replacements").c_str()) == 0;
    save::remove_tree(work);
    return installed ? Result{true, "Textures installed. Enable Texture replacements and save."}
                     : Result{false, error.empty() ? "Could not install the texture pack." : error};
}

inline std::vector<std::string> installed(const std::string &root, const std::string &serial,
                                          const std::string &crc, GameSettingsCategory category)
{
    std::vector<std::string> files;
    if (!valid_serial(serial))
        return files;
    if (category == GameSettingsCategory::textures)
    {
        const auto base = root + "/textures/" + serial;
        if (exists(base + "/replacements.pak"))
            files.push_back("replacements.pak");
        if (!save::list_directory(base + "/replacements").empty())
            files.push_back("replacements folder");
        return files;
    }
    const auto folder = root + (category == GameSettingsCategory::cheats ? "/cheats" : "/patches");
    const auto scan = [&](const std::string &dir, bool scoped)
    {
        for (const auto &entry : save::list_directory(dir))
        {
            if (entry.directory)
                continue;
            std::string name = entry.name;
            for (auto &c : name)
                if (c >= 'a' && c <= 'z')
                    c -= 'a' - 'A';
            if (!name.ends_with(".PNACH"))
                continue;
            if (!scoped && name != serial + ".PNACH" && !name.starts_with(serial + "_") &&
                (crc.empty() || (name != crc + ".PNACH" && !name.starts_with(crc + "_"))))
                continue;
            files.push_back(entry.name);
            if (files.size() >= 48)
                break;
        }
    };
    scan(folder, false);
    if (files.size() < 48)
        scan(folder + "/" + serial, true);
    return files;
}

inline std::string patch_revision(std::string_view serial, std::string_view file)
{
    std::string name(file);
    for (char &c : name)
        if (c >= 'a' && c <= 'z')
            c -= 'a' - 'A';
    std::string_view candidate(name);
    if (candidate.starts_with(std::string(serial) + "_"))
        candidate.remove_prefix(serial.size() + 1);
    if (candidate.size() <= 8 || (candidate[8] != '.' && candidate[8] != '_') ||
        candidate.substr(0, 8).find_first_not_of("0123456789ABCDEF") != std::string_view::npos)
        return {};
    return std::string(candidate.substr(0, 8));
}

inline std::vector<std::string> groups(const std::string &root, const std::string &serial,
                                       const std::string &crc, GameSettingsCategory category,
                                       const std::string &file)
{
    if (category == GameSettingsCategory::textures ||
        file.find_first_of("/\\") != std::string::npos)
        return {};
    const auto available = installed(root, serial, crc, category);
    if (std::find(available.begin(), available.end(), file) == available.end())
        return {};
    const auto revision = patch_revision(serial, file);
    if (!revision.empty() && revision != crc)
        return {};
    const auto dir = root + (category == GameSettingsCategory::cheats ? "/cheats/" : "/patches/");
    std::string text;
    if (!save::read_file(dir + file, &text, 1u << 20) &&
        !save::read_file(dir + serial + "/" + file, &text, 1u << 20))
        return {};
    if (text.starts_with("\xef\xbb\xbf"))
        text.erase(0, 3);
    std::vector<std::string> result;
    for (std::string_view rest(text); !rest.empty() && result.size() < 64;)
    {
        const auto end = rest.find('\n');
        auto line = rest.substr(0, end);
        rest.remove_prefix(end == std::string_view::npos ? rest.size() : end + 1);
        line = line.substr(0, line.find("//"));
        const auto first = line.find_first_not_of(" \t\r");
        if (first == std::string_view::npos)
            continue;
        line = line.substr(first, line.find_last_not_of(" \t\r") - first + 1);
        if (!line.starts_with('[') || !line.ends_with(']') || line.size() < 3 || line.size() > 102)
            continue;
        std::string name(line.substr(1, line.size() - 2));
        if (std::find(result.begin(), result.end(), name) == result.end())
            result.push_back(std::move(name));
    }
    return result;
}

inline Result download(const std::string &root, const std::string &serial, const std::string &crc,
                       GameSettingsCategory category)
{
    if (!valid_serial(serial))
        return {false, "No verified PS2 disc serial."};
    return category == GameSettingsCategory::textures
               ? download_textures(root, serial)
               : download_codes(root, serial, crc, category == GameSettingsCategory::cheats);
}

} // namespace hui::orion::ps2_content

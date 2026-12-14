// ORION Media Center - Titles' sizes as the system keeps them.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "orion/sizes.hpp"

#include "core/save_file.hpp"

#include <sys/stat.h>

namespace hui::orion
{

std::unordered_map<std::string, std::uint64_t> parse_sizes(std::string_view text)
{
    std::unordered_map<std::string, std::uint64_t> sizes;
    for (std::size_t start = 0; start < text.size();)
    {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos)
            end = text.size();
        const std::string_view line = text.substr(start, end - start);
        start = end + 1;
        const std::size_t tab = line.find('\t');
        if (tab == 0 || tab == std::string_view::npos || tab + 1 >= line.size())
            continue;
        std::uint64_t bytes = 0;
        bool digits = true;
        for (const char c : line.substr(tab + 1))
        {
            if (c == '\r')
                break;
            if (c < '0' || c > '9' || bytes > (UINT64_MAX - 9) / 10)
            {
                digits = false;
                break;
            }
            bytes = bytes * 10 + static_cast<std::uint64_t>(c - '0');
        }
        if (digits && bytes > 0)
            sizes[std::string(line.substr(0, tab))] = bytes;
    }
    return sizes;
}

std::unordered_map<std::string, std::uint64_t> read_sizes(const std::string &state_dir)
{
    std::string text;
    if (state_dir.empty() || !save::read_file(state_dir + "/sizes.txt", &text, 1u << 20))
        return {};
    return parse_sizes(text);
}

std::string ps3_game_directory(std::string_view executable)
{
    constexpr std::string_view suffix = "/USRDIR/EBOOT.BIN";
    if (!executable.starts_with('/') || !executable.ends_with(suffix) ||
        executable.size() <= suffix.size())
        return {};
    const auto folder = executable.substr(0, executable.size() - suffix.size());
    if (folder.ends_with("/PS3_GAME"))
    {
        const auto parent = std::string(folder.substr(0, folder.size() - 9));
        struct stat marker = {};
        if (!parent.empty() && ::lstat((parent + "/PS3_DISC.SFB").c_str(), &marker) == 0 &&
            S_ISREG(marker.st_mode))
            return parent;
    }
    return std::string(folder);
}

namespace
{
bool measure(const std::string &path, dev_t device, int depth, std::uint64_t &total)
{
    if (depth > 64)
        return false;
    save::ListingStats stats;
    const auto entries = save::list_directory(path, &stats, false);
    if (stats.open_error || stats.read_error || stats.stat_failures)
        return false;
    for (const auto &entry : entries)
    {
        const auto item = path + "/" + entry.name;
        struct stat info = {};
        if (::lstat(item.c_str(), &info) != 0)
            return false;
        if (info.st_dev != device)
            continue;
        if (S_ISDIR(info.st_mode) && !measure(item, device, depth + 1, total))
            return false;
        if (S_ISREG(info.st_mode))
        {
            if (info.st_size < 0 || static_cast<std::uint64_t>(info.st_size) > UINT64_MAX - total)
                return false;
            total += static_cast<std::uint64_t>(info.st_size);
        }
    }
    return true;
}
} // namespace

std::uint64_t game_directory_bytes(const std::string &directory)
{
    struct stat root = {};
    std::uint64_t total = 0;
    return !directory.empty() && ::lstat(directory.c_str(), &root) == 0 && S_ISDIR(root.st_mode) &&
                   measure(directory, root.st_dev, 0, total)
               ? total
               : 0;
}

} // namespace hui::orion

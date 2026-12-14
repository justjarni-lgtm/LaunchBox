// ORION Media Center - ORION's folders: counting and copying what they hold.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "orion/storage.hpp"

#include "core/save_file.hpp"
#include "orion/art_fetcher.hpp"

#include <cstdio>
#include <atomic>
#include <chrono>
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace hui::orion
{

namespace
{

constexpr int kDepth = 4;                   // folders below the one given
constexpr std::size_t kMaxFile = 32u << 20; // bytes of one file
constexpr int kMaxFiles = 20000;

bool ends_with(std::string_view text, std::string_view end)
{
    return text.size() >= end.size() &&
           text.compare(text.size() - end.size(), end.size(), end) == 0;
}

int copy_level(const std::string &from, const std::string &to, int depth, int *budget)
{
    int copied = 0;
    for (const save::DirectoryEntry &entry : save::list_directory(from))
    {
        if (entry.name.empty() || entry.name.front() == '.' || *budget <= 0)
            continue;
        const std::string source = from + "/" + entry.name;
        const std::string target = to + "/" + entry.name;
        if (entry.directory)
        {
            if (depth > 0)
                copied += copy_level(source, target, depth - 1, budget);
            continue;
        }
        struct stat info = {};
        if (::stat(target.c_str(), &info) == 0)
            continue; // already there
        std::string bytes;
        if (!make_directories(to) || !save::read_file(source, &bytes, kMaxFile) ||
            !save::write_atomic(target, bytes).empty())
            continue;
        ++copied;
        --*budget;
    }
    return copied;
}

int count_level(const std::string &folder, std::string_view suffix, int depth)
{
    int count = 0;
    for (const save::DirectoryEntry &entry : save::list_directory(folder))
    {
        if (entry.name.empty() || entry.name.front() == '.')
            continue;
        if (entry.directory)
            count += depth > 0 ? count_level(folder + "/" + entry.name, suffix, depth - 1) : 0;
        else if (suffix.empty() || ends_with(entry.name, suffix))
            ++count;
    }
    return count;
}

} // namespace

int copy_tree(const std::string &from, const std::string &to)
{
    if (from.empty() || to.empty() || from == to)
        return 0;
    int budget = kMaxFiles;
    return copy_level(from, to, kDepth, &budget);
}

int count_files(const std::string &folder, std::string_view suffix)
{
    return count_level(folder, suffix, kDepth);
}

int remove_files(const std::string &folder, std::string_view suffix)
{
    int removed = 0;
    for (const save::DirectoryEntry &entry : save::list_directory(folder))
    {
        if (!entry.directory && ends_with(entry.name, suffix) &&
            std::remove((folder + "/" + entry.name).c_str()) == 0)
            ++removed;
    }
    return removed;
}

bool local_path(const std::string &root, const std::string &path)
{
    struct stat volume = {};
    if (root.empty() || !path.starts_with(root) || ::lstat(root.c_str(), &volume) != 0 ||
        !S_ISDIR(volume.st_mode))
        return false;
    for (std::size_t at = root.size(); at < path.size();)
    {
        if (path[at] != '/')
            return false;
        const auto end = path.find('/', at + 1);
        const auto name = path.substr(at + 1, end == std::string::npos ? end : end - at - 1);
        struct stat item = {};
        if (name.empty() || name == "." || name == ".." ||
            ::lstat(path.substr(0, end).c_str(), &item) != 0 || item.st_dev != volume.st_dev ||
            !(S_ISDIR(item.st_mode) || (end == std::string::npos && S_ISREG(item.st_mode))))
            return false;
        at = end;
    }
    return true;
}

namespace
{

bool copy_local_file(const std::string &from, const std::string &to, const struct stat &expected)
{
    const int source = ::open(from.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (source < 0)
        return false;
    struct stat info = {};
    const bool same = ::fstat(source, &info) == 0 && info.st_dev == expected.st_dev &&
                      info.st_ino == expected.st_ino && S_ISREG(info.st_mode);
    const int target = same ? ::open(to.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0666) : -1;
    bool ok = target >= 0;
    if (ok)
    {
        std::vector<char> buffer(256u << 10);
        off_t copied = 0;
        for (;;)
        {
            const auto count = ::read(source, buffer.data(), buffer.size());
            if (count <= 0)
            {
                if (count < 0 && errno == EINTR)
                    continue;
                ok = count == 0 && copied == expected.st_size;
                break;
            }
            ssize_t written = 0;
            while (written < count)
            {
                const auto n = ::write(target, buffer.data() + written, count - written);
                if (n < 0 && errno == EINTR)
                    continue;
                if (n <= 0)
                    break;
                written += n;
            }
            if (written != count)
            {
                ok = false;
                break;
            }
            copied += count;
        }
        if (ok && ::fsync(target) != 0)
            ok = false;
        if (::close(target) != 0)
            ok = false;
    }
    ::close(source);
    return ok;
}

bool copy_local_entry(const std::string &from, const std::string &to, dev_t device, int depth)
{
    struct stat info = {};
    if (depth >= 64 || ::lstat(from.c_str(), &info) != 0 || info.st_dev != device)
        return false;
    if (S_ISREG(info.st_mode))
        return copy_local_file(from, to, info);
    if (!S_ISDIR(info.st_mode) || ::mkdir(to.c_str(), 0777) != 0)
        return false;
    save::ListingStats stats;
    const auto entries = save::list_directory(from, &stats, false);
    if (stats.open_error || stats.read_error || stats.stat_failures)
        return false;
    for (const auto &entry : entries)
        if (!copy_local_entry(from + "/" + entry.name, to + "/" + entry.name, device, depth + 1))
            return false;
    return true;
}

} // namespace

std::string erase_local(const std::string &path)
{
    struct stat info = {};
    if (::lstat(path.c_str(), &info) == 0 &&
        ((S_ISDIR(info.st_mode) && save::remove_tree(path)) ||
         (S_ISREG(info.st_mode) && ::unlink(path.c_str()) == 0)))
        return {};
    return "Could not fully delete the selected entry.";
}

std::string transfer_local(const std::string &from, const std::string &directory, bool move)
{
    struct stat source = {}, destination = {}, existing = {};
    if (directory == from || directory.starts_with(from + "/"))
        return "Choose a destination outside the selected folder.";
    if (::lstat(from.c_str(), &source) != 0 || ::lstat(directory.c_str(), &destination) != 0 ||
        !S_ISDIR(destination.st_mode))
        return "The source or destination is no longer available.";
    const std::string to = directory + "/" + from.substr(from.rfind('/') + 1);
    if (::lstat(to.c_str(), &existing) == 0 || errno != ENOENT)
        return "An entry with that name already exists, or the destination is unavailable.";
    if (move && source.st_dev == destination.st_dev && ::rename(from.c_str(), to.c_str()) == 0)
        return {};

    static std::atomic<unsigned> sequence{0};
    const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::string staging = directory + "/.orion-transfer-" + std::to_string(tick) + "-" +
                                std::to_string(sequence.fetch_add(1));
    if (::mkdir(staging.c_str(), 0700) != 0)
        return "Could not prepare the destination.";
    const std::string item = staging + "/entry";
    const bool copied = copy_local_entry(from, item, source.st_dev, 0);
    const bool available = ::lstat(to.c_str(), &existing) != 0 && errno == ENOENT;
    const bool placed = copied && available && ::rename(item.c_str(), to.c_str()) == 0;
    save::remove_tree(staging);
    if (!placed)
        return "Could not copy the entry. Check free space, permissions, and connected drives.";
    if (move && !erase_local(from).empty())
        return "Copied successfully, but the original could not be fully removed.";
    return {};
}

} // namespace hui::orion

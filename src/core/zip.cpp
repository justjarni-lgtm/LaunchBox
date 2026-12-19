// ORION Media Center - Reading a ZIP archive held in memory (stored and deflated entries).
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/zip.hpp"

#include "core/mapped_file.hpp"
#include "third_party/stb/image.h" // stbi_zlib_decode_noheader_buffer: raw deflate

#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <memory>
#include <limits>

namespace hui
{

namespace
{

constexpr std::uint32_t kEndOfDirectory = 0x06054b50;
constexpr std::uint32_t kDirectoryEntry = 0x02014b50;
constexpr std::uint32_t kLocalHeader = 0x04034b50;
// A file this big is not something ORION unpacks (its largest is ~35 MB).
constexpr std::uint32_t kMaxEntry = 256u << 20;

std::uint32_t u16(std::string_view bytes, std::size_t at)
{
    return static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[at])) |
           static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[at + 1])) << 8;
}

std::uint32_t u32(std::string_view bytes, std::size_t at)
{
    return u16(bytes, at) | u16(bytes, at + 2) << 16;
}

// CRC-32 (IEEE 802.3, reflected), as ZIP keeps for each file.
std::uint32_t crc32(std::string_view bytes)
{
    std::uint32_t crc = 0xffffffffu;
    for (const char byte : bytes)
    {
        crc ^= static_cast<std::uint8_t>(byte);
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

void put16(std::string &out, std::uint32_t value)
{
    out += static_cast<char>(value & 0xffu);
    out += static_cast<char>((value >> 8) & 0xffu);
}

void put32(std::string &out, std::uint32_t value)
{
    put16(out, value & 0xffffu);
    put16(out, value >> 16);
}

bool fail(std::string *error, std::string why)
{
    if (error != nullptr)
        *error = std::move(why);
    return false;
}

} // namespace

std::string zip_files(const std::vector<std::pair<std::string, std::string>> &files)
{
    std::string out;
    std::string directory;
    for (const auto &[name, data] : files)
    {
        const auto offset = static_cast<std::uint32_t>(out.size());
        const std::uint32_t crc = crc32(data);
        const auto size = static_cast<std::uint32_t>(data.size());
        const auto name_size = static_cast<std::uint32_t>(name.size());
        // The local header: version 2.0, names in UTF-8 (bit 11), stored,
        // no date (1980-01-01 00:00).
        put32(out, kLocalHeader);
        put16(out, 20);
        put16(out, 0x0800);
        put16(out, 0);
        put16(out, 0);
        put16(out, 0x21);
        put32(out, crc);
        put32(out, size);
        put32(out, size);
        put16(out, name_size);
        put16(out, 0);
        out += name;
        out += data;
        put32(directory, kDirectoryEntry);
        put16(directory, 20);
        put16(directory, 20);
        put16(directory, 0x0800);
        put16(directory, 0);
        put16(directory, 0);
        put16(directory, 0x21);
        put32(directory, crc);
        put32(directory, size);
        put32(directory, size);
        put16(directory, name_size);
        put16(directory, 0); // extra
        put16(directory, 0); // comment
        put16(directory, 0); // disk
        put16(directory, 0); // internal attributes
        put32(directory, 0); // external attributes
        put32(directory, offset);
        directory += name;
    }
    const auto start = static_cast<std::uint32_t>(out.size());
    out += directory;
    put32(out, kEndOfDirectory);
    put16(out, 0);
    put16(out, 0);
    put16(out, static_cast<std::uint32_t>(files.size()));
    put16(out, static_cast<std::uint32_t>(files.size()));
    put32(out, static_cast<std::uint32_t>(directory.size()));
    put32(out, start);
    put16(out, 0);
    return out;
}

template <typename Read>
static bool visit_zip(std::size_t archive_size, const Read &read, const ZipVisitor &each,
                      std::string *error, std::string_view member, std::size_t limit)
{
    // Only the tail, central directory and selected entry need to be read.
    std::string tail_buffer, directory_buffer, header_buffer, payload_buffer;
    const auto tail_size = std::min<std::size_t>(archive_size, 65557);
    const auto tail = read(archive_size - tail_size, tail_size, tail_buffer);
    if (tail.size() < 22)
        return fail(error, "not a ZIP archive");
    std::size_t end = std::string_view::npos;
    for (std::size_t at = tail.size() - 22;; --at)
    {
        if (u32(tail, at) == kEndOfDirectory && at + 22 + u16(tail, at + 20) == tail.size())
        {
            end = at;
            break;
        }
        if (at == 0)
            break;
    }
    if (end == std::string_view::npos)
        return fail(error, "not a ZIP archive");
    const std::uint32_t count = u16(tail, end + 10);
    const std::size_t directory_size = u32(tail, end + 12);
    const std::size_t directory_offset = u32(tail, end + 16);
    if (count == 0xffff || directory_offset == 0xffffffff)
        return fail(error, "ZIP64 archives are not read");
    if ((!member.empty() && directory_size > (16u << 20)) ||
        directory_offset > archive_size - tail_size + end ||
        directory_size > archive_size - tail_size + end - directory_offset)
        return fail(error, "a broken central directory");
    const auto directory = read(directory_offset, directory_size, directory_buffer);
    if (directory.size() != directory_size)
        return fail(error, "a broken central directory");
    std::size_t at = 0;
    // Inflated entries go to a mapping of their own: the largest is
    // tens of MB, too much for the app's fixed heap (core/mapped_file.hpp).
    MappedBuffer out;
    for (std::uint32_t i = 0; i < count; ++i)
    {
        if (at + 46 > directory.size() || u32(directory, at) != kDirectoryEntry)
            return fail(error, "a broken central directory");
        const std::uint32_t flags = u16(directory, at + 8);
        const std::uint32_t method = u16(directory, at + 10);
        const std::uint32_t packed = u32(directory, at + 20);
        const std::uint32_t size = u32(directory, at + 24);
        const std::uint32_t name_length = u16(directory, at + 28);
        const std::uint32_t extra_length = u16(directory, at + 30);
        const std::uint32_t comment_length = u16(directory, at + 32);
        const std::size_t local = u32(directory, at + 42);
        if (at + 46 + name_length + extra_length + comment_length > directory.size())
            return fail(error, "a broken central directory");
        const std::string name(directory.substr(at + 46, name_length));
        at += 46 + name_length + extra_length + comment_length;
        if (!name.empty() && name.back() == '/')
            continue; // a folder
        if (!member.empty() && name != member)
            continue;
        if ((flags & 1u) != 0)
            return fail(error, name + " is encrypted");
        if (size > limit || packed > (member.empty() ? kMaxEntry : limit + 4096))
            return fail(error, name + " is too big");
        const auto header = read(local, 30, header_buffer);
        if (header.size() != 30 || u32(header, 0) != kLocalHeader)
            return fail(error, name + ": a broken local header");
        const std::size_t data = local + 30 + u16(header, 26) + u16(header, 28);
        const auto stored = read(data, packed, payload_buffer);
        if (data > archive_size || stored.size() != packed)
            return fail(error, name + " is cut short");
        if (method == 0)
        {
            if (packed != size)
                return fail(error, name + ": sizes disagree");
            if (!each(name, stored))
                return false;
            continue;
        }
        if (method != 8)
            return fail(error, name + ": compression method " + std::to_string(method));
        if (!out.reserve(size))
            return fail(error, name + ": no memory to inflate it");
        const int written =
            stbi_zlib_decode_noheader_buffer(out.data(), static_cast<int>(size == 0 ? 1 : size),
                                             stored.data(), static_cast<int>(packed));
        if (written < 0 || static_cast<std::uint32_t>(written) != size)
            return fail(error, name + " does not inflate");
        if (!each(name, std::string_view(out.data(), size)))
            return false;
    }
    return true;
}

bool unzip(std::string_view archive, const ZipVisitor &each, std::string *error)
{
    return visit_zip(archive.size(),
                     [&](std::size_t offset, std::size_t size, std::string &)
                     {
                         return offset > archive.size() ? std::string_view{}
                                                        : archive.substr(offset, size);
                     },
                     each, error, {}, kMaxEntry);
}

bool read_zip_member(const std::string &path, std::string_view member, std::size_t limit,
                     std::string *out)
{
    std::unique_ptr<std::FILE, decltype(&std::fclose)> file(std::fopen(path.c_str(), "rb"),
                                                          std::fclose);
    if (!file || ::fseeko(file.get(), 0, SEEK_END) != 0)
        return false;
    const auto bytes = ::ftello(file.get());
    if (bytes < 0)
        return false;
    const auto archive_size = static_cast<std::size_t>(bytes);
    const auto read = [&](std::size_t offset, std::size_t count, std::string &buffer)
        -> std::string_view
    {
        if (offset > archive_size || count > archive_size - offset ||
            ::fseeko(file.get(), static_cast<off_t>(offset), SEEK_SET) != 0)
            return {};
        buffer.resize(count);
        if (std::fread(buffer.data(), 1, count, file.get()) != count)
            return {};
        return buffer;
    };
    bool found = false;
    visit_zip(archive_size, read,
              [&](const std::string &, std::string_view contents)
              {
                  out->assign(contents);
                  found = true;
                  return false;
              },
              nullptr, member, limit);
    return found;
}

} // namespace hui

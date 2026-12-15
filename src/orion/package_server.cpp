// ORION Media Center - Serves one package to the console's installer, streamed from its drive.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "orion/package_server.hpp"

#include "library/json.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace hui::orion
{

PackageOpener local_package(const std::string &path, std::uint64_t *size)
{
    struct File
    {
        int fd;
        ~File()
        {
            if (fd >= 0)
                ::close(fd);
        }
    };
    struct Source final : PackageSource
    {
        std::shared_ptr<File> file;
        long long read(std::uint64_t offset, void *buffer, std::size_t count) override
        {
            ssize_t bytes;
            do
            {
                bytes = ::pread(file->fd, buffer, count, static_cast<off_t>(offset));
            } while (bytes < 0 && errno == EINTR);
            return bytes;
        }
    };
    auto file =
        std::shared_ptr<File>(new File{::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK)});
    struct stat info = {};
    if (file->fd < 0 || ::fstat(file->fd, &info) != 0 || !S_ISREG(info.st_mode) ||
        info.st_size <= 0)
        return {};
    *size = static_cast<std::uint64_t>(info.st_size);
    return [file](std::string *)
    {
        auto source = std::make_unique<Source>();
        source->file = file;
        return source;
    };
}

namespace
{

long long now_ms()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

bool send_all(int fd, const char *data, std::size_t size)
{
    while (size > 0)
    {
        const ssize_t put = ::send(fd, data, size, MSG_NOSIGNAL);
        if (put < 0 && errno == EINTR)
            continue;
        if (put <= 0)
            return false;
        data += put;
        size -= static_cast<std::size_t>(put);
    }
    return true;
}

// One request's head, or empty when the connection ends or stays quiet.
std::string read_head(int fd, std::string *buffer, const std::atomic<bool> &stopping)
{
    for (;;)
    {
        const std::size_t end = buffer->find("\r\n\r\n");
        if (end != std::string::npos)
        {
            std::string head = buffer->substr(0, end);
            buffer->erase(0, end + 4);
            return head;
        }
        if (buffer->size() > 16 * 1024 || stopping.load())
            return {};
        // The installer keeps a connection open between ranges a while; it
        // is looked at twice a second, so stopping never waits on it.
        int quiet = 0;
        pollfd wait = {fd, POLLIN, 0};
        while (::poll(&wait, 1, 500) == 0)
        {
            if (stopping.load() || ++quiet > 120)
                return {};
        }
        if ((wait.revents & POLLIN) == 0)
            return {};
        char chunk[4096];
        const ssize_t got = ::recv(fd, chunk, sizeof(chunk), 0);
        if (got <= 0)
            return {};
        buffer->append(chunk, static_cast<std::size_t>(got));
    }
}

std::string header_value(const std::string &head, const char *name)
{
    std::string lower = head;
    for (char &c : lower)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const std::string key = std::string("\r\n") + name + ":";
    const std::size_t at = lower.find(key);
    if (at == std::string::npos)
        return {};
    std::size_t start = at + key.size();
    while (start < head.size() && head[start] == ' ')
        ++start;
    const std::size_t end = head.find("\r\n", start);
    return head.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

// A date as HTTP writes it: "Wed, 01 Jan 2025 00:00:00 GMT".
std::string http_date(std::time_t when)
{
    std::tm parts = {};
    gmtime_r(&when, &parts);
    char text[64];
    const std::size_t size = std::strftime(text, sizeof(text), "%a, %d %b %Y %H:%M:%S GMT", &parts);
    return std::string(text, size);
}

// Sony's installer is answered as ps5upload's server answers it: a Date, and a
// Last-Modified that never changes (a package that seems to change between
// ranges is read again from the start).
constexpr std::time_t kFixedModified = 1735689600; // 2025-01-01

} // namespace

std::string submit_etahen_package(const std::string &url, const std::string &name,
                                  const std::string &content_id)
{
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return "Could not open the etaHEN installer connection.";

    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_port = htons(9090);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const auto submit = [&]() -> std::string
    {
        if (::connect(fd, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) != 0)
            return "etaHEN's Direct PKG Installer is unavailable on port 9090.";
        std::string fields = "{\"url\":" + json::quote(url);
        if (!content_id.empty())
            fields += ",\"content_id\":" + json::quote(content_id);
        const auto named = fields + ",\"content_name\":" + json::quote(name) + "}";
        // The original service reads its request in one 1024-byte buffer.
        const std::string request = named.size() < 1024 ? named : fields + "}";
        if (!send_all(fd, request.data(), request.size()))
            return "Could not send the package to etaHEN.";

        std::string response;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        while (response.size() < 4096)
        {
            const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                                       deadline - std::chrono::steady_clock::now())
                                       .count();
            pollfd readable{fd, POLLIN, 0};
            if (remaining <= 0 || ::poll(&readable, 1, static_cast<int>(remaining)) <= 0)
                return "etaHEN did not answer.";
            char buffer[256];
            const auto size = ::recv(fd, buffer, sizeof(buffer), 0);
            if (size <= 0)
                break;
            response.append(buffer, static_cast<std::size_t>(size));
            json::Value result;
            if (json::parse(response, &result) && result.is_object())
            {
                if (result["res"].string_or("") == "0" || result["res"].number_or(-1) == 0)
                    return {};
                const auto code = result["res"].string_or("");
                return code.empty() || code.size() > 20 ||
                               code.find_first_not_of("0123456789-") != std::string::npos
                           ? "etaHEN refused the package."
                           : "etaHEN refused the package (code " + code + ").";
            }
        }
        return "etaHEN returned an invalid installer response.";
    };

    auto result = submit();
    ::close(fd);
    return result;
}

std::string request_path(const std::string &line)
{
    const std::size_t space = line.find(' ');
    if (space == std::string::npos)
        return {};
    const std::size_t end = line.find(' ', space + 1);
    std::string target =
        line.substr(space + 1, end == std::string::npos ? std::string::npos : end - space - 1);
    const std::size_t scheme = target.find("://");
    if (scheme != std::string::npos)
    {
        const std::size_t path = target.find('/', scheme + 3);
        target = path == std::string::npos ? std::string("/") : target.substr(path);
    }
    const std::size_t query = target.find_first_of("?#");
    if (query != std::string::npos)
        target.erase(query);
    return target;
}

std::vector<std::string> PackageServer::requests() const
{
    const std::lock_guard<std::mutex> lock(requests_mutex_);
    return requests_;
}

void PackageServer::note_request(const std::string &line, const std::string &answer)
{
    const std::lock_guard<std::mutex> lock(requests_mutex_);
    if (requests_.size() < 24)
        requests_.push_back(line.substr(0, 200) + " -> " + answer);
}

bool parse_range(const std::string &header, std::uint64_t size, std::uint64_t *first,
                 std::uint64_t *last)
{
    if (size == 0 || header.rfind("bytes=", 0) != 0 || header.find(',') != std::string::npos)
        return false;
    const std::string spec = header.substr(6);
    const std::size_t dash = spec.find('-');
    if (dash == std::string::npos)
        return false;
    const std::string from = spec.substr(0, dash);
    const std::string to = spec.substr(dash + 1);
    const auto number = [](const std::string &text, std::uint64_t *value)
    {
        if (text.empty() || text.size() > 19)
            return false;
        std::uint64_t n = 0;
        for (const char c : text)
        {
            if (c < '0' || c > '9')
                return false;
            n = n * 10 + static_cast<std::uint64_t>(c - '0');
        }
        *value = n;
        return true;
    };
    std::uint64_t a = 0;
    std::uint64_t b = 0;
    if (from.empty())
    {
        // The last bytes.
        if (!number(to, &b) || b == 0)
            return false;
        *first = b >= size ? 0 : size - b;
        *last = size - 1;
        return true;
    }
    if (!number(from, &a) || a >= size)
        return false;
    *first = a;
    *last = to.empty() || !number(to, &b) || b >= size ? size - 1 : b;
    return *last >= *first;
}

PackageServer::~PackageServer()
{
    stop();
}

bool PackageServer::start(std::string token, std::uint64_t size, PackageOpener open, int port)
{
    stop();
    const int listener = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listener < 0)
        return false;
    int on = 1;
    ::setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<std::uint16_t>(port));
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::bind(listener, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) != 0 ||
        ::listen(listener, 8) != 0)
    {
        ::close(listener);
        return false;
    }
    token_ = std::move(token);
    {
        const std::lock_guard<std::mutex> lock(requests_mutex_);
        requests_.clear();
    }
    size_ = size;
    port_ = port;
    open_ = std::move(open);
    sent_ = 0;
    last_ms_ = now_ms();
    stopping_ = false;
    running_ = true;
    listener_ = listener;
    listener_thread_ = std::thread([this, listener]() { listen_loop(listener); });
    return true;
}

void PackageServer::stop()
{
    if (!running_.load() && !listener_thread_.joinable())
        return;
    stopping_ = true;
    if (listener_thread_.joinable())
        listener_thread_.join();
    std::vector<std::thread> clients;
    {
        const std::lock_guard<std::mutex> lock(clients_mutex_);
        clients.swap(clients_);
    }
    for (std::thread &client : clients)
    {
        if (client.joinable())
            client.join();
    }
    if (listener_ >= 0)
        ::close(listener_);
    listener_ = -1;
    running_ = false;
}

std::string PackageServer::url() const
{
    return "http://127.0.0.1:" + std::to_string(port_) + "/" + token_ + "/package.pkg";
}

int PackageServer::quiet_seconds() const
{
    return static_cast<int>((now_ms() - last_ms_.load()) / 1000);
}

void PackageServer::listen_loop(int listener)
{
    while (!stopping_.load())
    {
        pollfd wait = {listener, POLLIN, 0};
        if (::poll(&wait, 1, 250) <= 0)
            continue;
        const int client = ::accept(listener, nullptr, nullptr);
        if (client < 0)
            continue;
        const std::lock_guard<std::mutex> lock(clients_mutex_);
        clients_.emplace_back([this, client]() { serve(client); });
    }
}

void PackageServer::serve(int client)
{
    ++connections_;
    std::string error;
    std::unique_ptr<PackageSource> source;
    std::string buffer;
    std::vector<char> chunk(1u << 20);
    for (;;)
    {
        const std::string head = read_head(client, &buffer, stopping_);
        if (head.empty())
            break;
        const std::size_t line_end = head.find("\r\n");
        const std::string line = head.substr(0, line_end);
        const bool get = line.rfind("GET ", 0) == 0;
        const bool only_head = line.rfind("HEAD ", 0) == 0;
        std::string closing = header_value(head, "connection");
        for (char &c : closing)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const bool keep = closing.find("close") == std::string::npos;
        if ((!get && !only_head) || request_path(line) != "/" + token_ + "/package.pkg")
        {
            note_request(line, "404");
            const std::string answer = std::string("HTTP/1.1 404 Not Found\r\nContent-Length: "
                                                   "0\r\nConnection: ") +
                                       (keep ? "keep-alive" : "close") + "\r\n\r\n";
            if (!send_all(client, answer.data(), answer.size()) || !keep)
                break;
            continue;
        }
        std::uint64_t first = 0;
        std::uint64_t last = size_ == 0 ? 0 : size_ - 1;
        const std::string range = header_value(head, "range");
        const bool ranged = !range.empty() && parse_range(range, size_, &first, &last);
        if (!range.empty() && !ranged)
        {
            note_request(line, "416 (" + range + ")");
            const std::string answer =
                "HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */" +
                std::to_string(size_) + "\r\nAccept-Ranges: bytes\r\nContent-Length: 0\r\n\r\n";
            if (!send_all(client, answer.data(), answer.size()))
                break;
            continue;
        }
        note_request(line, ranged ? "206 " + std::to_string(first) + "-" + std::to_string(last)
                                  : std::string("200"));
        const std::uint64_t length = size_ == 0 ? 0 : last - first + 1;
        std::string answer =
            std::string(ranged ? "HTTP/1.1 206 Partial Content\r\n" : "HTTP/1.1 200 OK\r\n") +
            "Date: " + http_date(std::time(nullptr)) +
            "\r\nLast-Modified: " + http_date(kFixedModified) +
            "\r\nContent-Type: application/octet-stream\r\nAccept-Ranges: bytes\r\n"
            "Content-Length: " +
            std::to_string(length) + "\r\n";
        if (ranged)
            answer += "Content-Range: bytes " + std::to_string(first) + "-" + std::to_string(last) +
                      "/" + std::to_string(size_) + "\r\n";
        answer += std::string("Connection: ") + (keep ? "keep-alive" : "close") + "\r\n\r\n";
        if (!send_all(client, answer.data(), answer.size()))
            break;
        if (only_head || length == 0)
        {
            if (!keep)
                break;
            continue;
        }
        if (!source)
        {
            source = open_(&error);
            if (!source)
                break; // the length is promised: all that can be done is to close
        }
        std::uint64_t at = first;
        bool ok = true;
        while (at <= last && !stopping_.load())
        {
            const std::size_t want =
                static_cast<std::size_t>(std::min<std::uint64_t>(chunk.size(), last - at + 1));
            const long long got = source->read(at, chunk.data(), want);
            if (got <= 0 || !send_all(client, chunk.data(), static_cast<std::size_t>(got)))
            {
                ok = false;
                break;
            }
            at += static_cast<std::uint64_t>(got);
            sent_ += static_cast<std::uint64_t>(got);
            last_ms_ = now_ms();
        }
        if (!ok || stopping_.load() || !keep)
            break;
    }
    ::close(client);
    --connections_;
}

} // namespace hui::orion

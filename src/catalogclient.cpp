// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalogclient.h"

#include "base/event_loop.h"
#include "base/paths.h"

#include <cctype>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <optional>

namespace AppStore {

// Parses one curl default-progress frame such as
// " 45.6%  123K  45.6K/s  00:05" or "45.6% 123K/270K 45.6K/s 00:05" into the
// structured sample. Returns nullopt when the line is not a progress frame.
std::optional<CatalogClient::ProgressInfo> CatalogClient::parseProgressFrame(const std::string& line)
{
    const size_t percent = line.find('%');
    if (percent == std::string::npos) return std::nullopt;
    // The number before the '%': the fraction.
    size_t start = percent;
    while (start > 0 && (std::isdigit(static_cast<unsigned char>(line[start - 1])) || line[start - 1] == '.'))
        --start;
    if (start >= percent) return std::nullopt;
    CatalogClient::ProgressInfo info;
    info.fraction = std::atof(line.substr(start, percent - start).c_str()) / 100.0;
    if (info.fraction < 0.0 || info.fraction > 1.0) return std::nullopt;

    // A size token like "123K", "45.6M", "1.2G" or plain "999"; the "X/Y"
    // pair is two of them separated by a slash.
    const auto parseSize = [](const std::string& token) -> std::uint64_t {
        if (token.empty()) return 0;
        double value = std::atof(token.c_str());
        if (value <= 0) return 0;
        const char suffix = token.back();
        if (suffix == 'K' || suffix == 'k') value *= 1024.0;
        else if (suffix == 'M' || suffix == 'm') value *= 1024.0 * 1024.0;
        else if (suffix == 'G' || suffix == 'g') value *= 1024.0 * 1024.0 * 1024.0;
        return static_cast<std::uint64_t>(value);
    };
    const auto nextToken = [&line](size_t from, size_t* endOut = nullptr) {
        while (from < line.size() && std::isspace(static_cast<unsigned char>(line[from]))) ++from;
        size_t end = from;
        while (end < line.size() && !std::isspace(static_cast<unsigned char>(line[end]))) ++end;
        if (endOut) *endOut = end;
        return line.substr(from, end - from);
    };
    size_t at = percent + 1;
    const std::string sizeToken = nextToken(at, &at);
    if (!sizeToken.empty()) {
        const size_t slash = sizeToken.find('/');
        if (slash != std::string::npos) {
            info.downloaded = parseSize(sizeToken.substr(0, slash));
            info.total = parseSize(sizeToken.substr(slash + 1));
        } else {
            info.downloaded = parseSize(sizeToken);
        }
    }
    // The rate token ends in "/s".
    const std::string rateToken = nextToken(at);
    if (rateToken.size() > 2 && rateToken.ends_with("/s"))
        info.bytesPerSecond = parseSize(rateToken.substr(0, rateToken.size() - 2));
    return info;
}

CatalogClient::CatalogClient(Lingmo::base::EventLoop& loop)
    : m_loop(loop)
    , m_cacheDirectory(std::filesystem::path(Lingmo::base::paths::cacheHome()) / "lingmo-appstore")
{
}

CatalogClient::~CatalogClient() { m_alive.reset(); }

void CatalogClient::get(std::string url, Completion completion)
{
    const int id = m_nextId++;
    start(id, std::move(url), std::nullopt, std::move(completion), {});
}

int CatalogClient::download(std::string url, std::filesystem::path destination, Completion completion,
                            Progress progress)
{
    const int id = m_nextId++;
    start(id, std::move(url), std::move(destination), std::move(completion), std::move(progress));
    return id;
}

void CatalogClient::cancelDownload(int id)
{
    const auto found = m_processes.find(id);
    if (found == m_processes.end())
        return;
    found->second->terminate();
}

void CatalogClient::pauseDownload(int id)
{
    const auto found = m_processes.find(id);
    if (found == m_processes.end())
        return;
    found->second->sendSignal(SIGSTOP);
}

void CatalogClient::resumeDownload(int id)
{
    const auto found = m_processes.find(id);
    if (found == m_processes.end())
        return;
    found->second->sendSignal(SIGCONT);
}

void CatalogClient::start(int id, std::string url, std::optional<std::filesystem::path> destination,
                          Completion completion, Progress progress)
{
    auto process = std::make_unique<Lingmo::base::Process>(&m_loop);
    auto* child = process.get();
    auto done = std::make_shared<Completion>(std::move(completion));
    m_processes.emplace(id, std::move(process));

    std::vector<std::string> args = {"--fail", "--location", "--retry", "3", "--retry-all-errors",
                                     "--connect-timeout", "10",
                                     "--user-agent", "Mozilla/5.0 lingmo-appstore (Linux; LingmoOS)",
                                     "--header", "Accept: */*"};
    // A download reports its percentage on stderr, parsed into `progress`.
    // Plain requests stay silent so their body is the whole output.
    if (destination) {
        // Packages reach hundreds of megabytes; a fixed wall-clock cap cut
        // every large install short at 45 seconds. Abandon a transfer only
        // when it truly stalls (under 1 KiB/s for 30 seconds) instead. The
        // default progress meter carries the byte counts and rate the bubble
        // shows, unlike the bar-only "--progress-bar".
        args.insert(args.end(), {"--speed-time", "30", "--speed-limit", "1024", "--progress-meter"});
    } else {
        args.insert(args.end(), {"--max-time", "45", "--silent", "--show-error"});
    }
    if (destination) {
        std::error_code error;
        std::filesystem::create_directories(destination->parent_path(), error);
        args.push_back("--output");
        args.push_back(destination->string());
    }
    args.push_back(std::move(url));

    // Shared with the completion: curl's last frame usually stops short of
    // 100%, and a fast download may never print a percentage at all.
    std::shared_ptr<Progress> report;
    if (destination && progress) {
        report = std::make_shared<Progress>(std::move(progress));
        auto pending = std::make_shared<std::string>();
        // The default meter prints "45.6% 123K/270K 45.6K/s 00:05" frames,
        // each on its own \r line; a chunk can split one, so accumulate a
        // bounded tail and parse only complete lines. A retry legitimately
        // restarts at a lower value, so no monotonic filter here.
        child->onStandardError = [report, pending](std::string_view chunk) mutable {
            pending->append(chunk);
            size_t lineStart = 0;
            while (true) {
                const size_t nl = pending->find('\n', lineStart);
                const bool hasLine = nl != std::string::npos;
                const size_t lineEnd = hasLine ? nl : pending->size();
                const size_t cr = pending->rfind('\r', lineEnd);
                const size_t frame = cr == std::string::npos || cr < lineStart ? lineStart : cr + 1;
                const std::string line = pending->substr(frame, lineEnd - frame);
                if (const auto info = parseProgressFrame(line)) (*report)(*info);
                if (!hasLine) break;
                lineStart = nl + 1;
            }
            if (lineStart > 0) pending->erase(0, lineStart);
            if (pending->size() > 256) pending->erase(0, pending->size() - 256);
        };
    }

    child->onFinished = [this, id, child, destination, done, report](int code, bool crashed) {
        const bool success = code == 0 && !crashed;
        std::string body = child->standardOutput();
        std::string error = child->standardError();
        if (destination && !error.empty()) {
            // Drop curl's "\r####  45.6%" frames; the failure log should hold
            // the diagnostic, not the progress bar.
            if (const size_t cr = error.rfind('\r'); cr != std::string::npos)
                error.erase(0, cr + 1);
        }
        const std::weak_ptr<int> alive = m_alive;
        Lingmo::base::EventLoop* loop = &m_loop;
        if (destination && success) {
            body = destination->string();
            // Close the bar at 100% before the completion hands over to the
            // installer, even when curl printed no final frame.
            if (report) {
                ProgressInfo done;
                done.fraction = 1.0;
                done.downloaded = done.total;
                (*report)(done);
            }
        } else if (destination) {
            std::error_code ignored;
            std::filesystem::remove(*destination, ignored);
        }
        (*done)(success, std::move(body), std::move(error));
        loop->post([this, id, alive] { if (!alive.expired()) m_processes.erase(id); });
    };
    if (!child->start("curl", args)) {
        (*done)(false, {}, "Could not start curl");
        m_processes.erase(id);
    }
}

} // namespace AppStore

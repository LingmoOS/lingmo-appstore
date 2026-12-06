// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalogclient.h"

#include "base/event_loop.h"
#include "base/paths.h"

#include <cctype>
#include <csignal>
#include <cstdlib>
#include <filesystem>

namespace AppStore {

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

    std::vector<std::string> args = {"--fail", "--location", "--http1.1", "--tlsv1.2", "--tls-max", "1.2",
                                     "--retry", "3", "--retry-all-errors", "--connect-timeout", "10",
                                     "--user-agent", "Mozilla/5.0 lingmo-appstore (Linux; LingmoOS)",
                                     "--header", "Accept: */*"};
    // A download reports its percentage on stderr, parsed into `progress`.
    // Plain requests stay silent so their body is the whole output.
    if (destination) {
        // Packages reach hundreds of megabytes; a fixed wall-clock cap cut
        // every large install short at 45 seconds. Abandon a transfer only
        // when it truly stalls (under 1 KiB/s for 30 seconds) instead.
        args.insert(args.end(), {"--speed-time", "30", "--speed-limit", "1024", "--progress-bar"});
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
        // curl writes "\r####  45.6%" frames; a chunk can split the digits
        // from the '%', so accumulate a bounded tail and parse only complete
        // samples. A retry legitimately restarts at a lower value, so no
        // monotonic filter here.
        child->onStandardError = [report, pending](std::string_view chunk) mutable {
            pending->append(chunk);
            size_t end;
            while ((end = pending->find('%')) != std::string::npos) {
                size_t start = end;
                while (start > 0 && (std::isdigit(static_cast<unsigned char>((*pending)[start - 1])) ||
                                     (*pending)[start - 1] == '.'))
                    --start;
                if (start < end) {
                    const double value = std::atof(pending->substr(start, end - start).c_str()) / 100.0;
                    if (value >= 0.0 && value <= 1.0) (*report)(value);
                }
                pending->erase(0, end + 1);
            }
            if (pending->size() > 64) pending->erase(0, pending->size() - 64);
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
            if (report) (*report)(1.0);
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

// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalogclient.h"

#include "base/event_loop.h"
#include "base/paths.h"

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
    start(std::move(url), std::nullopt, std::move(completion));
}

void CatalogClient::download(std::string url, std::filesystem::path destination, Completion completion)
{
    start(std::move(url), std::move(destination), std::move(completion));
}

void CatalogClient::start(std::string url, std::optional<std::filesystem::path> destination, Completion completion)
{
    const int id = m_nextId++;
    auto process = std::make_unique<Lingmo::base::Process>(&m_loop);
    auto* child = process.get();
    auto done = std::make_shared<Completion>(std::move(completion));
    m_processes.emplace(id, std::move(process));

    std::vector<std::string> args = {"--fail", "--location", "--silent", "--show-error", "--http1.1",
                                     "--tlsv1.2", "--tls-max", "1.2",
                                     "--retry", "3", "--retry-all-errors", "--connect-timeout", "10", "--max-time", "45",
                                     "--user-agent", "Mozilla/5.0 Spark-Store/4.8 (Linux; LingmoOS)",
                                     "--header", "Accept: */*"};
    if (destination) {
        std::error_code error;
        std::filesystem::create_directories(destination->parent_path(), error);
        args.push_back("--output");
        args.push_back(destination->string());
    }
    args.push_back(std::move(url));
    child->onFinished = [this, id, child, destination, done](int code, bool crashed) {
        const bool success = code == 0 && !crashed;
        std::string body = child->standardOutput();
        std::string error = child->standardError();
        const std::weak_ptr<int> alive = m_alive;
        Lingmo::base::EventLoop* loop = &m_loop;
        if (destination && success) body = destination->string();
        else if (destination) {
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

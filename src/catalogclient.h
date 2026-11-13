// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "base/process.h"

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <optional>

namespace Lingmo::base { class EventLoop; }

namespace AppStore {

class CatalogClient
{
public:
    using Completion = std::function<void(bool, std::string, std::string)>;

    explicit CatalogClient(Lingmo::base::EventLoop& loop);
    ~CatalogClient();

    void get(std::string url, Completion completion);
    void download(std::string url, std::filesystem::path destination, Completion completion);
    const std::filesystem::path& cacheDirectory() const { return m_cacheDirectory; }

private:
    void start(std::string url, std::optional<std::filesystem::path> destination, Completion completion);

    Lingmo::base::EventLoop& m_loop;
    std::filesystem::path m_cacheDirectory;
    int m_nextId = 1;
    std::shared_ptr<int> m_alive = std::make_shared<int>(0);
    std::map<int, std::unique_ptr<Lingmo::base::Process>> m_processes;
};

} // namespace AppStore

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
    // From 0 to 1 as a download advances; sent when the size is known.
    using Progress = std::function<void(double)>;

    explicit CatalogClient(Lingmo::base::EventLoop& loop);
    ~CatalogClient();

    void get(std::string url, Completion completion);
    int download(std::string url, std::filesystem::path destination, Completion completion, Progress progress = {});
    // Stop a download returned by download(): the curl process ends and its
    // completion reports failure.
    void cancelDownload(int id);
    // Suspend or resume a download's transfer without ending it.
    void pauseDownload(int id);
    void resumeDownload(int id);
    const std::filesystem::path& cacheDirectory() const { return m_cacheDirectory; }

private:
    void start(int id, std::string url, std::optional<std::filesystem::path> destination, Completion completion,
               Progress progress);

    Lingmo::base::EventLoop& m_loop;
    std::filesystem::path m_cacheDirectory;
    int m_nextId = 1;
    std::shared_ptr<int> m_alive = std::make_shared<int>(0);
    std::map<int, std::unique_ptr<Lingmo::base::Process>> m_processes;
};

} // namespace AppStore

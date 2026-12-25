// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "base/process.h"

#include <cstdint>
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
    // One download sample: how much of the file is here, its total size (0
    // while curl has not reported it yet) and the transfer rate. Sent as curl
    // prints progress; the final sample carries the whole size.
    struct ProgressInfo
    {
        double fraction = 0;       // 0..1
        std::uint64_t downloaded = 0;  // bytes so far
        std::uint64_t total = 0;       // bytes total, 0 when unknown
        double bytesPerSecond = 0;     // transfer rate, 0 when unknown
    };
    using Progress = std::function<void(const ProgressInfo&)>;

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

    // Parses one curl default-progress frame into its fraction, byte counts
    // and rate. Exposed for the unit test; the download path uses it directly.
    static std::optional<ProgressInfo> parseProgressFrame(const std::string& line);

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

// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "base/json.h"

#include <string>
#include <vector>

namespace AppStore {

struct App
{
    std::string name;
    std::string package;
    std::string category;
    std::string description;
    std::string iconUrl;
    std::string version;
    std::string author;
    std::string contributor;
    std::string website;
    std::string filename;
    std::string size;
    std::string updated;
    std::string tags;
    std::string details;
    std::vector<std::string> screenshots;
};

struct Category
{
    const char* key;
    const char* title;
    const char* icon;
};

const std::vector<Category>& categories();
std::string architectureDirectory();
std::string defaultServerUrl();
std::vector<App> parseCatalog(const Lingmo::base::json::Value& root, const std::string& category);
App parseAppInfo(const Lingmo::base::json::Value& root, App app);
std::string catalogUrl(const std::string& server, const std::string& category);
std::string searchCatalogUrl(const std::string& query);
std::string appInfoUrl(const std::string& server, const App& app);
std::string appIconUrl(const std::string& server, const App& app);
std::string appScreenshotUrl(const std::string& server, const App& app, size_t index);
std::string appPackageUrl(const std::string& server, const App& app);
std::string urlEncodePath(const std::string& value);

} // namespace AppStore

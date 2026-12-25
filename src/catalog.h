// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "base/json.h"

#include <string>
#include <vector>

namespace AppStore {

// Where an application comes from. One application can be published by more
// than one of them, which is what the badges on its page say.
enum class Source {
    Store,     // the configured catalog URL, the distribution's own repository
    Flatpak,   // a Flatpak remote
    Official,  // the distribution's apt repository
    Debian,    // the Debian archive
};

struct App
{
    Source source = Source::Store;
    // Every repository the application is published by, its own first. Empty
    // for an application whose origin is unknown.
    std::vector<Source> sources;
    // False when the repositories only carry it for another architecture or a
    // newer release than this system.
    bool compatible = true;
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
    // The license and the supported languages, where a source publishes them.
    // Spark's app.json does not carry either; Flatpak and Debian AppStream do.
    std::string license;
    std::string languages;
    std::vector<std::string> screenshots;
};

struct Category
{
    const char* key;
    const char* title;
    const char* icon;
};

const std::vector<Category>& categories();
// The translated name of a category; the key itself when it is unknown.
std::string categoryTitle(const std::string& key);
// The name of a repository, as the interface shows it.
std::string sourceName(Source source);
// Debian version comparison: negative, zero or positive as `a` sorts before,
// equal to or after `b`. The epoch is handled and digit runs in the upstream
// part compare numerically, so "1.10" is newer than "1.9".
int compareVersions(const std::string& a, const std::string& b);
// The category key a desktop entry's categories name.
std::string categoryForDesktop(const std::vector<std::string>& categories);
std::string architectureDirectory();
std::string defaultServerUrl();
// The uninstaller for packages the store installed itself, overridable the
// same way as the catalog URL.
std::string storeHelperUninstaller();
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

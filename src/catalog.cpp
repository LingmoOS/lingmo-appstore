// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog.h"

#include <algorithm>
#include <cctype>
#include <set>

namespace AppStore {
using Lingmo::base::json::Value;

const std::vector<Category>& categories()
{
    static const std::vector<Category> values = {
        {"", "Featured", "starred"}, {"network", "Internet", "network-wireless"},
        {"chat", "Communication", "user-available"}, {"music", "Music", "audio-x-generic"},
        {"video", "Video", "video-x-generic"}, {"image_graphics", "Graphics", "applications-graphics"},
        {"games", "Games", "applications-games"}, {"office", "Office", "x-office-document"},
        {"reading", "Reading", "accessories-dictionary"}, {"development", "Development", "applications-development"},
        {"tools", "Utilities", "applications-utilities"}, {"themes", "Themes", "preferences-desktop-theme"},
        {"others", "Other", "applications-other"},
    };
    return values;
}

std::string architectureDirectory()
{
#if defined(__aarch64__)
    return "aarch64-store";
#elif defined(__loongarch__)
    return "loong64-store";
#elif defined(__riscv)
    return "riscv64-store";
#else
    return "store";
#endif
}

std::string defaultServerUrl() { return "https://cdn-d.spark-app.store/"; }

static std::string firstString(const Value& value, std::initializer_list<const char*> keys)
{
    for (const char* key : keys) {
        const auto candidate = value[key].toString();
        if (!candidate.empty()) return candidate;
    }
    return {};
}

static std::string cleanSlug(std::string slug, const std::string& category)
{
    while (!slug.empty() && slug.front() == '/') slug.erase(slug.begin());
    const std::string prefix = category.empty() ? std::string{} : category + "/";
    if (!prefix.empty() && slug.starts_with(prefix)) slug.erase(0, prefix.size());
    if (slug.ends_with("/app.json")) slug.resize(slug.size() - 9);
    return slug;
}

static std::string categoryForKey(const std::string& key)
{
    for (const Category& category : categories()) if (key == category.key && !key.empty()) return key;
    return {};
}

static void collect(const Value& value, std::string category, const std::string& inherited,
                    std::vector<App>& apps, std::set<std::string>& seen)
{
    if (value.isArray()) {
        for (const Value& child : value.toArray()) collect(child, category, {}, apps, seen);
        return;
    }
    if (!value.isObject()) {
        if (value.isString() && inherited.empty()) {
            App app;
            app.name = value.toString();
            app.package = cleanSlug(value.toString(), category);
            app.category = category;
            if (!app.package.empty() && seen.insert(app.category + "/" + app.package).second) apps.push_back(std::move(app));
        }
        return;
    }

    std::string name = firstString(value, {"Name", "name", "title", "appName", "display_name"});
    std::string package = firstString(value, {"Pkgname", "pkgname", "package", "packageName", "Package", "pkg", "id", "slug", "path", "spk", "url", "app_url", "detail_url"});
    if (package.empty()) package = inherited;
    package = cleanSlug(std::move(package), category);
    std::string appCategory = firstString(value, {"Category", "category", "type"});
    const size_t slash = package.rfind('/');
    if (slash != std::string::npos) {
        const std::string routeCategory = package.substr(0, slash);
        package.erase(0, slash + 1);
        const size_t parent = routeCategory.rfind('/');
        appCategory = routeCategory.substr(parent == std::string::npos ? 0 : parent + 1);
    }
    if (appCategory.empty()) appCategory = category;
    if (name.empty() && !package.empty() && value.toObject().size() == 1) {
        const auto& [key, child] = *value.toObject().begin();
        if ((child.isObject() || child.isArray()) && !categoryForKey(key).empty()) {
            collect(child, key, {}, apps, seen);
            return;
        }
    }
    if (name.empty()) {
        bool hasNestedValue = false;
        for (const auto& [key, child] : value.toObject()) {
            if (child.isObject() || child.isArray()) {
                hasNestedValue = true;
                collect(child, categoryForKey(key).empty() ? category : categoryForKey(key), key, apps, seen);
            }
        }
        if (hasNestedValue) return;
    }
    if (!package.empty()) {
        App app;
        app.name = name.empty() ? package : std::move(name);
        app.package = std::move(package);
        app.category = std::move(appCategory);
        app.description = firstString(value, {"Description", "description", "summary", "desc"});
        app.iconUrl = firstString(value, {"icons", "icon", "Icon", "icon_url"});
        if (seen.insert(app.category + "/" + app.package).second) apps.push_back(std::move(app));
        return;
    }

    for (const auto& [key, child] : value.toObject()) {
        const std::string childCategory = categoryForKey(key);
        if (child.isObject() || child.isArray()) collect(child, childCategory.empty() ? category : childCategory, key, apps, seen);
    }
}

std::vector<App> parseCatalog(const Value& root, const std::string& category)
{
    std::vector<App> apps;
    std::set<std::string> seen;
    collect(root, category, {}, apps, seen);
    return apps;
}

App parseAppInfo(const Value& root, App app)
{
    app.name = firstString(root, {"Name", "name", "title", "appName", "display_name"}).empty()
        ? (app.name.empty() ? app.package : app.name)
        : firstString(root, {"Name", "name", "title", "appName", "display_name"});
    app.package = firstString(root, {"Pkgname", "pkgname", "Package"}).empty() ? app.package : firstString(root, {"Pkgname", "pkgname", "Package"});
    app.description = firstString(root, {"Description", "description", "summary"}).empty() ? app.description : firstString(root, {"Description", "description", "summary"});
    app.iconUrl = firstString(root, {"icons", "icon", "Icon", "icon_url"});
    app.version = firstString(root, {"Version"});
    app.author = firstString(root, {"Author"});
    app.contributor = firstString(root, {"Contributor"});
    app.website = firstString(root, {"Website"});
    app.filename = firstString(root, {"Filename"});
    app.size = firstString(root, {"Size"});
    app.updated = firstString(root, {"Update"});
    app.tags = firstString(root, {"Tags"});
    app.details = firstString(root, {"More"});
    app.screenshots.clear();
    const Value imageUrls = Value::parse(firstString(root, {"img_urls", "screenshots"})).value_or(Value{});
    if (imageUrls.isArray()) {
        for (const Value& url : imageUrls.toArray()) {
            if (url.isString() && (url.toString().starts_with("https://") || url.toString().starts_with("http://")))
                app.screenshots.push_back(url.toString());
            if (app.screenshots.size() == 5) break;
        }
    }
    return app;
}

std::string urlEncodePath(const std::string& value)
{
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string encoded;
    for (unsigned char c : value) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~' || c == '/') encoded += char(c);
        else { encoded += '%'; encoded += hex[c >> 4]; encoded += hex[c & 15]; }
    }
    return encoded;
}

static std::string baseUrl(std::string server)
{
    if (server.empty()) server = defaultServerUrl();
    if (!server.ends_with('/')) server += '/';
    return server;
}

std::string catalogUrl(const std::string& server, const std::string& category)
{
    std::string url = baseUrl(server) + architectureDirectory() + "/";
    if (!category.empty()) url += urlEncodePath(category) + "/";
    return url + "applist.json";
}

std::string searchCatalogUrl(const std::string& query)
{
    std::string encoded;
    static constexpr char hex[] = "0123456789ABCDEF";
    for (unsigned char c : query) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') encoded += char(c);
        else { encoded += '%'; encoded += hex[c >> 4]; encoded += hex[c & 15]; }
    }
    return "https://search.deepinos.org.cn/appinfo/search?keyword=" + encoded;
}

std::string appInfoUrl(const std::string& server, const App& app)
{
    return baseUrl(server) + architectureDirectory() + "/" + urlEncodePath(app.category) + "/" + urlEncodePath(app.package) + "/app.json";
}

std::string appIconUrl(const std::string& server, const App& app)
{
    return baseUrl(server) + architectureDirectory() + "/" + urlEncodePath(app.category) + "/" + urlEncodePath(app.package) + "/icon.png";
}

std::string appScreenshotUrl(const std::string& server, const App& app, size_t index)
{
    return baseUrl(server) + architectureDirectory() + "/" + urlEncodePath(app.category) + "/" + urlEncodePath(app.package)
        + "/screen_" + std::to_string(index + 1) + ".png";
}

std::string appPackageUrl(const std::string& server, const App& app)
{
    return baseUrl(server) + architectureDirectory() + "/" + urlEncodePath(app.category) + "/" + urlEncodePath(app.package) + "/" + urlEncodePath(app.filename);
}

} // namespace AppStore

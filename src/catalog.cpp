// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog.h"

#include "base/i18n.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <set>
#include <string_view>

namespace AppStore {
using Lingmo::base::json::Value;

const std::vector<Category>& categories()
{
    static const std::vector<Category> values = {
        {"", Lingmo::I18n::trNoop("Featured"), "starred"},
        {"network", Lingmo::I18n::trNoop("Internet"), "network-wireless"},
        {"chat", Lingmo::I18n::trNoop("Communication"), "user-available"},
        {"music", Lingmo::I18n::trNoop("Music"), "audio-x-generic"},
        {"video", Lingmo::I18n::trNoop("Video"), "video-x-generic"},
        {"image_graphics", Lingmo::I18n::trNoop("Graphics"), "applications-graphics"},
        {"games", Lingmo::I18n::trNoop("Games"), "applications-games"},
        {"office", Lingmo::I18n::trNoop("Office"), "x-office-document"},
        {"reading", Lingmo::I18n::trNoop("Reading"), "accessories-dictionary"},
        {"development", Lingmo::I18n::trNoop("Development"), "applications-development"},
        {"tools", Lingmo::I18n::trNoop("Utilities"), "applications-utilities"},
        {"themes", Lingmo::I18n::trNoop("Themes"), "preferences-desktop-theme"},
        {"others", Lingmo::I18n::trNoop("Other"), "applications-other"},
    };
    return values;
}

std::string categoryTitle(const std::string& key)
{
    for (const Category& category : categories())
        if (key == category.key) return Lingmo::I18n::tr(category.title);
    return key;
}

std::string sourceName(Source source)
{
    switch (source) {
    case Source::Store: return Lingmo::I18n::tr("Official");
    case Source::Flatpak: return "Flathub";
    case Source::Official: return Lingmo::I18n::tr("Official");
    case Source::Debian: return "Debian";
    }
    return {};
}

int compareVersions(const std::string& a, const std::string& b)
{
    const auto epoch = [](const std::string& v) -> long {
        const size_t colon = v.find(':');
        if (colon == std::string::npos) return 0;
        try {
            return std::stol(v.substr(0, colon));
        } catch (...) {
            return 0;
        }
    };
    const long ea = epoch(a);
    const long eb = epoch(b);
    if (ea != eb) return ea < eb ? -1 : 1;

    // The upstream part is everything before the last '-'.
    const auto upstream = [](const std::string& v) -> std::string_view {
        const size_t colon = v.find(':');
        const size_t start = colon == std::string::npos ? 0 : colon + 1;
        const size_t dash = v.rfind('-');
        const size_t end = dash == std::string::npos || dash < start ? v.size() : dash;
        return std::string_view(v).substr(start, end - start);
    };
    const std::string_view ua = upstream(a);
    const std::string_view ub = upstream(b);

    // Compare the upstream parts: digits numerically, the rest bytewise.
    size_t i = 0, j = 0;
    while (i < ua.size() && j < ub.size()) {
        const bool da = std::isdigit(static_cast<unsigned char>(ua[i]));
        const bool db = std::isdigit(static_cast<unsigned char>(ub[j]));
        if (da && db) {
            size_t si = i, sj = j;
            while (i < ua.size() && std::isdigit(static_cast<unsigned char>(ua[i]))) ++i;
            while (j < ub.size() && std::isdigit(static_cast<unsigned char>(ub[j]))) ++j;
            // Skip leading zeroes.
            while (si + 1 < i && ua[si] == '0') ++si;
            while (sj + 1 < j && ub[sj] == '0') ++sj;
            const size_t li = i - si, lj = j - sj;
            if (li != lj) return li < lj ? -1 : 1;
            for (size_t k = 0; k < li; ++k) {
                if (ua[si + k] != ub[sj + k]) return ua[si + k] < ub[sj + k] ? -1 : 1;
            }
        } else if (da != db) {
            return da ? 1 : -1;   // a digit sorts after a letter.
        } else {
            if (ua[i] != ub[j]) return ua[i] < ub[j] ? -1 : 1;
            ++i;
            ++j;
        }
    }
    if (i < ua.size()) return 1;
    if (j < ub.size()) return -1;
    return 0;
}

std::string categoryForDesktop(const std::vector<std::string>& categories)
{
    for (const std::string& category : categories) {
        if (category == "Graphics") return "image_graphics";
        if (category == "Video") return "video";
        if (category == "AudioVideo" || category == "Audio") return "music";
        if (category == "Game") return "games";
        if (category == "Office") return "office";
        if (category == "Network") return "network";
        if (category == "Development") return "development";
        if (category == "Education" || category == "Science") return "reading";
        if (category == "Utility" || category == "System") return "tools";
        if (category == "Settings" || category == "Themes") return "themes";
    }
    return {};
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

std::string defaultServerUrl()
{
    // The catalog the store serves. The build-time default is overridden by the
    // environment, so a downstream can point the store at its own server
    // without rebuilding.
    if (const char* configured = std::getenv("LINGMO_APPSTORE_CATALOG_URL"); configured && *configured)
        return configured;
#if defined(LINGMO_APPSTORE_CATALOG_URL)
    return LINGMO_APPSTORE_CATALOG_URL;
#else
    return "https://cdn-d.spark-app.store/";
#endif
}

std::string storeHelperUninstaller()
{
    if (const char* configured = std::getenv("LINGMO_APPSTORE_STORE_HELPER"); configured && *configured)
        return configured;
#if defined(LINGMO_APPSTORE_STORE_HELPER)
    return LINGMO_APPSTORE_STORE_HELPER;
#else
    return "/opt/durapps/spark-store/bin/store-helper/uninstaller";
#endif
}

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

// The catalog publishes a one-line summary rarely; most entries carry their
// text in More, which holds markup and several paragraphs. A card needs the
// opening sentence only.
static std::string summaryText(std::string text)
{
    std::string cleaned;
    bool inTag = false;
    for (char c : text) {
        if (c == '<') { inTag = true; continue; }
        if (c == '>') { inTag = false; continue; }
        if (!inTag) cleaned += c;
    }
    if (const size_t newline = cleaned.find('\n'); newline != std::string::npos) cleaned.resize(newline);
    const size_t first = cleaned.find_first_not_of(" \t\r");
    const size_t last = cleaned.find_last_not_of(" \t\r");
    if (first == std::string::npos) return {};
    cleaned = cleaned.substr(first, last - first + 1);
    if (cleaned.size() > 180) {
        // Cut on a character boundary, never inside a UTF-8 sequence.
        size_t cut = 0;
        int characters = 0;
        while (cut < cleaned.size() && characters < 90) {
            const unsigned char lead = static_cast<unsigned char>(cleaned[cut]);
            cut += lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
            ++characters;
        }
        cleaned.resize(std::min(cut, cleaned.size()));
        cleaned += "\u2026";
    }
    return cleaned;
}

static std::string summaryOf(const Value& value)
{
    std::string text = firstString(value, {"Description", "description", "summary", "desc"});
    if (text.empty()) text = firstString(value, {"More", "more"});
    return summaryText(std::move(text));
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
        app.description = summaryOf(value);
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
    if (const std::string summary = summaryOf(root); !summary.empty()) app.description = summary;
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
    app.license = firstString(root, {"License", "license", "Licence", "licence"});
    app.languages = firstString(root, {"Languages", "languages", "language"});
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

// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog.h"
#include "catalogclient.h"

#include <cassert>
#include <cmath>

using Lingmo::base::json::Value;

int main()
{
    const auto json = Value::parse(R"({"apps":[{"Name":"Example","Pkgname":"org.example.app","Description":"A test"}]})");
    assert(json);
    const auto apps = AppStore::parseCatalog(*json, "tools");
    assert(apps.size() == 1);
    assert(apps[0].name == "Example");
    assert(apps[0].package == "org.example.app");
    assert(AppStore::catalogUrl("https://mirror/", "tools").ends_with("/tools/applist.json"));
    assert(AppStore::catalogUrl("https://mirror/", "").ends_with("/store/applist.json"));
    const auto nested = Value::parse(R"({"tools":{"org.example.nested":{"Name":"Nested app","Description":"Nested"}}})");
    assert(nested);
    const auto nestedApps = AppStore::parseCatalog(*nested, "");
    assert(nestedApps.size() == 1);
    assert(nestedApps[0].package == "org.example.nested");
    assert(nestedApps[0].category == "tools");
    assert(AppStore::searchCatalogUrl("中文 app").find("%E4%B8%AD%E6%96%87%20app") != std::string::npos);
    const auto route = Value::parse(R"([{"Name":"Routed","path":"/store/games/org.example.game"}])");
    assert(route);
    const auto routedApps = AppStore::parseCatalog(*route, "");
    assert(routedApps.size() == 1);
    assert(routedApps[0].category == "games");
    assert(AppStore::appInfoUrl("https://mirror/", routedApps[0]).ends_with("/games/org.example.game/app.json"));
    assert(AppStore::appScreenshotUrl("https://mirror/", routedApps[0], 0).ends_with("/games/org.example.game/screen_1.png"));
    AppStore::App detail = AppStore::parseAppInfo(
        *Value::parse(R"({"Name":"Example","Version":"2.0","Filename":"example.deb","More":"Notes","Author":"Author","Website":"https://example.org","Tags":"community;tools","License":"GPL-3.0","Languages":"en;zh","img_urls":"[\"https://example.org/one.png\",\"https://example.org/two.png\"]"})"), apps[0]);
    assert(detail.version == "2.0");
    assert(detail.filename == "example.deb");
    assert(detail.details == "Notes");
    assert(detail.author == "Author");
    assert(detail.website == "https://example.org");
    assert(detail.tags == "community;tools");
    assert(detail.license == "GPL-3.0");
    assert(detail.languages == "en;zh");
    assert(detail.screenshots.size() == 2);

    // Debian version order: epoch, upstream digits and revision.
    assert(AppStore::compareVersions("1.10", "1.9") > 0);
    assert(AppStore::compareVersions("1.9", "1.10") < 0);
    assert(AppStore::compareVersions("2.0", "2.0") == 0);
    assert(AppStore::compareVersions("1:1.0", "2.0") > 0);

    // The download progress frames curl prints on stderr: the fraction, the
    // byte counts (with and without a total) and the transfer rate.
    using ProgressInfo = AppStore::CatalogClient::ProgressInfo;
    const auto frame = AppStore::CatalogClient::parseProgressFrame("  45.6%  123K  45.6K/s  00:05");
    assert(frame.has_value());
    assert(std::abs(frame->fraction - 0.456) < 0.001);
    assert(frame->downloaded == 123 * 1024);
    assert(std::abs(frame->bytesPerSecond - 45.6 * 1024) < 1.0);
    const auto paired = AppStore::CatalogClient::parseProgressFrame("45.6% 123K/270K 45.6K/s 00:05");
    assert(paired.has_value());
    assert(paired->total == 270 * 1024);
    assert(paired->downloaded == 123 * 1024);
    const auto megabytes = AppStore::CatalogClient::parseProgressFrame(" 100.0%  12.3M  1.2M/s  00:00");
    assert(megabytes.has_value());
    assert(megabytes->fraction == 1.0);
    assert(megabytes->total == 0);  // no slash: the total is unknown
    // A line without a percentage is not a progress frame.
    assert(!AppStore::CatalogClient::parseProgressFrame("curl: (22) some error").has_value());
}

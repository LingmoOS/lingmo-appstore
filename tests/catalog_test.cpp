// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog.h"

#include <cassert>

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
        *Value::parse(R"({"Name":"Example","Version":"2.0","Filename":"example.deb","More":"Notes","Author":"Author","Website":"https://example.org","Tags":"community;tools","img_urls":"[\"https://example.org/one.png\",\"https://example.org/two.png\"]"})"), apps[0]);
    assert(detail.version == "2.0");
    assert(detail.filename == "example.deb");
    assert(detail.details == "Notes");
    assert(detail.author == "Author");
    assert(detail.website == "https://example.org");
    assert(detail.tags == "community;tools");
    assert(detail.screenshots.size() == 2);

    // Debian version order: epoch, upstream digits and revision.
    assert(AppStore::compareVersions("1.10", "1.9") > 0);
    assert(AppStore::compareVersions("1.9", "1.10") < 0);
    assert(AppStore::compareVersions("2.0", "2.0") == 0);
    assert(AppStore::compareVersions("1:1.0", "2.0") > 0);
}

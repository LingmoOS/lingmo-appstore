// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "appwindow.h"

#include "ui/application.h"
#include "ui/keys.h"
#include "ui/test_input.h"
#include "ui/window.h"

#include <cassert>
#include <cstdio>
#include <sstream>
#include <string>

using namespace Lingmo::ui;

namespace {

using AppStore::App;
using AppStore::AppWindow;

struct Element
{
    bool found = false;
    bool hidden = false;
    RectF geometry;
};

Element element(const std::string& dump, const std::string& name)
{
    Element result;
    std::istringstream lines(dump);
    std::string line;
    const std::string needle = "\"" + name + "\"";
    while (std::getline(lines, line)) {
        const size_t at = line.find(needle);
        if (at == std::string::npos) continue;
        const size_t logical = line.find(" logical ");
        if (logical == std::string::npos || logical < at) continue;
        std::istringstream numbers(line.substr(logical + 9));
        double x = 0, y = 0, width = 0, height = 0;
        numbers >> x >> y >> width >> height;
        result.found = true;
        result.hidden = line.find(" hidden") != std::string::npos;
        result.geometry = {x, y, width, height};
        return result;
    }
    return result;
}

// The same element with its geometry in window coordinates: device geometry
// is absolute, where logical one is relative to the parent.
Element deviceElement(const std::string& dump, const std::string& name)
{
    Element result;
    std::istringstream lines(dump);
    std::string line;
    const std::string needle = "\"" + name + "\"";
    while (std::getline(lines, line)) {
        const size_t at = line.find(needle);
        if (at == std::string::npos) continue;
        if (line.find(" hidden") != std::string::npos) continue;
        const size_t device = line.find(" device ");
        if (device == std::string::npos || device < at) continue;
        std::istringstream numbers(line.substr(device + 8));
        double x = 0, y = 0, width = 0, height = 0;
        numbers >> x >> y >> width >> height;
        result.found = true;
        result.geometry = {x, y, width, height};
        return result;
    }
    return result;
}

Element visible(const std::string& dump, const std::string& name)
{
    // List rows keep spare views around hidden: the first match may be one of
    // them, so look for the first match that is actually shown.
    Element result;
    std::istringstream lines(dump);
    std::string line;
    const std::string needle = "\"" + name + "\"";
    while (std::getline(lines, line)) {
        const size_t at = line.find(needle);
        if (at == std::string::npos) continue;
        if (line.find(" hidden") != std::string::npos) continue;
        const size_t logical = line.find(" logical ");
        if (logical == std::string::npos || logical < at) continue;
        std::istringstream numbers(line.substr(logical + 9));
        double x = 0, y = 0, width = 0, height = 0;
        numbers >> x >> y >> width >> height;
        result.found = true;
        result.geometry = {x, y, width, height};
        return result;
    }
    const Element found = element(dump, name);
    if (!found.found || found.hidden) std::fprintf(stderr, "visible() failed for \"%s\"\n", name.c_str());
    assert(found.found);
    assert(!found.hidden);
    return result;
}

void assertHidden(const std::string& dump, const std::string& name)
{
    const Element found = element(dump, name);
    assert(found.found);
    assert(found.hidden);
}

// A control that is absent or hidden: a block that is not shown at all leaves
// no visible line behind.
void assertNotVisible(const std::string& dump, const std::string& name)
{
    const Element found = element(dump, name);
    if (found.found && !found.hidden) std::fprintf(stderr, "Unexpectedly visible: %s\n", name.c_str());
    assert(!found.found || found.hidden);
}

size_t countVisible(const std::string& dump, const std::string& name)
{
    size_t count = 0;
    std::istringstream lines(dump);
    std::string line;
    const std::string needle = "\"" + name + "\"";
    while (std::getline(lines, line)) {
        if (line.find(needle) == std::string::npos) continue;
        if (line.find(" hidden") != std::string::npos) continue;
        if (line.find(" logical ") == std::string::npos) continue;
        ++count;
    }
    return count;
}

// Counts the shown `name` descendants of `scope`, as the dump's indentation
// nests them; other pages keep their own copies of the same row name. A name
// with "::" is a view type, which the dump prints without quotes.
size_t countVisibleUnder(const std::string& dump, const std::string& scope, const std::string& name)
{
    std::istringstream lines(dump);
    std::string line;
    size_t count = 0;
    bool inScope = false;
    size_t scopeIndent = 0;
    const std::string scopeNeedle = "\"" + scope + "\"";
    const std::string needle = name.find("::") == std::string::npos ? "\"" + name + "\"" : name;
    while (std::getline(lines, line)) {
        const size_t indent = line.find_first_not_of(' ');
        if (indent == std::string::npos) continue;
        if (!inScope) {
            if (line.find(scopeNeedle) == std::string::npos) continue;
            inScope = true;
            scopeIndent = indent;
            continue;
        }
        if (indent <= scopeIndent) {
            inScope = false;
            continue;
        }
        if (line.find(needle) == std::string::npos) continue;
        if (line.find(" hidden") != std::string::npos) continue;
        if (line.find(" logical ") == std::string::npos) continue;
        ++count;
    }
    return count;
}

void clickSidebar(AppWindow& window, const char* id)
{
    // Locate the destination's row by its name and click its centre, so the
    // test stays correct however the sidebar groups its entries (group headings
    // and a collapsing strip both move the rows).
    const std::string dump = window.window().layoutDump();
    const Element row = deviceElement(dump, std::string("sidebar:") + id);
    assert(row.found);
    TestInput::click(window.window(),
                     {row.geometry.x + row.geometry.width / 2, row.geometry.y + row.geometry.height / 2});
    window.window().grab(0);
}

App sampleApp()
{
    App app;
    app.name = "Example App";
    app.package = "org.example.app";
    app.category = "tools";
    app.description = "A sample application description";
    app.version = "2.4.1";
    app.size = "54 MB";
    app.author = "Example Studio";
    app.updated = "2026-11-13";
    app.filename = "example.deb";
    app.details = "Application details for layout verification.";
    app.website = "https://example.org";
    app.tags = "tools;productivity";
    app.license = "GPL-3.0-or-later";
    app.screenshots = {"https://example.invalid/one.png", "https://example.invalid/two.png"};
    return app;
}

} // namespace

int main(int argc, char** argv)
{
    Application app(argc, argv, Application::Platform::Headless);
    app.setApplicationId("lingmo-appstore-layout-test");
    AppWindow window(app);
    // The layout is checked against injected data, never the network.
    window.setOffline(true);
    window.show();
    assert(!window.window().grab(0).isNull());
    assert(window.installModeFor(sampleApp()) == AppStore::InstallButton::Mode::Install);

    // The window: a title bar over the whole width, the application's name in
    // the sidebar's inset and the page's title in the content area.
    const std::string dump = window.window().layoutDump();
    assert((element(dump, "windowHeader").geometry == RectF{0, 0, 1180, 48}));
    const Element name = visible(dump, "windowTitle");
    assert((name.geometry == RectF{22, 16, 188, 22}));
    const Element title = visible(dump, "pageTitle");
    assert(title.geometry.x == 88 && title.geometry.y == 12 && title.geometry.width > 600);
    const Element refresh = visible(dump, "refreshButton");
    // The refresh and downloads buttons sit at the right, the downloads one
    // beside the window buttons, and the title ends before them.
    assert(refresh.geometry.x > title.geometry.x + title.geometry.width);
    const Element downloads = visible(dump, "downloadsButton");
    assert(downloads.geometry.x > refresh.geometry.x);
    // The back and forward pair is always on the header, dimmed where a
    // direction has nowhere to go.
    const Element navigationButtons = visible(dump, "navigationButtons");
    assert((navigationButtons.geometry == RectF{16, 13, 60, 30}));
    visible(dump, "backButton");
    visible(dump, "forwardButton");

    // Search belongs to the sidebar, above the destinations.
    const Element search = visible(dump, "sidebarSearch");
    assert(search.geometry.x == 14 && search.geometry.y == 52 && search.geometry.width == 204);

    // Every destination is an SDK sidebar item.
    const Element navigation = visible(dump, "sidebarNavigation");
    assert(navigation.geometry.x == 10 && navigation.geometry.y == 96);
    for (const char* id : {"discover", "create", "work", "play", "develop", "categories", "updates", "installed"})
        assert(element(dump, std::string("sidebar:") + id).found);

    // The front page is shown first.
    visible(dump, "discoverPage");
    assertHidden(dump, "categoriesPage");
    assertHidden(dump, "detailPage");

    // Activating a sidebar destination switches the page.
    clickSidebar(window, "categories");
    std::string categoriesDump = window.window().layoutDump();
    visible(categoriesDump, "categoriesPage");
    assertHidden(categoriesDump, "discoverPage");
    assert(element(categoriesDump, "categoryGrid").found);
    for (const auto& child : {std::string("categoryPicks")})
        assert(element(categoriesDump, child).found);

    // The updates page: an empty state, then the updates themselves. The
    // sidebar puts it between Categories and Installed.
    clickSidebar(window, "updates");
    window.window().grab(0);
    const std::string updatesDump = window.window().layoutDump();
    visible(updatesDump, "updatesPage");
    visible(updatesDump, "updatesCount");
    visible(updatesDump, "updatesUpdateAll");
    visible(updatesDump, "updatesEmpty");

    AppStore::InstalledApp update;
    update.source = AppStore::Source::Official;
    update.package = "org.example.update";
    update.name = "Update Example";
    update.version = "1.0";
    update.availableVersion = "1.1";
    window.useUpdates({update});
    clickSidebar(window, "updates");
    window.window().grab(0);
    const std::string updateRowsDump = window.window().layoutDump();
    assert(countVisible(updateRowsDump, "updateApplication") == 1);
    visible(updateRowsDump, "updatesUpdate");
    assertHidden(updateRowsDump, "updatesEmpty");

    // The installed page: its own search, an Open action for a desktop entry
    // and an Update action for an application with a newer version.
    AppStore::InstalledApp alpha;
    alpha.source = AppStore::Source::Official;
    alpha.package = "org.example.alpha";
    alpha.name = "Alpha App";
    alpha.version = "1.0";
    alpha.availableVersion = "1.1";
    AppStore::InstalledApp beta;
    beta.source = AppStore::Source::Flatpak;
    beta.package = "org.example.Beta";
    beta.name = "Beta Tool";
    beta.version = "2.0";
    beta.desktopId = "org.example.Beta";
    window.useInstalled({alpha, beta});
    clickSidebar(window, "installed");
    window.window().grab(0);
    const std::string installedDump = window.window().layoutDump();
    const Element installedPage = visible(installedDump, "installedPage");
    const Element installedSearch = visible(installedDump, "installedSearch");
    visible(installedDump, "installedOpen");
    visible(installedDump, "installedUpdate");
    assert(countVisible(installedDump, "installedApplication") == 2);

    // Typing in the page's own search filters the rows in place. The dump
    // reports a child's position inside its page, so the page's origin is
    // added to reach window coordinates.
    TestInput::setKeyboardFocus(window.window(), true);
    // The page sits in the content column, one sidebar to the right.
    TestInput::click(window.window(),
                     {232 + installedPage.geometry.x + installedSearch.geometry.x + 30,
                      installedPage.geometry.y + installedSearch.geometry.y + installedSearch.geometry.height / 2});
    TestInput::typeText(window.window(), "Beta");
    window.window().grab(0);
    const std::string filteredDump = window.window().layoutDump();
    assert(countVisible(filteredDump, "installedApplication") == 1);
    visible(filteredDump, "installedOpen");

    // The catalog feeds the pages without a connection.
    window.useCatalog({sampleApp()});
    window.window().grab(0);
    clickSidebar(window, "discover");
    const std::string homeDump = window.window().layoutDump();
    visible(homeDump, "discoverPage");
    visible(homeDump, "homeHero");
    visible(homeDump, "heroTitle");
    visible(homeDump, "editorsChoice");

    // Typing in the sidebar search shows the result cards; clicking a card
    // opens the application's page — the card itself takes pointer events,
    // not only its action button.
    TestInput::setKeyboardFocus(window.window(), true);
    TestInput::click(window.window(), {116, 67});
    TestInput::typeText(window.window(), "Example");
    window.window().grab(0);
    const std::string resultsDump = window.window().layoutDump();
    visible(resultsDump, "resultsPage");
    const Element resultCard = deviceElement(resultsDump, "searchResult");
    assert(resultCard.found);
    TestInput::click(window.window(), {resultCard.geometry.x + resultCard.geometry.width / 2,
                                       resultCard.geometry.y + resultCard.geometry.height / 2});
    window.window().grab(0);
    visible(window.window().layoutDump(), "detailPage");
    // Back out of the detail and the results, so the following checks start
    // from the home page again.
    TestInput::typeKey(window.window(), key::Escape);
    window.window().grab(0);
    TestInput::typeKey(window.window(), key::Escape);
    window.window().grab(0);
    visible(window.window().layoutDump(), "discoverPage");

    // Opening an application shows its page, and Escape comes back.
    App info = sampleApp();
    window.openApp(info);
    window.window().grab(0);
    const std::string detailDump = window.window().layoutDump();
    visible(detailDump, "detailPage");
    visible(detailDump, "backButton");
    visible(detailDump, "applicationTitle");
    visible(detailDump, "applicationInstall");
    visible(detailDump, "applicationMetadata");
    assert(element(detailDump, "metadataLabel").found);
    // The structured Information block holds the website, tags and license.
    visible(detailDump, "applicationInformation");
    // What's New carries the change log; the sample's details are present.
    visible(detailDump, "applicationWhatsNew");
    // Not installed yet: no library actions under the header.
    assertNotVisible(detailDump, "detailOpen");
    assertNotVisible(detailDump, "detailUninstall");
    size_t screenshots = 0;
    size_t cursor = 0;
    while ((cursor = detailDump.find("\"applicationScreenshot\"", cursor)) != std::string::npos) {
        ++screenshots;
        ++cursor;
    }
    assert(screenshots == 2);
    assertHidden(detailDump, "pageTitle");

    TestInput::typeKey(window.window(), key::Escape);
    window.window().grab(0);
    const std::string backDump = window.window().layoutDump();
    assertHidden(backDump, "detailPage");
    visible(backDump, "discoverPage");

    // Forward returns along the history that Back left behind: the second
    // segment of the plate, one segment right of the content edge.
    TestInput::click(window.window(), {232 + 16 + 45, 28});
    window.window().grab(0);
    const std::string forwardDump = window.window().layoutDump();
    visible(forwardDump, "detailPage");
    TestInput::typeKey(window.window(), key::Escape);
    window.window().grab(0);

    // Once installed, the primary action is Open and the separate block only
    // offers Uninstall; there is no duplicate Open button.
    AppStore::InstalledApp installedExample;
    installedExample.source = AppStore::Source::Official;
    installedExample.package = "org.example.app";
    installedExample.name = "Example App";
    installedExample.version = "2.4.1";
    installedExample.desktopId = "org.example.app";
    window.useInstalled({installedExample});
    // The catalog rows consult the same state: an installed application no
    // longer offers to install, and an older one offers an update.
    assert(window.installModeFor(sampleApp()) == AppStore::InstallButton::Mode::Installed);
    installedExample.version = "2.4.0";
    window.useInstalled({installedExample});
    assert(window.installModeFor(sampleApp()) == AppStore::InstallButton::Mode::Update);
    installedExample.version = "2.4.1";
    window.useInstalled({installedExample});
    window.openApp(sampleApp());
    window.window().grab(0);
    const std::string installedDetailDump = window.window().layoutDump();
    assertNotVisible(installedDetailDump, "detailOpen");
    visible(installedDetailDump, "detailUninstall");
    // The primary button is Open after installation. Activating it must not
    // enter the installer again (the registry has no real example entry, so
    // this also exercises the harmless launch-failure path).
    const Element installedDetailPage = visible(installedDetailDump, "detailPage");
    const Element primaryAction = visible(installedDetailDump, "applicationInstall");
    TestInput::click(window.window(),
                     {232 + installedDetailPage.geometry.x + primaryAction.geometry.x + primaryAction.geometry.width / 2,
                      installedDetailPage.geometry.y + primaryAction.geometry.y + primaryAction.geometry.height / 2});
    window.window().grab(0);
    assert(!window.installRunning());
    // Without a desktop entry the primary button is a disabled Installed
    // status, but it still must not fall through to another installation.
    installedExample.desktopId.clear();
    window.useInstalled({installedExample});
    window.window().grab(0);
    TestInput::click(window.window(),
                     {232 + installedDetailPage.geometry.x + primaryAction.geometry.x + primaryAction.geometry.width / 2,
                      installedDetailPage.geometry.y + primaryAction.geometry.y + primaryAction.geometry.height / 2});
    window.window().grab(0);
    assert(!window.installRunning());
    TestInput::typeKey(window.window(), key::Escape);
    window.window().grab(0);

    // A narrow window collapses the sidebar to an icon strip, so the title
    // stays clear of the window controls and the page keeps its room.
    window.window().resize({980, 640});
    window.window().grab(0);
    const std::string narrowDump = window.window().layoutDump();
    const Element narrowTitle = visible(narrowDump, "pageTitle");
    assert(narrowTitle.geometry.x == 88);
    const Element narrowRefresh = visible(narrowDump, "refreshButton");
    assert(narrowTitle.geometry.x + narrowTitle.geometry.width <= narrowRefresh.geometry.x);
    // The sidebar collapsed to 60 px, leaving 980 - 60 for the content column.
    const Element narrowPage = visible(narrowDump, "discoverPage");
    assert((narrowPage.geometry == RectF{34, 62, 980 - 60 - 2 * 34, 640 - 62 - 20}));

    // At a genuinely narrow content width the featured cards and application
    // rows become one column; their names keep useful room instead of being
    // squeezed beside a second column.
    std::vector<App> catalog;
    for (int i = 0; i < 4; ++i) {
        App app = sampleApp();
        app.package += "." + std::to_string(i);
        app.name += " " + std::to_string(i);
        catalog.push_back(app);
    }
    window.useCatalog(catalog);
    // The sidebar has collapsed to a 60 px strip, so a 616 px window leaves the
    // content the same ~488 px it had before the sidebar could collapse.
    window.window().resize({616, 640});
    clickSidebar(window, "discover");
    const std::string compactHomeDump = window.window().layoutDump();
    assert(visible(compactHomeDump, "featureTitle").geometry.width > 250);
    assert(visible(compactHomeDump, "applicationName").geometry.width > 240);

    clickSidebar(window, "categories");
    const std::string compactCategoriesDump = window.window().layoutDump();
    // Twelve categories occupy six rows in two columns rather than four in
    // three. The long heading also gets the width its empty note never uses.
    assert(visible(compactCategoriesDump, "categoryGrid").geometry.height == 274);

    window.openApp(catalog.front());
    window.window().grab(0);
    const std::string compactDetailDump = window.window().layoutDump();
    assert(visible(compactDetailDump, "applicationMetadata").geometry.height == 116);

    window.useInstalled({beta});
    clickSidebar(window, "installed");
    window.window().grab(0);
    const std::string compactInstalledDump = window.window().layoutDump();
    // The actions move below the name and meta in a compact installed row.
    assert(visible(compactInstalledDump, "installedApplication").geometry.height == 92);

    // A long section is laid out a page at a time: the list holds the page's
    // twelve applications and the turner moves between the pages.
    std::vector<App> many;
    for (int i = 0; i < 30; ++i) {
        App app = sampleApp();
        app.package = "org.example.music." + std::to_string(i);
        app.name = "Song App " + std::to_string(i);
        app.category = "music";
        many.push_back(app);
    }
    window.window().resize({1180, 800});
    window.useCatalog(many);
    clickSidebar(window, "create"); // Create: graphics, music and video.
    window.window().grab(0);
    const std::string firstPageDump = window.window().layoutDump();
    assert(countVisibleUnder(firstPageDump, "browsePage", "AppStore::AppListCell") == 12);
    visible(firstPageDump, "browsePager");
    visible(firstPageDump, "browsePrev");
    visible(firstPageDump, "browseNext");

    const auto clickPager = [&](const char* button) {
        const std::string before = window.window().layoutDump();
        const Element target = deviceElement(before, button);
        assert(target.found);
        TestInput::click(window.window(),
                         {target.geometry.x + target.geometry.width / 2,
                          target.geometry.y + target.geometry.height / 2});
        window.window().grab(0);
        return window.window().layoutDump();
    };
    const std::string secondPageDump = clickPager("browseNext");
    assert(countVisibleUnder(secondPageDump, "browsePage", "AppStore::AppListCell") == 12);
    const std::string thirdPageDump = clickPager("browseNext");
    assert(countVisibleUnder(thirdPageDump, "browsePage", "AppStore::AppListCell") == 6);
    const std::string backPageDump = clickPager("browsePrev");
    assert(countVisibleUnder(backPageDump, "browsePage", "AppStore::AppListCell") == 12);

    // A Flatpak-only application shows its own origin badge, never the orange
    // "unknown source" pill: its origin is known even when the official
    // repository does not carry it.
    App flatpakOnly = sampleApp();
    flatpakOnly.source = AppStore::Source::Flatpak;
    flatpakOnly.package = "org.example.FlatpakOnly";
    flatpakOnly.sources = {AppStore::Source::Flatpak};
    window.useCatalog({flatpakOnly});
    window.openApp(flatpakOnly);
    window.window().grab(0);
    const std::string flatpakDetailDump = window.window().layoutDump();
    assert(element(flatpakDetailDump, "badgeFlatpak").found);
    assert(!element(flatpakDetailDump, "badgeUnknown").found);
}

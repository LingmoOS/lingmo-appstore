// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "appwindow.h"

#include "ui/application.h"
#include "ui/keys.h"
#include "ui/test_input.h"
#include "ui/window.h"

#include <cassert>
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

void clickSidebar(AppWindow& window, int index)
{
    // Sidebar entries start at y=104 and follow each other by 42.
    TestInput::click(window.window(), {116, double(124 + 42 * index)});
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
    clickSidebar(window, 5);
    std::string categoriesDump = window.window().layoutDump();
    visible(categoriesDump, "categoriesPage");
    assertHidden(categoriesDump, "discoverPage");
    assert(element(categoriesDump, "categoryGrid").found);
    for (const auto& child : {std::string("categoryPicks")})
        assert(element(categoriesDump, child).found);

    // The updates page: an empty state, then the updates themselves. The
    // sidebar puts it between Categories and Installed.
    clickSidebar(window, 6);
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
    clickSidebar(window, 6);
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
    clickSidebar(window, 7);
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
    clickSidebar(window, 0);
    const std::string homeDump = window.window().layoutDump();
    visible(homeDump, "discoverPage");
    visible(homeDump, "homeHero");
    visible(homeDump, "heroTitle");
    visible(homeDump, "editorsChoice");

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

    // Once the application is installed its page offers Open and Uninstall.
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
    visible(installedDetailDump, "detailOpen");
    visible(installedDetailDump, "detailUninstall");
    TestInput::typeKey(window.window(), key::Escape);
    window.window().grab(0);

    // A narrow window keeps the title off the window controls and the page
    // inside the content area.
    window.window().resize({980, 640});
    window.window().grab(0);
    const std::string narrowDump = window.window().layoutDump();
    const Element narrowTitle = visible(narrowDump, "pageTitle");
    assert(narrowTitle.geometry.x == 88);
    const Element narrowRefresh = visible(narrowDump, "refreshButton");
    assert(narrowTitle.geometry.x + narrowTitle.geometry.width <= narrowRefresh.geometry.x);
    const Element narrowPage = visible(narrowDump, "discoverPage");
    assert((narrowPage.geometry == RectF{34, 62, 980 - 232 - 2 * 34, 640 - 62 - 20}));
}

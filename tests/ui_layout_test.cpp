// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "appwindow.h"

#include "ui/application.h"

#include <cassert>
#include <sstream>

int main(int argc, char** argv)
{
    Lingmo::ui::Application app(argc, argv, Lingmo::ui::Application::Platform::Headless);
    app.setApplicationId("lingmo-appstore-layout-test");
    AppStore::AppWindow window(app);
    window.show();
    assert(!window.window().grab().isNull());

    const std::string dump = window.window().layoutDump();
    assert(dump.find("WindowHeader \"windowHeader\" logical 0 0 1120 56") != std::string::npos);
    assert(dump.find("NavigationRow \"applicationManagementNavigation\"") != std::string::npos);

    int controlsAtRight = 0;
    bool titleAtLeft = false;
    bool pageTitleAligned = false;
    std::istringstream lines(dump);
    std::string line;
    while (std::getline(lines, line)) {
        const size_t title = line.find("Label \"windowTitle\"");
        if (title != std::string::npos) {
            double x = 0, y = 0, width = 0, height = 0;
            std::istringstream geometry(line.substr(line.find(" logical ") + 9));
            geometry >> x >> y >> width >> height;
            titleAtLeft = x == 20 && x < 246 && y == 6 && width > 0 && height == 34;
        }
        const size_t pageTitle = line.find("Label \"pageTitle\"");
        if (pageTitle != std::string::npos) {
            double x = 0, y = 0, width = 0, height = 0;
            std::istringstream geometry(line.substr(line.find(" logical ") + 9));
            geometry >> x >> y >> width >> height;
            pageTitleAligned = x == 255 && y == 9 && width > 700;
        }

        if (line.find("Button logical ") != std::string::npos) {
            double x = 0, y = 0, width = 0, height = 0;
            std::istringstream geometry(line.substr(line.find(" logical ") + 9));
            geometry >> x >> y >> width >> height;
            if (x >= 248 && width == 32) ++controlsAtRight;
        }
    }
    assert(titleAtLeft);
    assert(pageTitleAligned);
    assert(controlsAtRight == 3);

    AppStore::App appInfo;
    appInfo.name = "Example App";
    appInfo.package = "org.example.app";
    appInfo.category = "tools";
    appInfo.description = "A sample application description";
    appInfo.version = "2.4.1";
    appInfo.size = "54 MB";
    appInfo.author = "Example Studio";
    appInfo.updated = "2026-11-13";
    appInfo.filename = "example.deb";
    appInfo.details = "Application details for layout verification.";
    appInfo.screenshots = {"https://example.invalid/one.png", "https://example.invalid/two.png"};
    window.openApp(appInfo);
    assert(!window.window().grab().isNull());
    const std::string detailDump = window.window().layoutDump();
    assert(detailDump.find("MetadataStrip \"applicationMetadata\"") != std::string::npos);
    assert(detailDump.find("Label \"metadataLabel\"") != std::string::npos);
    size_t screenshotCount = 0;
    size_t cursor = 0;
    while ((cursor = detailDump.find("ImageView \"applicationScreenshot\"", cursor)) != std::string::npos) {
        ++screenshotCount;
        ++cursor;
    }
    assert(screenshotCount == 2);
}

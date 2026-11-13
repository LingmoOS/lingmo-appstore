// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "catalog.h"
#include "catalogclient.h"
#include "globalmenu.h"
#include "base/signal.h"
#include "ui/window.h"

#include <memory>
#include <set>
#include <cstdint>
#include <string>
#include <vector>

namespace Lingmo::ui { class AboutDialog; class Application; class Menu; class View; }

namespace AppStore {

struct InstalledApp
{
    std::string package;
    std::string name;
    std::string size;
    std::string icon;
};

class AppWindow
{
public:
    explicit AppWindow(Lingmo::ui::Application& application);
    ~AppWindow();

    void show();
    Lingmo::ui::Window& window() { return m_window; }
    void refresh();
    void openApp(App app);
    void openManagement();
    void uninstallPackage(std::string package);

private:
    class Root;
    void loadCategory(const std::string& category);
    void loadAppInfo(App app);
    void loadInstalledApps();
    void installCurrentApp();
    void applySearch(const std::string& query);
    void searchAll(const std::string& query);
    void showMenu(Lingmo::ui::View* anchor);
    void showAbout();
    std::vector<GlobalMenu::Entry> menuEntries();

    Lingmo::ui::Application& m_application;
    Lingmo::ui::Window m_window;
    CatalogClient m_client;
    Root* m_root = nullptr;
    std::vector<App> m_apps;
    std::vector<App> m_visibleApps;
    std::vector<InstalledApp> m_installedApps;
    std::set<std::string> m_seenApps;
    size_t m_homeRequestsRemaining = 0;
    size_t m_homeRequestsFailed = 0;
    uint64_t m_catalogRequestId = 0;
    std::string m_category;
    std::string m_searchQuery;
    App m_currentApp;
    std::unique_ptr<Lingmo::base::Process> m_installProcess;
    std::unique_ptr<Lingmo::base::Process> m_installedQuery;
    std::unique_ptr<Lingmo::base::Process> m_uninstallProcess;
    std::unique_ptr<Lingmo::ui::Menu> m_localMenu;
    std::unique_ptr<Lingmo::ui::AboutDialog> m_about;
    std::unique_ptr<GlobalMenu> m_globalMenu;
    Lingmo::base::Subscription m_menuAvailability;
};

} // namespace AppStore

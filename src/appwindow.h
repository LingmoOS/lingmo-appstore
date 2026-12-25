// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "catalog.h"
#include "catalogclient.h"
#include "globalmenu.h"
#include "storeviews.h"
#include "systemtray.h"

#include "base/signal.h"
#include "base/timer.h"
#include "ui/window.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace Lingmo::ui {
class AboutDialog;
class Application;
class ConfirmDialog;
class Menu;
class Toast;
class View;
}

namespace AppStore {

// What the window is showing; the sidebar's current entry is the section that
// led here.
enum class Page {
    Discover,
    Categories,
    Section,
    Results,
    Detail,
    Installed,
    Updates,
};

class AppWindow
{
public:
    explicit AppWindow(Lingmo::ui::Application& application);
    ~AppWindow();

    void show();
    // Keeps the window off the network: a test or a preview feeds it with
    // useCatalog() instead.
    void setOffline(bool offline);
    Lingmo::ui::Window& window() { return m_window; }
    void refresh();
    void openApp(App app);
    void openManagement();
    void openUpdates();
    void uninstallPackage(std::string package, Source source);
    void updatePackage(const InstalledApp& app);
    void updateAll();
    // Refreshes the apt and Flatpak indexes (the latter without root) and then
    // re-checks for updates, so the list is not bound to the indexes already
    // on disk.
    void getUpdates();
    void launchInstalled(const InstalledApp& app);
    // Fills the browse pages from catalog entries that are already parsed,
    // without a store connection. The interface tests use it so their content
    // does not depend on the network.
    void useCatalog(std::vector<App> apps);
    void useInstalled(std::vector<InstalledApp> apps);
    void useUpdates(std::vector<InstalledApp> apps);

    // What the install button offers for an application: a fresh install, an
    // upgrade (a newer version than the installed one exists), or nothing,
    // the newest version being installed already.
    InstallButton::Mode installModeFor(const App& app) const;
    // The install button's resting label for the application.
    std::string installLabelFor(const App& app) const;

    // Leaves the window for the tray: the window minimizes and the process
    // keeps running in the background until the tray's "Quit" is chosen.
    void hideToTray();
    // Brings the window back from the tray.
    void showFromTray();
    // Quits for good: stops any running work and exits the application.
    void quit();

    // The running install, when there is one: pause or resume it, or cancel it
    // for good.
    void pauseInstall();
    void resumeInstall();
    void cancelInstall();
    bool installRunning() const;

private:
    class Root;

    // A place the window can come back to.
    struct Route
    {
        Page page = Page::Discover;
        std::string section;
        std::string query;
        App app;
    };

    void navigate(Route route);
    void goBack();
    void goForward();
    bool canGoBack() const;
    bool canGoForward() const;
    void applyRoute(const Route& route, bool reload);
    void loadSection(const std::string& section);
    void loadCategories();
    void loadKeys(const std::vector<std::string>& keys, Page page, const std::string& section);
    void loadAppInfo(App app);
    void loadFlatpakSizes();
    void installFlatpak(const std::string& id, const std::string& name);
    void installApt(const std::string& package, const std::string& name);
    // Starts the update of one installed application, replacing whatever the
    // update runs on.
    void performUpdate(const InstalledApp& app);
    void loadUpdates();
    // A package operation changes both the package database and the desktop
    // entries. Refresh both, including the registry's asynchronous rescan.
    void refreshAfterSystemChange();
    void computeUpdates(uint64_t generation);
    void startBatchItem();
    void finishBatchItem(bool ok, const std::string& name);
    void endBatch();
    // Whether an install, update, uninstall or a batch owns the system right
    // now; a second operation is refused with a toast.
    bool operationBusy() const;
    void showToast(std::string message);
    void performUninstall(const std::string& package, Source source);
    void openCurrentApp();
    // Executes a catalog row's advertised action instead of using the action
    // button as another way to open the details page.
    void activateAppAction(App app);
    void uninstallCurrentApp();
    const InstalledApp* installedAppFor(const std::string& package) const;
    void publishUpdates();
    // The applications the two archives publish, read once.
    void loadAptCatalog();
    // Fills in the repositories an application is published by, and whether
    // this system can install it.
    void attachSources(App& app);
    const std::vector<App>& flatpakApps();
    void applySearch(const std::string& query);
    void searchAll(const std::string& query);
    void installCurrentApp();
    void loadInstalledApps(std::function<void()> done = {});
    void showMenu(Lingmo::ui::View* anchor);
    void showAbout();
    std::vector<GlobalMenu::Entry> menuEntries();

    Lingmo::ui::Application& m_application;
    Lingmo::ui::Window m_window;
    CatalogClient m_client;
    Root* m_root = nullptr;

    Page m_page = Page::Discover;
    Route m_route;
    // The visited places and the one being shown; going back keeps the entries
    // ahead so Forward can return to them.
    std::vector<Route> m_history;
    size_t m_historyIndex = 0;

    std::vector<App> m_apps;
    std::vector<App> m_visibleApps;
    // The whole result set of the search page: the local matches, merged with
    // what the remote search returned. Typing then filters this, never the
    // catalog behind it.
    std::vector<App> m_resultBase;
    // The folded searchable text of each m_apps entry, built once per catalog
    // load so typing only scans, never re-folds or re-joins.
    std::vector<std::string> m_searchHaystacks;
    std::vector<InstalledApp> m_installedApps;
    std::vector<InstalledApp> m_updates;
    uint64_t m_installedGeneration = 0;
    uint64_t m_updatesGeneration = 0;
    bool m_updatesInjected = false;
    // A batch of updates runs one at a time; a failure stops it.
    struct UpdateBatch
    {
        std::vector<InstalledApp> queue;
        size_t index = 0;
        bool running = false;
        int succeeded = 0;
    };
    UpdateBatch m_batch;
    // Hands the next batch item to the event loop: the previous item ends
    // inside the process callback that the next install replaces.
    std::unique_ptr<Lingmo::base::Timer> m_batchTimer;
    std::unique_ptr<Lingmo::ui::ConfirmDialog> m_confirm;
    std::vector<App> m_flatpakApps;
    std::vector<App> m_officialApps;
    std::vector<App> m_debianApps;
    std::map<std::string, std::string> m_flatpakSizes;
    bool m_flatpakRead = false;
    bool m_aptRead = false;
    std::map<std::string, std::vector<App>> m_catalogCache;
    std::set<std::string> m_seenApps;

    bool m_offline = false;
    uint64_t m_requestId = 0;
    App m_currentApp;
    std::string m_searchQuery;

    std::unique_ptr<Lingmo::base::Process> m_installProcess;
    std::unique_ptr<Lingmo::base::Process> m_installedQuery;
    std::unique_ptr<Lingmo::base::Process> m_uninstallProcess;
    std::unique_ptr<Lingmo::base::Process> m_flatpakQuery;
    std::unique_ptr<Lingmo::base::Process> m_updatesQuery;
    std::unique_ptr<Lingmo::base::Process> m_flatpakSizeQuery;
    // The `apt-get update` run of "Get updates", then the flatpak metadata
    // refresh reuses m_updatesQuery; both finish before the list reloads.
    std::unique_ptr<Lingmo::base::Process> m_refreshProcess;

    // One place holds everything about the install in flight: its identity,
    // its progress, the pause/cancel flags, the download handle, and a token
    // that makes stale async callbacks harmless. The terminal outcome stays
    // after `running` goes false so a page change can restore the caption.
    enum class InstallOutcome { None, Complete, Failed, Cancelled };
    struct InstallState
    {
        std::string package;
        std::string name;
        double progress = kProgressHidden;  // 0..1, busy, or hidden
        std::string phase;                 // the caption under the bar
        std::string pausedPhase;           // the phase to put back on resume
        bool running = false;
        bool paused = false;
        int downloadId = 0;   // the client's handle, 0 while installing
        uint64_t token = 0;   // guards the finished callbacks
        InstallOutcome outcome = InstallOutcome::None;
        std::string outcomeText;
        // A running update (not a fresh install), and whether a batch owns it.
        bool update = false;
        bool controllable = true;
    };
    InstallState m_install;
    uint64_t m_installToken = 0;

    // Starts a fresh install and invalidates every callback of the old one.
    uint64_t beginInstall(const std::string& package, const std::string& name, double progress,
                          const std::string& phase, bool controllable = true);
    bool installCurrent(uint64_t token) const;
    // Whether the install's caption (running phase or final outcome) should
    // win over a "Loading…" note for this application's detail page.
    bool installOwnsCaption(const std::string& package) const;
    void setInstallRunningProgress(double progress);
    void endInstall(InstallOutcome outcome, const std::string& caption);
    void finishInstall(uint64_t token, bool ok, const std::string& error);
    // Restores a running install, or its final caption, onto the detail page.
    void restoreInstallStateToDetail();

    // A download or install in flight, shown in the title bar's transfers.
    struct Transfer
    {
        std::string package;
        std::string name;
        double progress = 0;          // 0..1, unknown while a request is pending
        bool busy = true;             // still waiting, no progress yet
        std::uint64_t downloaded = 0; // bytes so far
        std::uint64_t total = 0;      // bytes total, 0 when unknown
        double bytesPerSecond = 0;    // transfer rate, 0 when unknown
    };
    std::vector<Transfer> m_transfers;
    void upsertTransfer(const std::string& package, const std::string& name, double progress, bool busy);
    // Updates the byte counts and rate of an in-flight transfer, from the
    // download's structured progress.
    void upsertTransferBytes(const std::string& package, std::uint64_t downloaded, std::uint64_t total,
                             double bytesPerSecond);
    void removeTransfer(const std::string& package);
    void refreshTransfers();

    std::unique_ptr<Lingmo::ui::Menu> m_localMenu;
    std::unique_ptr<Lingmo::ui::AboutDialog> m_about;
    std::unique_ptr<GlobalMenu> m_globalMenu;
    std::unique_ptr<SystemTray> m_tray;
    std::unique_ptr<Lingmo::ui::Toast> m_toast;
    Lingmo::base::Subscription m_menuAvailability;
    Lingmo::base::Subscription m_registryRefresh;
    // Reads the archives' indexes while the window is opening: they are large
    // and the first page would otherwise wait for them.
    std::thread m_aptWarmup;
};

} // namespace AppStore

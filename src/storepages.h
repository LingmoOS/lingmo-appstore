// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "storeviews.h"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace Lingmo::ui {
class SearchField;
}

namespace AppStore {

// The front page: a featured application, two highlights and a run of
// editors' picks.
class DiscoverPage final : public ScrollPage
{
public:
    explicit DiscoverPage(CatalogClient& client);

    std::function<void(const App&)> onOpen;
    std::function<void(const App&)> onAction;
    std::function<std::string(const App&)> actionLabel;
    std::function<void()> onRetry;
    void setApps(std::vector<App> apps);
    void setStatus(std::string text);
    // Shows the Retry action beside a failed load's status, wired to onRetry.
    void setRetryVisible(bool visible);
    // A running install's progress, shown on the matching list row.
    void setInstallProgress(const std::string& package, double progress);
    void refreshActions();

private:
    class FeatureRow;
    HeroCard* m_hero;
    FeatureRow* m_features;
    SectionHeader* m_heading;
    AppListBlock* m_list;
    StatusLine* m_status;
    std::vector<App> m_apps;
};

// Every category, then a short selection from the catalog.
class CategoriesPage final : public ScrollPage
{
public:
    explicit CategoriesPage(CatalogClient& client);

    std::function<void(const App&)> onOpen;
    std::function<void(const App&)> onAction;
    std::function<void(const std::string&)> onCategory;
    std::function<std::string(const App&)> actionLabel;
    void setFeatured(std::vector<App> apps);
    void setInstallProgress(const std::string& package, double progress);
    void refreshActions();

private:
    CategoryGrid* m_grid;
    SectionHeader* m_heading;
    AppListBlock* m_list;
};

// A section of the catalog: applications of one or more categories.
class BrowsePage final : public ScrollPage
{
public:
    explicit BrowsePage(CatalogClient& client);

    std::function<void(const App&)> onOpen;
    std::function<void(const App&)> onAction;
    std::function<std::string(const App&)> actionLabel;
    std::function<void()> onRetry;
    void setApps(std::vector<App> apps);
    void setStatus(std::string text);
    void setRetryVisible(bool visible);
    void setInstallProgress(const std::string& package, double progress);
    void refreshActions();

private:
    class Pager;

    // Shows one page of the applications; the count above it is always the
    // number of all of them.
    void applyPage();

    AppListBlock* m_list;
    Lingmo::ui::Label* m_count;
    Pager* m_pager;
    StatusLine* m_status;
    std::vector<App> m_apps;
    size_t m_page = 0;
    size_t m_pageSize = 12;
};

// The applications the repositories carry a newer version of, with a single
// update action and one for all of them.
class UpdatesPage final : public Lingmo::ui::View
{
public:
    UpdatesPage();

    std::function<void(const InstalledApp&)> onUpdate;
    std::function<void()> onUpdateAll;
    // Refresh the apt and Flatpak indexes before checking again, so the list
    // is not limited to the indexes already on disk.
    std::function<void()> onGetUpdates;
    std::function<void(const InstalledApp&)> onOpen;
    std::function<void()> onRetry;

    void setApps(std::vector<InstalledApp> apps);
    void setStatus(std::string text);
    void setRetryVisible(bool visible);
    void setBusy(bool busy);
    void setProgress(const std::string& package, double progress);

protected:
    void layout() override;

private:
    class Row;
    Lingmo::ui::Label* m_count;
    Lingmo::ui::Button* m_getUpdates;
    Lingmo::ui::Button* m_updateAll;
    StatusLine* m_status;
    Lingmo::ui::Label* m_empty;
    Lingmo::ui::ListView* m_list;
    std::vector<InstalledApp> m_apps;
    std::map<std::string, double> m_displays;
    std::string m_busyPackage;
    bool m_busy = false;
};

// The results of a catalog search, two cards to a row.
class ResultsPage final : public Lingmo::ui::View
{
public:
    explicit ResultsPage(CatalogClient& client);
    ~ResultsPage() override;

    std::function<void(const App&)> onOpen;
    std::function<void(const App&)> onAction;
    std::function<void()> onRetry;
    std::function<std::string(const App&)> actionLabel;
    void setQuery(std::string query);
    void setApps(std::vector<App> apps);
    void setStatus(std::string text);
    void setRetryVisible(bool visible);
    void refreshActions();
    // A running install's progress, shown on the matching result card.
    void setInstallProgress(const std::string& package, double progress);
    const std::string& query() const { return m_query; }
    size_t count() const { return m_apps.size(); }

protected:
    void layout() override;

private:
    CatalogClient& m_client;
    Lingmo::ui::ListView* m_list;
    Lingmo::ui::Label* m_summary;
    Lingmo::ui::Label* m_empty;
    StatusLine* m_status;
    std::vector<App> m_apps;
    std::map<std::string, double> m_displays;
    std::string m_query;
    bool m_compact = false;
    std::shared_ptr<int> m_alive = std::make_shared<int>(0);
};

// One application: its icon and name, the facts strip, what is new and the
// screenshots.
class DetailPage final : public Lingmo::ui::View
{
public:
    explicit DetailPage(CatalogClient& client);
    ~DetailPage() override;

    std::function<void()> onInstall;
    // Pause/resume and cancel the running install.
    std::function<void()> onPause;
    std::function<void()> onResume;
    std::function<void()> onCancel;
    // Start and remove an application that is installed already.
    std::function<void()> onOpen;
    std::function<void()> onUninstall;
    void setApp(const App& app, const std::string& server);
    // The primary button becomes Open for an installed, launchable application;
    // the separate block below the header only offers Uninstall.
    void setLibraryActions(bool installed, bool launchable);
    // The install button's resting offer: a fresh install, an upgrade, or
    // already installed. The label is the button's text.
    void setInstallOffer(InstallButton::Mode mode, std::string label);
    void setInstallEnabled(bool enabled);
    // The phase caption below the button: "Downloading…", "Installing…",
    // "Installation complete." or "Installation failed.", empty to hide it.
    void setInstallPhase(std::string text);
    // The bar below the button, from 0 to 1; negative hides it.
    void setInstallProgress(double progress);
    // While an install runs the single button becomes its control: pause or
    // resume in the main area, cancel in the strip at its right.
    void setInstallRunning(bool running);
    void setInstallControllable(bool controllable);
    void setInstallPaused(bool paused);
    void scrollToTop();

protected:
    void layout() override;

private:
    CatalogClient& m_client;
    class Header;
    class LibraryActions;
    Lingmo::ui::ScrollView* m_scroll;
    ScrollPage::Body* m_body;
    Header* m_header;
    LibraryActions* m_actions;
    StatsStrip* m_strip;
    TextSection* m_changes;
    TextSection* m_whatsNew;
    InfoSection* m_info;
    SectionHeader* m_previewHeading;
    ScreenshotStrip* m_screenshots;
    std::shared_ptr<int> m_alive = std::make_shared<int>(0);
};

// The applications installed on this system, with their removal action.
class InstalledPage final : public Lingmo::ui::View
{
public:
    InstalledPage();

    std::function<void(const InstalledApp&)> onOpen;
    std::function<void(const InstalledApp&)> onUpdate;
    std::function<void(const std::string&, Source)> onUninstall;
    void setApps(std::vector<InstalledApp> apps);
    void setStatus(std::string text);
    // The application with an operation in flight: its row's actions are
    // disabled and its note reads the phase.
    void setBusy(std::string package, std::string phase);

protected:
    void layout() override;

private:
    void applyFilter();

    Lingmo::ui::Label* m_count;
    Lingmo::ui::SearchField* m_search;
    StatusLine* m_status;
    Lingmo::ui::Label* m_empty;
    Lingmo::ui::ListView* m_list;
    std::vector<InstalledApp> m_allApps;
    std::vector<InstalledApp> m_apps;
    std::string m_busyPackage;
    std::string m_busyPhase;
    bool m_compact = false;
};

} // namespace AppStore

// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "appwindow.h"

#include "appstream.h"
#include "apt.h"
#include "flatpak.h"
#include "storepages.h"

#include "base/application_registry.h"
#include "base/desktop_entry.h"
#include "base/i18n.h"
#include "base/json.h"
#include "base/paths.h"
#include "base/process.h"

#include "ui/about_dialog.h"
#include "ui/application.h"
#include "ui/color_id.h"
#include "ui/color_mixer.h"
#include "ui/color_provider.h"
#include "ui/dialog_window.h"
#include "ui/drop_down_popup.h"
#include "ui/header_button.h"
#include "ui/keys.h"
#include "ui/label.h"
#include "ui/menu.h"
#include "ui/navigation_buttons.h"
#include "ui/painter.h"
#include "ui/progress_bar.h"
#include "ui/search_field.h"
#include "ui/sidebar.h"
#include "ui/theme.h"
#include "ui/toast.h"
#include "ui/window_header.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace Lingmo::ui;

namespace AppStore {
namespace {

constexpr double kSidebarWidth = 232;
constexpr double kSidebarNarrowWidth = 60;
// Below this overall window width the sidebar collapses to an icon strip.
constexpr double kSidebarCollapseThreshold = 1060;
constexpr double kHeaderHeight = 48;
constexpr double kPagePadding = 34;
// The XF86Back / XF86Forward keys, bound as the settings window binds them.
constexpr uint32_t kBackKey = 0x1008ff26;
constexpr uint32_t kForwardKey = 0x1008ff27;

std::string tr(const char* text) { return Lingmo::I18n::tr(text); }

std::string folded(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}

// The folded text an application is matched on: its name, package, summary,
// developer and tags. Built once per catalog load so typing only scans.
std::string searchHaystack(const App& app)
{
    return folded(app.name + " " + app.package + " " + app.description + " " + app.author + " " + app.tags);
}

// The sidebar's first-level destinations. Sections that stand for a group of
// catalog categories carry their keys; Discover and Categories browse all of
// them. `group` is the sidebar's heading above a run of entries; the first
// entry of a group carries it, the rest repeat an empty heading to stay with it.
struct Section
{
    const char* id;
    const char* title;
    const char* icon;
    const char* group;
    std::vector<const char*> keys;
};

const std::vector<Section>& sections()
{
    static const std::vector<Section> values = {
        {"discover", Lingmo::I18n::trNoop("Discover"), "starred-symbolic", Lingmo::I18n::trNoop("Browse"), {}},
        {"categories", Lingmo::I18n::trNoop("Categories"), "view-grid-symbolic", "", {}},
        {"create", Lingmo::I18n::trNoop("Create"), "applications-graphics-symbolic", Lingmo::I18n::trNoop("Categories"), {"image_graphics", "music", "video"}},
        {"work", Lingmo::I18n::trNoop("Work"), "applications-office-symbolic", "", {"office", "reading"}},
        {"play", Lingmo::I18n::trNoop("Games"), "applications-games-symbolic", "", {"games"}},
        {"develop", Lingmo::I18n::trNoop("Develop"), "applications-development-symbolic", "", {"development"}},
        {"updates", Lingmo::I18n::trNoop("Updates"), "system-software-update-symbolic", Lingmo::I18n::trNoop("Manage"), {}},
        {"installed", Lingmo::I18n::trNoop("Installed"), "applications-system-symbolic", "", {}},
    };
    return values;
}

const Section* sectionById(const std::string& id)
{
    for (const Section& section : sections())
        if (id == section.id) return &section;
    return nullptr;
}

std::vector<std::string> allCategoryKeys()
{
    std::vector<std::string> keys;
    for (const Category& category : categories())
        if (*category.key) keys.emplace_back(category.key);
    return keys;
}

// “query” 的结果 / “query” results.
std::string resultsTitle(const std::string& query)
{
    if (query.empty()) return tr("Search results");
    return std::string("\u201c") + query + "\u201d" + tr(" results");
}

// Appends a failed install's diagnostics to the store's log, so the user can
// inspect why an installation failed. The file lives in the cache directory,
// the store's own space.
void logInstallFailure(const std::string& package, const std::string& detail)
{
    try {
        const std::filesystem::path directory =
            std::filesystem::path(Lingmo::base::paths::cacheHome()) / "lingmo-appstore";
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        if (error) return;
        std::ofstream log(directory / "install.log", std::ios::app);
        if (!log) return;
        const std::time_t now = std::time(nullptr);
        char stamp[32];
        std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", std::localtime(&now));
        log << "[" << stamp << "] " << package << ": " << (detail.empty() ? std::string{"failed"} : detail) << "\n";
    } catch (...) {
    }
}

// The same application is often published by more than one catalog: keep the
// entry that came first and fold the other origins into it.
void mergeByPackage(std::vector<App>& apps)
{
    std::map<std::string, size_t> seen;
    std::vector<App> merged;
    merged.reserve(apps.size());
    for (App& app : apps) {
        const auto found = seen.find(app.package);
        if (found == seen.end()) {
            seen.emplace(app.package, merged.size());
            merged.push_back(std::move(app));
            continue;
        }
        App& kept = merged[found->second];
        for (const Source source : app.sources)
            if (std::find(kept.sources.begin(), kept.sources.end(), source) == kept.sources.end())
                kept.sources.push_back(source);
        if (kept.version.empty()) kept.version = app.version;
        if (kept.description.empty()) kept.description = app.description;
        if (kept.iconUrl.empty()) kept.iconUrl = app.iconUrl;
    }
    apps = std::move(merged);
}

} // namespace

// SidebarPane

// The title bar's own content: the local menu button at the sidebar's edge,
// the rest of the bar left for dragging and the window controls.
class HeaderContent final : public View
{
public:
    explicit HeaderContent(std::function<void(View*)> openMenu)
        : m_menu(addChild<HeaderButton>("menu", 30))
        , m_openMenu(std::move(openMenu))
    {
        m_menu->setGlyph("menu", 16);
        m_menu->setToolTip(tr("Application menu"));
        m_menu->onClicked = [this] {
            if (m_openMenu) m_openMenu(m_menu);
        };
    }

    void setMenuVisible(bool visible)
    {
        m_menu->setVisible(visible);
        requestLayout();
    }

    // The sidebar's current width, so the menu button tracks its right edge
    // (and centres in the strip when the sidebar collapses).
    void setSidebarWidth(double width)
    {
        if (width == m_sidebarWidth)
            return;
        m_sidebarWidth = width;
        requestLayout();
    }

    HeaderButton* menuButton() const { return m_menu; }

protected:
    void layout() override
    {
        const double x = m_sidebarWidth < kSidebarWidth
                             ? std::round((m_sidebarWidth - 30) / 2)
                             : kSidebarWidth - 44;
        m_menu->setGeometry({x, std::round((localRect().height - 30) / 2), 30, 30});
    }

private:
    HeaderButton* m_menu;
    std::function<void(View*)> m_openMenu;
    double m_sidebarWidth = kSidebarWidth;
};

class SidebarPane final : public View
{
public:
    explicit SidebarPane(std::function<void(const std::string&)> activated)
        : m_appName(addChild<Label>(tr("App Store")))
        , m_search(addChild<SearchField>(tr("Search")))
        , m_list(addChild<SidebarList>())
        , m_activated(std::move(activated))
    {
        setName("sidebarPane");
        m_appName->setName("windowTitle");
        m_appName->setFontSize(15);
        m_appName->setWeight(650);
        m_appName->setColor(ColorRecipe(ColorId::Text));
        m_search->setName("sidebarSearch");
        m_search->setFrameVisible(true);
        m_list->setName("sidebarNavigation");

        std::vector<SidebarList::Entry> entries;
        for (const Section& section : sections()) {
            SidebarList::Entry entry{section.id, tr(section.title), section.icon, tr(section.group)};
            entries.push_back(std::move(entry));
        }
        m_list->setEntries(std::move(entries));
        // The entries' own glyph in the theme's colour, not the SDK's tile; and
        // no tooltip, as the label is always in view.
        for (const auto& child : m_list->children()) {
            if (auto* item = dynamic_cast<SidebarItem*>(child.get())) {
                item->setIconBackgroundVisible(false);
                item->setToolTip({});
            }
        }
        m_list->onActivated = [this](const std::string& id) {
            if (m_activated) m_activated(id);
        };
    }

    SearchField* search() const { return m_search; }
    SidebarList* list() const { return m_list; }

    void setCurrent(const std::string& id) { m_list->setCurrent(id); }

    void setSearchText(std::string text) { m_search->setText(std::move(text)); }
    std::string searchText() const { return m_search->text(); }

    // Narrow-window mode: the pane shrinks to a strip of icons; the app title
    // and search box hide, and the list collapses to icons with tooltips.
    void setCollapsed(bool collapsed)
    {
        if (collapsed == m_collapsed)
            return;
        m_collapsed = collapsed;
        m_appName->setVisible(!collapsed);
        m_search->setVisible(!collapsed);
        m_list->setCollapsed(collapsed);
        requestLayout();
    }

protected:
    void layout() override
    {
        const RectF r = localRect();
        const double inset = 22;
        m_appName->setGeometry({inset, 16, std::max(0.0, r.width - 2 * inset), 22});
        m_search->setGeometry({14, 52, std::max(0.0, r.width - 28), 30});
        // Expanded, the list starts under the search; collapsed, it starts at
        // the top since the title and search are hidden.
        const double navTop = m_collapsed ? 16 : 96;
        const double listWidth = std::max(0.0, r.width - 20);
        m_list->setGeometry({10, navTop, listWidth, m_list->heightForWidth(listWidth)});
    }

private:
    Label* m_appName;
    SearchField* m_search;
    SidebarList* m_list;
    std::function<void(const std::string&)> m_activated;
    bool m_collapsed = false;
};

// Root

// One running transfer in the title bar's bubble: the application's name and
// its progress, a spinner while it is still being requested.
class TransferRow final : public View
{
public:
    TransferRow(std::string name)
        : m_name(addChild<Label>(std::move(name)))
        , m_status(addChild<Label>())
        , m_spinner(addChild<BusyIndicator>())
        , m_bar(addChild<ProgressBar>())
    {
        m_name->setElide(Label::Elide::Right);
        m_name->setFontSize(13);
        m_status->setElide(Label::Elide::Right);
        m_status->setFontSize(11);
        m_status->setColor(ColorRecipe(ColorId::DisabledText));
        m_spinner->setVisible(false);
        m_bar->setValue(0);
    }

    void setNameText(std::string name) { m_name->setText(std::move(name)); }
    void setBusy(bool busy)
    {
        m_spinner->setRunning(busy);
        m_spinner->setVisible(busy);
        m_bar->setVisible(!busy);
        m_bar->setIndeterminate(busy);
        if (busy) m_status->setText(tr("Waiting…"));
        requestLayout();
    }
    void setProgress(double progress) { m_bar->setValue(progress); }
    // The byte counts and rate of the download, shown beside the bar.
    void setProgressInfo(std::uint64_t downloaded, std::uint64_t total, double bytesPerSecond)
    {
        std::string text = formatBytes(downloaded);
        if (total > 0) text += " / " + formatBytes(total);
        if (bytesPerSecond > 0) text += "  ·  " + formatBytes(static_cast<std::uint64_t>(bytesPerSecond)) + "/s";
        m_status->setText(std::move(text));
    }

    SizeF sizeHint() const override { return {220, 48}; }

protected:
    void layout() override
    {
        const RectF r = localRect();
        m_name->setGeometry({12, 4, r.width - 24, 18});
        if (m_spinner->isVisible()) {
            m_spinner->setGeometry({12, 26, 16, 16});
            m_status->setGeometry({34, 26, r.width - 46, 16});
        } else {
            m_bar->setGeometry({12, 30, r.width - 24, 4});
            m_status->setGeometry({12, 36, r.width - 24, 14});
        }
    }

private:
    static std::string formatBytes(std::uint64_t bytes)
    {
        const char* units[] = {"B", "KB", "MB", "GB"};
        double value = static_cast<double>(bytes);
        int unit = 0;
        while (value >= 1024.0 && unit < 3) {
            value /= 1024.0;
            ++unit;
        }
        char buffer[32];
        if (unit == 0) std::snprintf(buffer, sizeof(buffer), "%llu %s", static_cast<unsigned long long>(bytes), units[unit]);
        else std::snprintf(buffer, sizeof(buffer), "%.1f %s", value, units[unit]);
        return buffer;
    }

    Label* m_name;
    Label* m_status;
    BusyIndicator* m_spinner;
    ProgressBar* m_bar;
};

// The transfers bubble's body: a fixed-size plate that reports its size, so
// the popup sizes itself to it even when it only carries a single empty label.
class TransfersBody final : public View
{
public:
    void setBodySize(SizeF size)
    {
        m_size = size;
        requestLayout();
    }

    SizeF sizeHint() const override { return m_size; }
    double heightForWidth(double width) const override
    {
        (void)width;
        return m_size.height;
    }

private:
    SizeF m_size;
};

class AppWindow::Root final : public View
{
public:
    explicit Root(AppWindow& owner)
        : m_owner(owner)
        , m_sidebar(addChild<SidebarPane>([this](const std::string& id) {
            if (onSectionActivated) onSectionActivated(id);
        }))
        , m_content(addChild<View>())
        , m_windowHeader(addChild<WindowHeader>(kHeaderHeight))
        , m_headerContent(m_windowHeader->setContent<HeaderContent>([this](View* anchor) {
            if (onMenu) onMenu(anchor);
        }))
        // The title bar owns the pointer over the whole header, so the buttons
        // that live on it are its siblings above it, not the content's below:
        // a press on the plate must reach the button, not start a window move.
        , m_headerOverlay(addChild<View>())
        , m_navigation(m_headerOverlay->addChild<NavigationButtons>(30, 16))
        , m_title(m_headerOverlay->addChild<Label>())
        , m_downloads(m_headerOverlay->addChild<DownloadsButton>())
        , m_refresh(m_headerOverlay->addChild<HeaderButton>(std::string{}, 30))
        , m_discover(m_content->addChild<DiscoverPage>(owner.m_client))
        , m_browse(m_content->addChild<BrowsePage>(owner.m_client))
        , m_categories(m_content->addChild<CategoriesPage>(owner.m_client))
        , m_results(m_content->addChild<ResultsPage>(owner.m_client))
        , m_detail(m_content->addChild<DetailPage>(owner.m_client))
        , m_installed(m_content->addChild<InstalledPage>())
        , m_updatesPage(m_content->addChild<UpdatesPage>())
    {
        setName("root");
        m_windowHeader->setName("windowHeader");
        m_windowHeader->setButtonMargin(4);
        m_windowHeader->setButtonsCentered(true);
        m_content->setName("contentPane");
        m_headerOverlay->setName("headerOverlay");

        // Back and forward share one plate, the way the settings window's
        // header carries them: one control, not two.
        m_navigation->setName("navigationButtons");
        m_navigation->back()->setName("backButton");
        m_navigation->back()->setToolTip(tr("Back"));
        m_navigation->back()->onClicked = [this] {
            if (onBack) onBack();
        };
        m_navigation->forward()->setName("forwardButton");
        m_navigation->forward()->setToolTip(tr("Forward"));
        m_navigation->forward()->onClicked = [this] {
            if (onForward) onForward();
        };
        m_title->setName("pageTitle");
        m_title->setFontSize(26);
        m_title->setWeight(650);
        m_title->setElide(Label::Elide::Right);
        m_refresh->setName("refreshButton");
        m_refresh->setGlyph("refresh", 16);
        m_refresh->setToolTip(tr("Refresh applications"));
        m_refresh->onClicked = [this] {
            if (onRefresh) onRefresh();
        };
        m_downloads->setName("downloadsButton");
        m_downloads->setToolTip(tr("Downloads and installations"));
        m_downloads->onClicked = [this] { toggleTransfers(); };
        m_headerContent->menuButton()->setName("menuButton");
        m_discover->onOpen = [this](const App& app) {
            if (onOpenApp) onOpenApp(app);
        };
        m_browse->onOpen = [this](const App& app) {
            if (onOpenApp) onOpenApp(app);
        };
        m_categories->onOpen = [this](const App& app) {
            if (onOpenApp) onOpenApp(app);
        };
        m_categories->onCategory = [this](const std::string& key) {
            if (onOpenCategory) onOpenCategory(key);
        };
        m_results->onOpen = [this](const App& app) {
            if (onOpenApp) onOpenApp(app);
        };
        m_detail->onInstall = [this] { m_owner.installCurrentApp(); };
        m_detail->onPause = [this] { m_owner.pauseInstall(); };
        m_detail->onResume = [this] { m_owner.resumeInstall(); };
        m_detail->onCancel = [this] { m_owner.cancelInstall(); };
        m_detail->onOpen = [this] { m_owner.openCurrentApp(); };
        m_detail->onUninstall = [this] { m_owner.uninstallCurrentApp(); };
        m_installed->onUninstall = [this](const std::string& package, Source source) {
            if (onUninstall) onUninstall(package, source);
        };
        m_installed->onOpen = [this](const InstalledApp& app) { m_owner.launchInstalled(app); };
        m_installed->onUpdate = [this](const InstalledApp& app) { m_owner.updatePackage(app); };
        m_updatesPage->onUpdate = [this](const InstalledApp& app) { m_owner.updatePackage(app); };
        m_updatesPage->onUpdateAll = [this] { m_owner.updateAll(); };
        m_updatesPage->onGetUpdates = [this] { m_owner.getUpdates(); };
        m_updatesPage->onOpen = [this](const InstalledApp& app) { m_owner.launchInstalled(app); };
        m_updatesPage->onRetry = [this] { m_owner.loadUpdates(); };
        m_results->onRetry = [this] { m_owner.searchAll(m_owner.m_searchQuery); };

        // The rows of every catalog page name the install state of an
        // application, so an installed one stops offering to install.
        const auto actionLabel = [this](const App& app) { return m_owner.installLabelFor(app); };
        const auto action = [this](const App& app) { m_owner.activateAppAction(app); };
        m_discover->onAction = action;
        m_categories->onAction = action;
        m_browse->onAction = action;
        m_results->onAction = action;
        m_discover->onRetry = [this] { m_owner.refresh(); };
        m_browse->onRetry = [this] { m_owner.refresh(); };
        m_discover->actionLabel = actionLabel;
        m_categories->actionLabel = actionLabel;
        m_browse->actionLabel = actionLabel;
        m_results->actionLabel = actionLabel;

        m_rootSearch = m_sidebar->search();
        m_rootSearch->onTextChanged = [this] {
            m_owner.applySearch(m_rootSearch->text());
        };
        m_rootSearch->onAccepted = [this] {
            m_owner.searchAll(m_rootSearch->text());
        };
        showOnly(m_discover);
        setNavigation(false, false);
    }

    std::function<void(const std::string&)> onSectionActivated;
    std::function<void(const App&)> onOpenApp;
    std::function<void(const std::string&)> onOpenCategory;
    std::function<void()> onBack;
    std::function<void()> onForward;
    std::function<void()> onRefresh;
    std::function<void(View*)> onMenu;
    std::function<void(const std::string&, Source)> onUninstall;

    void present(Page page, std::string title)
    {
        m_page = page;
        m_title->setText(std::move(title));
        // The detail page names the application in its own header.
        m_title->setVisible(page != Page::Detail);
        switch (page) {
        case Page::Discover: showOnly(m_discover); break;
        case Page::Categories: showOnly(m_categories); break;
        case Page::Section: showOnly(m_browse); break;
        case Page::Results: showOnly(m_results); break;
        case Page::Detail: showOnly(m_detail); break;
        case Page::Installed: showOnly(m_installed); break;
        case Page::Updates: showOnly(m_updatesPage); break;
        }
        requestLayout();
        requestPaint();
    }

    // The pair stays on the plate and dims where a direction has nowhere to go,
    // so the header never shifts as the history grows.
    void setNavigation(bool back, bool forward)
    {
        if (m_navigation->back()->isEnabled() != back) m_navigation->back()->setEnabled(back);
        if (m_navigation->forward()->isEnabled() != forward) m_navigation->forward()->setEnabled(forward);
        requestPaint();
    }

    void setSidebarCurrent(const std::string& id) { m_sidebar->setCurrent(id); }
    void setSearchText(const std::string& text) { m_sidebar->setSearchText(text); }
    void focusSearch() { m_rootSearch->setFocus(); }
    std::string searchText() const { return m_sidebar->searchText(); }

    void setBrowseApps(Page page, const std::vector<App>& apps)
    {
        if (page == Page::Discover) m_discover->setApps(apps);
        else if (page == Page::Section) m_browse->setApps(apps);
        else if (page == Page::Categories) m_categories->setFeatured(apps);
        requestLayout();
    }

    void setStatus(Page page, const std::string& text)
    {
        if (page == Page::Discover) m_discover->setStatus(text);
        else if (page == Page::Section) m_browse->setStatus(text);
        else if (page == Page::Results) m_results->setStatus(text);
    }

    void setStatusRetry(Page page, bool visible)
    {
        if (page == Page::Discover) m_discover->setRetryVisible(visible);
        else if (page == Page::Section) m_browse->setRetryVisible(visible);
    }

    void setResults(const std::string& query, const std::vector<App>& apps, const std::string& status)
    {
        m_results->setQuery(query);
        m_results->setApps(apps);
        m_results->setStatus(status);
        requestLayout();
    }

    void showDetail(const App& app)
    {
        m_detail->setApp(app, defaultServerUrl());
        m_detail->setInstallOffer(m_owner.installModeFor(app), detailInstallLabel(app));
        refreshLibraryActions();
        m_owner.restoreInstallStateToDetail();
        m_detail->scrollToTop();
        requestLayout();
    }

    void refreshLibraryActions()
    {
        const InstalledApp* installed = m_owner.installedAppFor(m_owner.m_currentApp.package);
        m_detail->setLibraryActions(installed != nullptr, installed != nullptr && !installed->desktopId.empty());
    }

    std::string detailInstallLabel(const App& app)
    {
        // The detail page's primary action closes the installation loop:
        // Install/Update while possible, Open once the application is usable.
        // Catalog rows still say Installed because activating a row opens the
        // application's page rather than the application itself.
        if (m_owner.installModeFor(app) == InstallButton::Mode::Installed) {
            const InstalledApp* installed = m_owner.installedAppFor(app.package);
            if (installed && !installed->desktopId.empty()) return tr("Open");
        }
        return m_owner.installLabelFor(app);
    }

    // Re-reads what every catalog row offers after the installed set changed.
    void refreshCatalogActions()
    {
        m_discover->refreshActions();
        m_categories->refreshActions();
        m_browse->refreshActions();
        m_results->refreshActions();
        if (m_page == Page::Detail) refreshInstallOffer();
    }

    // Re-reads the install state for the application the detail page is
    // showing, after the installed set changed.
    void refreshInstallOffer()
    {
        m_detail->setInstallOffer(m_owner.installModeFor(m_owner.m_currentApp), detailInstallLabel(m_owner.m_currentApp));
        refreshLibraryActions();
        // setOffer clears the caption; put a running or finished install back.
        m_owner.restoreInstallStateToDetail();
    }

    void setInstallEnabled(bool enabled) { m_detail->setInstallEnabled(enabled); }
    void setInstallPhase(const std::string& text) { m_detail->setInstallPhase(text); }
    void setInstallProgress(double progress) { m_detail->setInstallProgress(progress); }
    void setInstallRunning(bool running) { m_detail->setInstallRunning(running); }
    void setInstallControllable(bool controllable) { m_detail->setInstallControllable(controllable); }
    void setInstallPaused(bool paused) { m_detail->setInstallPaused(paused); }

    // Pushes the running install's progress to the rows that show its package,
    // across every page that has a list of applications.
    void broadcastInstallProgress(const std::string& package, double progress)
    {
        m_discover->setInstallProgress(package, progress);
        m_browse->setInstallProgress(package, progress);
        m_categories->setInstallProgress(package, progress);
        m_results->setInstallProgress(package, progress);
        m_updatesPage->setProgress(package, progress);
    }

    // The title bar's transfers button: the overall progress and how many are
    // in flight.
    void setTransfers(double progress, int count)
    {
        m_downloads->setActiveCount(count);
        m_downloads->setProgress(count > 0 ? progress : -1);
        requestPaint();
    }

    // The transfers bubble: the running downloads and installs, each leading
    // back to its application.
    void toggleTransfers()
    {
        if (m_transfersPopup && m_transfersPopup->isOpen()) {
            m_transfersPopup->close();
            return;
        }
        if (!m_transfersPopup) m_transfersPopup = std::make_unique<DropDownPopup>();
        const std::vector<AppWindow::Transfer> transfers = m_owner.m_transfers;
        auto body = std::make_unique<TransfersBody>();
        body->setName("transfersList");
        const double rowHeight = 48;
        if (transfers.empty()) {
            auto* empty = body->addChild<Label>(tr("No downloads or installations in progress."));
            empty->setFontSize(13);
            empty->setColor(ColorRecipe(ColorId::DisabledText));
            empty->setGeometry({12, 10, 220, 18});
            body->setBodySize({244, 38});
        } else {
            double y = 6;
            for (const AppWindow::Transfer& transfer : transfers) {
                auto* row = body->addChild<TransferRow>(transfer.name);
                row->setBusy(transfer.busy);
                if (!transfer.busy) {
                    row->setProgress(transfer.progress);
                    row->setProgressInfo(transfer.downloaded, transfer.total, transfer.bytesPerSecond);
                }
                row->setGeometry({0, y, 232, rowHeight});
                y += rowHeight;
            }
            body->setBodySize({232, y + 6});
        }
        m_transfersPopup->setContentView(std::move(body));
        m_transfersPopup->popupFor(m_downloads, 4);
    }

    void setInstalled(const std::vector<InstalledApp>& apps) { m_installed->setApps(apps); }
    void setInstalledStatus(const std::string& text) { m_installed->setStatus(text); }
    void setInstalledBusy(const std::string& package, const std::string& phase)
    {
        m_installed->setBusy(package, phase);
    }
    void setUpdates(const std::vector<InstalledApp>& apps) { m_updatesPage->setApps(apps); }
    void setUpdatesStatus(const std::string& text) { m_updatesPage->setStatus(text); }
    void setUpdatesRetry(bool visible) { m_updatesPage->setRetryVisible(visible); }
    void setUpdatesBusy(bool busy) { m_updatesPage->setBusy(busy); }
    void setResultsRetry(bool visible) { m_results->setRetryVisible(visible); }

    void setLocalMenuVisible(bool visible)
    {
        m_headerContent->setMenuVisible(visible);
        requestLayout();
    }

protected:
    void layout() override
    {
        const RectF r = localRect();
        // Collapse the sidebar to an icon strip when the window narrows, so the
        // content keeps its room; expand it again once there is space.
        const bool narrow = r.width < kSidebarCollapseThreshold;
        if (narrow != m_narrow) {
            m_narrow = narrow;
            m_sidebar->setCollapsed(narrow);
        }
        m_sidebarWidth = narrow ? kSidebarNarrowWidth : kSidebarWidth;
        m_sidebar->setGeometry({0, 0, m_sidebarWidth, r.height});
        m_content->setGeometry({m_sidebarWidth, 0, std::max(0.0, r.width - m_sidebarWidth), r.height});
        m_windowHeader->setGeometry({0, 0, r.width, kHeaderHeight});
        m_headerContent->setSidebarWidth(m_sidebarWidth);

        const RectF c = m_content->localRect();
        // The overlay shares the content's column, so the header's items sit on
        // the same x as the pages below them.
        m_headerOverlay->setGeometry({m_sidebarWidth, 0, std::max(0.0, r.width - m_sidebarWidth), kHeaderHeight});
        // Two 30px segments; the title starts one gap after the plate.
        const double navigationWidth = 60;
        const double titleX = 16 + navigationWidth + 12;
        m_navigation->setGeometry({16, 13, navigationWidth, 30});
        // The window buttons (three, 32 px each, 4 px from the end) hold the
        // right edge; the downloads button with its ring sits to their left,
        // and the refresh button to its left. The title ends before them.
        const double windowButtons = 3 * 32 + 4;
        const double downloadsX = c.width - windowButtons - 8 - 30;
        const double refreshX = downloadsX - 8 - 30;
        m_downloads->setGeometry({downloadsX, 9, 30, 30});
        m_refresh->setGeometry({refreshX, 11, 30, 30});
        m_title->setGeometry({titleX, 12, std::max(0.0, refreshX - 8 - titleX), 34});

        const double pageTop = 62;
        const double width = std::max(0.0, c.width - 2 * kPagePadding);
        const double height = std::max(0.0, c.height - pageTop - 20);
        for (View* view : {static_cast<View*>(m_discover), static_cast<View*>(m_browse), static_cast<View*>(m_categories),
                           static_cast<View*>(m_results), static_cast<View*>(m_detail), static_cast<View*>(m_installed),
                           static_cast<View*>(m_updatesPage)})
            view->setGeometry({kPagePadding, pageTop, width, height});

        applyMaterial();
    }

    // The window's material: glass under the sidebar, solid content beside it.
    // Applied outside the paint pass, so painting itself changes no state.
    void applyMaterial()
    {
        const Theme& theme = Theme::current();
        const bool glassAvailable = m_owner.m_window.backgroundGlassAvailable();
        const bool active = m_owner.m_window.isActive();
        const double scale = window() ? window()->scale() : 1;
        if (m_glassDark && *m_glassDark == theme.darkMode && m_glassAvailable && *m_glassAvailable == glassAvailable
            && m_windowActive && *m_windowActive == active && m_blurHeight == geometry().height && m_blurScale == scale)
            return;
        const double blurWidth = std::round(m_sidebarWidth * scale) / scale;
        if (glassAvailable) {
            m_owner.m_window.setBackgroundColor(Color{0, 0, 0, 0});
            GlassMaterial glass;
            glass.blurSigma = 20;
            if (theme.darkMode) {
                glass.tintRed = glass.tintGreen = 0.18;
                glass.tintBlue = 0.20;
            }
            m_owner.m_window.setBackgroundGlass(glass);
            m_owner.m_window.setTranslucentSubpixelText(false);
        } else {
            m_owner.m_window.setBackgroundGlass(std::nullopt);
            m_owner.m_window.setBackgroundColor(color(active ? ColorId::TranslucentWindowBackground
                                                             : ColorId::TranslucentWindowBackgroundInactive));
            m_owner.m_window.setTranslucentSubpixelText(true);
        }
        m_owner.m_window.setBackgroundBlur({0, 0, blurWidth, geometry().height}, theme.windowRadius);
        m_glassDark = theme.darkMode;
        m_glassAvailable = glassAvailable;
        m_windowActive = active;
        m_blurHeight = geometry().height;
        m_blurScale = scale;
    }

    void paint(Painter& painter) override
    {
        const Theme& theme = Theme::current();
        const bool glassAvailable = m_owner.m_window.backgroundGlassAvailable();
        painter.fillRect({m_sidebarWidth, 0, std::max(0.0, geometry().width - m_sidebarWidth), geometry().height},
                         theme.secondBackground);
        const Color sidebar = theme.darkMode ? theme.background.lighter(1.5) : theme.background.darker(1.05);
        painter.fillRect({0, 0, m_sidebarWidth, geometry().height}, glassAvailable ? sidebar.withAlpha(0.7) : theme.background);
        painter.drawVerticalLine(m_sidebarWidth - 1, 0, geometry().height, theme.text.withAlpha(0.07),
                                 painter.borderWidth(1));
    }

private:
    void showOnly(View* page)
    {
        for (View* view : {static_cast<View*>(m_discover), static_cast<View*>(m_browse), static_cast<View*>(m_categories),
                           static_cast<View*>(m_results), static_cast<View*>(m_detail), static_cast<View*>(m_installed),
                           static_cast<View*>(m_updatesPage)})
            view->setVisible(view == page);
        if (m_page != Page::Detail) requestLayout();
    }

    AppWindow& m_owner;
    SidebarPane* m_sidebar;
    View* m_content;
    WindowHeader* m_windowHeader;
    HeaderContent* m_headerContent;
    View* m_headerOverlay;
    NavigationButtons* m_navigation;
    Label* m_title;
    DownloadsButton* m_downloads;
    HeaderButton* m_refresh;
    DiscoverPage* m_discover;
    BrowsePage* m_browse;
    CategoriesPage* m_categories;
    ResultsPage* m_results;
    DetailPage* m_detail;
    InstalledPage* m_installed;
    UpdatesPage* m_updatesPage;
    SearchField* m_rootSearch = nullptr;
    std::unique_ptr<DropDownPopup> m_transfersPopup;
    Page m_page = Page::Discover;
    std::optional<bool> m_glassDark;
    std::optional<bool> m_glassAvailable;
    std::optional<bool> m_windowActive;
    double m_blurHeight = -1;
    double m_blurScale = -1;
    double m_sidebarWidth = kSidebarWidth;
    bool m_narrow = false;
};

// AppWindow

AppWindow::AppWindow(Application& application)
    : m_application(application)
    , m_client(application.loop())
{
    m_window.setTitle(tr("App Store"));
    m_window.setMinimumSize({980, 640});
    m_window.resize({1180, 800});
    m_window.setRestoreId("lingmo-appstore");
    m_window.setTranslucentSubpixelText(false);
    m_window.addShortcut(ControlModifier, key::letter('r'), [this] { refresh(); });
    m_window.addShortcut(ControlModifier, key::letter('q'), [this] { quit(); });
    m_window.addShortcut(ControlModifier, key::letter('f'), [this] {
        if (m_root) m_root->focusSearch();
    });
    m_window.addShortcut(NoModifier, key::Escape, [this] { goBack(); });
    m_window.addShortcut(AltModifier, key::Left, [this] { goBack(); });
    m_window.addShortcut(AltModifier, key::Right, [this] { goForward(); });
    m_window.addShortcut(NoModifier, kBackKey, [this] { goBack(); });
    m_window.addShortcut(NoModifier, kForwardKey, [this] { goForward(); });
    m_window.addShortcut(NoModifier, key::F1, [this] { showAbout(); });

    // Closing the window does not quit: it leaves for the tray and keeps
    // running in the background. Quitting happens from the tray's menu.
    m_window.onCloseRequested = [this] { hideToTray(); };

    auto root = std::make_unique<Root>(*this);
    root->onSectionActivated = [this](const std::string& id) {
        Route route;
        route.section = id;
        if (id == "discover") route.page = Page::Discover;
        else if (id == "categories") route.page = Page::Categories;
        else if (id == "installed") route.page = Page::Installed;
        else if (id == "updates") route.page = Page::Updates;
        else route.page = Page::Section;
        navigate(route);
    };
    root->onOpenApp = [this](const App& app) { openApp(app); };
    root->onOpenCategory = [this](const std::string& key) {
        Route route;
        route.page = Page::Section;
        route.section = "category:" + key;
        navigate(route);
    };
    root->onBack = [this] { goBack(); };
    root->onForward = [this] { goForward(); };
    root->onRefresh = [this] { refresh(); };
    root->onMenu = [this](View* anchor) { showMenu(anchor); };
    root->onUninstall = [this](const std::string& package, Source source) { uninstallPackage(package, source); };

    m_root = root.get();
    m_window.setContentView(std::move(root));
    m_window.onActiveChanged = [this] {
        m_window.requestLayout();
        if (m_root) m_root->requestPaint();
    };
    m_window.onStatesChanged = [this] {
        m_window.requestLayout();
        if (m_root) m_root->requestPaint();
    };

    if (application.sessionBus()) {
        m_globalMenu = std::make_unique<GlobalMenu>(application.sessionBus(), [this] { return menuEntries(); });
        m_menuAvailability = m_globalMenu->availabilityChanged.connect([this](bool available) {
            if (m_root) m_root->setLocalMenuVisible(!available);
        });
        // The tray icon keeps the store reachable once its window is closed.
        m_tray = std::make_unique<SystemTray>(application.sessionBus(), [this] { showFromTray(); },
                                              [this] { quit(); });
    }

    Route route;
    route.page = Page::Discover;
    route.section = "discover";
    m_route = route;
    // The front page is the first place in the history, so leaving it and
    // coming back behaves like every later step.
    m_history.push_back(route);
    m_historyIndex = 0;
    m_root->present(Page::Discover, tr("Discover"));
    m_root->setSidebarCurrent("discover");
    m_root->setNavigation(false, false);
}

AppWindow::~AppWindow()
{
    if (m_aptWarmup.joinable()) m_aptWarmup.join();
}

void AppWindow::show()
{
    m_window.show();
    // The catalog is fetched once the window is on screen; a preview or a test
    // can keep it off the network with setOffline().
    if (!m_offline && m_apps.empty()) {
        if (!m_aptWarmup.joinable()) m_aptWarmup = std::thread([] { Apt::packages(); });
        loadSection("discover");
    }
    // The catalog rows and the detail page must know what is installed before
    // the first one is opened.
    loadInstalledApps();
}

void AppWindow::setOffline(bool offline) { m_offline = offline; }

void AppWindow::hideToTray()
{
    // Minimize rather than hide: a hidden Wayland surface cannot come back on
    // its own, while a minimized one is restored by the compositor when the
    // tray icon activates it. The process keeps running in the background.
    m_window.minimize();
}

void AppWindow::showFromTray()
{
    // Bring the window back: show in case it was never mapped, then ask the
    // compositor to restore and focus it.
    m_window.show();
    m_window.activate();
}

void AppWindow::restoreInstallStateToDetail()
{
    if (!m_root || m_install.package != m_currentApp.package)
        return;
    if (m_install.running) {
        m_root->setInstallControllable(m_install.controllable);
        m_root->setInstallProgress(m_install.progress);
        m_root->setInstallPhase(m_install.phase);
        m_root->setInstallRunning(true);
        m_root->setInstallPaused(m_install.paused);
    } else if (m_install.outcome != InstallOutcome::None) {
        // A finished install keeps its caption until the next install begins,
        // so coming back to the page still says what happened.
        m_root->setInstallProgress(kProgressHidden);
        m_root->setInstallRunning(false);
        m_root->setInstallEnabled(installModeFor(m_currentApp) == InstallButton::Mode::Installed ||
                                  m_install.outcome != InstallOutcome::Complete);
        m_root->setInstallPhase(m_install.outcomeText);
    }
}

uint64_t AppWindow::beginInstall(const std::string& package, const std::string& name, double progress,
                                 const std::string& phase, bool controllable)
{
    // A new install invalidates every callback of the previous one. Without
    // the token, a late onFinished (for instance after a cancel) would clear
    // the state of the install that replaced it.
    m_install = InstallState{};
    m_install.package = package;
    m_install.name = name;
    m_install.progress = progress;
    m_install.phase = phase;
    m_install.running = true;
    m_install.controllable = controllable;
    m_install.token = ++m_installToken;
    if (m_root) {
        m_root->setInstallControllable(controllable);
        m_root->broadcastInstallProgress(package, progress);
    }
    return m_install.token;
}

bool AppWindow::installCurrent(uint64_t token) const
{
    return m_install.running && m_install.token == token;
}

bool AppWindow::installOwnsCaption(const std::string& package) const
{
    return m_install.package == package &&
           (m_install.running || m_install.outcome != InstallOutcome::None);
}

void AppWindow::setInstallRunningProgress(double progress)
{
    if (!m_install.running || m_install.paused || progress == m_install.progress)
        return;
    m_install.progress = progress;
    // The caption carries the percentage, so the phase line is useful even
    // without watching the bar, and survives a page change verbatim.
    m_install.phase = tr("Downloading…") + " " + std::to_string(int(std::lround(progress * 100))) + "%";
    if (m_root) {
        m_root->broadcastInstallProgress(m_install.package, progress);
        if (m_currentApp.package == m_install.package) {
            m_root->setInstallProgress(progress);
            m_root->setInstallPhase(m_install.phase);
        }
    }
}

void AppWindow::endInstall(InstallOutcome outcome, const std::string& caption)
{
    const std::string package = m_install.package;
    m_install.running = false;
    m_install.paused = false;
    m_install.downloadId = 0;
    m_install.progress = kProgressHidden;
    m_install.outcome = outcome;
    m_install.outcomeText = caption;
    if (m_root) {
        m_root->broadcastInstallProgress(package, kProgressHidden);
        if (m_currentApp.package == package) {
            m_root->setInstallProgress(kProgressHidden);
            m_root->setInstallRunning(false);
            // A successful operation is not clickable again until the
            // installed-set refresh turns it into Open or an updated offer.
            m_root->setInstallEnabled(outcome != InstallOutcome::Complete);
            m_root->setInstallPhase(caption);
        }
    }
}

void AppWindow::finishInstall(uint64_t token, bool ok, const std::string& error)
{
    if (!installCurrent(token))
        return;  // cancelled, or a newer install already owns the state
    const bool update = m_install.update;
    const std::string package = m_install.package;
    const std::string name = m_install.name;
    if (!ok && !error.empty())
        logInstallFailure(package, error);
    removeTransfer(package);
    endInstall(ok ? InstallOutcome::Complete : InstallOutcome::Failed,
               ok ? (update ? tr("Update complete.") : tr("Installation complete."))
                  : (update ? tr("Update failed.") : tr("Installation failed.")));
    if (m_batch.running) {
        finishBatchItem(ok, name);
        return;
    }
    const std::string subject = name.empty() ? tr("Application") : name;
    if (ok)
        showToast(update ? subject + " " + tr("updated successfully.") : subject + " " + tr("installed successfully."));
    else
        showToast(update ? subject + " " + tr("could not be updated.") : subject + " " + tr("could not be installed."));
    if (update && m_root) m_root->setInstalledBusy({}, {});
    // A finished install changes both lists: the installed one gains an entry
    // and the update list may lose the application it upgraded.
    if (ok)
        refreshAfterSystemChange();
    else if (update)
        loadUpdates();
}

void AppWindow::showToast(std::string message)
{
    if (!m_toast) m_toast = std::make_unique<Toast>(&m_window);
    m_toast->show(std::move(message), Toast::Short);
}

void AppWindow::quit()
{
    // Stop any download or install in flight, then leave for good.
    if (m_install.downloadId)
        m_client.cancelDownload(m_install.downloadId);
    if (m_installProcess && m_installProcess->isRunning())
        m_installProcess->terminate();
    m_application.quit();
}

void AppWindow::pauseInstall()
{
    if (!m_install.running || m_install.paused || !m_install.controllable)
        return;
    m_install.paused = true;
    m_install.pausedPhase = m_install.phase;
    m_install.phase = tr("Paused.");
    if (m_install.downloadId)
        m_client.pauseDownload(m_install.downloadId);
    else if (m_installProcess && m_installProcess->isRunning())
        m_installProcess->sendSignal(SIGSTOP);
    if (m_root) {
        m_root->setInstallPaused(true);
        m_root->setInstallPhase(m_install.phase);
    }
}

void AppWindow::resumeInstall()
{
    if (!m_install.running || !m_install.paused || !m_install.controllable)
        return;
    m_install.paused = false;
    m_install.phase = m_install.pausedPhase.empty() ? tr("Installing…") : m_install.pausedPhase;
    m_install.pausedPhase.clear();
    if (m_install.downloadId)
        m_client.resumeDownload(m_install.downloadId);
    else if (m_installProcess && m_installProcess->isRunning())
        m_installProcess->sendSignal(SIGCONT);
    if (m_root) {
        m_root->setInstallPaused(false);
        m_root->setInstallPhase(m_install.phase);
    }
}

void AppWindow::cancelInstall()
{
    if (!m_install.running || !m_install.controllable)
        return;
    const std::string package = m_install.package;
    if (m_install.downloadId) {
        m_client.cancelDownload(m_install.downloadId);
        m_install.downloadId = 0;
    }
    if (m_installProcess && m_installProcess->isRunning())
        m_installProcess->terminate();
    // endInstall turns `running` off, so every finished callback of this
    // install fails installCurrent() and leaves the new caption alone.
    removeTransfer(package);
    endInstall(InstallOutcome::Cancelled, tr("Cancelled."));
}

bool AppWindow::installRunning() const { return m_install.running; }

std::vector<GlobalMenu::Entry> AppWindow::menuEntries()
{
    const bool back = canGoBack();
    const bool forward = canGoForward();
    return {
        {tr("View"),
         {},
         {{tr("Back"), [this] { goBack(); }, {}, "Alt+Left", back},
          {tr("Forward"), [this] { goForward(); }, {}, "Alt+Right", forward},
          {tr("Refresh"), [this] { refresh(); }, {}, "Ctrl+R", true},
          {tr("Search"), [this] { if (m_root) m_root->focusSearch(); }, {}, "Ctrl+F", true},
          {tr("Installed Applications"), [this] { openManagement(); }, {}, {}, !operationBusy()},
          {tr("Updates"), [this] { openUpdates(); }, {}, {}, true},
          {tr("Check for Updates"), [this] { refresh(); openUpdates(); }, {}, {}, !operationBusy()}},
         {},
         true},
        {tr("Help"), {}, {{tr("About App Store"), [this] { showAbout(); }, {}, "F1", true}}, {}, true},
    };
}

void AppWindow::showMenu(View* anchor)
{
    // The local fallback menu is built from the same entries as the global
    // menu, so their actions, shortcuts and disabled states stay in step. The
    // View/Help structure below mirrors menuEntries().
    const std::function<void(Menu*, const std::vector<GlobalMenu::Entry>&)> addEntries =
        [&](Menu* menu, const std::vector<GlobalMenu::Entry>& entries) {
            for (const GlobalMenu::Entry& entry : entries) {
                if (!entry.children.empty()) {
                    Menu* submenu = menu->addSubmenu(entry.label);
                    addEntries(submenu, entry.children);
                } else {
                    const size_t index = menu->addItem(entry.label, entry.action, entry.shortcut);
                    menu->setItemEnabled(index, entry.enabled);
                }
            }
        };
    m_localMenu = std::make_unique<Menu>();
    addEntries(m_localMenu.get(), menuEntries());
    m_localMenu->popupFor(anchor);
}

void AppWindow::showAbout()
{
    if (!m_about) {
        m_about = std::make_unique<AboutDialog>(&m_window);
        m_about->setName(tr("App Store"));
        m_about->setDescription(tr("Browse and install applications from the official repository, the Debian archive and Flathub."));
        m_about->setIconSource("lingmo-appstore");
    }
    m_about->show();
}

void AppWindow::refresh()
{
    loadInstalledApps();
    if (m_page == Page::Detail) {
        loadAppInfo(m_currentApp);
        return;
    }
    m_catalogCache.clear();
    m_flatpakApps.clear();
    m_flatpakRead = false;
    applyRoute(m_route, true);
}

void AppWindow::navigate(Route route)
{
    const bool same = !m_history.empty() && m_historyIndex < m_history.size() &&
                      m_history[m_historyIndex].page == route.page && m_history[m_historyIndex].section == route.section &&
                      m_history[m_historyIndex].query == route.query &&
                      m_history[m_historyIndex].app.package == route.app.package;
    if (same) {
        m_route = route;
        applyRoute(route, true);
        return;
    }
    // A new place from the middle of the history drops the entries ahead of it:
    // there is no longer one way forward from here.
    if (m_history.empty()) m_historyIndex = 0;
    else m_history.resize(m_historyIndex + 1);
    m_history.push_back(route);
    m_historyIndex = m_history.size() - 1;
    m_route = route;
    applyRoute(route, true);
}

bool AppWindow::canGoBack() const { return !m_history.empty() && m_historyIndex > 0; }

bool AppWindow::canGoForward() const
{
    return !m_history.empty() && m_historyIndex + 1 < m_history.size();
}

void AppWindow::goBack()
{
    if (!canGoBack()) return;
    --m_historyIndex;
    m_route = m_history[m_historyIndex];
    applyRoute(m_route, true);
}

void AppWindow::goForward()
{
    if (!canGoForward()) return;
    ++m_historyIndex;
    m_route = m_history[m_historyIndex];
    applyRoute(m_route, true);
}

void AppWindow::applyRoute(const Route& route, bool reload)
{
    m_page = route.page;
    if (m_root) m_root->setNavigation(canGoBack(), canGoForward());

    switch (route.page) {
    case Page::Discover:
        if (m_root) {
            m_root->present(Page::Discover, tr("Discover"));
            m_root->setSidebarCurrent("discover");
        }
        loadSection("discover");
        break;
    case Page::Categories:
        if (m_root) {
            m_root->present(Page::Categories, tr("Categories"));
            m_root->setSidebarCurrent("categories");
        }
        loadCategories();
        break;
    case Page::Section: {
        const std::string& section = route.section;
        std::string title = tr("Applications");
        if (section.starts_with("category:")) {
            const std::string key = section.substr(9);
            for (const Category& category : categories())
                if (key == category.key) title = tr(category.title);
            if (m_root) m_root->setSidebarCurrent("categories");
        } else if (const Section* found = sectionById(section)) {
            title = tr(found->title);
            if (m_root) m_root->setSidebarCurrent(section);
        }
        if (m_root) m_root->present(Page::Section, title);
        loadSection(section);
        break;
    }
    case Page::Results: {
        const std::string needle = folded(m_route.query);
        m_visibleApps.clear();
        for (const App& app : m_apps) {
            if (needle.empty() || searchHaystack(app).find(needle) != std::string::npos) m_visibleApps.push_back(app);
        }
        m_resultBase = m_visibleApps;
        if (m_root) {
            m_root->present(Page::Results, resultsTitle(m_route.query));
            m_root->setResults(m_route.query, m_visibleApps,
                               m_visibleApps.empty() ? tr("No matching applications.") : std::string{});
            m_root->setResultsRetry(false);
        }
        break;
    }
    case Page::Detail:
        // The route holds the application the page showed; coming back to it
        // must show that one, not whichever was opened last.
        if (!route.app.package.empty()) m_currentApp = route.app;
        if (m_root) {
            m_root->present(Page::Detail, m_currentApp.name.empty() ? m_currentApp.package : m_currentApp.name);
            m_root->showDetail(m_currentApp);
        }
        if (reload) loadAppInfo(m_currentApp);
        break;
    case Page::Installed:
        if (m_root) {
            m_root->present(Page::Installed, tr("Installed"));
            m_root->setSidebarCurrent("installed");
        }
        loadInstalledApps();
        break;
    case Page::Updates:
        if (m_root) {
            m_root->present(Page::Updates, tr("Updates"));
            m_root->setSidebarCurrent("updates");
        }
        loadUpdates();
        break;
    }
}

void AppWindow::loadSection(const std::string& section)
{
    std::vector<std::string> keys;
    Page page = Page::Section;
    if (section == "discover") {
        keys = allCategoryKeys();
        page = Page::Discover;
    } else if (section == "categories") {
        keys = allCategoryKeys();
        page = Page::Categories;
    } else if (section.starts_with("category:")) {
        keys = {section.substr(9)};
        page = Page::Section;
    } else if (const Section* found = sectionById(section)) {
        for (const char* key : found->keys) keys.emplace_back(key);
    }
    loadKeys(keys, page, section);
}

void AppWindow::loadCategories()
{
    std::vector<std::string> keys;
    for (const Category& category : categories())
        if (*category.key) keys.emplace_back(category.key);
    loadKeys(keys, Page::Categories, "categories");
}

void AppWindow::loadKeys(const std::vector<std::string>& keys, Page page, const std::string& section)
{
    m_apps.clear();
    m_visibleApps.clear();
    m_seenApps.clear();
    m_searchHaystacks.clear();

    const std::string cacheKey = (section == "discover" || section == "categories") ? "all" : section;
    const auto cached = m_catalogCache.find(cacheKey);
    if (cached != m_catalogCache.end()) {
        m_apps = cached->second;
        m_visibleApps = m_apps;
        m_searchHaystacks.reserve(m_apps.size());
        for (const App& app : m_apps) m_searchHaystacks.push_back(searchHaystack(app));
        if (m_root) {
            m_root->setBrowseApps(page, m_visibleApps);
            m_root->setStatus(page, {});
        }
        return;
    }

    if (m_root) {
        m_root->setBrowseApps(page, {});
        m_root->setStatus(page, page == Page::Discover ? tr("Loading featured applications…") : tr("Loading catalog…"));
    }
    // A test or preview injects the whole catalog under "all"; a section then
    // shows its own categories from it instead of waiting for a store that is
    // never asked.
    if (m_offline) {
        const auto all = m_catalogCache.find("all");
        if (all != m_catalogCache.end()) {
            for (const App& app : all->second)
                if (std::find(keys.begin(), keys.end(), app.category) != keys.end()) m_apps.push_back(app);
            m_visibleApps = m_apps;
            m_searchHaystacks.reserve(m_apps.size());
            for (const App& app : m_apps) m_searchHaystacks.push_back(searchHaystack(app));
            if (m_root) m_root->setStatus(page, {});
            if (m_root) m_root->setBrowseApps(page, m_visibleApps);
        }
        return;
    }
    if (keys.empty()) return;

    const uint64_t requestId = ++m_requestId;
    auto remaining = std::make_shared<size_t>(keys.size());
    auto failed = std::make_shared<size_t>(0);
    auto lastError = std::make_shared<std::string>();
    // Results arrive in whatever order the network answers; the list keeps the
    // order of the categories it was asked for.
    auto results = std::make_shared<std::vector<std::vector<App>>>(keys.size());
    for (size_t index = 0; index < keys.size(); ++index) {
        const std::string& key = keys[index];
        m_client.get(catalogUrl(defaultServerUrl(), key),
                     [this, requestId, index, key, page, cacheKey, total = keys.size(), remaining, failed, lastError,
                      results, wanted = std::set<std::string>(keys.begin(), keys.end())](
                         bool ok, std::string body, std::string error) {
                         if (requestId != m_requestId) return;
                         const auto parsed = ok ? Lingmo::base::json::Value::parse(body) : std::nullopt;
                         if (!parsed) {
                             ++*failed;
                             if (lastError->empty()) *lastError = error;
                         } else {
                             (*results)[index] = parseCatalog(*parsed, key);
                         }
                         if (*remaining > 0) --*remaining;
                         if (*remaining > 0) return;
                         std::vector<App> storeApps;
                         for (const std::vector<App>& group : *results) {
                             for (const App& app : group) {
                                 if (app.package.empty()) continue;
                                 const std::string id = app.category + "/" + app.package;
                                 if (m_seenApps.insert(id).second) storeApps.push_back(app);
                             }
                         }
                         for (App& app : storeApps) attachSources(app);
                         // Flatpak applications join the same categories; the two
                         // catalogs alternate so a page shows both, not only the
                         // first one's share.
                         std::vector<App> flatpakGroup;
                         for (const App& app : flatpakApps()) {
                             if (!wanted.contains(app.category)) continue;
                             if (m_seenApps.insert("flatpak/" + app.package).second) flatpakGroup.push_back(app);
                         }
                         for (App& app : flatpakGroup) attachSources(app);
                         // The archives' own applications, beside the store's.
                         std::vector<App> officialGroup;
                         std::vector<App> debianGroup;
                         if (!m_offline) {
                             loadAptCatalog();
                             for (const App& app : m_officialApps) {
                                 if (!wanted.contains(app.category)) continue;
                                 if (m_seenApps.insert("apt/" + app.package).second) officialGroup.push_back(app);
                             }
                             for (const App& app : m_debianApps) {
                                 if (!wanted.contains(app.category)) continue;
                                 if (m_seenApps.insert("deb/" + app.package).second) debianGroup.push_back(app);
                             }
                         }
                         m_apps.clear();
                         m_searchHaystacks.clear();
                         // One from each catalog in turn, so a page shows every
                         // origin instead of only the first one's share. The
                         // order is the origin's priority: official first, then
                         // Flatpak, and the Debian archive last.
                         const std::vector<const std::vector<App>*> groups = {&storeApps, &officialGroup, &flatpakGroup,
                                                                              &debianGroup};
                         size_t longest = 0;
                         for (const auto* group : groups) longest = std::max(longest, group->size());
                         m_apps.reserve(longest * groups.size());
                         for (size_t i = 0; i < longest; ++i) {
                             for (const auto* group : groups) {
                                 if (i < group->size()) m_apps.push_back((*group)[i]);
                             }
                         }
                         mergeByPackage(m_apps);
                         m_visibleApps = m_apps;
                         // The searchable text, folded once per catalog load so
                         // typing and filtering only scan it, never re-fold.
                         m_searchHaystacks.reserve(m_apps.size());
                         for (const App& app : m_apps) m_searchHaystacks.push_back(searchHaystack(app));
                         if (!m_apps.empty()) m_catalogCache[cacheKey] = m_apps;
                         if (m_root) {
                             m_root->setBrowseApps(page, m_visibleApps);
                             const bool allFailed = *failed == total;
                             if (m_apps.empty())
                                 m_root->setStatus(page, allFailed
                                                             ? (lastError->empty()
                                                                    ? tr("Could not load the catalog. Check your connection and retry.")
                                                                    : tr("Catalog request failed: ") + *lastError)
                                                             : tr("No applications are currently available."));
                             else
                                 m_root->setStatus(page, {});
                             // A failed request offers Retry on the browse pages;
                             // an empty catalog with no error does not.
                             m_root->setStatusRetry(page, m_apps.empty() && allFailed);
                         }
                     });
    }
}

void AppWindow::applySearch(const std::string& query)
{
    const std::string needle = folded(query);
    if (m_page != Page::Results && needle.empty()) {
        // Empty search keeps the page that is open.
        m_searchQuery.clear();
        m_visibleApps = m_apps;
        if (m_root) {
            m_root->setBrowseApps(m_page, m_visibleApps);
            m_root->setStatus(m_page, {});
        }
        return;
    }
    if (m_page != Page::Results) {
        Route route;
        route.page = Page::Results;
        route.query = query;
        navigate(route);
    }
    m_searchQuery = query;
    // Typing filters the result set the remote search built, not the catalog
    // behind it: the local matches found before the request stay visible.
    m_visibleApps.clear();
    for (const App& app : m_resultBase) {
        if (needle.empty() || searchHaystack(app).find(needle) != std::string::npos) m_visibleApps.push_back(app);
    }
    if (m_root) {
        m_root->present(Page::Results, resultsTitle(query));
        m_root->setResults(query, m_visibleApps, m_visibleApps.empty() ? tr("No matching applications.") : std::string{});
        m_root->setResultsRetry(false);
    }
}

void AppWindow::searchAll(const std::string& query)
{
    if (query.empty()) return;
    const uint64_t requestId = ++m_requestId;
    m_searchQuery = query;
    Route route;
    route.page = Page::Results;
    route.query = query;
    navigate(route);
    // The matches of the loaded catalog stay on screen while the remote
    // search runs, and remain when it fails.
    const std::vector<App> local = m_resultBase;
    if (!local.empty()) m_visibleApps = local;
    if (m_root) {
        m_root->setResults(query, local, tr("Searching the catalog…"));
        m_root->setResultsRetry(false);
    }
    if (m_offline) {
        if (m_root)
            m_root->setResults(query, local, local.empty() ? tr("No matching applications.") : std::string{});
        return;
    }
    m_client.get(searchCatalogUrl(query), [this, query, requestId, local](bool ok, std::string body, std::string) {
        if (requestId != m_requestId || query != m_searchQuery) return;
        const auto parsed = Lingmo::base::json::Value::parse(body);
        if (!ok || !parsed) {
            m_resultBase = local;
            m_visibleApps = local;
            if (m_root) {
                m_root->setResults(query, local, tr("Search failed; showing local results."));
                m_root->setResultsRetry(true);
            }
            return;
        }
        std::vector<App> remote = parseCatalog(*parsed, "");
        for (App& app : remote) attachSources(app);
        mergeByPackage(remote);
        std::vector<App> merged = remote;
        for (const App& app : local) {
            bool present = false;
            for (const App& known : remote)
                if (known.package == app.package) {
                    present = true;
                    break;
                }
            if (!present) merged.push_back(app);
        }
        m_resultBase = merged;
        m_visibleApps = merged;
        if (m_root) {
            m_root->setResults(query, m_visibleApps,
                               m_visibleApps.empty() ? tr("No matching applications.") : std::string{});
            m_root->setResultsRetry(false);
        }
    });
}

void AppWindow::openApp(App app)
{
    if (app.source == Source::Flatpak && app.size.empty()) {
        if (const auto size = m_flatpakSizes.find(app.package); size != m_flatpakSizes.end()) app.size = size->second;
    }
    // The page names every repository the application is published by.
    attachSources(app);
    Route route;
    route.page = Page::Detail;
    route.section = m_route.section;
    route.app = app;
    m_currentApp = std::move(app);
    navigate(route);
}

void AppWindow::activateAppAction(App app)
{
    const InstallButton::Mode mode = installModeFor(app);
    if (mode == InstallButton::Mode::Installed) {
        if (const InstalledApp* installed = installedAppFor(app.package); installed && !installed->desktopId.empty()) {
            launchInstalled(*installed);
            return;
        }
        // An installed package without a launcher still has a useful page.
        openApp(std::move(app));
        return;
    }
    openApp(std::move(app));
    if (mode == InstallButton::Mode::Update) {
        if (const InstalledApp* installed = installedAppFor(m_currentApp.package)) updatePackage(*installed);
        return;
    }
    installCurrentApp();
}

void AppWindow::openManagement()
{
    Route route;
    route.page = Page::Installed;
    navigate(route);
}

void AppWindow::openUpdates()
{
    Route route;
    route.page = Page::Updates;
    navigate(route);
}

void AppWindow::useInstalled(std::vector<InstalledApp> apps)
{
    m_installedApps = std::move(apps);
    if (!m_root) return;
    m_root->setInstalled(m_installedApps);
    m_root->setInstalledStatus({});
    m_root->refreshCatalogActions();
}

void AppWindow::useUpdates(std::vector<InstalledApp> apps)
{
    m_updatesInjected = true;
    m_updates = std::move(apps);
    publishUpdates();
    if (m_root) {
        m_root->setUpdatesStatus({});
        m_root->setUpdatesRetry(false);
    }
}

void AppWindow::useCatalog(std::vector<App> apps)
{
    m_apps = std::move(apps);
    for (App& app : m_apps) attachSources(app);
    mergeByPackage(m_apps);
    m_visibleApps = m_apps;
    m_searchHaystacks.clear();
    m_catalogCache["all"] = m_apps;
    if (!m_root) return;
    m_root->setBrowseApps(Page::Discover, m_apps);
    m_root->setBrowseApps(Page::Categories, m_apps);
    m_root->setBrowseApps(Page::Section, m_apps);
    m_root->setStatus(Page::Discover, {});
    m_root->setStatus(Page::Section, {});
}

InstallButton::Mode AppWindow::installModeFor(const App& app) const
{
    const std::string package = app.package;
    for (const InstalledApp& installed : m_installedApps) {
        if (installed.package != package) continue;
        // Installed somewhere: an upgrade only when the catalog offers a
        // strictly newer version than the one on the system.
        if (!app.version.empty() && !installed.version.empty() && compareVersions(app.version, installed.version) > 0)
            return InstallButton::Mode::Update;
        return InstallButton::Mode::Installed;
    }
    return InstallButton::Mode::Install;
}

std::string AppWindow::installLabelFor(const App& app) const
{
    switch (installModeFor(app)) {
    case InstallButton::Mode::Update: return tr("Update");
    case InstallButton::Mode::Installed: {
        const InstalledApp* installed = installedAppFor(app.package);
        return installed && !installed->desktopId.empty() ? tr("Open") : tr("Installed");
    }
    case InstallButton::Mode::Install: return tr("Install");
    }
    return tr("Install");
}

void AppWindow::loadAppInfo(App app)
{
    m_currentApp = std::move(app);
    // A running install keeps its progress while the page reloads, and a
    // finished one keeps its outcome; otherwise the caption is the loading
    // note.
    const bool ownsCaption = installOwnsCaption(m_currentApp.package);
    if (m_root) {
        m_root->showDetail(m_currentApp);
        if (!ownsCaption) {
            if (m_currentApp.source == Source::Flatpak) m_root->setInstallPhase({});
            else m_root->setInstallPhase(tr("Loading application information…"));
        }
    }
    if (m_currentApp.source == Source::Flatpak) {
        // The metadata already carries the record; the download size is the
        // one thing it does not, and the remote listing fills it in.
        if (m_currentApp.size.empty()) {
            if (const auto size = m_flatpakSizes.find(m_currentApp.package); size != m_flatpakSizes.end())
                m_currentApp.size = size->second;
        }
        return;
    }
    if (m_offline) return;
    const App requested = m_currentApp;
    m_client.get(appInfoUrl(defaultServerUrl(), requested),
                 [this, requested](bool ok, std::string body, std::string error) {
                     if (m_currentApp.package != requested.package || m_currentApp.category != requested.category) return;
                     const auto json = Lingmo::base::json::Value::parse(body);
                     if (!ok || !json) {
                         if (m_root && !installOwnsCaption(requested.package))
                             m_root->setInstallPhase(error.empty() ? tr("Could not load application details.") : error);
                         return;
                     }
                     m_currentApp = parseAppInfo(*json, requested);
                     if (m_root) {
                         m_root->showDetail(m_currentApp);
                         if (!installOwnsCaption(requested.package))
                             m_root->setInstallPhase({});
                     }
                 });
}

void AppWindow::loadInstalledApps(std::function<void()> done)
{
    // A test or a preview feeds the window itself; never spawn dpkg there.
    if (m_offline) {
        if (done) done();
        return;
    }

    const uint64_t generation = ++m_installedGeneration;
    if (m_root) m_root->setInstalledStatus(tr("Reading installed applications…"));

    struct EntryInfo
    {
        std::string name;
        std::string icon;
        std::string id;
    };
    // The desktop entries give the names, the icons and the id to start.
    const auto entries = std::make_shared<std::map<std::string, EntryInfo>>();
    // A package's name and its desktop file often differ (google-chrome-stable
    // ships google-chrome.desktop), so the program an entry runs is a second
    // way to find it.
    const auto byExec = std::make_shared<std::map<std::string, EntryInfo>>();
    {
        auto& registry = Lingmo::base::ApplicationRegistry::instance(&m_application.loop());
        for (const auto& entry : registry.applications()) {
            std::string id = entry->id;
            if (id.ends_with(".desktop")) id.resize(id.size() - 8);
            const EntryInfo info{entry->name, entry->icon, entry->id};
            (*entries)[folded(std::move(id))] = info;
            const std::vector<std::string> command =
                Lingmo::base::DesktopEntry::parseExec(entry->tryExec.empty() ? entry->exec : entry->tryExec);
            if (command.empty()) continue;
            std::string program = command.front();
            const size_t slash = program.rfind('/');
            if (slash != std::string::npos) program = program.substr(slash + 1);
            if (!program.empty()) (*byExec)[folded(std::move(program))] = info;
        }
    }

    struct LoadState
    {
        int remaining = 1;
        bool failed = false;
        std::vector<InstalledApp> apps;
    };
    const auto state = std::make_shared<LoadState>();
    const auto finish = [this, state, done, generation] {
        if (generation != m_installedGeneration) return;
        if (--state->remaining > 0) return;
        m_installedApps = std::move(state->apps);
        std::sort(m_installedApps.begin(), m_installedApps.end(), [](const InstalledApp& a, const InstalledApp& b) {
            const std::string an = folded(a.name.empty() ? a.package : a.name);
            const std::string bn = folded(b.name.empty() ? b.package : b.name);
            return an < bn;
        });
        if (m_root) {
            m_root->setInstalled(m_installedApps);
            m_root->setInstalledStatus(m_installedApps.empty() && state->failed
                                           ? tr("Could not read installed applications.")
                                           : std::string{});
            m_root->refreshCatalogActions();
        }
        if (done) done();
    };

    m_installedQuery = std::make_unique<Lingmo::base::Process>(&m_application.loop());
    m_installedQuery->onFinished = [this, entries, byExec, state, finish](int code, bool crashed) {
        if (crashed || code != 0) {
            state->failed = true;
            finish();
            return;
        }
        std::istringstream stream(m_installedQuery->standardOutput());
        std::string line;
        while (std::getline(stream, line)) {
            std::istringstream fields(line);
            std::string package, sizeKb, status, version;
            if (!std::getline(fields, package, '\t') || !std::getline(fields, sizeKb, '\t') ||
                !std::getline(fields, status, '\t') || !status.starts_with("ii"))
                continue;
            std::getline(fields, version, '\t');
            // Look the package up by desktop-file name, then by the program
            // the entry runs. The two maps are separate: only dereference the
            // iterator the hit came from.
            const EntryInfo* info = nullptr;
            if (const auto named = entries->find(folded(package)); named != entries->end())
                info = &named->second;
            else if (const auto program = byExec->find(folded(package)); program != byExec->end())
                info = &program->second;
            if (!info) continue;
            InstalledApp app;
            // The archive a package was installed from is what its row says,
            // and what the uninstaller has to be.
            app.source = Source::Store;
            for (const Source source : Apt::sourcesOf(package)) {
                if (source == Source::Official) {
                    app.source = Source::Official;
                    break;
                }
                if (source == Source::Debian) app.source = Source::Debian;
            }
            app.package = package;
            app.version = version;
            app.icon = info->icon;
            app.name = info->name;
            app.desktopId = info->id;
            try {
                const double mb = std::stod(sizeKb) / 1024.0;
                app.size = mb >= 1024 ? std::to_string(static_cast<int>(mb / 1024)) + " GB"
                                      : std::to_string(static_cast<int>(mb + 0.5)) + " MB";
            } catch (...) {
                app.size = tr("Size unavailable");
            }
            state->apps.push_back(std::move(app));
        }
        finish();
    };
    const std::string format = "${binary:Package}\t${Installed-Size}\t${db:Status-Abbrev}\t${Version}\n";
    if (!m_installedQuery->start("dpkg-query", {"-W", "--showformat=" + format})) {
        state->failed = true;
        finish();
    }

    if (!Flatpak::available()) return;
    ++state->remaining;
    m_flatpakQuery = std::make_unique<Lingmo::base::Process>(&m_application.loop());
    m_flatpakQuery->onFinished = [this, entries, state, finish](int code, bool crashed) {
        if (crashed || code != 0) {
            state->failed = true;
            finish();
            return;
        }
        for (const Flatpak::Installed& entry : Flatpak::parseInstalled(m_flatpakQuery->standardOutput())) {
            InstalledApp app;
            app.source = Source::Flatpak;
            app.package = entry.id;
            app.name = entry.name;
            app.version = entry.version;
            // Flatpak exports its desktop file under the application id, and
            // `flatpak run` starts it even when the registry has no entry.
            app.desktopId = entry.id;
            if (const auto named = entries->find(folded(entry.id)); named != entries->end()) {
                app.icon = named->second.icon;
                app.desktopId = named->second.id;
            }
            // The icon Flatpak exported may not be in the theme; the catalog
            // already has the picture on disk.
            for (const App& known : m_flatpakApps) {
                if (known.package != entry.id) continue;
                if (known.iconUrl.starts_with("/")) app.iconFile = known.iconUrl;
                break;
            }
            state->apps.push_back(std::move(app));
        }
        finish();
    };
    if (!m_flatpakQuery->start("flatpak", {"list", "--app", "--columns=application,name,version"})) {
        state->failed = true;
        finish();
    }
}

const InstalledApp* AppWindow::installedAppFor(const std::string& package) const
{
    for (const InstalledApp& app : m_installedApps)
        if (app.package == package) return &app;
    return nullptr;
}

bool AppWindow::operationBusy() const
{
    return m_install.running || m_batch.running ||
           (m_uninstallProcess && m_uninstallProcess->isRunning()) ||
           (m_refreshProcess && m_refreshProcess->isRunning());
}

void AppWindow::uninstallPackage(std::string package, Source source)
{
    if (operationBusy()) {
        showToast(tr("Another installation is in progress."));
        return;
    }
    const InstalledApp* installed = installedAppFor(package);
    const std::string name =
        installed && !installed->name.empty() ? installed->name : (package.empty() ? tr("Application") : package);
    if (!m_confirm) m_confirm = std::make_unique<ConfirmDialog>(&m_window, tr("Uninstall"));
    m_confirm->setTitle(tr("Uninstall"));
    m_confirm->setText(name + " " + tr("will be removed from this system."));
    m_confirm->setConfirmText(tr("Uninstall"));
    m_confirm->setCancelText(tr("Cancel"));
    m_confirm->setDestructive(true);
    m_confirm->onAccepted = [this, package, source] { performUninstall(package, source); };
    m_confirm->onRejected = {};
    m_confirm->show();
}

void AppWindow::performUninstall(const std::string& package, Source source)
{
    const InstalledApp* installed = installedAppFor(package);
    const std::string name = installed && !installed->name.empty() ? installed->name : package;
    if (m_root) m_root->setInstalledBusy(package, tr("Removing…"));
    m_uninstallProcess = std::make_unique<Lingmo::base::Process>(&m_application.loop());
    m_uninstallProcess->onFinished = [this, name](int code, bool crashed) {
        const bool ok = code == 0 && !crashed;
        if (m_root) m_root->setInstalledBusy({}, {});
        showToast(ok ? name + " " + tr("uninstalled.") : name + " " + tr("could not be removed."));
        if (ok)
            refreshAfterSystemChange();
        else
            loadUpdates();
    };
    const bool started =
        source == Source::Flatpak
            ? m_uninstallProcess->start("flatpak", Flatpak::uninstallArguments(package))
            : source == Source::Official || source == Source::Debian
                  ? m_uninstallProcess->start("pkexec", {"apt-get", "remove", "-y", package})
                  : m_uninstallProcess->start("pkexec", {storeHelperUninstaller(), package});
    if (!started) {
        if (m_root) m_root->setInstalledBusy({}, {});
        showToast(source == Source::Flatpak ? tr("Could not start the Flatpak uninstaller.")
                                            : tr("Could not start the package uninstaller."));
    }
}

void AppWindow::updatePackage(const InstalledApp& app)
{
    if (operationBusy()) {
        showToast(tr("Another installation is in progress."));
        return;
    }
    performUpdate(app);
}

void AppWindow::performUpdate(const InstalledApp& app)
{
    const std::string name = app.name.empty() ? app.package : app.name;
    const uint64_t token = beginInstall(app.package, name, kProgressBusy, tr("Updating…"), app.source == Source::Flatpak);
    m_install.update = true;
    if (m_root) {
        m_root->setInstallPhase(tr("Updating…"));
        m_root->setInstallProgress(kProgressBusy);
        m_root->setInstallRunning(true);
        m_root->setInstallPaused(false);
        m_root->setInstalledBusy(app.package, tr("Updating…"));
    }
    upsertTransfer(app.package, name, 0, true);
    m_installProcess = std::make_unique<Lingmo::base::Process>(&m_application.loop());
    m_installProcess->onFinished = [this, token](int code, bool crashed) {
        if (!installCurrent(token)) return;
        const bool ok = code == 0 && !crashed;
        finishInstall(token, ok, ok ? std::string{} : m_installProcess->standardError());
    };
    const bool started =
        app.source == Source::Flatpak
            ? m_installProcess->start("flatpak", Flatpak::updateArguments(app.package))
            : m_installProcess->start("pkexec", {"apt-get", "install", "-y", "--only-upgrade", app.package});
    if (!started) finishInstall(token, false, tr("Could not start the updater."));
}

void AppWindow::updateAll()
{
    if (operationBusy()) {
        showToast(tr("Another installation is in progress."));
        return;
    }
    if (m_updates.empty()) {
        showToast(tr("Everything is up to date."));
        return;
    }
    if (!m_confirm) m_confirm = std::make_unique<ConfirmDialog>(&m_window, tr("Update all"));
    m_confirm->setTitle(tr("Update all"));
    m_confirm->setText(tr("Update all") + " (" + std::to_string(m_updates.size()) + ")");
    m_confirm->setConfirmText(tr("Update"));
    m_confirm->setCancelText(tr("Cancel"));
    m_confirm->setDestructive(false);
    m_confirm->onAccepted = [this] {
        m_batch.queue = m_updates;
        m_batch.index = 0;
        m_batch.succeeded = 0;
        m_batch.running = true;
        if (m_root) m_root->setUpdatesBusy(true);
        startBatchItem();
    };
    m_confirm->show();
}

void AppWindow::startBatchItem()
{
    if (!m_batch.running) return;
    if (m_batch.index >= m_batch.queue.size()) {
        endBatch();
        return;
    }
    if (m_root)
        m_root->setUpdatesStatus(tr("Updating") + " " + std::to_string(m_batch.index + 1) + " / " +
                                 std::to_string(m_batch.queue.size()) + "\u2026");
    performUpdate(m_batch.queue[m_batch.index]);
}

void AppWindow::finishBatchItem(bool ok, const std::string& name)
{
    if (ok) ++m_batch.succeeded;
    ++m_batch.index;
    if (!ok || m_batch.index >= m_batch.queue.size()) {
        if (!ok && !name.empty()) showToast(name + " " + tr("could not be updated."));
        endBatch();
        return;
    }
    // The finished item's process callback is still on the stack; start the
    // next one once it returns.
    if (!m_batchTimer) m_batchTimer = std::make_unique<Lingmo::base::Timer>(&m_application.loop());
    m_batchTimer->setSingleShot(true);
    m_batchTimer->onTimeout = [this] { startBatchItem(); };
    m_batchTimer->start(std::chrono::milliseconds(1));
}

void AppWindow::endBatch()
{
    if (m_batchTimer) m_batchTimer->stop();
    const int succeeded = m_batch.succeeded;
    m_batch.running = false;
    m_batch.queue.clear();
    m_batch.index = 0;
    if (m_root) {
        m_root->setInstalledBusy({}, {});
        m_root->setUpdatesBusy(false);
        m_root->setUpdatesStatus({});
    }
    if (succeeded > 0) {
        showToast(std::to_string(succeeded) + " " +
                  (succeeded == 1 ? tr("application updated.") : tr("applications updated.")));
        refreshAfterSystemChange();
    } else {
        loadUpdates();
    }
}

void AppWindow::refreshAfterSystemChange()
{
    if (m_offline) {
        loadUpdates();
        return;
    }
    // dpkg can report the package before the registry has seen its new
    // .desktop file. Read immediately, then read once more after that scan so
    // a newly installed application gains its Open action reliably.
    auto& registry = Lingmo::base::ApplicationRegistry::instance(&m_application.loop());
    m_registryRefresh = registry.changed.connect([this] {
        m_registryRefresh.reset();
        loadUpdates();
    });
    registry.scheduleScan();
    loadUpdates();
}

void AppWindow::getUpdates()
{
    if (operationBusy()) {
        showToast(tr("Another operation is in progress."));
        return;
    }
    if (m_offline) {
        loadUpdates();
        return;
    }
    // Refreshing the apt indexes needs root; the Flatpak metadata refresh does
    // not. Both finish before the list is re-checked, so a candidate is no
    // longer bound to the indexes that were on disk.
    const uint64_t generation = ++m_updatesGeneration;
    if (m_root) {
        m_root->setUpdatesStatus(tr("Refreshing the indexes…"));
        m_root->setUpdatesRetry(false);
        m_root->setUpdatesBusy(true);
    }
    m_refreshProcess = std::make_unique<Lingmo::base::Process>(&m_application.loop());
    m_refreshProcess->onFinished = [this, generation](int code, bool crashed) {
        if (generation != m_updatesGeneration) return;
        const bool aptOk = code == 0 && !crashed;
        auto finish = [this, generation, aptOk] {
            if (generation != m_updatesGeneration) return;
            if (m_root) m_root->setUpdatesBusy(false);
            if (!aptOk) {
                m_root->setUpdatesStatus(tr("Could not refresh the indexes."));
                m_root->setUpdatesRetry(true);
                return;
            }
            // The indexes are fresh; ask for the update list again.
            loadUpdates();
        };
        if (!aptOk || !Flatpak::available()) {
            finish();
            return;
        }
        m_updatesQuery = std::make_unique<Lingmo::base::Process>(&m_application.loop());
        m_updatesQuery->onFinished = [this, generation, finish](int, bool) {
            if (generation != m_updatesGeneration) return;
            finish();
        };
        if (!m_updatesQuery->start("flatpak", {"update", "--appstream"})) finish();
    };
    if (!m_refreshProcess->start("pkexec", {"apt-get", "update"})) {
        if (m_root) m_root->setUpdatesBusy(false);
        m_root->setUpdatesStatus(tr("Could not refresh the indexes."));
        m_root->setUpdatesRetry(true);
    }
}

void AppWindow::loadUpdates()
{
    if (m_offline) {
        if (!m_updatesInjected) m_updates.clear();
        publishUpdates();
        if (m_root) {
            m_root->setUpdatesStatus({});
            m_root->setUpdatesRetry(false);
        }
        return;
    }
    const uint64_t generation = ++m_updatesGeneration;
    if (m_root) {
        m_root->setUpdatesStatus(tr("Checking for updates…"));
        m_root->setUpdatesRetry(false);
    }
    loadInstalledApps([this, generation] {
        if (generation != m_updatesGeneration) return;
        computeUpdates(generation);
    });
}

void AppWindow::computeUpdates(uint64_t generation)
{
    if (generation != m_updatesGeneration) return;
    std::vector<InstalledApp> updates;
    const auto& packages = Apt::packages();
    for (const InstalledApp& app : m_installedApps) {
        if (app.source == Source::Flatpak) continue;
        const auto found = packages.find(app.package);
        if (found == packages.end() || !found->second.compatible) continue;
        if (found->second.version.empty() || app.version.empty()) continue;
        if (compareVersions(found->second.version, app.version) <= 0) continue;
        InstalledApp update = app;
        update.availableVersion = found->second.version;
        updates.push_back(std::move(update));
    }
    m_updates = std::move(updates);

    if (!Flatpak::available()) {
        publishUpdates();
        if (m_root) m_root->setUpdatesStatus({});
        return;
    }
    m_updatesQuery = std::make_unique<Lingmo::base::Process>(&m_application.loop());
    m_updatesQuery->onFinished = [this, generation](int code, bool crashed) {
        if (generation != m_updatesGeneration) return;
        if (!crashed && code == 0) {
            for (const Flatpak::Update& update : Flatpak::parseUpdates(m_updatesQuery->standardOutput())) {
                const InstalledApp* installed = installedAppFor(update.id);
                if (!installed || installed->source != Source::Flatpak) continue;
                bool present = false;
                for (const InstalledApp& known : m_updates)
                    if (known.package == update.id) present = true;
                if (present) continue;
                InstalledApp entry = *installed;
                entry.availableVersion = update.version.empty() ? tr("New version") : update.version;
                m_updates.push_back(std::move(entry));
            }
            publishUpdates();
            if (m_root) m_root->setUpdatesStatus({});
        } else {
            publishUpdates();
            if (m_root) {
                m_root->setUpdatesStatus(tr("Could not check for updates."));
                m_root->setUpdatesRetry(true);
            }
        }
    };
    if (!m_updatesQuery->start("flatpak", {"remote-ls", "--updates", "--app", "--columns=application,version"})) {
        publishUpdates();
        if (m_root) {
            m_root->setUpdatesStatus(tr("Could not check for updates."));
            m_root->setUpdatesRetry(true);
        }
    }
}

void AppWindow::publishUpdates()
{
    std::sort(m_updates.begin(), m_updates.end(), [](const InstalledApp& a, const InstalledApp& b) {
        const std::string an = folded(a.name.empty() ? a.package : a.name);
        const std::string bn = folded(b.name.empty() ? b.package : b.name);
        return an < bn;
    });
    if (m_root) m_root->setUpdates(m_updates);
}

void AppWindow::launchInstalled(const InstalledApp& app)
{
    auto& registry = Lingmo::base::ApplicationRegistry::instance(&m_application.loop());
    std::string desktopId = app.desktopId;
    if (desktopId.empty() && app.source == Source::Flatpak) desktopId = app.package;
    auto entry = desktopId.empty() ? nullptr : registry.byId(desktopId);
    if (!entry && desktopId.ends_with(".desktop"))
        entry = registry.byId(desktopId.substr(0, desktopId.size() - 8));
    if (entry) {
        std::vector<std::string> command = entry->command();
        if (!command.empty()) {
            const std::string program = command.front();
            command.erase(command.begin());
            if (Lingmo::base::Process::startDetached(program, command) > 0) return;
        }
    }
    if (app.source == Source::Flatpak) {
        if (Lingmo::base::Process::startDetached("flatpak", {"run", app.package}) > 0) return;
    }
    const std::string name = app.name.empty() ? app.package : app.name;
    showToast(tr("Could not start") + " " + name + ".");
}

void AppWindow::openCurrentApp()
{
    if (const InstalledApp* installed = installedAppFor(m_currentApp.package)) launchInstalled(*installed);
}

void AppWindow::uninstallCurrentApp()
{
    if (const InstalledApp* installed = installedAppFor(m_currentApp.package))
        uninstallPackage(installed->package, installed->source);
}

const std::vector<App>& AppWindow::flatpakApps()
{
    // A test or a preview feeds the window itself.
    if (m_offline) return m_flatpakApps;
    if (!m_flatpakRead) {
        m_flatpakApps = Flatpak::catalog();
        m_flatpakRead = true;
        loadFlatpakSizes();
    }
    return m_flatpakApps;
}

void AppWindow::loadFlatpakSizes()
{
    if (m_offline || !Flatpak::available() || !m_flatpakSizes.empty()) return;
    m_flatpakSizeQuery = std::make_unique<Lingmo::base::Process>(&m_application.loop());
    m_flatpakSizeQuery->onFinished = [this](int code, bool crashed) {
        if (crashed || code != 0) return;
        m_flatpakSizes = Flatpak::parseSizes(m_flatpakSizeQuery->standardOutput());
        if (m_currentApp.source == Source::Flatpak && m_currentApp.size.empty()) {
            if (const auto size = m_flatpakSizes.find(m_currentApp.package); size != m_flatpakSizes.end()) {
                m_currentApp.size = size->second;
                if (m_root) m_root->showDetail(m_currentApp);
            }
        }
    };
    m_flatpakSizeQuery->start("flatpak", {"remote-ls", "--app", "--columns=application,download-size"});
}

void AppWindow::installFlatpak(const std::string& id, const std::string& name)
{
    const uint64_t token = beginInstall(id, name, kProgressBusy, tr("Installing…"));
    if (m_root) {
        m_root->setInstallPhase(tr("Installing…"));
        m_root->setInstallProgress(kProgressBusy);
        m_root->setInstallRunning(true);
        m_root->setInstallPaused(false);
    }
    upsertTransfer(id, name, 0, true);
    m_installProcess = std::make_unique<Lingmo::base::Process>(&m_application.loop());
    m_installProcess->onFinished = [this, token](int code, bool crashed) {
        if (!installCurrent(token)) return;
        const bool ok = code == 0 && !crashed;
        finishInstall(token, ok, ok ? std::string{} : m_installProcess->standardError());
    };
    App app;
    app.package = id;
    if (!m_installProcess->start("flatpak", Flatpak::installArguments(app)))
        finishInstall(token, false, tr("Could not start the installer."));
}

void AppWindow::loadAptCatalog()
{
    if (m_aptRead) return;
    m_aptRead = true;
    m_officialApps = Apt::catalog();
    m_debianApps = Debian::catalog(m_client.cacheDirectory());

    // An application that is installed already has the name and the icon its
    // desktop entry gives it; the archive only knows the package.
    auto& registry = Lingmo::base::ApplicationRegistry::instance(&m_application.loop());
    std::map<std::string, std::shared_ptr<const Lingmo::base::DesktopEntry>> entries;
    for (const auto& entry : registry.applications()) {
        std::string id = entry->id;
        if (id.ends_with(".desktop")) id.resize(id.size() - 8);
        entries.emplace(folded(id), entry);
    }
    for (App& app : m_officialApps) {
        const auto found = entries.find(folded(app.package));
        if (found == entries.end()) continue;
        const auto& entry = found->second;
        if (!entry->name.empty()) app.name = entry->name;
        // The archive's own applications take the system's icon by name.
        if (!entry->icon.empty()) app.iconUrl = entry->icon;
        if (!entry->categories.empty()) app.category = categoryForDesktop(entry->categories);
    }
    for (App& app : m_debianApps) {
        const auto found = entries.find(folded(app.package));
        if (found == entries.end()) continue;
        const auto& entry = found->second;
        if (!entry->name.empty()) app.name = entry->name;
        if (!entry->categories.empty()) app.category = categoryForDesktop(entry->categories);
    }
}

void AppWindow::attachSources(App& app)
{
    std::vector<Source> sources;
    switch (app.source) {
    // A package of the configured catalog is a package of the official
    // repository: the store serves what the distribution's archive publishes.
    case Source::Store: sources.push_back(Source::Official); break;
    case Source::Flatpak: sources.push_back(Source::Flatpak); break;
    case Source::Official: sources.push_back(Source::Official); break;
    case Source::Debian: sources.push_back(Source::Debian); break;
    }
    // A Flatpak is named after its desktop id; the archive knows the last
    // segment as the package.
    std::string package = app.package;
    if (app.source == Source::Flatpak) {
        const size_t dot = package.rfind('.');
        if (dot != std::string::npos) package = folded(package.substr(dot + 1));
    }
    for (const Source source : Apt::sourcesOf(package))
        if (std::find(sources.begin(), sources.end(), source) == sources.end()) sources.push_back(source);
    app.sources = sources;
}

void AppWindow::installApt(const std::string& package, const std::string& name)
{
    const uint64_t token = beginInstall(package, name, kProgressBusy, tr("Installing…"), false);
    if (m_root) {
        m_root->setInstallPhase(tr("Installing…"));
        m_root->setInstallProgress(kProgressBusy);
        m_root->setInstallRunning(true);
        m_root->setInstallPaused(false);
    }
    upsertTransfer(package, name, 0, true);
    m_installProcess = std::make_unique<Lingmo::base::Process>(&m_application.loop());
    m_installProcess->onFinished = [this, token](int code, bool crashed) {
        if (!installCurrent(token)) return;
        const bool ok = code == 0 && !crashed;
        finishInstall(token, ok, ok ? std::string{} : m_installProcess->standardError());
    };
    if (!m_installProcess->start("pkexec", {"apt-get", "install", "-y", package}))
        finishInstall(token, false, tr("Could not start the installer."));
}

void AppWindow::upsertTransfer(const std::string& package, const std::string& name, double progress, bool busy)
{
    for (Transfer& transfer : m_transfers) {
        if (transfer.package == package) {
            // The title-bar ring only resolves whole percent; repainting it on
            // every curl tick is wasted work. The bubble reads the stored
            // values when it opens, so it still shows the exact number.
            const bool changed = transfer.busy != busy ||
                                 std::abs(transfer.progress - progress) >= 0.01 ||
                                 progress == 0 || progress >= 1;
            transfer.name = name;
            transfer.progress = progress;
            transfer.busy = busy;
            if (changed) refreshTransfers();
            return;
        }
    }
    m_transfers.push_back({package, name, progress, busy});
    refreshTransfers();
}

void AppWindow::upsertTransferBytes(const std::string& package, std::uint64_t downloaded, std::uint64_t total,
                                    double bytesPerSecond)
{
    for (Transfer& transfer : m_transfers) {
        if (transfer.package == package) {
            transfer.downloaded = downloaded;
            transfer.total = total;
            transfer.bytesPerSecond = bytesPerSecond;
            return;  // the byte counts only show when the bubble opens
        }
    }
}

void AppWindow::removeTransfer(const std::string& package)
{
    for (size_t i = 0; i < m_transfers.size(); ++i) {
        if (m_transfers[i].package == package) {
            m_transfers.erase(m_transfers.begin() + i);
            break;
        }
    }
    refreshTransfers();
}

void AppWindow::refreshTransfers()
{
    if (!m_root) return;
    double total = 0;
    for (const Transfer& transfer : m_transfers) total += transfer.progress;
    const int count = int(m_transfers.size());
    const double overall = count > 0 ? total / count : -1;
    m_root->setTransfers(overall, count);
}

void AppWindow::installCurrentApp()
{
    // Defense below the view as well: even a stale or programmatically
    // triggered Installed action must open the application, never install it
    // a second time.
    if (installModeFor(m_currentApp) == InstallButton::Mode::Installed) {
        openCurrentApp();
        return;
    }
    if (m_install.package == m_currentApp.package && m_install.outcome == InstallOutcome::Complete)
        return;  // the successful operation is awaiting the installed-set refresh
    if (operationBusy()) {
        showToast(tr("Another installation is in progress."));
        return;
    }
    const std::string name = m_currentApp.name.empty() ? m_currentApp.package : m_currentApp.name;
    if (m_currentApp.source == Source::Flatpak) {
        installFlatpak(m_currentApp.package, name);
        return;
    }
    if (m_currentApp.source == Source::Official || m_currentApp.source == Source::Debian) {
        installApt(m_currentApp.package, name);
        return;
    }
    if (m_currentApp.filename.empty()) {
        if (m_root) m_root->setInstallPhase(tr("This application has no downloadable package."));
        return;
    }
    const std::string package = m_currentApp.package;
    const uint64_t token = beginInstall(package, name, 0, tr("Downloading…"));
    if (m_root) {
        m_root->setInstallPhase(tr("Downloading…"));
        m_root->setInstallProgress(0);
        m_root->setInstallRunning(true);
        m_root->setInstallPaused(false);
    }
    upsertTransfer(package, name, 0, true);
    const auto deb = safeCachePath(m_client.cacheDirectory() / "packages",
                                   m_currentApp.package + "_" + m_currentApp.version, ".deb");
    m_install.downloadId = m_client.download(appPackageUrl(defaultServerUrl(), m_currentApp), deb,
                      [this, deb, package, name, token](bool ok, std::string, std::string error) {
                          if (!installCurrent(token)) return;
                          m_install.downloadId = 0;
                          if (!ok) {
                              finishInstall(token, false, error);
                              return;
                          }
                          // The download is done; the installer reports no
                          // numbers, so the same install switches to a busy
                          // bar rather than disappearing.
                          m_install.progress = kProgressBusy;
                          m_install.phase = tr("Installing…");
                          // The download can be paused and cancelled; the
                          // pkexec package-install child tree cannot.
                          m_install.controllable = false;
                          if (m_root) {
                              m_root->setInstallControllable(false);
                              m_root->broadcastInstallProgress(package, kProgressBusy);
                              if (m_currentApp.package == package) {
                                  m_root->setInstallProgress(kProgressBusy);
                                  m_root->setInstallPhase(tr("Installing…"));
                              }
                          }
                          m_installProcess = std::make_unique<Lingmo::base::Process>(&m_application.loop());
                          m_installProcess->onFinished = [this, token](int code, bool crashed) {
                              if (!installCurrent(token)) return;
                              const bool ok = code == 0 && !crashed;
                              finishInstall(token, ok, ok ? std::string{} : m_installProcess->standardError());
                          };
                          if (!m_installProcess->start("pkexec", {"/usr/local/bin/ssinstall", deb.string(), "--delete-after-install"}))
                              finishInstall(token, false, tr("Could not start the installer."));
                      },
                      [this, package, name, token](const CatalogClient::ProgressInfo& info) {
                          if (!installCurrent(token)) return;
                          // The name belongs to this download, not to whatever
                          // application the window happens to be showing now.
                          upsertTransfer(package, name, info.fraction, false);
                          upsertTransferBytes(package, info.downloaded, info.total, info.bytesPerSecond);
                          setInstallRunningProgress(info.fraction);
                      });
}

} // namespace AppStore

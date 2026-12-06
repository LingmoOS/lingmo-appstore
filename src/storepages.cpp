// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storepages.h"

#include "base/i18n.h"
#include "base/json.h"

#include "ui/button.h"
#include "ui/color_id.h"
#include "ui/color_mixer.h"
#include "ui/icon.h"
#include "ui/image_view.h"
#include "ui/label.h"
#include "ui/list_view.h"
#include "ui/painter.h"
#include "ui/progress_bar.h"
#include "ui/scroll_view.h"
#include "ui/search_field.h"
#include "ui/theme.h"
#include "ui/window.h"

#include <algorithm>
#include <cctype>
#include <sstream>

using namespace Lingmo::ui;

namespace AppStore {
namespace {

std::string tr(const char* text) { return Lingmo::I18n::tr(text); }

std::string foldedText(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}

std::string detailText(const App& app)
{
    std::string source = app.details.empty() ? app.description : app.details;
    std::string result;
    size_t start = 0;
    while (start <= source.size()) {
        const size_t end = source.find('\n', start);
        std::string line = source.substr(start, end == std::string::npos ? std::string::npos : end - start);
        const size_t first = line.find_first_not_of(" \t");
        if (first != std::string::npos && line.compare(first, 2, "* ") == 0) line.replace(first, 2, "• ");
        if (!result.empty()) result += '\n';
        result += line;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    if (!app.website.empty()) result = tr("Website: ") + app.website + "\n\n" + result;
    if (!app.tags.empty()) result += "\n\n" + tr("Tags: ") + app.tags;
    if (result.empty()) result = tr("No details were published for this application.");
    return result;
}

// The version and the date beside the "About This App" heading.
std::string versionNote(const App& app)
{
    std::string note;
    if (!app.version.empty()) note = tr("Version ") + app.version;
    if (!app.updated.empty()) {
        const std::string date = app.updated.substr(0, std::min<size_t>(10, app.updated.size()));
        note += note.empty() ? date : "  ·  " + date;
    }
    return note;
}

} // namespace

// DiscoverPage

class DiscoverPage::FeatureRow final : public View
{
public:
    explicit FeatureRow(CatalogClient& client)
    {
        m_left = addChild<FeatureCard>(client, tr("NEW"));
        m_right = addChild<FeatureCard>(client, tr("FREE PICKS"));
    }

    FeatureCard* left() const { return m_left; }
    FeatureCard* right() const { return m_right; }

    SizeF sizeHint() const override { return {0, 150}; }

protected:
    void layout() override
    {
        const RectF r = localRect();
        const double gap = 16;
        const double width = std::max(0.0, (r.width - gap) / 2);
        m_left->setGeometry({0, 0, width, r.height});
        m_right->setGeometry({width + gap, 0, width, r.height});
    }

private:
    FeatureCard* m_left;
    FeatureCard* m_right;
};

DiscoverPage::DiscoverPage(CatalogClient& client)
    : ScrollPage(18)
{
    setName("discoverPage");
    m_hero = body()->addChild<HeroCard>(client);
    m_hero->setName("homeHero");
    m_hero->onActivated = [this] {
        if (onOpen && !m_apps.empty()) onOpen(m_apps.front());
    };
    m_features = body()->addChild<FeatureRow>(client);
    m_features->left()->onActivated = [this](const App& app) {
        if (onOpen && !app.package.empty()) onOpen(app);
    };
    m_features->right()->onActivated = [this](const App& app) {
        if (onOpen && !app.package.empty()) onOpen(app);
    };
    m_heading = body()->addChild<SectionHeader>(tr("Editors' Choice"), tr("Popular in the catalog"));
    m_list = body()->addChild<AppListBlock>(client, defaultServerUrl());
    m_list->setName("editorsChoice");
    m_list->setColumns(2);
    m_list->setLimit(8);
    m_list->onActivated = [this](const App& app) {
        if (onOpen) onOpen(app);
    };
    m_status = body()->addChild<StatusLine>();
    m_status->setName("catalogStatus");
    m_status->setVisible(false);
    body()->addBlock(m_hero);
    body()->addBlock(m_features);
    body()->addBlock(m_heading);
    body()->addBlock(m_list);
    body()->addBlock(m_status);
}

void DiscoverPage::setApps(std::vector<App> apps)
{
    m_apps = std::move(apps);
    m_list->actionLabel = actionLabel;
    const std::string server = defaultServerUrl();
    if (m_apps.empty()) {
        const App empty;
        m_hero->setApp(empty, server);
        m_features->left()->setApp(empty, server);
        m_features->right()->setApp(empty, server);
        m_list->setApps({});
        return;
    }
    m_hero->setApp(m_apps.front(), server);
    m_features->left()->setApp(m_apps.size() > 1 ? m_apps[1] : App{}, server);
    m_features->right()->setApp(m_apps.size() > 2 ? m_apps[2] : App{}, server);
    std::vector<App> picks(m_apps.begin() + std::min<size_t>(3, m_apps.size()), m_apps.end());
    m_list->setApps(std::move(picks));
}

void DiscoverPage::setStatus(std::string text)
{
    m_status->setText(std::move(text));
    m_status->setVisible(!m_status->text().empty());
    requestLayout();
    if (window()) window()->requestLayout();
}

void DiscoverPage::setInstallProgress(const std::string& package, double progress)
{
    m_list->setInstallProgress(package, progress);
}

void DiscoverPage::refreshActions() { m_list->refreshActions(); }

// CategoriesPage

CategoriesPage::CategoriesPage(CatalogClient& client)
    : ScrollPage(18)
{
    setName("categoriesPage");
    m_grid = body()->addChild<CategoryGrid>();
    m_grid->setName("categoryGrid");
    m_grid->onCategoryActivated = [this](const std::string& key) {
        if (onCategory) onCategory(key);
    };
    m_heading = body()->addChild<SectionHeader>(tr("Editors' Choice: Top Apps for Every Task"));
    m_list = body()->addChild<AppListBlock>(client, defaultServerUrl());
    m_list->setName("categoryPicks");
    m_list->setColumns(2);
    m_list->setLimit(8);
    m_list->onActivated = [this](const App& app) {
        if (onOpen) onOpen(app);
    };
    body()->addBlock(m_grid);
    body()->addBlock(m_heading);
    body()->addBlock(m_list);
}

void CategoriesPage::setFeatured(std::vector<App> apps)
{
    m_list->actionLabel = actionLabel;
    m_list->setApps(std::move(apps));
}

void CategoriesPage::refreshActions() { m_list->refreshActions(); }

void CategoriesPage::setInstallProgress(const std::string& package, double progress)
{
    m_list->setInstallProgress(package, progress);
}

// BrowsePage

BrowsePage::BrowsePage(CatalogClient& client)
    : ScrollPage(16)
{
    setName("browsePage");
    m_count = body()->addChild<Label>();
    m_count->setName("sectionCount");
    m_count->setFontSize(12);
    m_count->setColor(ColorRecipe(ColorId::DisabledText));
    m_list = body()->addChild<AppListBlock>(client, defaultServerUrl());
    m_list->setName("sectionApplications");
    m_list->setColumns(2);
    m_list->setLimit(40);
    m_list->onActivated = [this](const App& app) {
        if (onOpen) onOpen(app);
    };
    m_status = body()->addChild<StatusLine>();
    m_status->setName("catalogStatus");
    m_status->setVisible(false);
    body()->addBlock(m_count);
    body()->addBlock(m_list);
    body()->addBlock(m_status);
}

void BrowsePage::setApps(std::vector<App> apps)
{
    m_apps = std::move(apps);
    m_count->setText(m_apps.empty() ? std::string{}
                                    : m_apps.size() == 1 ? tr("1 application")
                                                         : std::to_string(m_apps.size()) + " " + tr("applications"));
    m_list->actionLabel = actionLabel;
    m_list->setApps(m_apps);
}

void BrowsePage::refreshActions() { m_list->refreshActions(); }

void BrowsePage::setStatus(std::string text)
{
    m_status->setText(std::move(text));
    m_status->setVisible(!m_status->text().empty());
    requestLayout();
    if (window()) window()->requestLayout();
}

void BrowsePage::setInstallProgress(const std::string& package, double progress)
{
    m_list->setInstallProgress(package, progress);
}

// UpdatesPage

class UpdatesPage::Row final : public View
{
public:
    Row()
        : m_icon(addChild<ThemeIcon>("application-x-executable", 40))
        , m_image(addChild<ImageView>())
        , m_name(addChild<Label>())
        , m_meta(addChild<Label>())
        , m_open(addChild<Button>(tr("Open")))
        , m_update(addChild<Button>(tr("Update")))
        , m_progress(addChild<ProgressBar>())
    {
        setName("updateApplication");
        m_name->setFontSize(14);
        m_name->setWeight(550);
        m_name->setElide(Label::Elide::Right);
        m_meta->setFontSize(12);
        m_meta->setColor(ColorRecipe(ColorId::DisabledText));
        m_meta->setElide(Label::Elide::Right);
        m_image->setFillMode(ImageView::FillMode::PreserveAspectCrop);
        m_image->setCornerRadius(8);
        m_image->setVisible(false);
        m_open->setName("updatesOpen");
        m_update->setName("updatesUpdate");
        m_progress->setName("updatesProgress");
        m_progress->setVisible(false);
        m_open->onClicked = [this] {
            if (onOpen) onOpen(m_app);
        };
        m_update->onClicked = [this] {
            if (onUpdate) onUpdate(m_app);
        };
    }

    std::function<void(const InstalledApp&)> onOpen;
    std::function<void(const InstalledApp&)> onUpdate;

    void bind(const InstalledApp& app, bool busy, double progress)
    {
        m_app = app;
        m_name->setText(app.name.empty() ? app.package : app.name);
        m_meta->setText(app.version + "  \u2192  " + app.availableVersion);
        if (!app.iconFile.empty()) {
            m_image->setSource(app.iconFile);
            m_image->setVisible(true);
            m_icon->setVisible(false);
        } else {
            m_image->setVisible(false);
            m_icon->setVisible(true);
            if (!app.icon.empty()) m_icon->setIconName(app.icon);
        }
        const bool active = busy || progress != kProgressHidden;
        m_open->setVisible(!app.desktopId.empty() && !active);
        m_update->setVisible(!active);
        m_progress->setVisible(active);
        if (!active) {
            m_progress->setIndeterminate(false);
        } else if (progress >= 0) {
            m_progress->setIndeterminate(false);
            m_progress->setValue(progress);
        } else {
            m_progress->setIndeterminate(true);
        }
        m_open->setEnabled(!busy);
        m_update->setEnabled(!busy);
        requestLayout();
    }

    SizeF sizeHint() const override { return {0, 76}; }

protected:
    void layout() override
    {
        const RectF r = localRect();
        m_icon->setGeometry({0, std::round((r.height - 40) / 2), 40, 40});
        m_image->setGeometry({0, std::round((r.height - 40) / 2), 40, 40});
        double x = r.width;
        if (m_update->isVisible()) {
            x -= 84;
            m_update->setGeometry({x, std::round((r.height - 28) / 2), 84, 28});
            x -= 8;
        }
        if (m_open->isVisible()) {
            x -= 64;
            m_open->setGeometry({x, std::round((r.height - 28) / 2), 64, 28});
            x -= 8;
        }
        if (m_progress->isVisible()) {
            x -= 84;
            m_progress->setGeometry({x, std::round(r.height / 2) - 3, 84, 6});
            x -= 8;
        }
        const double textWidth = std::max(0.0, x - 52 - 8);
        m_name->setGeometry({52, 16, textWidth, 20});
        m_meta->setGeometry({52, 40, textWidth, 18});
    }

    void paint(Painter& painter) override
    {
        const Theme& theme = Theme::current();
        painter.drawHorizontalLine(52, localRect().height - 1, std::max(0.0, localRect().width - 60),
                                   theme.text.withAlpha(0.08), painter.borderWidth(1));
    }

private:
    ThemeIcon* m_icon;
    ImageView* m_image;
    Label* m_name;
    Label* m_meta;
    Button* m_open;
    Button* m_update;
    ProgressBar* m_progress;
    InstalledApp m_app;
};

UpdatesPage::UpdatesPage()
    : m_count(addChild<Label>())
    , m_updateAll(addChild<Button>(tr("Update all")))
    , m_status(addChild<StatusLine>())
    , m_empty(addChild<Label>())
    , m_list(addChild<ListView>())
{
    setName("updatesPage");
    m_count->setName("updatesCount");
    m_count->setFontSize(13);
    m_count->setColor(ColorRecipe(ColorId::DisabledText));
    m_updateAll->setName("updatesUpdateAll");
    m_updateAll->onClicked = [this] {
        if (onUpdateAll) onUpdateAll();
    };
    m_status->setName("updatesStatus");
    m_status->setVisible(false);
    m_status->onRetry = [this] {
        if (onRetry) onRetry();
    };
    m_empty->setName("updatesEmpty");
    m_empty->setText(tr("Everything is up to date."));
    m_empty->setFontSize(13);
    m_empty->setColor(ColorRecipe(ColorId::DisabledText));
    m_empty->setVisible(false);
    m_list->setName("updatesList");
    m_list->setRowHeight(76);
    m_list->setMargins({0, 4, 0, 12});
    m_list->createItem = [this] {
        auto row = std::make_unique<Row>();
        row->onOpen = [this](const InstalledApp& app) {
            if (onOpen) onOpen(app);
        };
        row->onUpdate = [this](const InstalledApp& app) {
            if (onUpdate) onUpdate(app);
        };
        return row;
    };
    m_list->bindItem = [this](View* item, size_t row) {
        if (row >= m_apps.size()) return;
        const InstalledApp& app = m_apps[row];
        const auto found = m_displays.find(app.package);
        static_cast<Row*>(item)->bind(app, !m_busyPackage.empty() && m_busyPackage == app.package,
                                      found == m_displays.end() ? kProgressHidden : found->second);
    };
}

void UpdatesPage::setApps(std::vector<InstalledApp> apps)
{
    m_apps = std::move(apps);
    m_busyPackage.clear();
    m_displays.clear();
    m_count->setText(m_apps.size() == 1 ? tr("1 update")
                                       : std::to_string(m_apps.size()) + " " + tr("updates"));
    m_empty->setVisible(m_apps.empty());
    m_updateAll->setEnabled(!m_busy && !m_apps.empty());
    m_list->setRowCount(m_apps.size());
    m_list->reload();
    requestLayout();
}

void UpdatesPage::setStatus(std::string text)
{
    m_status->setText(std::move(text));
    m_status->setVisible(!m_status->text().empty());
    requestLayout();
}

void UpdatesPage::setRetryVisible(bool visible) { m_status->setRetryVisible(visible); }

void UpdatesPage::setBusy(bool busy)
{
    m_busy = busy;
    m_updateAll->setEnabled(!busy && !m_apps.empty());
    if (!busy) {
        m_busyPackage.clear();
        m_displays.clear();
    }
    m_list->reload();
}

void UpdatesPage::setProgress(const std::string& package, double progress)
{
    m_busyPackage = package;
    if (progress == kProgressHidden)
        m_displays.erase(package);
    else
        m_displays[package] = progress;
    m_list->reload();
}

void UpdatesPage::layout()
{
    const RectF r = localRect();
    m_updateAll->setGeometry({std::max(0.0, r.width - 108), 0, 108, 30});
    m_count->setGeometry({0, 6, std::max(0.0, r.width - 124), 18});
    const double top = m_status->isVisible() ? 44 : 34;
    m_status->setGeometry({0, 18, r.width - 124, 22});
    m_empty->setGeometry({0, top, r.width, 20});
    m_list->setGeometry({0, top, r.width, std::max(0.0, r.height - top)});
}

// ResultCard and ResultRow

namespace {

class ResultCard final : public View
{
public:
    explicit ResultCard(CatalogClient& client)
        : m_client(client)
        , m_icon(addChild<AppIcon>(46))
        , m_name(addChild<Label>())
        , m_summary(addChild<Label>())
        , m_action(addChild<Button>(tr("Get")))
        , m_progress(addChild<ProgressBar>())
        , m_preview(addChild<ImageView>())
        , m_placeholder(addChild<Icon>("image", 26))
    {
        setName("searchResult");
        m_name->setFontSize(14);
        m_name->setWeight(600);
        m_name->setElide(Label::Elide::Right);
        m_summary->setFontSize(12);
        m_summary->setColor(ColorRecipe(ColorId::DisabledText));
        m_summary->setElide(Label::Elide::Right);
        m_action->setName("searchResultAction");
        m_progress->setName("searchResultProgress");
        m_progress->setVisible(false);
        m_preview->setFillMode(ImageView::FillMode::PreserveAspectCrop);
        m_preview->setCornerRadius(10);
        m_action->onClicked = [this] {
            if (onActivated) onActivated();
        };
        m_preview->setVisible(false);
        m_placeholder->setColor(ColorRecipe(ColorId::DisabledText));
        setCursorShape(CursorShape::Pointer);
    }

    ~ResultCard() override { m_alive.reset(); }

    std::function<void()> onActivated;

    void setActionText(std::string text) { m_action->setText(std::move(text)); }

    // The install state of this card, in place of the "Get" button.
    void setProgress(double progress)
    {
        if (progress == m_progressValue)
            return;
        m_progressValue = progress;
        const bool active = progress >= 0 || progress == kProgressBusy;
        m_action->setVisible(!active);
        m_progress->setVisible(active);
        if (!active) {
            m_progress->setIndeterminate(false);
        } else if (progress == kProgressBusy) {
            m_progress->setIndeterminate(true);
        } else {
            m_progress->setIndeterminate(false);
            m_progress->setValue(progress);
        }
    }

    void bind(const App& app, const std::string& server)
    {
        if (app.package == m_app.package && app.category == m_app.category) return;
        m_app = app;
        m_icon->bind(m_client, app, server);
        m_name->setText(app.name.empty() ? app.package : app.name);
        m_summary->setText(app.description.empty() ? categoryTitle(app.category) : app.description);
        m_preview->setVisible(false);
        m_placeholder->setVisible(true);
        requestLayout();
        requestPaint();
        fetchPreview(app, server);
    }

protected:
    void layout() override
    {
        const RectF r = localRect();
        m_icon->setGeometry({0, 0, 46, 46});
        const double actionWidth = 72;
        const double textWidth = std::max(0.0, r.width - 58 - actionWidth - 10);
        m_name->setGeometry({58, 2, textWidth, 20});
        m_summary->setGeometry({58, 24, textWidth, 18});
        m_action->setGeometry({r.width - actionWidth, 8, actionWidth, 28});
        m_progress->setGeometry({r.width - actionWidth, 19, actionWidth, 6});
        const RectF preview{0, 62, r.width, std::max(0.0, r.height - 62 - 16)};
        m_preview->setGeometry(preview);
        m_placeholder->setGeometry({std::round((preview.width - 26) / 2), std::round(preview.y + (preview.height - 26) / 2),
                                    26, 26});
    }

    void paint(Painter& painter) override
    {
        const Theme& theme = Theme::current();
        if (m_hovered) painter.fillRoundedRect(localRect().adjusted(2, 2, -2, -2), 12, rowHoverLight(), themeCorners());
        // The picture sits on its own panel, so a mostly white screenshot still
        // reads as a picture rather than as the page.
        painter.fillRoundedRect({0, 62, localRect().width, std::max(0.0, localRect().height - 62 - 16)}, 10,
                                theme.darkMode ? theme.background.lighter(1.08) : theme.alternateBackground,
                                themeCorners());
    }

    void pointerEnter() override { m_hovered = true; requestPaint(); }
    void pointerLeave() override { m_hovered = false; requestPaint(); }
    void pointerRelease(const PointerEvent& event) override
    {
        if (event.button == MouseButton::Left && localRect().contains(event.position) && onActivated) onActivated();
    }

private:
    static Color rowHoverLight()
    {
        const Theme& theme = Theme::current();
        return theme.darkMode ? Color{255, 255, 255, 24} : Color{0, 0, 0, 10};
    }

    void fetchPreview(const App& app, const std::string& server)
    {
        if (app.screenshots.empty() && app.package.empty()) return;
        const std::string url = app.screenshots.empty() ? appScreenshotUrl(server, app, 0) : app.screenshots.front();
        const auto path = safeCachePath(m_client.cacheDirectory() / "screenshots", app.package + "_thumb", ".png");
        if (std::filesystem::exists(path)) {
            show(path);
            return;
        }
        const auto weak = std::weak_ptr<int>(m_alive);
        m_client.download(url, path, [this, weak, package = app.package, path](bool ok, std::string, std::string) {
            if (!ok || weak.expired() || m_app.package != package) return;
            show(path);
        });
    }

    void show(const std::filesystem::path& path)
    {
        m_preview->setSource(path.string());
        m_preview->setVisible(true);
        m_placeholder->setVisible(false);
        requestPaint();
    }

    CatalogClient& m_client;
    AppIcon* m_icon;
    Label* m_name;
    Label* m_summary;
    Button* m_action;
    ProgressBar* m_progress;
    ImageView* m_preview;
    Icon* m_placeholder;
    App m_app;
    double m_progressValue = kProgressHidden;
    bool m_hovered = false;
    std::shared_ptr<int> m_alive = std::make_shared<int>(0);
};

class ResultRow final : public View
{
public:
    ResultRow(CatalogClient& client, std::function<void(const App&)> open,
              std::function<std::string(const App&)> label)
        : m_open(std::move(open))
        , m_label(std::move(label))
    {
        m_left = addChild<ResultCard>(client);
        m_right = addChild<ResultCard>(client);
    }

    void bind(const std::vector<App>& apps, const std::map<std::string, double>& displays, size_t row)
    {
        const size_t left = row * 2;
        bindCard(m_left, apps, displays, left);
        bindCard(m_right, apps, displays, left + 1);
    }

    void setProgress(size_t side, double progress)
    {
        (side == 0 ? m_left : m_right)->setProgress(progress);
    }

protected:
    void layout() override
    {
        const RectF r = localRect();
        const double gap = 28;
        const double width = std::max(0.0, (r.width - gap) / 2);
        m_left->setGeometry({0, 0, width, r.height});
        m_right->setGeometry({width + gap, 0, width, r.height});
    }

private:
    void bindCard(ResultCard* card, const std::vector<App>& apps,
                  const std::map<std::string, double>& displays, size_t index)
    {
        const bool shown = index < apps.size();
        card->setVisible(shown);
        if (!shown) return;
        const App app = apps[index];
        card->bind(app, defaultServerUrl());
        if (m_label) card->setActionText(m_label(app));
        const auto found = displays.find(app.package);
        card->setProgress(found == displays.end() ? kProgressHidden : found->second);
        card->onActivated = [open = m_open, app] {
            if (open) open(app);
        };
    }

    ResultCard* m_left;
    ResultCard* m_right;
    std::function<void(const App&)> m_open;
    std::function<std::string(const App&)> m_label;
};

} // namespace

// ResultsPage

ResultsPage::ResultsPage(CatalogClient& client)
    : m_client(client)
    , m_list(addChild<ListView>())
    , m_summary(addChild<Label>())
    , m_status(addChild<StatusLine>())
{
    setName("resultsPage");
    m_summary->setName("resultsSummary");
    m_summary->setFontSize(12);
    m_summary->setColor(ColorRecipe(ColorId::DisabledText));
    m_status->setName("resultsStatus");
    m_status->setVisible(false);
    m_status->onRetry = [this] {
        if (onRetry) onRetry();
    };
    m_list->setRowHeight(268);
    m_list->setMargins({0, 4, 0, 12});
    m_list->setName("searchResults");
    m_list->createItem = [this] {
        return std::make_unique<ResultRow>(m_client,
                                           [this](const App& app) {
                                               if (onOpen) onOpen(app);
                                           },
                                           [this](const App& app) {
                                               return actionLabel ? actionLabel(app) : tr("Get");
                                           });
    };
    m_list->bindItem = [this](View* item, size_t row) {
        static_cast<ResultRow*>(item)->bind(m_apps, m_displays, row);
    };
}

ResultsPage::~ResultsPage() { m_alive.reset(); }

void ResultsPage::setInstallProgress(const std::string& package, double progress)
{
    if (progress == kProgressHidden)
        m_displays.erase(package);
    else
        m_displays[package] = progress;
    // Only the visible rows showing this package need repainting; the map is
    // also applied when a row is rebound as the list scrolls.
    for (size_t i = 0; i < m_apps.size(); ++i) {
        if (m_apps[i].package != package) continue;
        if (View* item = m_list->itemForRow(i / 2))
            static_cast<ResultRow*>(item)->setProgress(i % 2, progress);
    }
}

void ResultsPage::setQuery(std::string query)
{
    m_query = std::move(query);
    m_apps.clear();
    m_list->setRowCount(0);
    m_list->reload();
    m_summary->setText({});
    requestLayout();
}

void ResultsPage::setApps(std::vector<App> apps)
{
    m_apps = std::move(apps);
    m_list->setRowCount((m_apps.size() + 1) / 2);
    m_list->reload();
    m_list->setScrollPosition({0, 0});
    m_summary->setText(m_apps.empty() ? std::string{}
                                     : m_apps.size() == 1 ? tr("1 result")
                                                          : std::to_string(m_apps.size()) + " " + tr("results"));
    requestLayout();
    requestPaint();
}

void ResultsPage::refreshActions() { m_list->reload(); }

void ResultsPage::setStatus(std::string text)
{
    m_status->setText(std::move(text));
    m_status->setVisible(!m_status->text().empty());
    requestLayout();
}

void ResultsPage::setRetryVisible(bool visible) { m_status->setRetryVisible(visible); }

void ResultsPage::layout()
{
    const RectF r = localRect();
    m_summary->setGeometry({0, 0, r.width, 18});
    m_status->setGeometry({0, 0, r.width, 18});
    const double top = m_summary->text().empty() ? 0 : 28;
    m_list->setGeometry({0, top, r.width, std::max(0.0, r.height - top)});
}

// DetailPage::Header

class DetailPage::Header final : public View
{
public:
    Header()
        : m_icon(addChild<AppIcon>(96))
        , m_title(addChild<Label>())
        , m_subtitle(addChild<Label>())
        , m_badges(addChild<SourceBadges>())
        , m_action(addChild<InstallButton>(tr("Install")))
        , m_progress(addChild<ProgressBar>())
        , m_status(addChild<Label>())
    {
        setName("detailHeader");
        m_icon->setCornerRadius(20);
        m_title->setName("applicationTitle");
        m_title->setFontSize(24);
        m_title->setWeight(650);
        m_title->setElide(Label::Elide::Right);
        m_subtitle->setName("applicationSubtitle");
        m_subtitle->setFontSize(13);
        m_subtitle->setColor(ColorRecipe(ColorId::DisabledText));
        m_subtitle->setElide(Label::Elide::Right);
        m_action->setName("applicationInstall");
        m_progress->setName("applicationInstallProgress");
        m_progress->setVisible(false);
        m_status->setName("applicationInstallStatus");
        m_status->setFontSize(11);
        m_status->setColor(ColorRecipe(ColorId::DisabledText));
        m_status->setTextAlignment(Label::TextAlignment::Right);
        m_status->setWrap(true);
        m_status->setMaximumLineCount(2);
        m_status->setVisible(false);
        // Wired once, not on every layout pass. While an install runs the one
        // button carries all three actions: pause/resume in its main area and
        // cancel in the strip at its right.
        m_action->onClicked = [this] {
            if (m_running) {
                if (m_paused) {
                    if (onResume) onResume();
                } else if (onPause) {
                    onPause();
                }
            } else if (onInstall) {
                onInstall();
            }
        };
        m_action->onCancel = [this] {
            if (m_running && onCancel) onCancel();
        };
    }

    std::function<void()> onInstall;
    std::function<void()> onPause;
    std::function<void()> onResume;
    std::function<void()> onCancel;

    void setApp(const App& app, const std::string& server, CatalogClient& client)
    {
        m_icon->bind(client, app, server);
        m_title->setText(app.name.empty() ? app.package : app.name);
        m_subtitle->setText(app.description.empty() ? categoryTitle(app.category) : app.description);
        m_subtitle->setVisible(!m_subtitle->text().empty());
        m_badges->setApp(app);
        requestLayout();
        requestPaint();
    }

    void setEnabled(bool enabled) { m_action->setEnabled(enabled); }

    void setOffer(InstallButton::Mode mode, std::string label)
    {
        // A fresh offer returns the single button to its resting state and
        // clears the previous application's progress and caption.
        m_running = false;
        m_paused = false;
        m_action->setRunning(false);
        m_action->setMode(mode);
        m_action->setLabel(std::move(label));
        m_progress->setVisible(false);
        m_progress->setIndeterminate(false);
        m_progressValue = kProgressHidden;
        m_status->setText({});
        m_status->setVisible(false);
        m_phaseText.clear();
        requestLayout();
    }

    void setPhase(std::string text)
    {
        if (text == m_phaseText)
            return;
        m_phaseText = std::move(text);
        m_status->setText(m_phaseText);
        m_status->setVisible(!m_phaseText.empty());
    }

    void setProgress(double progress)
    {
        // A known percentage, kProgressBusy, or kProgressHidden. The bar's
        // geometry never changes, so only visibility changes need a layout.
        if (progress == m_progressValue)
            return;
        m_progressValue = progress;
        const bool active = progress >= 0 || progress == kProgressBusy;
        m_progress->setVisible(active);
        if (!active) {
            m_progress->setIndeterminate(false);
        } else if (progress == kProgressBusy) {
            m_progress->setIndeterminate(true);
        } else {
            m_progress->setIndeterminate(false);
            m_progress->setValue(progress);
        }
    }

    void setRunning(bool running)
    {
        if (m_running == running)
            return;
        m_running = running;
        m_action->setRunning(running);
        m_action->setEnabled(true);
        if (!running) m_paused = false;
    }

    void setPaused(bool paused)
    {
        m_paused = paused;
        m_action->setPaused(paused);
    }

    SizeF sizeHint() const override { return {0, 124}; }
    double heightForWidth(double width) const override
    {
        (void)width;
        return 124;
    }

protected:
    void layout() override
    {
        const RectF r = localRect();
        m_icon->setGeometry({0, 6, 96, 96});
        // Wide enough for "Resume" plus the cancel strip inside the same
        // button; the bar below keeps exactly the button's width.
        const double actionWidth = 120;
        const double textX = 116;
        const double textWidth = std::max(0.0, r.width - textX - actionWidth - 16);
        m_title->setGeometry({textX, 12, textWidth, 30});
        m_subtitle->setGeometry({textX, 46, textWidth, 20});
        m_badges->setGeometry({textX, 74, std::min(textWidth, m_badges->sizeHint().width), 22});
        m_action->setGeometry({r.width - actionWidth, 14, actionWidth, 32});
        // Pause/resume and cancel live inside the button, so the caption can
        // sit directly under the bar instead of below a row of buttons.
        m_progress->setGeometry({r.width - actionWidth, 52, actionWidth, 6});
        m_status->setGeometry({r.width - actionWidth, 64, actionWidth, 56});
    }

private:
    AppIcon* m_icon;
    Label* m_title;
    Label* m_subtitle;
    SourceBadges* m_badges;
    InstallButton* m_action;
    ProgressBar* m_progress;
    Label* m_status;
    double m_progressValue = kProgressHidden;
    std::string m_phaseText;
    bool m_running = false;
    bool m_paused = false;
};

// DetailPage::LibraryActions

class DetailPage::LibraryActions final : public View
{
public:
    LibraryActions()
        : m_open(addChild<Button>(tr("Open")))
        , m_uninstall(addChild<Button>(tr("Uninstall")))
    {
        setName("detailLibraryActions");
        m_open->setName("detailOpen");
        m_uninstall->setName("detailUninstall");
        m_open->onClicked = [this] {
            if (onOpen) onOpen();
        };
        m_uninstall->onClicked = [this] {
            if (onUninstall) onUninstall();
        };
        setVisible(false);
    }

    std::function<void()> onOpen;
    std::function<void()> onUninstall;

    void setActions(bool installed, bool launchable)
    {
        setVisible(installed);
        m_open->setVisible(installed && launchable);
        m_uninstall->setVisible(installed);
        requestLayout();
    }

    SizeF sizeHint() const override { return {0, 36}; }
    double heightForWidth(double width) const override
    {
        (void)width;
        return 36;
    }

protected:
    void layout() override
    {
        double x = 0;
        const double gap = 10;
        if (m_open->isVisible()) {
            m_open->setGeometry({x, 0, 88, 32});
            x += 88 + gap;
        }
        m_uninstall->setGeometry({x, 0, 108, 32});
    }

private:
    Button* m_open;
    Button* m_uninstall;
};

// DetailPage

DetailPage::DetailPage(CatalogClient& client)
    : m_client(client)
    , m_scroll(addChild<ScrollView>())
    , m_body(m_scroll->setContent<ScrollPage::Body>(20))
    , m_header(m_body->addChild<Header>())
    , m_actions(m_body->addChild<LibraryActions>())
    , m_strip(m_body->addChild<StatsStrip>())
    , m_changes(m_body->addChild<TextSection>(tr("About This App"), std::string{}))
    , m_previewHeading(m_body->addChild<SectionHeader>(tr("Preview")))
    , m_screenshots(m_body->addChild<ScreenshotStrip>(client))
{
    setName("detailPage");
    m_strip->setName("applicationMetadata");
    m_changes->setName("applicationChanges");
    m_previewHeading->setName("previewHeading");
    m_header->onInstall = [this] {
        if (onInstall) onInstall();
    };
    m_header->onPause = [this] {
        if (onPause) onPause();
    };
    m_header->onResume = [this] {
        if (onResume) onResume();
    };
    m_header->onCancel = [this] {
        if (onCancel) onCancel();
    };
    m_actions->onOpen = [this] {
        if (onOpen) onOpen();
    };
    m_actions->onUninstall = [this] {
        if (onUninstall) onUninstall();
    };
    m_body->addBlock(m_header);
    m_body->addBlock(m_actions);
    m_body->addBlock(m_strip);
    m_body->addBlock(m_changes);
    m_body->addBlock(m_previewHeading);
    m_body->addBlock(m_screenshots);
}

DetailPage::~DetailPage() { m_alive.reset(); }

void DetailPage::setApp(const App& app, const std::string& server)
{
    m_header->setApp(app, server, m_client);
    m_strip->setApp(app);
    m_changes->setText(detailText(app));
    m_changes->setNote(versionNote(app));
    m_screenshots->setApp(app, server);
    m_previewHeading->setVisible(m_screenshots->hasScreenshots());
    requestLayout();
    if (window()) window()->requestLayout();
}

void DetailPage::setLibraryActions(bool installed, bool launchable)
{
    m_actions->setActions(installed, launchable);
}

void DetailPage::setInstallEnabled(bool enabled) { m_header->setEnabled(enabled); }
void DetailPage::setInstallOffer(InstallButton::Mode mode, std::string label)
{
    m_header->setOffer(mode, std::move(label));
}
void DetailPage::setInstallPhase(std::string text) { m_header->setPhase(std::move(text)); }
void DetailPage::setInstallProgress(double progress) { m_header->setProgress(progress); }
void DetailPage::setInstallRunning(bool running) { m_header->setRunning(running); }
void DetailPage::setInstallPaused(bool paused) { m_header->setPaused(paused); }

void DetailPage::scrollToTop() { m_scroll->setScrollPosition({0, 0}); }

void DetailPage::layout()
{
    m_scroll->setGeometry(localRect());
    m_body->setGeometry({0, 0, localRect().width, m_body->heightForWidth(localRect().width)});
}

// InstalledPage

namespace {

class InstalledRow final : public View
{
public:
    InstalledRow()
        : m_icon(addChild<ThemeIcon>("application-x-executable", 36))
        , m_image(addChild<ImageView>())
        , m_name(addChild<Label>())
        , m_meta(addChild<Label>())
        , m_open(addChild<Button>(tr("Open")))
        , m_update(addChild<Button>(tr("Update")))
        , m_remove(addChild<Button>(tr("Uninstall")))
    {
        setName("installedApplication");
        m_name->setFontSize(14);
        m_name->setWeight(550);
        m_meta->setFontSize(12);
        m_meta->setColor(ColorRecipe(ColorId::DisabledText));
        m_meta->setElide(Label::Elide::Right);
        m_image->setFillMode(ImageView::FillMode::PreserveAspectCrop);
        m_image->setCornerRadius(8);
        m_image->setVisible(false);
        m_open->setName("installedOpen");
        m_update->setName("installedUpdate");
        m_remove->setName("installedRemove");
        m_open->onClicked = [this] {
            if (onOpen) onOpen(m_app);
        };
        m_update->onClicked = [this] {
            if (onUpdate) onUpdate(m_app);
        };
        m_remove->onClicked = [this] {
            if (onUninstall) onUninstall(m_app.package, m_app.source);
        };
    }

    std::function<void(const InstalledApp&)> onOpen;
    std::function<void(const InstalledApp&)> onUpdate;
    std::function<void(const std::string&, Source)> onUninstall;

    void bind(const InstalledApp& app, bool busy, const std::string& phase)
    {
        m_app = app;
        m_name->setText(app.name.empty() ? app.package : app.name);
        std::string meta;
        if (app.source == Source::Flatpak) {
            const std::string version = app.version.empty() ? app.size : app.version;
            meta = tr("Flatpak") + (version.empty() ? std::string{} : "  ·  " + version);
        } else if (app.source == Source::Official || app.source == Source::Debian) {
            const std::string version = app.version.empty() ? app.size : app.version;
            meta = sourceName(app.source) + (version.empty() ? std::string{} : "  ·  " + version);
        } else {
            meta = app.size + "  ·  " + app.package;
        }
        if (busy && !phase.empty()) meta = phase;
        m_meta->setText(std::move(meta));
        if (!app.iconFile.empty()) {
            m_image->setSource(app.iconFile);
            m_image->setVisible(true);
            m_icon->setVisible(false);
        } else {
            m_image->setVisible(false);
            m_icon->setVisible(true);
            if (!app.icon.empty()) m_icon->setIconName(app.icon);
        }
        m_open->setVisible(!app.desktopId.empty());
        m_update->setVisible(!app.availableVersion.empty());
        m_open->setEnabled(!busy);
        m_update->setEnabled(!busy);
        m_remove->setEnabled(!busy);
        requestLayout();
    }

    SizeF sizeHint() const override { return {0, 72}; }

protected:
    void layout() override
    {
        const RectF r = localRect();
        m_icon->setGeometry({0, std::round((r.height - 36) / 2), 36, 36});
        m_image->setGeometry({0, std::round((r.height - 36) / 2), 36, 36});
        double x = r.width;
        const double y = std::round((r.height - 28) / 2);
        if (m_remove->isVisible()) {
            x -= 96;
            m_remove->setGeometry({x, y, 96, 28});
            x -= 8;
        }
        if (m_update->isVisible()) {
            x -= 84;
            m_update->setGeometry({x, y, 84, 28});
            x -= 8;
        }
        if (m_open->isVisible()) {
            x -= 64;
            m_open->setGeometry({x, y, 64, 28});
            x -= 8;
        }
        const double textWidth = std::max(0.0, x - 52 - 8);
        m_name->setGeometry({52, 14, textWidth, 20});
        m_meta->setGeometry({52, 38, textWidth, 18});
    }

    void paint(Painter& painter) override
    {
        const Theme& theme = Theme::current();
        painter.drawHorizontalLine(52, localRect().height - 1, std::max(0.0, localRect().width - 60),
                                   theme.text.withAlpha(0.08), painter.borderWidth(1));
    }

private:
    ThemeIcon* m_icon;
    ImageView* m_image;
    Label* m_name;
    Label* m_meta;
    Button* m_open;
    Button* m_update;
    Button* m_remove;
    InstalledApp m_app;
};

} // namespace

InstalledPage::InstalledPage()
    : m_count(addChild<Label>())
    , m_search(addChild<SearchField>(tr("Search installed applications")))
    , m_status(addChild<StatusLine>())
    , m_list(addChild<ListView>())
{
    setName("installedPage");
    m_count->setName("installedCount");
    m_count->setFontSize(13);
    m_count->setColor(ColorRecipe(ColorId::DisabledText));
    m_search->setName("installedSearch");
    m_search->onTextChanged = [this] { applyFilter(); };
    m_status->setName("installedStatus");
    m_status->setVisible(false);
    m_list->setName("installedList");
    m_list->setRowHeight(72);
    m_list->setMargins({0, 4, 0, 12});
    m_list->createItem = [this] {
        auto row = std::make_unique<InstalledRow>();
        row->onOpen = [this](const InstalledApp& app) {
            if (onOpen) onOpen(app);
        };
        row->onUpdate = [this](const InstalledApp& app) {
            if (onUpdate) onUpdate(app);
        };
        row->onUninstall = [this](const std::string& package, Source source) {
            if (onUninstall) onUninstall(package, source);
        };
        return row;
    };
    m_list->bindItem = [this](View* item, size_t row) {
        if (row >= m_apps.size()) return;
        const InstalledApp& app = m_apps[row];
        static_cast<InstalledRow*>(item)->bind(app, m_busyPackage == app.package, m_busyPhase);
    };
}

void InstalledPage::setApps(std::vector<InstalledApp> apps)
{
    m_allApps = std::move(apps);
    m_busyPackage.clear();
    m_busyPhase.clear();
    applyFilter();
}

void InstalledPage::applyFilter()
{
    const std::string needle = foldedText(m_search->text());
    m_apps.clear();
    for (const InstalledApp& app : m_allApps) {
        if (needle.empty() ||
            foldedText(app.name + " " + app.package).find(needle) != std::string::npos)
            m_apps.push_back(app);
    }
    if (m_allApps.empty())
        m_count->setText(tr("No applications installed."));
    else if (needle.empty())
        m_count->setText(tr("Installed applications") + "  " + std::to_string(m_allApps.size()));
    else
        m_count->setText(std::to_string(m_apps.size()) + " / " + std::to_string(m_allApps.size()));
    m_list->setRowCount(m_apps.size());
    m_list->reload();
    requestLayout();
}

void InstalledPage::setStatus(std::string text)
{
    m_status->setText(std::move(text));
    m_status->setVisible(!m_status->text().empty());
    requestLayout();
}

void InstalledPage::setBusy(std::string package, std::string phase)
{
    m_busyPackage = std::move(package);
    m_busyPhase = std::move(phase);
    m_list->reload();
}

void InstalledPage::layout()
{
    const RectF r = localRect();
    m_count->setGeometry({0, 8, std::max(0.0, r.width - 260), 18});
    m_search->setGeometry({std::max(0.0, r.width - 240), 0, 240, 30});
    m_status->setGeometry({0, 32, r.width, 22});
    const double top = m_status->isVisible() ? 58 : 38;
    m_list->setGeometry({0, top, r.width, std::max(0.0, r.height - top)});
}

} // namespace AppStore

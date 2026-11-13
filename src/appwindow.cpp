// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "appwindow.h"

#include "base/i18n.h"
#include "base/json.h"
#include "base/paths.h"
#include "base/application_registry.h"
#include "base/desktop_entry.h"
#include "ui/application.h"
#include "ui/about_dialog.h"
#include "ui/button.h"
#include "ui/color_id.h"
#include "ui/color_provider.h"
#include "ui/header_button.h"
#include "ui/icon.h"
#include "ui/image_view.h"
#include "ui/keys.h"
#include "ui/label.h"
#include "ui/list_view.h"
#include "ui/layout.h"
#include "ui/menu.h"
#include "ui/painter.h"
#include "ui/scroll_view.h"
#include "ui/search_field.h"
#include "ui/segmented_control.h"
#include "ui/styled_label.h"
#include "ui/theme.h"
#include "ui/window_header.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <sstream>

using namespace Lingmo::ui;

namespace AppStore {
namespace {
constexpr double kSidebarWidth = 246;
constexpr double kHeaderHeight = 56;
constexpr double kPageMargin = 26;

std::string tr(const char* text) { return Lingmo::I18n::tr(text); }

std::string folded(std::string text)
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
        if (first != std::string::npos && line.compare(first, 2, "* ") == 0)
            line.replace(first, 2, "• ");
        if (!result.empty()) result += '\n';
        result += line;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    if (!app.website.empty()) result = tr("Website: ") + app.website + "\n\n" + result;
    if (!app.tags.empty()) result += "\n\n" + tr("Tags: ") + app.tags;
    return result;
}

std::filesystem::path safeCachePath(const std::filesystem::path& directory, const std::string& name, const char* suffix)
{
    std::string safe;
    for (unsigned char c : name) safe += std::isalnum(c) || c == '-' || c == '_' ? char(c) : '_';
    return directory / (safe + suffix);
}

std::string iconUrlFor(const std::string& server, const App& app)
{
    if (app.iconUrl.starts_with("https://") || app.iconUrl.starts_with("http://")) return app.iconUrl;
    return appIconUrl(server, app);
}
}

class AppHeaderContent final : public View
{
public:
    explicit AppHeaderContent(std::function<void(View*)> openMenu)
        : m_appTitle(addChild<Label>(tr("App Store")))
        , m_pageTitle(addChild<Label>(tr("Discover applications")))
        , m_menu(addChild<HeaderButton>("menu", 32))
    {
        m_appTitle->setName("windowTitle");
        m_appTitle->setFontSize(16);
        m_appTitle->setVerticallyCentered(true);
        m_pageTitle->setName("pageTitle");
        m_pageTitle->setFontSize(13 * 4.0 / 3.0);
        m_pageTitle->setElide(Label::Elide::Right);
        m_menu->setToolTip(tr("Application menu"));
        m_menu->onClicked = [this, openMenu = std::move(openMenu)] { openMenu(m_menu); };
    }

    void setPageTitle(std::string title) { m_pageTitle->setText(std::move(title)); }
    void setMenuVisible(bool visible) { m_menu->setVisible(visible); requestLayout(); }

protected:
    void layout() override
    {
        const Theme& theme = Theme::current();
        const Window* owner = window();
        const double scale = owner ? owner->scale() : 1;
        const auto snap = [scale](double value) { return std::round(value * scale) / scale; };
        const double titleBaselineHeight = 40 + 12;
        const double titleLeft = 12 + 8;
        const double titleY = theme.smallSpacing;
        const double titleHeight = titleBaselineHeight - theme.smallSpacing - 12;
        m_appTitle->setColor(owner && !owner->isActive() ? theme.disabledText : theme.text);
        m_appTitle->setGeometry({titleLeft, titleY, std::max(0.0, kSidebarWidth - 2 * titleLeft - 44), titleHeight});
        m_menu->setGeometry({kSidebarWidth - 12 - 32, snap((kHeaderHeight - 32) / 2), 32, 32});

        const double baseline = m_appTitle->geometry().y + m_appTitle->baselineOffset() - 1;
        const double pageTop = snap(baseline - m_pageTitle->baselineOffset());
        const double pageLeft = kSidebarWidth + theme.smallSpacing * 1.5;
        m_pageTitle->setColor(owner && !owner->isActive() ? theme.disabledText : theme.text);
        m_pageTitle->setGeometry({pageLeft, pageTop, std::max(0.0, geometry().width - pageLeft - theme.smallSpacing),
                                  m_pageTitle->sizeHint().height});
    }

private:
    Label* m_appTitle;
    Label* m_pageTitle;
    HeaderButton* m_menu;
};

class NavigationRow final : public View
{
public:
    NavigationRow(std::string iconName, std::string title)
        : m_icon(addChild<ThemeIcon>(std::move(iconName), 19)), m_title(addChild<Label>(std::move(title)))
    {
        m_title->setFontSize(13);
        m_title->setWeight(500);
        setCursorShape(CursorShape::Pointer);
    }
    void setSelected(bool selected) { m_selected = selected; requestPaint(); }
    std::function<void()> onClicked;
    bool acceptsPointer() const override { return true; }
protected:
    void layout() override
    {
        const RectF r = localRect();
        m_icon->setGeometry({16, (r.height - 19) / 2, 19, 19});
        const SizeF text = m_title->sizeHint();
        m_title->setGeometry({48, (r.height - text.height) / 2, std::max(0.0, r.width - 60), text.height});
    }
    void paint(Painter& painter) override
    {
        const auto& theme = Theme::current();
        const RectF r = localRect().adjusted(9, 2, -9, -2);
        if (m_selected) {
            painter.fillRoundedRect(r, 9, theme.highlight.withAlpha(theme.darkMode ? 0.23 : 0.13), themeCorners());
            painter.fillRoundedRect({r.x, r.y + 8, 3, r.height - 16}, 1.5, theme.highlight);
        } else if (m_hovered) {
            painter.fillRoundedRect(r, 9, theme.text.withAlpha(0.055), themeCorners());
        }
    }
    void pointerEnter() override { m_hovered = true; requestPaint(); }
    void pointerLeave() override { m_hovered = false; m_pressed = false; requestPaint(); }
    void pointerPress(const PointerEvent& e) override { m_pressed = e.button == MouseButton::Left; }
    void pointerRelease(const PointerEvent& e) override
    {
        if (m_pressed && e.button == MouseButton::Left && localRect().contains(e.position) && onClicked) onClicked();
        m_pressed = false;
    }
private:
    ThemeIcon* m_icon;
    Label* m_title;
    bool m_selected = false;
    bool m_hovered = false;
    bool m_pressed = false;
};

class MetadataStrip final : public View
{
public:
    MetadataStrip()
    {
        static const char* labels[] = {"Version", "Size", "Category", "Updated", "Developer"};
        for (const char* label : labels) {
            auto* title = addChild<Label>(tr(label));
            auto* value = addChild<Label>();
            title->setName("metadataLabel");
            value->setName("metadataValue");
            title->setFontSize(12);
            title->setColor(ColorRecipe(ColorId::DisabledText));
            title->setTextAlignment(Label::TextAlignment::Center);
            value->setFontSize(14);
            value->setWeight(550);
            value->setTextAlignment(Label::TextAlignment::Center);
            value->setElide(Label::Elide::Right);
            m_titles.push_back(title);
            m_values.push_back(value);
        }
    }

    void setValues(const App& app)
    {
        const auto category = std::find_if(categories().begin(), categories().end(), [&](const Category& item) {
            return app.category == item.key;
        });
        const std::string categoryName = category == categories().end() ? app.category : tr(category->title);
        const std::string developer = app.author.empty() ? app.contributor : app.author;
        const std::string values[] = {app.version, app.size, categoryName, app.updated, developer};
        for (size_t i = 0; i < m_values.size(); ++i) m_values[i]->setText(values[i].empty() ? tr("Not available") : values[i]);
    }

protected:
    void layout() override
    {
        const RectF r = localRect();
        const double columnWidth = r.width / double(m_titles.size());
        for (size_t i = 0; i < m_titles.size(); ++i) {
            const double left = columnWidth * i + 6;
            const double width = std::max(0.0, columnWidth - 12);
            m_titles[i]->setGeometry({left, 13, width, 18});
            m_values[i]->setGeometry({left, 36, width, 23});
        }
    }
    void paint(Painter& painter) override
    {
        const Theme& theme = Theme::current();
        painter.drawHorizontalLine(0, 0, localRect().width, theme.text.withAlpha(0.1), painter.borderWidth(1));
        const double step = localRect().width / double(m_titles.size());
        for (size_t i = 1; i < m_titles.size(); ++i)
            painter.drawVerticalLine(step * i, 12, localRect().height - 24, theme.text.withAlpha(0.1), painter.borderWidth(1));
    }

private:
    std::vector<Label*> m_titles;
    std::vector<Label*> m_values;
};

class CardText final : public Button
{
public:
    using Button::Button;
    void forceLayout() { layout(); }
protected:
    void layout() override { Button::layout(); }
    void paint(Painter&) override {}
};

class CardImage final : public ImageView
{
public:
    void forceLayout() { layout(); }
};

class AppRow final : public View
{
public:
    explicit AppRow(CatalogClient& client)
        : m_client(client), m_icon(addChild<CardImage>()), m_fallbackIcon(addChild<ThemeIcon>("applications-other", 52)),
          m_title(addChild<CardText>()), m_subtitle(addChild<CardText>()),
          m_install(addChild<Button>(tr("Install")))
    {
        m_icon->setFillMode(ImageView::FillMode::PreserveAspectFit);
        m_icon->setCornerRadius(10);
        setCursorShape(CursorShape::Pointer);
    }
    void bind(const App& app, std::function<void()> clicked)
    {
        m_app = app;
        m_clicked = std::move(clicked);
        m_title->setText(app.name.empty() ? app.package : app.name);
        m_subtitle->setText(app.description.empty() ? app.package : app.description);
        m_icon->setVisible(true);
        m_fallbackIcon->setVisible(true);
        m_title->setVisible(true);
        m_subtitle->setVisible(true);
        m_install->setVisible(true);
        m_install->onClicked = m_clicked;
        m_title->onClicked = m_clicked;
        m_subtitle->onClicked = m_clicked;
        setName("applicationCard");
        m_icon->setSource({});
        loadIcon(app);
        // Spark Store resolves the display fields from app.json before it
        // requests icon.png. This also handles catalog entries represented by
        // a route path rather than a complete package record.
        const auto requested = app;
        m_client.get(appInfoUrl(defaultServerUrl(), requested), [this, requested](bool ok, std::string body, std::string) {
            if (!ok || m_app.package != requested.package || m_app.category != requested.category) return;
            const auto json = Lingmo::base::json::Value::parse(body);
            if (!json) return;
            m_app = parseAppInfo(*json, requested);
            m_title->setText(m_app.name.empty() ? m_app.package : m_app.name);
            m_subtitle->setText(m_app.description.empty() ? m_app.package : m_app.description);
            loadIcon(m_app);
            if (window()) window()->requestLayout();
            requestPaint();
        });
        layout();
        m_title->forceLayout();
        m_subtitle->forceLayout();
        m_icon->forceLayout();
        if (window()) window()->requestLayout();
        requestPaint();
    }
    ~AppRow() override { m_alive.reset(); }
    bool acceptsPointer() const override { return true; }
protected:
    void layout() override
    {
        const RectF r = localRect();
        m_icon->setGeometry({18, (r.height - 64) / 2, 64, 64});
        m_fallbackIcon->setGeometry({24, (r.height - 52) / 2, 52, 52});
        const double textX = 98;
        const double width = std::max(0.0, r.width - textX - 104);
        m_title->setGeometry({textX, 18, width, 28});
        m_subtitle->setGeometry({textX, 48, width, 40});
        m_install->setGeometry({std::max(textX, r.width - 86), (r.height - 34) / 2, 70, 34});
    }
    void paint(Painter& painter) override
    {
        const auto& theme = Theme::current();
        painter.fillRoundedRect(localRect().adjusted(2, 2, -2, -2), 14,
                                m_hovered ? theme.highlight.withAlpha(0.10) : theme.background, themeCorners());
        painter.drawRoundedRect(localRect().adjusted(2, 2, -2, -2), {14, 0, themeCorners()}, Color{0, 0, 0, 0},
                               painter.borderWidth(1), theme.text.withAlpha(0.08));
        // Keep a readable card state even while image/text children are being
        // rebound by the virtualized list.
    }
    void pointerEnter() override { m_hovered = true; requestPaint(); }
    void pointerLeave() override { m_hovered = false; m_pressed = false; requestPaint(); }
    void pointerPress(const PointerEvent& e) override { m_pressed = e.button == MouseButton::Left; }
    void pointerRelease(const PointerEvent& e) override
    {
        if (m_pressed && e.button == MouseButton::Left && localRect().contains(e.position) && m_clicked) m_clicked();
        m_pressed = false;
    }
private:
    void loadIcon(const App& app)
    {
        const auto path = safeCachePath(m_client.cacheDirectory() / "icons", app.package, ".png");
        if (std::filesystem::exists(path)) {
            m_icon->setSource(path.string());
            m_fallbackIcon->setVisible(false);
            return;
        }
        const auto weak = std::weak_ptr<int>(m_alive);
        m_client.download(iconUrlFor(defaultServerUrl(), app), path,
            [this, weak, package = app.package, path](bool ok, std::string, std::string) {
                if (ok && !weak.expired() && m_app.package == package) {
                    m_icon->setSource(path.string());
                    m_fallbackIcon->setVisible(false);
                    if (window()) window()->requestLayout();
                }
            });
    }

    CatalogClient& m_client;
    CardImage* m_icon;
    ThemeIcon* m_fallbackIcon;
    CardText* m_title;
    CardText* m_subtitle;
    Button* m_install;
    App m_app;
    std::function<void()> m_clicked;
    std::shared_ptr<int> m_alive = std::make_shared<int>(0);
    bool m_hovered = false;
    bool m_pressed = false;
};

class AppGridRow final : public View
{
public:
    explicit AppGridRow(CatalogClient& client)
        : m_cells{addChild<AppRow>(client), addChild<AppRow>(client), addChild<AppRow>(client),
                   addChild<AppRow>(client), addChild<AppRow>(client), addChild<AppRow>(client)} {}
    void bind(const std::vector<App>& apps, size_t row, size_t columns, std::function<void(const App&)> open)
    {
        m_columns = columns;
        layout();
        for (size_t i = 0; i < m_cells.size(); ++i) {
            const size_t index = row * columns + i;
            m_cells[i]->setVisible(i < columns && index < apps.size());
            if (i < columns && index < apps.size()) {
                App app = apps[index];
                m_cells[i]->bind(app, [open, app = std::move(app)] { open(app); });
            }
        }
        requestPaint();
    }
protected:
    void layout() override
    {
        const double gap = 14;
        const double cell = (localRect().width - gap * (m_columns - 1)) / m_columns;
        for (size_t i = 0; i < m_cells.size(); ++i)
            m_cells[i]->setGeometry({i * (cell + gap), 0, cell, localRect().height});
    }
private:
    std::array<AppRow*, 6> m_cells;
    size_t m_columns = 1;
};

class InstalledRow final : public View
{
public:
    explicit InstalledRow(AppWindow& owner)
        : m_owner(owner), m_icon(addChild<ThemeIcon>("application-x-executable", 38)),
          m_title(addChild<Label>()), m_meta(addChild<Label>()), m_remove(addChild<Button>(tr("Uninstall")))
    {
        m_title->setFontSize(14);
        m_title->setWeight(550);
        m_meta->setFontSize(12);
        m_meta->setColor(ColorRecipe(ColorId::DisabledText));
        m_meta->setElide(Label::Elide::Right);
    }
    void bind(std::string package, std::string name, std::string size, std::string icon)
    {
        m_package = std::move(package);
        m_title->setText(name.empty() ? m_package : std::move(name));
        m_meta->setText(std::move(size) + "  |  " + m_package);
        if (!icon.empty()) m_icon->setIconName(std::move(icon));
        m_remove->onClicked = [this, package = m_package] { m_owner.uninstallPackage(package); };
    }
protected:
    void layout() override
    {
        const RectF r = localRect();
        m_icon->setGeometry({4, (r.height - 38) / 2, 38, 38});
        m_remove->setGeometry({std::max(0.0, r.width - 92), (r.height - 32) / 2, 82, 32});
        const double textWidth = std::max(0.0, r.width - 160);
        m_title->setGeometry({56, 14, textWidth, 21});
        m_meta->setGeometry({56, 38, textWidth, 18});
    }
    void paint(Painter& painter) override
    {
        painter.drawHorizontalLine(56, localRect().height - 1, std::max(0.0, localRect().width - 64),
                                   Theme::current().text.withAlpha(0.08), painter.borderWidth(1));
    }
private:
    AppWindow& m_owner;
    ThemeIcon* m_icon;
    Label* m_title;
    Label* m_meta;
    Button* m_remove;
    std::string m_package;
};

class FeatureTile final : public View
{
public:
    FeatureTile(std::string title, std::string subtitle, std::string icon, std::function<void()> clicked)
        : m_title(addChild<Label>(std::move(title))), m_subtitle(addChild<Label>(std::move(subtitle))),
          m_icon(addChild<ThemeIcon>(std::move(icon), 52)), m_clicked(std::move(clicked))
    {
        m_title->setFontSize(23);
        m_title->setWeight(650);
        m_subtitle->setFontSize(14);
        m_subtitle->setColor(ColorRecipe(ColorId::DisabledText));
        setCursorShape(CursorShape::Pointer);
    }
    bool acceptsPointer() const override { return true; }
protected:
    void layout() override
    {
        const auto r = localRect();
        m_title->setGeometry({24, 28, std::max(0.0, r.width - 112), 34});
        m_subtitle->setGeometry({24, 68, std::max(0.0, r.width - 112), 42});
        m_icon->setGeometry({std::max(0.0, r.width - 82), (r.height - 52) / 2, 52, 52});
    }
    void paint(Painter& painter) override
    {
        const auto& theme = Theme::current();
        painter.fillRoundedRect(localRect().adjusted(0, 0, -1, -1), 10,
                                theme.darkMode ? theme.background.lighter(1.16) : theme.highlight.withAlpha(0.12), themeCorners());
    }
    void pointerRelease(const PointerEvent& event) override
    {
        if (event.button == MouseButton::Left && localRect().contains(event.position) && m_clicked) m_clicked();
    }
private:
    Label* m_title;
    Label* m_subtitle;
    ThemeIcon* m_icon;
    std::function<void()> m_clicked;
};

class InstalledPairRow final : public View
{
public:
    explicit InstalledPairRow(AppWindow& owner)
        : m_left(addChild<InstalledRow>(owner)), m_right(addChild<InstalledRow>(owner)) {}
    void bind(const std::vector<InstalledApp>& apps, size_t row)
    {
        const size_t left = row * 2;
        m_left->setVisible(left < apps.size());
        if (left < apps.size()) m_left->bind(apps[left].package, apps[left].name, apps[left].size, apps[left].icon);
        m_right->setVisible(left + 1 < apps.size());
        if (left + 1 < apps.size()) m_right->bind(apps[left + 1].package, apps[left + 1].name, apps[left + 1].size, apps[left + 1].icon);
    }
protected:
    void layout() override
    {
        const double half = localRect().width / 2;
        m_left->setGeometry({0, 0, half - 12, localRect().height});
        m_right->setGeometry({half + 12, 0, half - 12, localRect().height});
    }
private:
    InstalledRow* m_left;
    InstalledRow* m_right;
};

class AppWindow::Root final : public View
{
public:
    explicit Root(AppWindow& owner)
        : m_owner(owner), m_sidebar(addChild<View>()), m_content(addChild<View>()),
          m_windowHeader(addChild<WindowHeader>(kHeaderHeight)),
          m_headerContent(m_windowHeader->setContent<AppHeaderContent>([&owner](View* anchor) { owner.showMenu(anchor); })),
          m_search(m_content->addChild<SearchField>(tr("Search applications"))),
          m_refresh(m_content->addChild<HeaderButton>("refresh", 30)),
          m_status(m_content->addChild<Label>()), m_featureLeft(m_content->addChild<FeatureTile>(tr("Discover applications"), tr("Browse popular applications"), "starred", [&owner] { owner.refresh(); })),
          m_featureRight(m_content->addChild<FeatureTile>(tr("Explore the catalog"), tr("Find tools for work and everyday use"), "applications-other", [&owner] { owner.refresh(); })),
          m_list(m_content->addChild<ListView>()), m_managementTabs(m_content->addChild<TabBar>(std::vector<std::string>{tr("Uninstall applications"), tr("Speed settings")})),
          m_installedCount(m_content->addChild<Label>()), m_installedList(m_content->addChild<ListView>()),
          m_speedHeading(m_content->addChild<Label>(tr("Download source"))), m_speedText(m_content->addChild<Label>()),
          m_speedRefresh(m_content->addChild<Button>(tr("Refresh catalog"))),
          m_detailBack(m_content->addChild<Button>(tr("Back to results"))),
          m_detailIcon(m_content->addChild<ImageView>()), m_detailTitle(m_content->addChild<Label>()),
          m_detailSubtitle(m_content->addChild<Label>()), m_detailMeta(m_content->addChild<Label>()),
          m_metadataStrip(m_content->addChild<MetadataStrip>()),
          m_screenshotScroll(m_content->addChild<ScrollView>()),
          m_screenshotRow(m_screenshotScroll->setContent<Row>()),
          m_infoHeading(m_content->addChild<Label>(tr("Application information"))),
          m_detailText(m_content->addChild<Label>()), m_install(m_content->addChild<Button>(tr("Install"))),
          m_installStatus(m_content->addChild<Label>())
    {
        m_windowHeader->setName("windowHeader");
        m_search->setFrameVisible(true);
        m_refresh->setToolTip(tr("Refresh applications"));
        m_refresh->onClicked = [&owner] { owner.refresh(); };
        m_list->setRowHeight(112);
        m_list->setMargins({4, 4, 4, 4});
        m_featureLeft->setName("homeFeatureLeft");
        m_featureRight->setName("homeFeatureRight");
        m_managementTabs->setContentHeight(38);
        m_installedCount->setFontSize(17);
        m_installedCount->setWeight(600);
        m_installedList->setRowHeight(82);
        m_installedList->setMargins({4, 4, 4, 4});
        m_installedList->createItem = [&owner] { return std::make_unique<InstalledPairRow>(owner); };
        m_installedList->bindItem = [&owner](View* item, size_t row) {
            static_cast<InstalledPairRow*>(item)->bind(owner.m_installedApps, row);
        };
        m_managementTabs->onCurrentChanged = [this](int index) {
            m_speedPage = index == 1;
            updateManagementVisibility();
        };
        m_speedHeading->setFontSize(18);
        m_speedHeading->setWeight(600);
        m_speedText->setFontSize(13);
        m_speedText->setColor(ColorRecipe(ColorId::DisabledText));
        m_speedText->setText(tr("Current Spark Store mirror: ") + defaultServerUrl());
        m_speedRefresh->setVisible(false);
        m_list->createItem = [&owner] { return std::make_unique<AppGridRow>(owner.m_client); };
        m_list->bindItem = [&owner, this](View* item, size_t row) {
            static_cast<AppGridRow*>(item)->bind(owner.m_visibleApps, row, m_gridColumns,
                                                 [&owner](const App& app) { owner.openApp(app); });
        };
        m_search->onTextChanged = [this, &owner] { owner.applySearch(m_search->text()); };
        m_search->onAccepted = [this, &owner] { owner.searchAll(m_search->text()); };
        m_detailBack->onClicked = [this] { showList(); };
        m_detailIcon->setFillMode(ImageView::FillMode::PreserveAspectFit);
        m_detailIcon->setCornerRadius(18);
        m_detailTitle->setFontSize(25);
        m_detailTitle->setWeight(650);
        m_detailSubtitle->setFontSize(13);
        m_detailSubtitle->setColor(ColorRecipe(ColorId::DisabledText));
        m_detailMeta->setFontSize(12);
        m_detailMeta->setColor(ColorRecipe(ColorId::DisabledText));
        m_detailMeta->setWrap(true);
        m_metadataStrip->setName("applicationMetadata");
        m_screenshotScroll->setScrollDirections(true, false);
        m_screenshotScroll->setVerticalBarPolicy(ScrollView::BarPolicy::AlwaysOff);
        m_screenshotRow->setSpacing(12);
        m_infoHeading->setFontSize(19);
        m_infoHeading->setWeight(600);
        m_detailText->setWrap(true);
        m_detailText->setColor(ColorRecipe(ColorId::Text));
        m_install->onClicked = [&owner] { owner.installCurrentApp(); };
        for (const Category& category : categories()) {
            auto* row = m_sidebar->addChild<NavigationRow>(category.icon, tr(category.title));
            m_navRows.push_back(row);
            const std::string key = category.key;
            row->onClicked = [&owner, this, key] { setCurrentCategory(key); owner.loadCategory(key); };
        }
        m_manageRow = m_sidebar->addChild<NavigationRow>("system-software-install", tr("Application management"));
        m_manageRow->setName("applicationManagementNavigation");
        m_manageRow->onClicked = [&owner] { owner.openManagement(); };
        m_navRows.front()->setSelected(true);
        m_windowHeader->setButtonMargin(4);
        m_windowHeader->setButtonsCentered(true);
        m_detailBack->setVisible(false);
        m_detailIcon->setVisible(false);
        m_detailTitle->setVisible(false);
        m_detailSubtitle->setVisible(false);
        m_detailMeta->setVisible(false);
        m_metadataStrip->setVisible(false);
        m_screenshotScroll->setVisible(false);
        m_infoHeading->setVisible(false);
        m_detailText->setVisible(false);
        m_install->setVisible(false);
        m_installStatus->setVisible(false);
        m_featureLeft->setVisible(false);
        m_featureRight->setVisible(false);
        m_managementTabs->setVisible(false);
        m_installedCount->setVisible(false);
        m_installedList->setVisible(false);
        m_speedHeading->setVisible(false);
        m_speedText->setVisible(false);
        m_speedRefresh->setVisible(false);
        m_list->setName("applicationList");
        m_sidebar->setName("glassSidebar");
        m_content->setName("opaqueContent");
    }

    ~Root() override { m_alive.reset(); }

    void setCurrentCategory(const std::string& key)
    {
        m_managementPage = false;
        updateManagementVisibility();
        m_search->clear();
        m_manageRow->setSelected(false);
        for (size_t i = 0; i < categories().size(); ++i) m_navRows[i]->setSelected(categories()[i].key == key);
        const auto found = std::find_if(categories().begin(), categories().end(), [&](const Category& c) { return c.key == key; });
        m_headerContent->setPageTitle(key.empty() ? tr("Discover applications") : (found == categories().end() ? key : tr(found->title)));
        showList();
    }
    void setHeading(std::string text) { m_headerContent->setPageTitle(std::move(text)); }

    void updateApps(const std::vector<App>& apps)
    {
        m_featureLeft->setVisible(false);
        m_featureRight->setVisible(false);
        const size_t count = apps.size();
        m_list->setRowCount((count + m_gridColumns - 1) / m_gridColumns);
        m_list->reload();
        requestLayout();
    }

    void showManagement()
    {
        m_managementPage = true;
        m_speedPage = false;
        m_managementTabs->setCurrentIndex(0);
        m_manageRow->setSelected(true);
        for (auto* row : m_navRows) row->setSelected(false);
        m_headerContent->setPageTitle(tr("Application management"));
        m_search->setVisible(false); m_refresh->setVisible(false); m_status->setVisible(false);
        m_list->setVisible(false); m_featureLeft->setVisible(false); m_featureRight->setVisible(false);
        m_detailBack->setVisible(false); m_detailIcon->setVisible(false); m_detailTitle->setVisible(false);
        m_detailSubtitle->setVisible(false); m_detailMeta->setVisible(false); m_detailText->setVisible(false);
        m_metadataStrip->setVisible(false); m_screenshotScroll->setVisible(false); m_infoHeading->setVisible(false);
        m_install->setVisible(false); m_installStatus->setVisible(false);
        m_managementTabs->setVisible(true);
        updateManagementVisibility();
        requestLayout();
    }
    void updateInstalled(const std::vector<InstalledApp>& apps)
    {
        m_installedCount->setText(tr("Installed applications") + "  " + std::to_string(apps.size()));
        m_installedList->setRowCount((apps.size() + 1) / 2);
        m_installedList->reload();
    }

    void setLocalMenuVisible(bool visible) { m_headerContent->setMenuVisible(visible); }
    std::string searchText() const { return m_search->text(); }

    void showList()
    {
        m_managementPage = false;
        m_manageRow->setSelected(false);
        m_managementTabs->setVisible(false);
        m_installedCount->setVisible(false); m_installedList->setVisible(false);
        m_speedHeading->setVisible(false); m_speedText->setVisible(false); m_speedRefresh->setVisible(false);
        m_detailBack->setVisible(false); m_detailIcon->setVisible(false); m_detailTitle->setVisible(false);
        m_detailSubtitle->setVisible(false); m_detailMeta->setVisible(false); m_detailText->setVisible(false);
        m_metadataStrip->setVisible(false);
        m_screenshotScroll->setVisible(false);
        m_infoHeading->setVisible(false);
        m_install->setVisible(false); m_installStatus->setVisible(false);
        m_search->setVisible(true); m_refresh->setVisible(true);
        m_list->setVisible(true); m_status->setVisible(true); requestLayout();
        updateApps(m_owner.m_visibleApps);
    }

    void showDetail(const App& app)
    {
        m_headerContent->setPageTitle(app.name);
        m_search->setVisible(false); m_refresh->setVisible(false);
        m_list->setVisible(false); m_status->setVisible(false);
        m_featureLeft->setVisible(false); m_featureRight->setVisible(false);
        m_detailBack->setVisible(false); m_detailIcon->setVisible(true); m_detailTitle->setVisible(true);
        m_detailSubtitle->setVisible(true); m_detailMeta->setVisible(false); m_detailText->setVisible(true);
        m_metadataStrip->setVisible(true);
        m_screenshotScroll->setVisible(!app.screenshots.empty());
        m_infoHeading->setVisible(true);
        m_install->setVisible(true); m_installStatus->setVisible(true);
        m_detailTitle->setText(app.name);
        m_detailSubtitle->setText(app.description.empty() ? app.package : app.description);
        m_metadataStrip->setValues(app);
        m_detailText->setText(detailText(app));
        while (!m_screenshotRow->children().empty())
            m_screenshotRow->takeChild(m_screenshotRow->children().back().get());
        m_screenshotImages.clear();
        const RectF contentBounds = m_content->localRect();
        const double pageWidth = std::max(0.0, contentBounds.width - 2 * kPageMargin);
        const double imageWidth = app.screenshots.size() == 1 ? std::min(400.0, pageWidth)
                                                               : std::max(0.0, (pageWidth - 12) / 2);
        const double imageHeight = imageWidth * 0.56;
        const double leadingMargin = app.screenshots.size() == 1 ? (pageWidth - imageWidth) / 2 : 0;
        m_screenshotRow->setMargins({leadingMargin, 0, 0, 0});
        for (size_t i = 0; i < app.screenshots.size(); ++i) {
            auto* screenshot = m_screenshotRow->addChild<ImageView>();
            screenshot->setName("applicationScreenshot");
            screenshot->setFillMode(ImageView::FillMode::PreserveAspectCrop);
            screenshot->setCornerRadius(8);
            LayoutHints screenshotHints;
            screenshotHints.preferredWidth = imageWidth;
            screenshotHints.preferredHeight = imageHeight;
            screenshot->setLayoutHints(screenshotHints);
            m_screenshotImages.push_back(screenshot);
            const auto imagePath = safeCachePath(m_owner.m_client.cacheDirectory() / "screenshots",
                                                  app.package + "_" + std::to_string(i + 1), ".png");
            if (std::filesystem::exists(imagePath)) {
                screenshot->setSource(imagePath.string());
            } else {
                const auto weak = std::weak_ptr<int>(m_alive);
                const std::string url = app.screenshots[i];
                m_owner.m_client.download(url, imagePath,
                    [this, weak, screenshot, package = app.package, imagePath](bool ok, std::string, std::string) {
                        if (!ok || weak.expired() || m_owner.m_currentApp.package != package) return;
                        const auto found = std::find(m_screenshotImages.begin(), m_screenshotImages.end(), screenshot);
                        if (found != m_screenshotImages.end()) screenshot->setSource(imagePath.string());
                    });
            }
        }
        m_detailIcon->setSource({});
        const auto path = safeCachePath(m_owner.m_client.cacheDirectory() / "icons", app.package, ".png");
        if (std::filesystem::exists(path)) m_detailIcon->setSource(path.string());
        else {
            const auto weak = std::weak_ptr<int>(m_alive);
            m_owner.m_client.download(iconUrlFor(defaultServerUrl(), app), path,
                [this, weak, package = app.package, path](bool ok, std::string, std::string) {
                    if (ok && !weak.expired() && m_owner.m_currentApp.package == package) m_detailIcon->setSource(path.string());
                });
        }
        m_install->setEnabled(!app.filename.empty());
        requestLayout();
    }

    void updateStatus(std::string text) { m_status->setText(std::move(text)); }
    void setInstallStatus(std::string text) { m_installStatus->setText(std::move(text)); }
    void setInstallEnabled(bool enabled) { m_install->setEnabled(enabled); }

protected:
    void layout() override
    {
        const RectF r = localRect();
        m_sidebar->setGeometry({0, 0, kSidebarWidth, r.height});
        m_content->setGeometry({kSidebarWidth, 0, std::max(0.0, r.width - kSidebarWidth), r.height});
        m_windowHeader->setGeometry({0, 0, r.width, kHeaderHeight});
        m_manageRow->setGeometry({0, std::max(62.0, r.height - 52), kSidebarWidth, 38});
        double navY = 108;
        for (auto* row : m_navRows) { row->setGeometry({0, navY, kSidebarWidth, 38}); navY += 42; }

        const RectF c = m_content->localRect();
        const double x = kPageMargin, width = std::max(0.0, c.width - 2 * kPageMargin);
        const double contentTop = kHeaderHeight;
        const size_t columns = std::clamp<size_t>(static_cast<size_t>(std::floor(width / 250.0)), 2, 6);
        if (columns != m_gridColumns) {
            m_gridColumns = columns;
            m_list->setRowCount((m_owner.m_visibleApps.size() + m_gridColumns - 1) / m_gridColumns);
            m_list->reload();
        }
        m_search->setGeometry({x, contentTop + 26, std::max(180.0, width - 54), 38});
        m_refresh->setGeometry({c.width - kPageMargin - 34, contentTop + 29, 30, 30});
        m_featureLeft->setGeometry({x, contentTop + 82, 0, 0});
        m_featureRight->setGeometry({x, contentTop + 82, 0, 0});
        m_status->setGeometry({x, contentTop + 76, width, 28});
        m_list->setGeometry({x - 4, contentTop + 104, width + 8,
                             std::max(0.0, c.height - contentTop - 124)});
        m_managementTabs->setGeometry({x, contentTop + 18, 350, 42});
        m_installedCount->setGeometry({x, contentTop + 82, width, 28});
        m_installedList->setGeometry({x - 4, contentTop + 118, width + 8, std::max(0.0, c.height - contentTop - 138)});
        m_speedHeading->setGeometry({x, contentTop + 90, width, 28});
        m_speedText->setGeometry({x, contentTop + 132, width, 44});
        m_speedRefresh->setGeometry({x, contentTop + 190, 150, 36});
        m_detailBack->setGeometry({x, contentTop + 12, 150, 36});
        m_detailIcon->setGeometry({x, contentTop + 18, 76, 76});
        const double infoX = x + 96;
        const double actionWidth = 106;
        const double infoWidth = std::max(0.0, width - 96 - actionWidth - 18);
        m_detailTitle->setGeometry({infoX, contentTop + 14, infoWidth, 30});
        m_detailSubtitle->setGeometry({infoX, contentTop + 47, infoWidth, 38});
        m_install->setGeometry({x + width - actionWidth, contentTop + 22, actionWidth, 36});
        m_installStatus->setGeometry({x + width - actionWidth, contentTop + 62, actionWidth, 32});
        m_metadataStrip->setGeometry({x, contentTop + 108, width, 76});
        const bool hasScreenshots = !m_screenshotImages.empty();
        const double screenshotHeight = hasScreenshots
            ? std::min(430.0, (std::max(0.0, width - (m_screenshotImages.size() == 1 ? 0.0 : 12.0))
                                      / (m_screenshotImages.size() == 1 ? 1.0 : 2.0)) * 0.56) + 8
            : 0;
        const double screenshotsTop = contentTop + 206;
        m_screenshotScroll->setGeometry({x, screenshotsTop, width, screenshotHeight});
        const double informationTop = screenshotsTop + screenshotHeight + 26;
        m_infoHeading->setGeometry({x, informationTop, width, 30});
        m_detailText->setGeometry({x, informationTop + 38, width,
                                   std::max(0.0, c.height - informationTop - 54)});
    }

    void paint(Painter& painter) override
    {
        const Theme& theme = Theme::current();
        const bool glassAvailable = m_owner.m_window.backgroundGlassAvailable();
        const bool active = m_owner.m_window.isActive();
        if (!m_glassDark || *m_glassDark != theme.darkMode || !m_glassAvailable || *m_glassAvailable != glassAvailable
            || !m_windowActive || *m_windowActive != active
            || m_blurHeight != geometry().height || m_blurScale != (window() ? window()->scale() : 1)) {
            const double scale = window() ? window()->scale() : 1;
            const double blurWidth = std::round(kSidebarWidth * scale) / scale;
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
        painter.fillRect({kSidebarWidth, 0, std::max(0.0, geometry().width - kSidebarWidth), geometry().height}, theme.secondBackground);
        const Color sidebar = theme.darkMode ? theme.background.lighter(1.5) : theme.background.darker(1.05);
        painter.fillRect({0, 0, kSidebarWidth, geometry().height}, glassAvailable ? sidebar.withAlpha(0.7) : theme.background);
        painter.drawVerticalLine(kSidebarWidth - 1, 0, geometry().height, theme.text.withAlpha(0.07), painter.borderWidth(1));
    }

private:
    void updateManagementVisibility()
    {
        m_installedCount->setVisible(m_managementPage && !m_speedPage);
        m_installedList->setVisible(m_managementPage && !m_speedPage);
        m_speedHeading->setVisible(m_managementPage && m_speedPage);
        m_speedText->setVisible(m_managementPage && m_speedPage);
        m_speedRefresh->setVisible(false);
    }
    AppWindow& m_owner;
    View* m_sidebar;
    View* m_content;
    WindowHeader* m_windowHeader;
    AppHeaderContent* m_headerContent;
    SearchField* m_search;
    HeaderButton* m_refresh;
    Label* m_status;
    FeatureTile* m_featureLeft;
    FeatureTile* m_featureRight;
    ListView* m_list;
    TabBar* m_managementTabs;
    Label* m_installedCount;
    ListView* m_installedList;
    Label* m_speedHeading;
    Label* m_speedText;
    Button* m_speedRefresh;
    Button* m_detailBack;
    ImageView* m_detailIcon;
    Label* m_detailTitle;
    Label* m_detailSubtitle;
    Label* m_detailMeta;
    MetadataStrip* m_metadataStrip;
    ScrollView* m_screenshotScroll;
    Row* m_screenshotRow;
    std::vector<ImageView*> m_screenshotImages;
    Label* m_infoHeading;
    Label* m_detailText;
    Button* m_install;
    Label* m_installStatus;
    std::vector<NavigationRow*> m_navRows;
    NavigationRow* m_manageRow = nullptr;
    bool m_managementPage = false;
    bool m_speedPage = false;
    size_t m_gridColumns = 2;
    std::shared_ptr<int> m_alive = std::make_shared<int>(0);
    std::optional<bool> m_glassDark;
    std::optional<bool> m_glassAvailable;
    std::optional<bool> m_windowActive;
    double m_blurHeight = -1;
    double m_blurScale = -1;
};

AppWindow::AppWindow(Application& application)
    : m_application(application), m_client(application.loop())
{
    m_window.setTitle(tr("App Store"));
    m_window.setMinimumSize({900, 600});
    m_window.resize({1120, 760});
    m_window.setRestoreId("lingmo-appstore");
    m_window.setTranslucentSubpixelText(false);
    m_window.addShortcut(ControlModifier, key::letter('r'), [this] { refresh(); });
    m_window.addShortcut(ControlModifier, key::letter('q'), [this] { m_application.quit(); });
    m_window.addShortcut(NoModifier, key::F1, [this] { showAbout(); });
    auto root = std::make_unique<Root>(*this);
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
    }
    if (application.platform() == Application::Platform::Wayland) loadCategory("");
}

AppWindow::~AppWindow() = default;
void AppWindow::show() { m_window.show(); }

std::vector<GlobalMenu::Entry> AppWindow::menuEntries()
{
    return {
        {tr("Applications"), {}, {{tr("Refresh"), [this] { refresh(); }, {}, "Ctrl+R", true},
                                   {tr("Quit"), [this] { m_application.quit(); }, {}, "Ctrl+Q", true}}, {}, true},
        {tr("Help"), {}, {{tr("About App Store"), [this] { showAbout(); }, {}, "F1", true}}, {}, true},
    };
}

void AppWindow::showMenu(View* anchor)
{
    m_localMenu = std::make_unique<Menu>();
    auto* app = m_localMenu->addSubmenu(tr("Applications"));
    app->addItem(tr("Refresh"), [this] { refresh(); }, "Ctrl+R");
    app->addItem(tr("Quit"), [this] { m_application.quit(); }, "Ctrl+Q");
    m_localMenu->addItem(tr("About App Store"), [this] { showAbout(); });
    m_localMenu->popupFor(anchor);
}

void AppWindow::showAbout()
{
    if (!m_about) {
        m_about = std::make_unique<AboutDialog>(&m_window);
        m_about->setName(tr("App Store"));
        m_about->setDescription(tr("Browse and install applications from the Spark Store catalog."));
        m_about->setIconSource("lingmo-appstore");
    }
    m_about->show();
}

void AppWindow::refresh() { loadCategory(m_category); }

void AppWindow::openManagement()
{
    ++m_catalogRequestId;
    m_root->showManagement();
    loadInstalledApps();
}

void AppWindow::loadInstalledApps()
{
    m_installedApps.clear();
    m_root->updateInstalled(m_installedApps);
    m_installedQuery = std::make_unique<Lingmo::base::Process>(&m_application.loop());
    m_installedQuery->onFinished = [this](int code, bool crashed) {
        if (crashed || code != 0) return;
        std::map<std::string, std::pair<std::string, std::string>> desktopApps;
        auto& registry = Lingmo::base::ApplicationRegistry::instance(&m_application.loop());
        for (const auto& entry : registry.applications()) {
            std::string id = entry->id;
            if (id.ends_with(".desktop")) id.resize(id.size() - 8);
            desktopApps[folded(std::move(id))] = {entry->name, entry->icon};
        }
        std::istringstream stream(m_installedQuery->standardOutput());
        std::string line;
        while (std::getline(stream, line)) {
            std::istringstream fields(line);
            std::string package, sizeKb, status;
            if (!std::getline(fields, package, '\t') || !std::getline(fields, sizeKb, '\t') ||
                !std::getline(fields, status, '\t') || !status.starts_with("ii")) continue;
            InstalledApp app;
            app.package = package;
            const auto named = desktopApps.find(folded(package));
            if (named == desktopApps.end()) continue;
            app.name = named->second.first;
            app.icon = named->second.second;
            try {
                const double mb = std::stod(sizeKb) / 1024.0;
                app.size = mb >= 1024 ? std::to_string(static_cast<int>(mb / 1024)) + " GB"
                                      : std::to_string(static_cast<int>(mb + 0.5)) + " MB";
            } catch (...) {
                app.size = tr("Size unavailable");
            }
            m_installedApps.push_back(std::move(app));
        }
        std::sort(m_installedApps.begin(), m_installedApps.end(), [](const InstalledApp& a, const InstalledApp& b) {
            const std::string an = folded(a.name.empty() ? a.package : a.name);
            const std::string bn = folded(b.name.empty() ? b.package : b.name);
            return an < bn;
        });
        m_root->updateInstalled(m_installedApps);
    };
    const std::string format = "${binary:Package}\\t${Installed-Size}\\t${db:Status-Abbrev}\\n";
    if (!m_installedQuery->start("dpkg-query", {"-W", "--showformat=" + format}))
        m_root->updateStatus(tr("Could not read installed applications."));
}

void AppWindow::uninstallPackage(std::string package)
{
    m_uninstallProcess = std::make_unique<Lingmo::base::Process>(&m_application.loop());
    m_uninstallProcess->onFinished = [this](int, bool) { loadInstalledApps(); };
    if (!m_uninstallProcess->start("pkexec", {"/opt/durapps/spark-store/bin/store-helper/uninstaller", package}))
        m_root->updateStatus(tr("Could not start the package uninstaller."));
}

void AppWindow::loadCategory(const std::string& category)
{
    const uint64_t requestId = ++m_catalogRequestId;
    m_category = category;
    m_searchQuery.clear();
    m_apps.clear();
    m_visibleApps.clear();
    m_seenApps.clear();
    m_root->updateApps(m_visibleApps);
    if (category.empty()) {
        m_homeRequestsRemaining = 0;
        m_homeRequestsFailed = 0;
        for (const Category& entry : categories()) if (*entry.key) ++m_homeRequestsRemaining;
        m_root->updateStatus(tr("Loading featured applications from all categories…"));
        for (const Category& entry : categories()) {
            const std::string sourceCategory = entry.key;
            if (sourceCategory.empty()) continue;
            m_client.get(catalogUrl(defaultServerUrl(), sourceCategory), [this, sourceCategory, requestId](bool ok, std::string body, std::string error) {
                if (requestId != m_catalogRequestId || !m_category.empty()) return;
                const auto parsed = ok ? Lingmo::base::json::Value::parse(body) : std::nullopt;
                if (!parsed) {
                    ++m_homeRequestsFailed;
                } else {
                    for (App& app : parseCatalog(*parsed, sourceCategory)) {
                        const std::string key = app.category + "/" + app.package;
                        if (m_seenApps.insert(key).second) m_apps.push_back(std::move(app));
                    }
                    m_visibleApps = m_apps;
                    applySearch(m_root->searchText());
                }
                if (m_homeRequestsRemaining > 0) --m_homeRequestsRemaining;
                if (m_homeRequestsRemaining == 0 && m_apps.empty()) {
                    m_root->updateStatus(m_homeRequestsFailed == categories().size() - 1
                        ? (error.empty() ? tr("Could not load featured applications. Check your connection and retry.") : tr("Catalog request failed: ") + error)
                        : tr("No applications are currently available."));
                }
            });
        }
        return;
    }

    m_root->updateStatus(tr("Loading catalog…"));
    m_client.get(catalogUrl(defaultServerUrl(), category), [this, category, requestId](bool ok, std::string body, std::string error) {
        if (requestId != m_catalogRequestId || category != m_category) return;
        const auto parsed = Lingmo::base::json::Value::parse(body);
        if (!ok || !parsed) {
            m_root->updateStatus(error.empty() ? tr("Could not load the application catalog. Check your connection and retry.") : tr("Catalog request failed: ") + error);
            m_root->updateApps(m_visibleApps);
            return;
        }
        m_apps = parseCatalog(*parsed, category);
        m_seenApps.clear();
        for (const App& app : m_apps) m_seenApps.insert(app.category + "/" + app.package);
        m_visibleApps = m_apps;
        m_root->updateApps(m_visibleApps);
        applySearch(m_root->searchText());
    });
}

void AppWindow::applySearch(const std::string& query)
{
    if (query != m_searchQuery) m_searchQuery.clear();
    const std::string needle = folded(query);
    m_visibleApps.clear();
    for (const App& app : m_apps) {
        const std::string haystack = folded(app.name + " " + app.package + " " + app.description + " " + app.author);
        if (needle.empty() || haystack.find(needle) != std::string::npos) m_visibleApps.push_back(app);
    }
    m_root->updateApps(m_visibleApps);
    m_root->updateStatus(m_visibleApps.empty() ? (m_apps.empty() ? tr("No applications were found in this category.") : tr("No matching applications."))
                                                : std::to_string(m_visibleApps.size()) + " " + tr("applications"));
}

void AppWindow::searchAll(const std::string& query)
{
    if (query.empty()) {
        loadCategory(m_category);
        return;
    }
    const uint64_t requestId = ++m_catalogRequestId;
    m_searchQuery = query;
    m_apps.clear();
    m_visibleApps.clear();
    m_root->setHeading(tr("Search results"));
    m_root->updateApps(m_visibleApps);
    m_root->updateStatus(tr("Searching the Spark Store catalog…"));
    m_client.get(searchCatalogUrl(query), [this, query, requestId](bool ok, std::string body, std::string error) {
        if (requestId != m_catalogRequestId || query != m_searchQuery) return;
        const auto parsed = Lingmo::base::json::Value::parse(body);
        if (!ok || !parsed) {
            m_root->updateStatus(error.empty() ? tr("Search request failed.") : error);
            return;
        }
        m_apps = parseCatalog(*parsed, "");
        m_visibleApps = m_apps;
        m_root->updateApps(m_visibleApps);
        m_root->updateStatus(m_apps.empty() ? tr("No matching applications.")
                                            : std::to_string(m_apps.size()) + " " + tr("applications"));
    });
}

void AppWindow::openApp(App app) { loadAppInfo(std::move(app)); }

void AppWindow::loadAppInfo(App app)
{
    m_currentApp = std::move(app);
    m_root->showDetail(m_currentApp);
    if (m_application.platform() == Application::Platform::Headless) return;
    m_root->setInstallStatus(tr("Loading application information…"));
    const App requested = m_currentApp;
    m_client.get(appInfoUrl(defaultServerUrl(), requested), [this, requested](bool ok, std::string body, std::string error) {
        if (m_currentApp.package != requested.package || m_currentApp.category != requested.category) return;
        const auto json = Lingmo::base::json::Value::parse(body);
        if (!ok || !json) {
            m_root->setInstallStatus(error.empty() ? tr("Could not load application details.") : error);
            return;
        }
        m_currentApp = parseAppInfo(*json, requested);
        m_root->showDetail(m_currentApp);
        m_root->setInstallStatus({});
    });
}

void AppWindow::installCurrentApp()
{
    if (m_currentApp.filename.empty()) {
        m_root->setInstallStatus(tr("This application has no downloadable package."));
        return;
    }
    m_root->setInstallEnabled(false);
    m_root->setInstallStatus(tr("Downloading package…"));
    const auto deb = safeCachePath(m_client.cacheDirectory() / "packages", m_currentApp.package + "_" + m_currentApp.version, ".deb");
    const std::string package = m_currentApp.package;
    m_client.download(appPackageUrl(defaultServerUrl(), m_currentApp), deb, [this, deb, package](bool ok, std::string, std::string error) {
        if (!ok) {
            if (m_currentApp.package == package) {
                m_root->setInstallStatus(error.empty() ? tr("Package download failed.") : error);
                m_root->setInstallEnabled(true);
            }
            return;
        }
        if (m_currentApp.package == package) m_root->setInstallStatus(tr("Verifying and installing…"));
        m_installProcess = std::make_unique<Lingmo::base::Process>(&m_application.loop());
        m_installProcess->onFinished = [this, package](int code, bool crashed) {
            if (m_currentApp.package == package) {
                m_root->setInstallStatus(code == 0 && !crashed ? tr("Installation complete.") : tr("Installation failed. Check the system package log."));
                m_root->setInstallEnabled(true);
            }
        };
        if (!m_installProcess->start("pkexec", {"/usr/local/bin/ssinstall", deb.string(), "--delete-after-install"})) {
            if (m_currentApp.package == package) {
                m_root->setInstallStatus(tr("Could not start the package installer."));
                m_root->setInstallEnabled(true);
            }
        }
    });
}

} // namespace AppStore

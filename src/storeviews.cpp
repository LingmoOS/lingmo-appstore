// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storeviews.h"

#include "base/i18n.h"
#include "base/process.h"

#include "ui/button.h"
#include "ui/color_id.h"
#include "ui/color_mixer.h"
#include "ui/color_provider.h"
#include "ui/dialog_window.h"
#include "ui/glass_surface.h"
#include "ui/icon.h"
#include "ui/image_view.h"
#include "ui/keys.h"
#include "ui/label.h"
#include "ui/painter.h"
#include "ui/path.h"
#include "ui/progress_bar.h"
#include "ui/scroll_view.h"
#include "ui/theme.h"
#include "ui/window.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

using namespace Lingmo::ui;

namespace AppStore {
namespace {

std::string tr(const char* text) { return Lingmo::I18n::tr(text); }

constexpr double kCardRadius = 14;
constexpr double kInnerRadius = 12;

Color cardFill()
{
    const Theme& theme = Theme::current();
    return theme.darkMode ? theme.background.lighter(1.14) : theme.alternateBackground;
}

// A row's hover wash. The alpha is a byte here, not a 0–1 fraction, so it must
// never be fed back through Color::withAlpha(); `strength` scales the wash for
// a press instead.
Color rowHover(double strength = 1)
{
    const Theme& theme = Theme::current();
    const double base = theme.darkMode ? 26 : 12;
    const auto alpha = uint8_t(std::min(255.0, std::round(base * strength)));
    return theme.darkMode ? Color{255, 255, 255, alpha} : Color{0, 0, 0, alpha};
}

} // namespace

std::filesystem::path safeCachePath(const std::filesystem::path& directory, const std::string& name, const char* suffix)
{
    std::string safe;
    for (unsigned char c : name) safe += std::isalnum(c) || c == '-' || c == '_' ? char(c) : '_';
    if (safe.empty()) safe = "entry";
    return directory / (safe + suffix);
}

std::string iconUrlFor(const std::string& server, const App& app)
{
    if (app.iconUrl.starts_with("https://") || app.iconUrl.starts_with("http://")) return app.iconUrl;
    // Flatpak metadata points at a file that is already on disk.
    if (app.iconUrl.starts_with("/")) return app.iconUrl;
    // The archives have no picture to download: the system's icon theme and
    // Debian's AppStream pictures are the ones the store draws.
    if (app.source != Source::Store) return {};
    return appIconUrl(server, app);
}

// AppIcon

AppIcon::AppIcon(double size)
    : m_size(size)
    , m_cornerRadius(std::round(size * 0.22))
{
    m_image = addChild<ImageView>();
    m_image->setName("applicationIcon");
    m_image->setFillMode(ImageView::FillMode::PreserveAspectCrop);
    m_image->setCornerRadius(m_cornerRadius);
    m_fallback = addChild<ThemeIcon>("application-x-executable", std::round(size * 0.72));
    // The glyph stands in until the picture is decoded: a file that is read
    // from the cache still takes a frame or two before it can be drawn.
    m_image->onStatusChanged = [this](ImageView::Status status) {
        const bool stand = status != ImageView::Status::Ready;
        if (m_fallback->isVisible() != stand) {
            m_fallback->setVisible(stand);
            requestPaint();
        }
    };
}

AppIcon::~AppIcon() { m_alive.reset(); }

void AppIcon::setCornerRadius(double radius)
{
    m_cornerRadius = radius;
    m_image->setCornerRadius(radius);
    requestPaint();
}

void AppIcon::bind(CatalogClient& client, const App& app, const std::string& server)
{
    if (app.package.empty() || app.package == m_package) return;
    m_package = app.package;
    m_image->setSource({});
    m_fallback->setVisible(true);
    load(client, app, server);
    requestPaint();
}

void AppIcon::load(CatalogClient& client, const App& app, const std::string& server)
{
    // A package of the archives has no picture to fetch: the system's own icon
    // theme names it after the package, or after the desktop entry's icon.
    if (app.source == Source::Official) {
        const std::string themed = app.iconUrl.empty() ? app.package : app.iconUrl;
        m_fallback->setIconName(themeIconPath(themed, int(m_size), 1).empty() ? "application-x-executable" : themed);
        m_fallback->setVisible(true);
        m_image->setSource({});
        return;
    }
    const auto path = safeCachePath(client.cacheDirectory() / "icons", app.package, ".png");
    if (std::filesystem::exists(path)) {
        m_image->setSource(path.string());
        return;
    }
    const std::string icon = iconUrlFor(server, app);
    if (icon.starts_with("/")) {
        // Flatpak keeps its icons on disk already.
        m_image->setSource(icon);
        return;
    }
    const auto weak = std::weak_ptr<int>(m_alive);
    const std::string package = app.package;
    client.download(icon, path, [this, weak, package, path](bool ok, std::string, std::string) {
        if (!ok || weak.expired() || m_package != package) return;
        m_image->setSource(path.string());
    });
}

void AppIcon::layout()
{
    const RectF r = localRect();
    m_image->setGeometry(r);
    const double glyph = std::round(m_size * 0.72);
    m_fallback->setGeometry({std::round((r.width - glyph) / 2), std::round((r.height - glyph) / 2), glyph, glyph});
}

// AppListCell

AppListCell::AppListCell(CatalogClient& client)
    : m_client(client)
    , m_icon(addChild<AppIcon>(52))
    , m_name(addChild<Label>())
    , m_summary(addChild<Label>())
    , m_action(addChild<Button>(tr("Get")))
    , m_progress(addChild<ProgressBar>())
    , m_percent(addChild<Label>())
{
    m_name->setName("applicationName");
    m_name->setFontSize(15);
    m_name->setWeight(600);
    m_name->setElide(Label::Elide::Right);
    m_summary->setName("applicationSummary");
    m_summary->setFontSize(12);
    m_summary->setColor(ColorRecipe(ColorId::DisabledText));
    m_summary->setElide(Label::Elide::Right);
    m_action->setName("applicationAction");
    m_action->onClicked = [this] {
        if (onAction)
            onAction();
        else if (onActivated)
            onActivated();
    };
    m_progress->setName("applicationListProgress");
    m_progress->setVisible(false);
    m_percent->setName("applicationListPercent");
    m_percent->setFontSize(10);
    m_percent->setColor(ColorRecipe(ColorId::DisabledText));
    m_percent->setTextAlignment(Label::TextAlignment::Right);
    m_percent->setVisible(false);
    setCursorShape(CursorShape::Pointer);
}

void AppListCell::setActionText(std::string text) { m_action->setText(std::move(text)); }

void AppListCell::setProgress(double progress)
{
    // The geometry is fixed: a percentage only repaints the bar, it never
    // needs a layout pass. Caching the value keeps the frequent download
    // updates from touching views that did not change.
    if (progress == m_progressValue)
        return;
    m_progressValue = progress;
    const bool active = progress >= 0 || progress == kProgressBusy;
    m_action->setVisible(!active);
    m_progress->setVisible(active);
    m_percent->setVisible(active && progress >= 0);
    if (!active) {
        m_progress->setIndeterminate(false);
    } else if (progress == kProgressBusy) {
        m_progress->setIndeterminate(true);
    } else {
        m_progress->setIndeterminate(false);
        m_progress->setValue(progress);
        const std::string text = std::to_string(int(std::lround(progress * 100))) + "%";
        if (text != m_percentText) {
            m_percentText = text;
            m_percent->setText(text);
        }
    }
}

void AppListCell::bind(const App& app, std::string server)
{
    m_icon->bind(m_client, app, server);
    m_name->setText(app.name.empty() ? app.package : app.name);
    m_summary->setText(app.description.empty() ? categoryTitle(app.category) : app.description);
    requestLayout();
    requestPaint();
}

void AppListCell::layout()
{
    const RectF r = localRect();
    m_icon->setGeometry({0, std::round((r.height - 52) / 2), 52, 52});
    const double actionWidth = 72;
    const double textX = 68;
    const double textWidth = std::max(0.0, r.width - textX - actionWidth - 12);
    m_name->setGeometry({textX, 16, textWidth, 20});
    m_summary->setGeometry({textX, 40, textWidth, 18});
    const double actionX = std::max(textX, r.width - actionWidth);
    m_action->setGeometry({actionX, std::round((r.height - 28) / 2), actionWidth, 28});
    m_percent->setGeometry({actionX, 26, actionWidth, 14});
    m_progress->setGeometry({actionX, 44, actionWidth, 6});
}

void AppListCell::paint(Painter& painter)
{
    if (m_hovered || m_pressed) {
        painter.fillRoundedRect(localRect().adjusted(2, 2, -2, -2), 10, rowHover(m_pressed ? 1.8 : 1.0),
                                themeCorners());
    }
}

void AppListCell::pointerEnter() { m_hovered = true; requestPaint(); }

void AppListCell::pointerLeave()
{
    m_hovered = false;
    m_pressed = false;
    requestPaint();
}

void AppListCell::pointerPress(const PointerEvent& event) { m_pressed = event.button == MouseButton::Left; }

void AppListCell::pointerRelease(const PointerEvent& event)
{
    const bool activated = m_pressed && event.button == MouseButton::Left && localRect().contains(event.position);
    m_pressed = false;
    requestPaint();
    if (activated && onActivated) onActivated();
}

// CategoryCell

CategoryCell::CategoryCell(std::string key, std::string title, std::string icon)
    : m_key(std::move(key))
    , m_icon(addChild<ThemeIcon>(std::move(icon), 20))
    , m_title(addChild<Label>(std::move(title)))
{
    m_title->setFontSize(13);
    setCursorShape(CursorShape::Pointer);
    setSeparatorVisible(true);
}

void CategoryCell::setSeparatorVisible(bool visible)
{
    m_separator = visible;
    requestPaint();
}

void CategoryCell::layout()
{
    const RectF r = localRect();
    m_icon->setGeometry({2, std::round((r.height - 20) / 2), 20, 20});
    m_title->setGeometry({34, std::round((r.height - 18) / 2), std::max(0.0, r.width - 48), 18});
}

void CategoryCell::paint(Painter& painter)
{
    const Theme& theme = Theme::current();
    if (m_hovered) painter.fillRoundedRect(localRect().adjusted(0, 3, 0, -3), 8, rowHover(), themeCorners());
    if (m_separator)
        painter.drawHorizontalLine(34, localRect().height - 1, std::max(0.0, localRect().width - 34),
                                   theme.text.withAlpha(0.08), painter.borderWidth(1));
}

void CategoryCell::pointerEnter() { m_hovered = true; requestPaint(); }
void CategoryCell::pointerLeave() { m_hovered = false; requestPaint(); }

void CategoryCell::pointerRelease(const PointerEvent& event)
{
    if (event.button == MouseButton::Left && localRect().contains(event.position) && onActivated) onActivated();
}

// CategoryGrid

CategoryGrid::CategoryGrid()
{
    for (const Category& category : categories()) {
        if (*category.key == '\0') continue;
        auto* cell = addChild<CategoryCell>(category.key, tr(category.title), category.icon);
        cell->onActivated = [this, key = std::string(category.key)] {
            if (onCategoryActivated) onCategoryActivated(key);
        };
        m_cells.push_back(cell);
    }
}

SizeF CategoryGrid::sizeHint() const { return {0, heightForWidth(geometry().width)}; }

namespace {

int categoryColumns(double width)
{
    if (width < 400) return 1;
    if (width < 640) return 2;
    return 3;
}

} // namespace

double CategoryGrid::heightForWidth(double width) const
{
    const int columns = categoryColumns(width);
    const size_t rows = (m_cells.size() + size_t(columns) - 1) / size_t(columns);
    return rows * 44 + std::max(0.0, (rows - 1) * 2.0);
}

void CategoryGrid::layout()
{
    const RectF r = localRect();
    const int columns = categoryColumns(r.width);
    const double gap = 28;
    const double columnWidth = std::max(0.0, (r.width - gap * (columns - 1)) / columns);
    const size_t rows = (m_cells.size() + size_t(columns) - 1) / size_t(columns);
    for (size_t i = 0; i < m_cells.size(); ++i) {
        const size_t row = i / size_t(columns);
        const size_t column = i % size_t(columns);
        m_cells[i]->setSeparatorVisible(row + 1 < rows);
        m_cells[i]->setGeometry({column * (columnWidth + gap), double(row) * 46.0, columnWidth, 44});
    }
}

// StatsStrip

StatsStrip::StatsStrip()
{
    static const char* const labels[] = {Lingmo::I18n::trNoop("Version"), Lingmo::I18n::trNoop("Size"),
                                         Lingmo::I18n::trNoop("Category"), Lingmo::I18n::trNoop("Updated"),
                                         Lingmo::I18n::trNoop("Developer"), Lingmo::I18n::trNoop("Source")};
    for (const char* label : labels) {
        auto* title = addChild<Label>(tr(label));
        auto* value = addChild<Label>();
        title->setName("metadataLabel");
        value->setName("metadataValue");
        title->setFontSize(11);
        title->setColor(ColorRecipe(ColorId::DisabledText));
        title->setTextAlignment(Label::TextAlignment::Center);
        title->setLetterSpacing(0.4);
        value->setFontSize(14);
        value->setWeight(600);
        value->setTextAlignment(Label::TextAlignment::Center);
        value->setElide(Label::Elide::Right);
        m_titles.push_back(title);
        m_values.push_back(value);
    }
}

void StatsStrip::setApp(const App& app)
{
    const std::string category = categoryTitle(app.category);
    const std::string developer = app.author.empty() ? app.contributor : app.author;
    // The catalog dates carry a time of day; the strip reads better as a date.
    const std::string updated = app.updated.size() > 10 ? app.updated.substr(0, 10) : app.updated;
    const std::string source = sourceName(app.source);
    const std::string values[] = {app.version, app.size, category, updated, developer, source};
    for (size_t i = 0; i < m_values.size(); ++i)
        m_values[i]->setText(values[i].empty() ? tr("Not available") : values[i]);
    requestLayout();
    requestPaint();
}

SizeF StatsStrip::sizeHint() const { return {0, heightForWidth(geometry().width)}; }

double StatsStrip::heightForWidth(double width) const
{
    // Six narrow facts become illegible on a small window; two rows of three
    // retain the labels and their values without squeezing them.
    return width < 640 ? 116 : 72;
}

void StatsStrip::layout()
{
    const RectF r = localRect();
    const bool compact = r.width < 640;
    const int columns = compact ? 3 : 6;
    const double rowHeight = compact ? 58 : 72;
    const double columnWidth = r.width / columns;
    for (size_t i = 0; i < m_titles.size(); ++i) {
        const int row = compact ? int(i) / 3 : 0;
        const int column = int(i) % columns;
        const double left = columnWidth * column;
        const double top = row * rowHeight;
        m_titles[i]->setGeometry({left + 6, top + (compact ? 8 : 14), std::max(0.0, columnWidth - 12), 16});
        m_values[i]->setGeometry({left + 6, top + (compact ? 26 : 32), std::max(0.0, columnWidth - 12), 20});
    }
}

void StatsStrip::paint(Painter& painter)
{
    const Theme& theme = Theme::current();
    const RectF r = localRect();
    const bool compact = r.width < 640;
    const int columns = compact ? 3 : 6;
    const double rowHeight = compact ? 58 : 72;
    painter.drawHorizontalLine(0, 0, r.width, theme.text.withAlpha(0.1), painter.borderWidth(1));
    painter.drawHorizontalLine(0, r.height - 1, r.width, theme.text.withAlpha(0.1), painter.borderWidth(1));
    if (compact) painter.drawHorizontalLine(0, rowHeight, r.width, theme.text.withAlpha(0.08), painter.borderWidth(1));
    const double step = r.width / columns;
    const int rows = compact ? 2 : 1;
    for (int row = 0; row < rows; ++row) {
        for (int column = 1; column < columns; ++column)
            painter.drawVerticalLine(step * column, row * rowHeight + (compact ? 8 : 14), compact ? 42 : 44,
                                     theme.text.withAlpha(0.1), painter.borderWidth(1));
    }
}

// SectionHeader

SectionHeader::SectionHeader(std::string title, std::string note)
    : m_title(addChild<Label>(std::move(title)))
    , m_note(addChild<Label>(std::move(note)))
{
    m_title->setFontSize(19);
    m_title->setWeight(650);
    m_title->setElide(Label::Elide::Right);
    m_note->setFontSize(12);
    m_note->setColor(ColorRecipe(ColorId::DisabledText));
    m_note->setTextAlignment(Label::TextAlignment::Right);
    m_note->setElide(Label::Elide::Right);
}

void SectionHeader::setTitle(std::string title) { m_title->setText(std::move(title)); }

void SectionHeader::setNote(std::string note)
{
    m_note->setText(std::move(note));
    m_note->setVisible(!m_note->text().empty());
}

void SectionHeader::layout()
{
    const RectF r = localRect();
    // An empty note must not reserve almost half the heading's width.
    const double noteWidth = m_note->text().empty() ? 0 : std::min(280.0, r.width * 0.45);
    m_title->setGeometry({0, std::round((r.height - 24) / 2), std::max(0.0, r.width - noteWidth - (noteWidth > 0 ? 12 : 0)), 24});
    m_note->setGeometry({std::max(0.0, r.width - noteWidth), std::round((r.height - 18) / 2) + 2, noteWidth, 18});
}

// StatusLine

StatusLine::StatusLine()
    : m_label(addChild<Label>())
    , m_retry(addChild<Button>(tr("Retry")))
{
    m_label->setName("statusText");
    m_label->setFontSize(12);
    m_label->setColor(ColorRecipe(ColorId::DisabledText));
    m_label->setElide(Label::Elide::Right);
    m_retry->setName("statusRetry");
    m_retry->setVisible(false);
    m_retry->onClicked = [this] {
        if (onRetry) onRetry();
    };
}

void StatusLine::setText(std::string text)
{
    m_text = std::move(text);
    m_label->setText(m_text);
    requestLayout();
}

double StatusLine::heightForWidth(double width) const
{
    (void)width;
    return 22;
}

void StatusLine::setRetryVisible(bool visible)
{
    m_retry->setVisible(visible);
    requestLayout();
}

void StatusLine::layout()
{
    const RectF r = localRect();
    const bool retry = m_retry->isVisible();
    const double retryWidth = 64;
    m_label->setGeometry({0, std::round((r.height - 18) / 2),
                          std::max(0.0, r.width - (retry ? retryWidth + 10 : 0)), 18});
    if (retry) m_retry->setGeometry({r.width - retryWidth, std::round((r.height - 26) / 2), retryWidth, 26});
}

// HeroCard

class HeroCard::Art final : public View
{
public:
    Art()
    {
        setClipsChildren(false);
    }

protected:
    void paint(Painter& painter) override
    {
        const RectF r = localRect();
        if (r.width <= 0 || r.height <= 0) return;
        const Theme& theme = Theme::current();
        const RectF whole = {0, 0, r.width + 1, r.height};
        const LinearGradient sky = LinearGradient::vertical(
            whole, theme.darkMode ? Color{42, 39, 74} : Color{232, 224, 246},
            theme.darkMode ? Color{120, 74, 92} : Color{250, 216, 206});
        painter.fillRect(whole, theme.darkMode ? Color{42, 39, 74} : Color{236, 228, 246});
        painter.save();
        painter.clip(whole);
        painter.fillRoundedRect(whole, 0, sky);

        // Concentric rings, as the store's editorial artwork has.
        const PointF centre{r.width * 0.52, r.height * 0.52};
        const double widest = std::sqrt(r.width * r.width + r.height * r.height);
        const Color ring = theme.darkMode ? Color{255, 255, 255, 34} : Color{255, 255, 255, 120};
        for (int i = 1; i <= 4; ++i) {
            const double radius = widest * 0.14 * double(i);
            Path path;
            path.addEllipse({centre.x - radius, centre.y - radius, radius * 2, radius * 2});
            painter.strokePath(path, ring, 1.2);
        }

        // A few discs in warm tints, at fixed places so the art is stable.
        struct Disc
        {
            double x, y, radius, alpha;
            Color color;
        };
        const Disc discs[] = {
            {0.18, 0.26, 26, 0.55, Color{255, 176, 120}},
            {0.31, 0.74, 18, 0.45, Color{255, 255, 255}},
            {0.76, 0.22, 14, 0.5, Color{150, 190, 255}},
            {0.88, 0.62, 22, 0.4, Color{255, 214, 150}},
            {0.62, 0.86, 12, 0.45, Color{255, 255, 255}},
        };
        for (const Disc& disc : discs) {
            painter.fillEllipse({r.width * disc.x - disc.radius, r.height * disc.y - disc.radius, disc.radius * 2,
                                 disc.radius * 2},
                                disc.color.withAlpha(disc.alpha));
        }
        painter.restore();
    }
};

HeroCard::HeroCard(CatalogClient& client)
    : m_client(client)
    , m_art(addChild<Art>())
    , m_icon(addChild<AppIcon>(104))
    , m_eyebrow(addChild<Label>(tr("FEATURED")))
    , m_title(addChild<Label>())
    , m_summary(addChild<Label>())
{
    m_icon->setVisible(false);
    m_icon->setCornerRadius(22);
    m_eyebrow->setFontSize(11);
    m_eyebrow->setWeight(700);
    m_eyebrow->setLetterSpacing(0.9);
    m_eyebrow->setColor(ColorRecipe(Color{255, 255, 255, 190}));
    m_title->setName("heroTitle");
    m_title->setFontSize(25);
    m_title->setWeight(650);
    m_title->setWrap(true);
    m_title->setMaximumLineCount(2);
    m_title->setColor(ColorRecipe(Color{255, 255, 255}));
    m_summary->setName("heroSummary");
    m_summary->setFontSize(12);
    m_summary->setWrap(true);
    m_summary->setMaximumLineCount(2);
    m_summary->setColor(ColorRecipe(Color{255, 255, 255, 178}));
    setClipsChildren(true);
    setChildClipRadius(kCardRadius);
    setCursorShape(CursorShape::Pointer);
}

void HeroCard::setApp(const App& app, const std::string& server)
{
    m_hasApp = !app.package.empty();
    m_icon->setVisible(m_hasApp);
    if (m_hasApp) m_icon->bind(m_client, app, server);
    m_eyebrow->setText(m_hasApp ? categoryTitle(app.category) : tr("FEATURED"));
    if (m_eyebrow->text().empty()) m_eyebrow->setText(tr("FEATURED"));
    m_title->setText(app.name.empty() ? tr("Discover applications") : app.name);
    m_summary->setText(app.description.empty() ? tr("No description provided.") : app.description);
    requestLayout();
    requestPaint();
}

void HeroCard::layout()
{
    const RectF r = localRect();
    m_art->setGeometry({r.width * 0.42, 0, r.width * 0.58, r.height});
    const double panel = std::min(r.width * 0.52, 360.0);
    m_eyebrow->setGeometry({28, 30, std::max(0.0, panel - 56), 16});
    m_title->setGeometry({28, 54, std::max(0.0, panel - 56), m_title->heightForWidth(std::max(0.0, panel - 56))});
    const double summaryHeight = m_summary->heightForWidth(std::max(0.0, panel - 56));
    m_summary->setGeometry({28, r.height - 28 - summaryHeight, std::max(0.0, panel - 56), summaryHeight});
    if (m_hasApp) {
        const RectF art = m_art->geometry();
        m_icon->setGeometry({std::round(art.x + (art.width - 104) / 2), std::round((r.height - 104) / 2), 104, 104});
    }
}

void HeroCard::paint(Painter& painter)
{
    const RectF r = localRect();
    // The panel the editorial text sits on, over the artwork's left edge.
    const double panel = m_art->geometry().x + 24;
    painter.fillRect({0, 0, panel, r.height}, Color{26, 24, 33});
    painter.fillRoundedRect({0, 0, panel, r.height}, 0,
                            LinearGradient::vertical({0, 0, panel, r.height}, Color{26, 24, 33, 236},
                                                     Color{26, 24, 33, 204}));
    if (!m_hovered) return;
    painter.strokeRoundedRect(localRect().adjusted(0.5, 0.5, -0.5, -0.5), kCardRadius, Color{255, 255, 255, 40});
}

void HeroCard::pointerEnter() { m_hovered = true; requestPaint(); }
void HeroCard::pointerLeave() { m_hovered = false; requestPaint(); }

void HeroCard::pointerRelease(const PointerEvent& event)
{
    if (event.button == MouseButton::Left && localRect().contains(event.position) && onActivated) onActivated();
}

// FeatureCard

FeatureCard::FeatureCard(CatalogClient& client, std::string eyebrow)
    : m_client(client)
    , m_icon(addChild<AppIcon>(64))
    , m_eyebrow(addChild<Label>(std::move(eyebrow)))
    , m_title(addChild<Label>())
    , m_summary(addChild<Label>())
{
    m_icon->setVisible(false);
    m_icon->setCornerRadius(16);
    m_eyebrow->setFontSize(11);
    m_eyebrow->setWeight(650);
    m_eyebrow->setElide(Label::Elide::Right);
    m_eyebrow->setColor(ColorRecipe(ColorId::Highlight));
    m_title->setName("featureTitle");
    m_title->setFontSize(17);
    m_title->setWeight(650);
    m_title->setWrap(true);
    m_title->setMaximumLineCount(2);
    m_summary->setName("featureSummary");
    m_summary->setFontSize(12);
    m_summary->setColor(ColorRecipe(ColorId::DisabledText));
    m_summary->setWrap(true);
    m_summary->setMaximumLineCount(2);
    setCursorShape(CursorShape::Pointer);
}

void FeatureCard::setApp(const App& app, const std::string& server)
{
    m_app = app;
    const bool hasApp = !app.package.empty();
    m_icon->setVisible(hasApp);
    if (hasApp) m_icon->bind(m_client, app, server);
    m_title->setText(hasApp ? (app.name.empty() ? app.package : app.name) : tr("Browse the catalog"));
    m_summary->setText(hasApp ? (app.description.empty() ? categoryTitle(app.category) : app.description)
                              : tr("Find tools for work and everyday use."));
    requestLayout();
    requestPaint();
}

void FeatureCard::layout()
{
    const RectF r = localRect();
    const double art = 84;
    const double textWidth = std::max(0.0, r.width - 56 - art);
    m_eyebrow->setGeometry({24, 22, textWidth, 15});
    m_title->setGeometry({24, 42, textWidth, m_title->heightForWidth(textWidth)});
    const double summaryHeight = m_summary->heightForWidth(textWidth);
    m_summary->setGeometry({24, 48 + m_title->geometry().height, textWidth, summaryHeight});
    m_icon->setGeometry({r.width - 24 - art + (art - 64) / 2, std::round((r.height - 64) / 2), 64, 64});
}

void FeatureCard::paint(Painter& painter)
{
    const RectF r = localRect();
    painter.fillRoundedRect(r, kInnerRadius, cardFill(), themeCorners());

    // The circle behind the icon, as the store's feature cards have.
    const double art = 84;
    const RectF circle{r.width - 24 - art, std::round((r.height - art) / 2), art, art};
    const Color accent = Theme::current().highlight;
    painter.fillEllipse(circle, accent.withAlpha(Theme::current().darkMode ? 0.30 : 0.16));
    if (m_hovered)
        painter.strokeRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), kInnerRadius,
                                  Theme::current().highlight.withAlpha(0.35));
}

void FeatureCard::pointerEnter() { m_hovered = true; requestPaint(); }
void FeatureCard::pointerLeave() { m_hovered = false; requestPaint(); }

void FeatureCard::pointerRelease(const PointerEvent& event)
{
    if (event.button == MouseButton::Left && localRect().contains(event.position) && onActivated) onActivated(m_app);
}

// AppListBlock

AppListBlock::AppListBlock(CatalogClient& client, std::string server)
    : m_client(client)
    , m_server(std::move(server))
{
}

void AppListBlock::setApps(std::vector<App> apps)
{
    if (apps.size() > m_limit) apps.resize(m_limit);
    m_apps = std::move(apps);
    const size_t needed = m_apps.size();
    while (m_cells.size() < needed) {
        auto owned = std::make_unique<AppListCell>(m_client);
        AppListCell* cell = owned.get();
        addChild(std::move(owned));
        m_cells.push_back(cell);
    }
    for (size_t i = 0; i < m_cells.size(); ++i) {
        AppListCell* cell = m_cells[i];
        cell->onActivated = [this, index = i] {
            if (onActivated && index < m_apps.size()) onActivated(m_apps[index]);
        };
        cell->onAction = [this, index = i] {
            if (onAction && index < m_apps.size()) onAction(m_apps[index]);
        };
    }
    requestLayout();
    if (window()) window()->requestLayout();
}

void AppListBlock::setColumns(int columns)
{
    m_columns = std::max(1, columns);
    requestLayout();
}

void AppListBlock::setLimit(size_t limit)
{
    m_limit = limit;
    requestLayout();
}

void AppListBlock::refreshActions()
{
    for (size_t i = 0; i < m_cells.size() && i < m_apps.size(); ++i)
        if (actionLabel) m_cells[i]->setActionText(actionLabel(m_apps[i]));
}

void AppListBlock::setInstallProgress(const std::string& package, double progress)
{
    if (progress == kProgressHidden)
        m_progress.erase(package);
    else
        m_progress[package] = progress;
    // Only the rows that show this package can change. Re-applying to every
    // row on each percentage tick used to relayout the whole list.
    for (size_t i = 0; i < m_cells.size() && i < m_apps.size(); ++i)
        if (m_apps[i].package == package)
            m_cells[i]->setProgress(progress);
}

SizeF AppListBlock::sizeHint() const { return {0, heightForWidth(geometry().width)}; }

int AppListBlock::columnsForWidth(double width) const
{
    // Below this width a second column leaves too little room for the name,
    // summary and action. One readable row is better than two elided ones.
    return m_columns > 1 && width < 640 ? 1 : m_columns;
}

double AppListBlock::heightForWidth(double width) const
{
    const int columns = columnsForWidth(width);
    const size_t shown = std::min(m_apps.size(), m_limit);
    const size_t rows = (shown + size_t(columns) - 1) / size_t(columns);
    return double(rows) * 88.0;
}

void AppListBlock::layout()
{
    const RectF r = localRect();
    const int columns = columnsForWidth(r.width);
    const double gap = 28;
    const double cellWidth = std::max(0.0, (r.width - gap * (columns - 1)) / columns);
    for (size_t i = 0; i < m_cells.size(); ++i) {
        if (i >= m_apps.size()) {
            m_cells[i]->setVisible(false);
            continue;
        }
        m_cells[i]->setVisible(true);
        const size_t row = i / size_t(columns);
        const size_t column = i % size_t(columns);
        m_cells[i]->setGeometry({column * (cellWidth + gap), double(row) * 88.0, cellWidth, 84});
        m_cells[i]->bind(m_apps[i], m_server);
        if (actionLabel) m_cells[i]->setActionText(actionLabel(m_apps[i]));
        const auto progress = m_progress.find(m_apps[i].package);
        m_cells[i]->setProgress(progress == m_progress.end() ? kProgressHidden : progress->second);
    }
}

// ScreenshotStrip

class ScreenshotStrip::StripContent final : public View
{
public:
    explicit StripContent(std::vector<ImageView*>* images)
        : m_images(images)
    {
    }

    void setDesignSize(SizeF size) { m_design = size; }
    SizeF sizeHint() const override { return m_design; }

protected:
    void layout() override
    {
        double x = 0;
        for (ImageView* image : *m_images) {
            if (!image->isVisible()) continue;
            image->setGeometry({x, 0, image->geometry().width, localRect().height});
            x += image->geometry().width + 12;
        }
    }


private:
    std::vector<ImageView*>* m_images;
    SizeF m_design;
};

namespace {

// A preview that opens the lightbox, with a wash on hover so it reads as
// something to click rather than part of the page.
class ScreenshotImage final : public ImageView
{
public:
    explicit ScreenshotImage(std::string path)
        : ImageView(std::move(path))
    {
    }

    std::function<void()> onClicked;

    bool acceptsPointer() const override { return true; }
    CursorShape cursorShape() const override { return CursorShape::Pointer; }

protected:
    void paint(Painter& painter) override
    {
        ImageView::paint(painter);
        if (!m_hovered) return;
        const Theme& theme = Theme::current();
        painter.fillRoundedRect(localRect(), 10,
                                theme.darkMode ? Color{255, 255, 255, 18} : Color{0, 0, 0, 12},
                                Corners::Circular);
    }

    void pointerEnter() override
    {
        m_hovered = true;
        requestPaint();
    }

    void pointerLeave() override
    {
        m_hovered = false;
        requestPaint();
    }

    void pointerRelease(const PointerEvent&) override
    {
        if (onClicked) onClicked();
    }

private:
    bool m_hovered = false;
};

} // namespace

// The enlarged picture: the whole dialog's content, dismissed by a click, the
// arrow keys moving between the application's screenshots.
class ScreenshotStrip::ScreenshotViewer final : public View
{
public:
    ScreenshotViewer()
        : m_image(addChild<ImageView>())
        , m_caption(addChild<Label>())
    {
        setName("screenshotViewer");
        m_image->setName("screenshotViewerImage");
        m_image->setFillMode(ImageView::FillMode::PreserveAspectFit);
        m_image->setCornerRadius(8);
        m_caption->setName("screenshotViewerCaption");
        m_caption->setFontSize(12);
        m_caption->setColor(ColorRecipe(ColorId::DisabledText));
        m_caption->setTextAlignment(Label::TextAlignment::Center);
        setCursorShape(CursorShape::Pointer);
    }

    std::function<void(int)> onNavigate;
    std::function<void()> onDismiss;

    void show(std::string path, size_t index, size_t total)
    {
        const bool ready = std::filesystem::exists(path);
        m_image->setSource(std::move(path));
        std::string caption = ready ? tr("Screenshot") + " " + std::to_string(index + 1) + " / " +
                                          std::to_string(total)
                                    : tr("Loading screenshot…");
        if (ready && total > 1) caption += "  ·  " + std::string(tr("Click or press Esc to close"));
        m_caption->setText(std::move(caption));
        requestLayout();
        requestPaint();
    }

    SizeF sizeHint() const override { return {0, 560}; }
    bool acceptsPointer() const override { return true; }
    bool acceptsFocus() const override { return true; }
    CursorShape cursorShape() const override { return CursorShape::Pointer; }

protected:
    void layout() override
    {
        const RectF r = localRect();
        m_image->setGeometry({0, 0, r.width, std::max(0.0, r.height - 30)});
        m_caption->setGeometry({0, r.height - 24, r.width, 18});
    }

    void pointerRelease(const PointerEvent&) override
    {
        if (onDismiss) onDismiss();
    }

    bool keyPress(const KeyEvent& event) override
    {
        if (event.key == key::Left && onNavigate) {
            onNavigate(-1);
            return true;
        }
        if (event.key == key::Right && onNavigate) {
            onNavigate(1);
            return true;
        }
        return false;
    }

private:
    ImageView* m_image;
    Label* m_caption;
};

ScreenshotStrip::ScreenshotStrip(CatalogClient& client)
    : m_client(client)
    , m_scroll(addChild<ScrollView>())
    , m_row(m_scroll->setContent<StripContent>(&m_images))
{
    m_scroll->setName("applicationScreenshots");
    m_scroll->setScrollDirections(true, false);
    m_scroll->setVerticalBarPolicy(ScrollView::BarPolicy::AlwaysOff);
}

ScreenshotStrip::~ScreenshotStrip() { m_alive.reset(); }

double ScreenshotStrip::heightForWidth(double width) const
{
    (void)width;
    if (m_images.empty()) return 0;
    return 180;
}

void ScreenshotStrip::setApp(const App& app, const std::string& server)
{
    while (!m_row->children().empty()) m_row->takeChild(m_row->children().back().get());
    m_images.clear();
    m_paths.clear();
    m_count = 0;
    m_appName = app.name.empty() ? app.package : app.name;
    const double height = 180;
    // Store previews are usually wide desktop shots; the card keeps their shape.
    const double imageWidth = std::round(height * 1.55);
    for (size_t i = 0; i < app.screenshots.size(); ++i) {
        const std::string url = app.screenshots[i].starts_with("http") ? app.screenshots[i]
                                                                     : appScreenshotUrl(server, app, i);
        const auto path = safeCachePath(m_client.cacheDirectory() / "screenshots",
                                        app.package + "_" + std::to_string(i + 1), ".png");
        auto* image = m_row->addChild<ScreenshotImage>(std::filesystem::exists(path) ? path.string() : std::string{});
        image->setName("applicationScreenshot");
        image->setFillMode(ImageView::FillMode::PreserveAspectCrop);
        image->setCornerRadius(10);
        image->setGeometry({0, 0, imageWidth, height});
        image->onClicked = [this, i] { openViewer(i); };
        m_images.push_back(image);
        m_paths.push_back(path.string());
        if (!std::filesystem::exists(path)) {
            const auto weak = std::weak_ptr<int>(m_alive);
            m_client.download(url, path,
                              [this, weak, image, path](bool ok, std::string, std::string) {
                                  if (!ok || weak.expired()) return;
                                  const auto found = std::find(m_images.begin(), m_images.end(), image);
                                  if (found == m_images.end()) return;
                                  image->setSource(path.string());
                                  // The lightbox may already be open on a picture
                                  // that was still downloading: fill it in.
                                  if (m_viewer && m_viewerIndex < m_paths.size() &&
                                      m_paths[m_viewerIndex] == path.string())
                                      showViewer(m_viewerIndex);
                              });
        }
    }
    m_count = m_images.size();
    m_row->setDesignSize({std::max(0.0, double(m_count) * (imageWidth + 12) - 12), height});
    m_scroll->setScrollPosition({0, 0});
    requestLayout();
    if (window()) window()->requestLayout();
}

void ScreenshotStrip::openViewer(size_t index)
{
    if (index >= m_paths.size() || !window()) return;
    if (!m_viewer) {
        const double width = std::clamp(window()->size().width * 0.82, 560.0, 1100.0);
        m_viewer = std::make_unique<DialogWindow>(window(), m_appName, width);
        m_viewerContent = m_viewer->setContent<ScreenshotViewer>();
        m_viewerContent->onDismiss = [this] {
            if (m_viewer) m_viewer->close();
        };
        m_viewerContent->onNavigate = [this](int delta) {
            if (m_paths.empty()) return;
            const int count = int(m_paths.size());
            int next = (int(m_viewerIndex) + delta) % count;
            if (next < 0) next += count;
            showViewer(size_t(next));
        };
    }
    showViewer(index);
    m_viewer->show();
    if (m_viewerContent) m_viewerContent->setFocus();
}

void ScreenshotStrip::showViewer(size_t index)
{
    if (!m_viewerContent || index >= m_paths.size()) return;
    m_viewerIndex = index;
    m_viewerContent->show(m_paths[index], index, m_paths.size());
    if (m_viewer)
        m_viewer->setTitle(m_appName + "  ·  " + std::to_string(index + 1) + " / " +
                           std::to_string(m_paths.size()));
}

void ScreenshotStrip::layout()
{
    m_scroll->setGeometry(localRect());
    m_row->setGeometry({0, 0, m_row->sizeHint().width, localRect().height});
}

// TextSection

TextSection::TextSection(std::string title, std::string note)
    : m_header(addChild<SectionHeader>(std::move(title), std::move(note)))
    , m_text(addChild<Label>())
{
    m_text->setName("applicationDetails");
    m_text->setWrap(true);
    m_text->setFontSize(13);
    m_text->setColor(ColorRecipe(ColorId::Text));
}

void TextSection::setText(std::string text)
{
    m_text->setText(std::move(text));
    requestLayout();
}

void TextSection::setNote(std::string note)
{
    m_header->setNote(std::move(note));
    requestLayout();
}

SizeF TextSection::sizeHint() const { return {0, heightForWidth(geometry().width)}; }

double TextSection::heightForWidth(double width) const
{
    return 34 + m_text->heightForWidth(std::max(0.0, width));
}

void TextSection::layout()
{
    const RectF r = localRect();
    m_header->setGeometry({0, 0, r.width, 34});
    const double textHeight = m_text->heightForWidth(r.width);
    m_text->setGeometry({0, 34 + 4, r.width, textHeight});
}

// InfoSection

namespace {

// The tags the catalog publishes are semicolon-separated; the block shows them
// as a comma-joined run instead of one opaque string.
std::string joinedTags(const std::string& tags)
{
    std::string result;
    size_t start = 0;
    while (start < tags.size()) {
        const size_t end = tags.find(';', start);
        const std::string tag = tags.substr(start, end == std::string::npos ? std::string::npos : end - start);
        const size_t first = tag.find_first_not_of(" \t");
        const size_t last = tag.find_last_not_of(" \t");
        if (first != std::string::npos) {
            if (!result.empty()) result += ", ";
            result += tag.substr(first, last - first + 1);
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return result;
}

} // namespace

class InfoSection::Row final : public View
{
public:
    explicit Row(std::string title)
        : m_title(addChild<Label>(std::move(title)))
        , m_value(addChild<Label>())
    {
        m_title->setFontSize(12);
        m_title->setColor(ColorRecipe(ColorId::DisabledText));
        m_value->setFontSize(13);
        m_value->setColor(ColorRecipe(ColorId::Text));
        m_value->setWrap(true);
    }

    void setValue(std::string value, bool link = false)
    {
        m_value->setText(std::move(value));
        m_link = link;
        m_value->setColor(ColorRecipe(m_link ? ColorId::Highlight : ColorId::Text));
        if (m_link) m_value->setSpans({{m_value->text(), 0, ColorId::Highlight, false, true, {}}});
        requestLayout();
    }

    bool isLink() const { return m_link; }
    std::function<void()> onActivated;
    bool acceptsPointer() const override { return m_link; }

    double heightForWidth(double width) const override
    {
        return m_value->heightForWidth(std::max(0.0, width - 128)) + 6;
    }

protected:
    void layout() override
    {
        const RectF r = localRect();
        m_title->setGeometry({0, 0, 120, 18});
        m_value->setGeometry({128, 0, std::max(0.0, r.width - 128), m_value->heightForWidth(r.width - 128)});
    }

    void pointerRelease(const PointerEvent&) override
    {
        if (m_link && onActivated) onActivated();
    }

private:
    Label* m_title;
    Label* m_value;
    bool m_link = false;
};

InfoSection::InfoSection()
    : m_header(addChild<SectionHeader>(tr("Information")))
{
    setName("infoSection");
}

void InfoSection::clear()
{
    for (Row* row : m_rows)
        takeChild(row);
    m_rows.clear();
}

InfoSection::Row* InfoSection::addRow(std::string title)
{
    Row* row = addChild<Row>(std::move(title));
    m_rows.push_back(row);
    return row;
}

void InfoSection::setApp(const App& app)
{
    clear();
    if (!app.website.empty()) {
        Row* row = addRow(tr("Website"));
        row->setValue(app.website, true);
        const std::string url = app.website;
        row->onActivated = [url] {
            Lingmo::base::Process::startDetached("xdg-open", {url});
        };
    }
    if (!app.tags.empty()) {
        Row* row = addRow(tr("Tags"));
        row->setValue(joinedTags(app.tags));
    }
    if (!app.license.empty()) {
        Row* row = addRow(tr("License"));
        row->setValue(app.license);
    }
    if (!app.languages.empty()) {
        Row* row = addRow(tr("Languages"));
        row->setValue(app.languages);
    }
    setVisible(!m_rows.empty());
    requestLayout();
}

SizeF InfoSection::sizeHint() const { return {0, heightForWidth(geometry().width)}; }

double InfoSection::heightForWidth(double width) const
{
    if (m_rows.empty()) return 0;
    double height = 34;
    for (const Row* row : m_rows) height += row->heightForWidth(width);
    return height;
}

void InfoSection::layout()
{
    const RectF r = localRect();
    m_header->setGeometry({0, 0, r.width, 34});
    double y = 34 + 4;
    for (Row* row : m_rows) {
        const double h = row->heightForWidth(r.width);
        row->setGeometry({0, y, r.width, h});
        y += h;
    }
}

void InfoSection::paint(Painter& painter)
{
    (void)painter;
}

// ScrollPage

ScrollPage::ScrollPage(double gap)
    : m_scroll(addChild<ScrollView>())
    , m_body(m_scroll->setContent<Body>(gap))
{
    m_scroll->setVerticalBarPolicy(ScrollView::BarPolicy::AsNeeded);
}

ScrollPage::Body::Body(double gap)
    : m_gap(gap)
{
}

void ScrollPage::Body::addBlock(View* block)
{
    m_blocks.push_back(block);
    requestLayout();
}

SizeF ScrollPage::Body::sizeHint() const { return {0, heightForWidth(geometry().width)}; }

double ScrollPage::Body::heightForWidth(double width) const
{
    double height = 0;
    for (size_t i = 0; i < m_blocks.size(); ++i) {
        if (!m_blocks[i]->isVisible()) continue;
        height += m_blocks[i]->heightForWidth(width);
        if (i + 1 < m_blocks.size()) height += m_gap;
    }
    return height;
}

void ScrollPage::Body::layout()
{
    const RectF r = localRect();
    double y = 0;
    bool first = true;
    for (View* block : m_blocks) {
        if (!block->isVisible()) continue;
        if (!first) y += m_gap;
        const double height = block->heightForWidth(r.width);
        block->setGeometry({0, y, r.width, height});
        y += height;
        first = false;
    }
}

void ScrollPage::layout() { m_scroll->setGeometry(localRect()); }

void ScrollPage::scrollToTop() { m_scroll->setScrollPosition({0, 0}); }

// SourceBadges

namespace {

constexpr double kBadgeHeight = 22;
constexpr double kBadgeRadius = 6;
// The padding around the glyph and the label inside a badge, equal on both
// sides so the contents sit centred.
constexpr double kBadgePadding = 8;
constexpr double kBadgeGap = 5;

// The colours the badges are drawn in, one per origin.
constexpr uint32_t kOfficialColor = 0x45A52D;
constexpr uint32_t kDebianColor = 0xAE0029;
constexpr uint32_t kFlatpakColor = 0x52CDFF;
constexpr uint32_t kUnknownColor = 0xE77C1B;
constexpr uint32_t kIncompatibleColor = 0xFF0000;

std::string& dataDirectory()
{
    static std::string directory = [] {
        if (const char* environment = std::getenv("LINGMO_APPSTORE_DATA_DIR")) return std::string(environment);
        std::string configured = APPSTORE_DATA_DIR;
        std::error_code error;
        if (std::filesystem::exists(configured + "/verify.svg", error)) return configured;
        // A build tree keeps the pictures beside the sources, not installed.
        const std::filesystem::path executable = std::filesystem::read_symlink("/proc/self/exe", error);
        if (!error) {
            const std::filesystem::path beside = executable.parent_path().parent_path() / "data";
            if (std::filesystem::exists(beside / "verify.svg", error)) return beside.string();
            const std::filesystem::path share = executable.parent_path().parent_path() / "share" / "lingmo-appstore";
            if (std::filesystem::exists(share / "verify.svg", error)) return share.string();
        }
        return configured;
    }();
    return directory;
}

} // namespace

void setDataDirectory(std::string directory) { dataDirectory() = std::move(directory); }

std::string dataPath(const std::string& name) { return dataDirectory() + "/" + name; }

// One badge: a filled pill with a white mark and, except for the Lingmo OS
// wordmark, a label.
class SourceBadges::Badge final : public View
{
public:
    Badge(Color fill, std::string text, std::string glyph, std::string picture, double pictureWidth,
          double pictureHeight)
        : m_fill(fill)
    {
        if (!picture.empty()) {
            m_picture = addChild<ImageView>();
            m_picture->setSource(picture);
            m_picture->setFillMode(ImageView::FillMode::PreserveAspectFit);
        } else if (!glyph.empty()) {
            m_glyph = addChild<Label>(std::move(glyph));
            m_glyph->setFontSize(12);
            m_glyph->setWeight(700);
            m_glyph->setColor(Color{255, 255, 255, 255});
            // White on a coloured pill: LCD subpixel fringes show as red/blue
            // edges, so draw these small labels in greyscale.
            m_glyph->setSubpixelAntialiasing(false);
        }
        if (!text.empty()) {
            m_text = addChild<Label>(std::move(text));
            m_text->setFontSize(11);
            m_text->setWeight(600);
            m_text->setColor(Color{255, 255, 255, 255});
            m_text->setSubpixelAntialiasing(false);
        }
        m_pictureWidth = pictureWidth;
        m_pictureHeight = pictureHeight;
    }

    SizeF sizeHint() const override { return {width(), kBadgeHeight}; }

    Color fill() const { return m_fill; }

protected:
    void layout() override
    {
        const RectF r = localRect();
        const double glyphWidth = m_picture ? m_pictureWidth : (m_glyph ? 10 : 0);
        const bool hasText = m_text != nullptr;
        const double textWidth = hasText ? m_text->sizeHint().width : 0;
        const double gap = glyphWidth > 0 && hasText ? kBadgeGap : 0;
        // The mark and the word are one group, centred in the pill: centring
        // the word alone would leave the mark hanging in extra space at the
        // left and a wider gap at the right.
        const double contentWidth = glyphWidth + gap + textWidth;
        const double left = std::round((r.width - contentWidth) / 2);
        const double markX = glyphWidth > 0 ? left : 0;
        const double textX = hasText ? left + glyphWidth + gap : 0;
        // A Label's line box is taller than its visible capitals, so centring
        // the box leaves the word a little low (and drawing from its top leaves
        // it high). Put the baseline where the capitals' middle lands on the
        // pill's centre, exactly where the centred picture sits.
        const auto centreCapitals = [&r](Label* label) {
            label->setBaseline(r.height / 2 + label->capHeight() / 2);
        };
        if (m_picture) {
            const double height = std::min(m_pictureHeight, r.height - 6);
            const double width = std::min(m_pictureWidth, r.width);
            m_picture->setGeometry({markX, std::round((r.height - height) / 2), width, height});
        } else if (m_glyph) {
            m_glyph->setGeometry({markX, 0, glyphWidth, r.height});
            centreCapitals(m_glyph);
        }
        if (m_text) {
            m_text->setGeometry({textX, 0, textWidth, r.height});
            centreCapitals(m_text);
        }
    }

private:
    double width() const
    {
        const double glyphWidth = m_picture ? m_pictureWidth : (m_glyph ? 10 : 0);
        const double textWidth = m_text ? m_text->sizeHint().width : 0;
        const double gap = glyphWidth > 0 && m_text ? kBadgeGap : 0;
        return std::round(2 * kBadgePadding + glyphWidth + gap + textWidth);
    }

    Color m_fill;
    ImageView* m_picture = nullptr;
    Label* m_glyph = nullptr;
    Label* m_text = nullptr;
    double m_pictureWidth = 0;
    double m_pictureHeight = 0;
};

SourceBadges::SourceBadges() { setName("sourceBadges"); }

SourceBadges::~SourceBadges() = default;

void SourceBadges::clear()
{
    for (Badge* badge : m_badges) takeChild(badge);
    m_badges.clear();
    requestLayout();
    requestPaint();
}

void SourceBadges::add(Source source)
{
    Badge* badge = nullptr;
    switch (source) {
    case Source::Official:
        badge = addChild<Badge>(Color::rgb(kOfficialColor), tr("Official"), std::string{}, dataPath("verify.svg"),
                                13, 12);
        break;
    case Source::Debian:
        badge = addChild<Badge>(Color::rgb(kDebianColor), "Debian", std::string{}, dataPath("deb.svg"), 13, 13);
        break;
    case Source::Flatpak:
        badge = addChild<Badge>(Color::rgb(kFlatpakColor), "Flatpak", std::string{}, dataPath("flatpak.svg"), 13, 13);
        break;
    case Source::Store:
        // The configured catalog serves the official repository; it is never a
        // badge of its own.
        break;
    }
    if (!badge) return;
    badge->setName(source == Source::Official ? "badgeOfficial"
                   : source == Source::Debian   ? "badgeDebian"
                                                : "badgeFlatpak");
    m_badges.push_back(badge);
}

void SourceBadges::addUnknown()
{
    Badge* badge = addChild<Badge>(Color::rgb(kUnknownColor), tr("Unknown source"), "!", std::string{}, 0, 0);
    badge->setName("badgeUnknown");
    m_badges.push_back(badge);
}

void SourceBadges::addIncompatible()
{
    Badge* badge = addChild<Badge>(Color::rgb(kIncompatibleColor), tr("Incompatible"), "\u2715", std::string{}, 0, 0);
    badge->setName("badgeIncompatible");
    m_badges.push_back(badge);
}

void SourceBadges::setApp(const App& app)
{
    clear();
    if (!app.compatible) {
        addIncompatible();
        requestLayout();
        return;
    }
    if (app.sources.empty()) {
        addUnknown();
        requestLayout();
        return;
    }
    const auto has = [&](Source source) {
        return std::find(app.sources.begin(), app.sources.end(), source) != app.sources.end();
    };
    // The official repository (which the configured catalog also serves) leads,
    // and Debian and Flatpak are its sub-badges when they appear beside it.
    // A package the official repository does not carry still has a real origin:
    // a Flatpak-only or Debian-only application shows that badge, never the
    // orange "unknown" pill.
    if (has(Source::Official)) {
        add(Source::Official);
        // The sub-badge beside the official one: Flatpak first, then Debian,
        // the archive being the lowest priority of the origins.
        if (has(Source::Flatpak)) add(Source::Flatpak);
        else if (has(Source::Debian)) add(Source::Debian);
    } else if (has(Source::Flatpak)) {
        add(Source::Flatpak);
    } else if (has(Source::Debian)) {
        add(Source::Debian);
    } else {
        addUnknown();
    }
    requestLayout();
}

SizeF SourceBadges::sizeHint() const
{
    double width = 0;
    for (const Badge* badge : m_badges) width += badge->sizeHint().width;
    return {width, m_badges.empty() ? 0 : kBadgeHeight};
}

double SourceBadges::heightForWidth(double width) const
{
    (void)width;
    return m_badges.empty() ? 0 : kBadgeHeight;
}

void SourceBadges::layout()
{
    // The badges are one control, not several: they sit edge to edge and the
    // group's ends are the only rounded ones.
    double x = 0;
    for (Badge* badge : m_badges) {
        const double width = badge->sizeHint().width;
        badge->setGeometry({x, 0, width, kBadgeHeight});
        x += width;
    }
}

void SourceBadges::paint(Painter& painter)
{
    if (m_badges.empty()) return;
    const RectF first = m_badges.front()->geometry();
    const RectF last = m_badges.back()->geometry();
    const RectF group{first.x, 0, last.x + last.width - first.x, kBadgeHeight};
    painter.save();
    painter.clipRoundedRect(group, kBadgeRadius, Corners::Circular);
    for (Badge* badge : m_badges) {
        const RectF r = badge->geometry();
        painter.fillRect({r.x, 0, r.width, kBadgeHeight}, badge->fill());
    }
    painter.restore();
}

// InstallButton

namespace {
constexpr double kInstallMinimumWidth = 104;
constexpr double kInstallHeight = 32;
// The right-hand strip of a running install button. It lives inside the one
// glass surface, so cancel is never a separate button of its own.
constexpr double kInstallCancelWidth = 38;
} // namespace

InstallButton::InstallButton(std::string label)
    : m_label(addChild<Label>(std::move(label)))
    , m_restingLabel(m_label->text())
{
    m_label->setTextAlignment(Label::TextAlignment::Center);
    m_label->setVerticallyCentered(true);
    m_label->setFadesWhenDisabled(false);
}

InstallButton::~InstallButton() = default;

void InstallButton::setLabel(std::string label)
{
    m_restingLabel = std::move(label);
    // A running install owns the label until it finishes.
    if (!m_running) m_label->setText(m_restingLabel);
    requestLayout();
    requestPaint();
}

void InstallButton::setMode(Mode mode)
{
    if (m_mode == mode) return;
    m_mode = mode;
    if (m_running) return;  // the running face stays until setRunning(false)
    requestLayout();
    requestPaint();
}

void InstallButton::setOpenAction(bool open)
{
    if (m_openAction == open) return;
    m_openAction = open;
    requestLayout();
    requestPaint();
}

void InstallButton::setEnabled(bool enabled)
{
    // The running install is controlled through this button, so it must stay
    // clickable even when the caller asks for a disabled offer.
    if (m_running) enabled = true;
    if (m_enabled == enabled) return;
    m_enabled = enabled;
    if (!enabled) m_pressed = false;
    requestPaint();
}

void InstallButton::setRunning(bool running)
{
    if (m_running == running) return;
    m_running = running;
    m_paused = false;
    m_pressed = false;
    m_pressedCancel = false;
    m_label->setText(running ? (m_controllable ? tr("Pause") : m_mode == Mode::Update ? tr("Updating…") : tr("Installing…"))
                             : m_restingLabel);
    if (running) m_enabled = m_controllable;
    requestLayout();
    requestPaint();
}

void InstallButton::setControllable(bool controllable)
{
    if (m_controllable == controllable) return;
    m_controllable = controllable;
    if (m_running) {
        m_paused = false;
        m_pressed = false;
        m_pressedCancel = false;
        m_label->setText(controllable ? tr("Pause") : m_mode == Mode::Update ? tr("Updating…") : tr("Installing…"));
        m_enabled = controllable;
    }
    requestLayout();
    requestPaint();
}

void InstallButton::setPaused(bool paused)
{
    if (!m_running || m_paused == paused) return;
    m_paused = paused;
    m_label->setText(paused ? tr("Resume") : tr("Pause"));
    requestLayout();
    requestPaint();
}

SizeF InstallButton::sizeHint() const
{
    const Theme& theme = Theme::current();
    const SizeF text = m_label->sizeHint();
    const double strip = m_running && m_controllable ? kInstallCancelWidth : 0;
    return {std::max(kInstallMinimumWidth, text.width + 2 * theme.largeSpacing + strip), kInstallHeight};
}

void InstallButton::layout()
{
    const Theme& theme = Theme::current();
    const bool installed = !m_running && m_mode == Mode::Installed && !m_openAction;
    // The non-launchable installed button carries a check before the label;
    // Open and the other actions fill the button without a check. A running
    // button reserves the cancel strip only when the process supports it.
    const double check = installed ? 16 : 0;
    const double strip = m_running && m_controllable ? kInstallCancelWidth : 0;
    m_label->setGeometry(localRect().adjusted(theme.largeSpacing + check, 0,
                                              -theme.largeSpacing - strip, 0));
    const bool primary = !m_running && (m_mode != Mode::Installed || m_openAction);
    // A primary action reads white on its filled accent surface. The quiet
    // installed state and the running control keep the accent-coloured label.
    m_label->setColor(primary ? ColorRecipe(m_enabled ? Color{255, 255, 255} : Color{255, 255, 255, 150})
                              : m_enabled ? ColorRecipe(color(ColorId::Highlight))
                                          : ColorRecipe(Theme::current().disabledText));
}

void InstallButton::paint(Painter& painter)
{
    const Theme& theme = Theme::current();
    const RectF bounds = localRect();
    const double radius = theme.mediumRadius;
    const Color accent = color(ColorId::Highlight);

    if (!m_running && m_mode == Mode::Installed && !m_openAction) {
        // Installed without a launcher: a quiet outline with a check, not a
        // lifted action. A running install always keeps the glass surface.
        painter.strokeRoundedRect(bounds.adjusted(0.5, 0.5, -0.5, -0.5), radius, accent.withAlpha(0.55), 1,
                                  themeCorners());
        // The check mark before the label, drawn as two strokes.
        const double check = 12;
        const double cx = theme.largeSpacing;
        const double cy = std::round((bounds.height - check) / 2);
        Path checkPath;
        checkPath.moveTo({cx + 1, cy + check * 0.5});
        checkPath.lineTo({cx + check * 0.36, cy + check * 0.82});
        checkPath.lineTo({cx + check, cy + check * 0.2});
        painter.strokePath(checkPath, accent, 1.6, LineCap::Round);
        return;
    }

    if (!m_running) {
        // Install, Update and Open share the primary accent surface; only the
        // secondary Uninstall action and the non-launchable status stay quiet.
        painter.fillRoundedRect(bounds, radius, accent.withAlpha(m_enabled ? 1.0 : 0.38), themeCorners());
        if (m_enabled && m_hovered)
            painter.fillRoundedRect(bounds, radius, Color{255, 255, 255, 18}, themeCorners());
        if (m_enabled && m_pressed)
            painter.fillRoundedRect(bounds, radius, Color{0, 0, 0, 24}, themeCorners());
        return;
    }

    // The running install keeps the glass surface and its integrated cancel
    // strip, rather than looking like a fresh primary action.
    paintGlassSurface(painter, bounds, radius, themeCorners(),
                      {.enabled = m_enabled, .pressed = m_pressed, .hover = m_hovered ? 1.0 : 0.0,
                       .accent = accent},
                      color(ColorId::ButtonBackground));

    if (m_running && m_controllable) {
        // One surface, two hit areas: a hairline divider and a cross in the
        // right-hand strip. Nothing here is a standalone button.
        const double edge = std::round(bounds.width - kInstallCancelWidth) + 0.5;
        const Color divider = theme.darkMode ? Color{255, 255, 255, 38} : Color{0, 0, 0, 28};
        Path line;
        line.moveTo({edge, 8});
        line.lineTo({edge, bounds.height - 8});
        painter.strokePath(line, divider, 1);
        const double cx = bounds.width - kInstallCancelWidth / 2;
        const double cy = bounds.height / 2;
        constexpr double arm = 4.5;
        Path cross;
        cross.moveTo({cx - arm, cy - arm});
        cross.lineTo({cx + arm, cy + arm});
        cross.moveTo({cx + arm, cy - arm});
        cross.lineTo({cx - arm, cy + arm});
        painter.strokePath(cross, accent, 1.6, LineCap::Round);
    }
}

void InstallButton::pointerEnter()
{
    m_hovered = true;
    requestPaint();
}

void InstallButton::pointerLeave()
{
    m_hovered = false;
    requestPaint();
}

void InstallButton::pointerPress(const PointerEvent& event)
{
    if (!m_enabled) return;
    m_pressed = true;
    // Remember which area the press started in: releasing over the other one
    // must not fire the wrong action.
    m_pressedCancel = m_running && event.position.x >= localRect().width - kInstallCancelWidth;
    requestPaint();
}

void InstallButton::pointerRelease(const PointerEvent& event)
{
    (void)event;
    const bool wasPressed = m_pressed;
    const bool cancel = m_pressedCancel;
    m_pressed = false;
    m_pressedCancel = false;
    requestPaint();
    if (!wasPressed || !m_enabled) return;
    if (cancel) {
        if (onCancel) onCancel();
    } else if (onClicked) {
        onClicked();
    }
}

// DownloadsButton

DownloadsButton::DownloadsButton()
    : m_icon(addChild<ThemeIcon>("download-symbolic", 18))
{
    setName("downloadsButton");
}

DownloadsButton::~DownloadsButton() = default;

void DownloadsButton::setProgress(double progress)
{
    m_progress = progress < 0 ? -1 : std::clamp(progress, 0.0, 1.0);
    requestPaint();
}

void DownloadsButton::setActiveCount(int count)
{
    m_count = count;
    requestPaint();
}

void DownloadsButton::paint(Painter& painter)
{
    const Theme& theme = Theme::current();
    const RectF bounds = localRect();

    // The plate on hover and press.
    if (m_hovered || m_pressed) {
        const double alpha = m_pressed ? 0.21 : 0.11;
        painter.fillEllipse(bounds, theme.highlight.withAlpha(alpha));
    }

    // The glyph is a child, centred by layout.
    m_icon->setGeometry({(bounds.width - 18) / 2, (bounds.height - 18) / 2, 18, 18});

    // The progress ring around the glyph when something is moving.
    if (m_progress >= 0) {
        const Color accent = color(ColorId::Highlight);
        const double inset = 2;
        const RectF ring = bounds.adjusted(inset, inset, -inset, -inset);
        // A faint full ring behind so the progress reads against the plate.
        Path track;
        track.arcTo(ring, 0, 360);
        painter.strokePath(track, theme.disabledText.withAlpha(0.25), 2.5, LineCap::Round);
        // The filled arc over it, from the top going clockwise. The toolkit's
        // arc puts 0° at the right and 90° at the top (y is down), so the arc
        // starts at the top and sweeps clockwise by the progress.
        Path arc;
        arc.moveTo({ring.x + ring.width / 2, ring.y});
        arc.arcTo(ring, 90, m_progress >= 1 ? 360 : 360 * m_progress);
        painter.strokePath(arc, accent, 2.5, LineCap::Round);
    }
}

void DownloadsButton::pointerEnter()
{
    m_hovered = true;
    requestPaint();
}

void DownloadsButton::pointerLeave()
{
    m_hovered = false;
    requestPaint();
}

void DownloadsButton::pointerPress(const PointerEvent& event)
{
    (void)event;
    m_pressed = true;
    requestPaint();
}

void DownloadsButton::pointerRelease(const PointerEvent& event)
{
    (void)event;
    const bool wasPressed = m_pressed;
    m_pressed = false;
    requestPaint();
    if (wasPressed && onClicked) onClicked();
}

} // namespace AppStore


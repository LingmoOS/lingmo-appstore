// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "catalog.h"
#include "catalogclient.h"

#include "ui/view.h"

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace Lingmo::ui {
class BusyIndicator;
class Button;
class DialogWindow;
class HeaderButton;
class ImageView;
class Label;
class ListView;
class ProgressBar;
class ScrollView;
class ThemeIcon;
}

namespace AppStore {

// The progress broadcast to list rows and the detail page. A value in 0..1 is
// a known percentage; kProgressBusy is an install that reports no numbers
// (the bar runs indeterminately); kProgressHidden ends or clears the display.
constexpr double kProgressHidden = -1.0;
constexpr double kProgressBusy = -2.0;

struct InstalledApp
{
    Source source = Source::Store;
    std::string package;
    std::string name;
    std::string version;
    std::string size;
    // A name in the icon theme, or a picture already on disk.
    std::string icon;
    std::string iconFile;
    // The desktop id to start, when the application has one.
    std::string desktopId;
    // A newer version the repositories carry; empty when the application is
    // up to date.
    std::string availableVersion;
};

// A file inside the cache directory whose name is safe on every file system.
std::filesystem::path safeCachePath(const std::filesystem::path& directory, const std::string& name, const char* suffix);
// The icon URL of an app, as the catalog gives it or as the store serves it.
std::string iconUrlFor(const std::string& server, const App& app);

// The pictures the window draws itself: the origin badges' logos.
void setDataDirectory(std::string directory);
std::string dataPath(const std::string& name);

// The row of origin badges under an application's name: where it is published,
// and whether this system can install it at all.
class SourceBadges final : public Lingmo::ui::View
{
public:
    SourceBadges();
    ~SourceBadges() override;

    void setApp(const App& app);
    Lingmo::ui::SizeF sizeHint() const override;
    double heightForWidth(double width) const override;

protected:
    void layout() override;
    void paint(Lingmo::ui::Painter& painter) override;

private:
    class Badge;
    void clear();
    void add(Source source);
    void addUnknown();
    void addIncompatible();

    std::vector<Badge*> m_badges;
};

// The install button of an application page: a lifted glass action that
// offers a fresh install, an upgrade, or — for the newest already in place —
// a quiet outline with a check mark. While an install runs this same button
// becomes its single control: the main area pauses or resumes and a small
// strip at its right cancels. The progress is a separate bar below it.
class InstallButton final : public Lingmo::ui::View
{
public:
    // What the button offers: a fresh install, an upgrade, or nothing to do
    // because the newest version is already installed.
    enum class Mode { Install, Update, Installed };

    explicit InstallButton(std::string label);
    ~InstallButton() override;

    // The label shown at rest, e.g. "Install".
    void setLabel(std::string label);
    // The resting state: Install and Update are the accent glass action,
    // Installed is a quiet outline with a check mark.
    void setMode(Mode mode);
    Mode mode() const { return m_mode; }
    // The installed state can be an Open action instead of a checked,
    // non-launchable status indicator.
    void setOpenAction(bool open);
    void setEnabled(bool enabled);

    // Turns the single button into the running install's control and back.
    // There are no separate pause/cancel buttons: the label reads
    // "Pause"/"Resume" and the right-hand strip cancels the install.
    void setRunning(bool running);
    // Downloads and Flatpak can be paused/cancelled; a pkexec/apt child tree
    // cannot safely offer the same controls.
    void setControllable(bool controllable);
    void setPaused(bool paused);

    Lingmo::ui::SizeF sizeHint() const override;
    bool acceptsPointer() const override { return true; }
    // At rest: start the install. While running: pause or resume.
    std::function<void()> onClicked;
    // The right-hand strip of the running button.
    std::function<void()> onCancel;

protected:
    void layout() override;
    void paint(Lingmo::ui::Painter& painter) override;
    void pointerEnter() override;
    void pointerLeave() override;
    void pointerPress(const Lingmo::ui::PointerEvent& event) override;
    void pointerRelease(const Lingmo::ui::PointerEvent& event) override;

private:
    Lingmo::ui::Label* m_label;
    std::string m_restingLabel;
    Mode m_mode = Mode::Install;
    bool m_openAction = false;
    bool m_enabled = true;
    bool m_running = false;
    bool m_paused = false;
    bool m_controllable = true;
    bool m_hovered = false;
    bool m_pressed = false;
    bool m_pressedCancel = false;
};

// The downloads button of the title bar: a download glyph on a round plate
// with a ring that fills with the overall progress of the running transfers.
class DownloadsButton final : public Lingmo::ui::View
{
public:
    DownloadsButton();
    ~DownloadsButton() override;

    // -1 hides the ring; 0..1 fills it.
    void setProgress(double progress);
    // The number of transfers in flight; shown as a small badge.
    void setActiveCount(int count);

    Lingmo::ui::SizeF sizeHint() const override { return {30, 30}; }
    bool acceptsPointer() const override { return true; }
    std::function<void()> onClicked;

protected:
    void paint(Lingmo::ui::Painter& painter) override;
    void pointerEnter() override;
    void pointerLeave() override;
    void pointerPress(const Lingmo::ui::PointerEvent& event) override;
    void pointerRelease(const Lingmo::ui::PointerEvent& event) override;

private:
    double m_progress = -1;
    int m_count = 0;
    bool m_hovered = false;
    bool m_pressed = false;
    Lingmo::ui::ThemeIcon* m_icon;
};

// An application's icon: the store's picture, or a themed glyph while it is
// not cached yet.
class AppIcon final : public Lingmo::ui::View
{
public:
    explicit AppIcon(double size);
    ~AppIcon() override;

    void bind(CatalogClient& client, const App& app, const std::string& server);
    void setCornerRadius(double radius);

protected:
    void layout() override;

private:
    void load(CatalogClient& client, const App& app, const std::string& server);
    Lingmo::ui::ImageView* m_image;
    Lingmo::ui::ThemeIcon* m_fallback;
    double m_size;
    double m_cornerRadius;
    std::string m_package;
    std::shared_ptr<int> m_alive = std::make_shared<int>(0);
};

// One application in a two-column list: its icon, its name and summary, and a
// button that opens its page.
class AppListCell final : public Lingmo::ui::View
{
public:
    explicit AppListCell(CatalogClient& client);

    void bind(const App& app, std::string server);
    void setActionText(std::string text);
    // Shows the download or install progress of this row, in place of the
    // action button. Accepts kProgressBusy and kProgressHidden.
    void setProgress(double progress);
    std::function<void()> onActivated;
    // The button performs its advertised Install/Update/Open action; clicking
    // elsewhere in the row opens the application's page.
    std::function<void()> onAction;

    Lingmo::ui::SizeF sizeHint() const override { return {0, 84}; }
    bool acceptsPointer() const override { return true; }

protected:
    void layout() override;
    void paint(Lingmo::ui::Painter& painter) override;
    void pointerEnter() override;
    void pointerLeave() override;
    void pointerPress(const Lingmo::ui::PointerEvent& event) override;
    void pointerRelease(const Lingmo::ui::PointerEvent& event) override;

private:
    CatalogClient& m_client;
    AppIcon* m_icon;
    Lingmo::ui::Label* m_name;
    Lingmo::ui::Label* m_summary;
    Lingmo::ui::Button* m_action;
    Lingmo::ui::ProgressBar* m_progress;
    Lingmo::ui::Label* m_percent;
    double m_progressValue = kProgressHidden;
    std::string m_percentText;
    bool m_hovered = false;
    bool m_pressed = false;
};

// A category entry of the responsive category grid.
class CategoryCell final : public Lingmo::ui::View
{
public:
    CategoryCell(std::string key, std::string title, std::string icon);

    const std::string& key() const { return m_key; }
    // The rule under the entry; the grid leaves it out on a last row.
    void setSeparatorVisible(bool visible);
    std::function<void()> onActivated;

    Lingmo::ui::SizeF sizeHint() const override { return {0, 44}; }
    bool acceptsPointer() const override { return true; }

protected:
    void layout() override;
    void pointerEnter() override;
    void pointerLeave() override;
    void pointerRelease(const Lingmo::ui::PointerEvent& event) override;

    void paint(Lingmo::ui::Painter& painter) override;
private:
    std::string m_key;
    Lingmo::ui::ThemeIcon* m_icon;
    Lingmo::ui::Label* m_title;
    bool m_hovered = false;
    bool m_separator = true;
};

// The catalog's categories: three to a row, two in a narrow window, with a
// rule under each entry.
class CategoryGrid final : public Lingmo::ui::View
{
public:
    CategoryGrid();
    std::function<void(const std::string&)> onCategoryActivated;

    Lingmo::ui::SizeF sizeHint() const override;
    double heightForWidth(double width) const override;

protected:
    void layout() override;

private:
    std::vector<CategoryCell*> m_cells;
};

// The hairline strip of facts under an application's name.
class StatsStrip final : public Lingmo::ui::View
{
public:
    StatsStrip();
    void setApp(const App& app);

    Lingmo::ui::SizeF sizeHint() const override;
    double heightForWidth(double width) const override;

protected:
    void layout() override;
    void paint(Lingmo::ui::Painter& painter) override;

private:
    std::vector<Lingmo::ui::Label*> m_titles;
    std::vector<Lingmo::ui::Label*> m_values;
};

// A heading above a run of content, with an optional note on the right.
class SectionHeader final : public Lingmo::ui::View
{
public:
    explicit SectionHeader(std::string title = {}, std::string note = {});
    void setTitle(std::string title);
    void setNote(std::string note);

    Lingmo::ui::SizeF sizeHint() const override { return {0, 34}; }

protected:
    void layout() override;

private:
    Lingmo::ui::Label* m_title;
    Lingmo::ui::Label* m_note;
};

// A status note under a page's content, with an optional Retry action for a
// request that failed.
class StatusLine final : public Lingmo::ui::View
{
public:
    StatusLine();

    void setText(std::string text);
    const std::string& text() const { return m_text; }
    void setRetryVisible(bool visible);
    std::function<void()> onRetry;

    Lingmo::ui::SizeF sizeHint() const override { return {0, 22}; }
    double heightForWidth(double width) const override;

protected:
    void layout() override;

private:
    Lingmo::ui::Label* m_label;
    Lingmo::ui::Button* m_retry;
    std::string m_text;
};

// The opening card of the Discover page: an editorial panel on the left, the
// featured application's artwork on the right.
class HeroCard final : public Lingmo::ui::View
{
public:
    explicit HeroCard(CatalogClient& client);
    void setApp(const App& app, const std::string& server);
    std::function<void()> onActivated;

    Lingmo::ui::SizeF sizeHint() const override { return {0, 276}; }
    bool acceptsPointer() const override { return true; }

protected:
    void layout() override;
    void pointerEnter() override;
    void pointerLeave() override;
    void pointerRelease(const Lingmo::ui::PointerEvent& event) override;

    void paint(Lingmo::ui::Painter& painter) override;
private:
    class Art;
    CatalogClient& m_client;
    Art* m_art;
    AppIcon* m_icon;
    Lingmo::ui::Label* m_eyebrow;
    Lingmo::ui::Label* m_title;
    Lingmo::ui::Label* m_summary;
    bool m_hovered = false;
    bool m_hasApp = false;
};

// A card beside the hero: a small note, a headline and a circular artwork.
class FeatureCard final : public Lingmo::ui::View
{
public:
    FeatureCard(CatalogClient& client, std::string eyebrow);
    void setApp(const App& app, const std::string& server);
    // The application the card currently shows; empty package when it is the
    // placeholder.
    const App& app() const { return m_app; }
    std::function<void(const App&)> onActivated;

    Lingmo::ui::SizeF sizeHint() const override { return {0, 150}; }
    bool acceptsPointer() const override { return true; }

protected:
    void layout() override;
    void pointerEnter() override;
    void pointerLeave() override;
    void pointerRelease(const Lingmo::ui::PointerEvent& event) override;

    void paint(Lingmo::ui::Painter& painter) override;
private:
    CatalogClient& m_client;
    App m_app;
    AppIcon* m_icon;
    Lingmo::ui::Label* m_eyebrow;
    Lingmo::ui::Label* m_title;
    Lingmo::ui::Label* m_summary;
    bool m_hovered = false;
};

// A run of application rows, one or more to a line.
class AppListBlock final : public Lingmo::ui::View
{
public:
    explicit AppListBlock(CatalogClient& client, std::string server);

    void setApps(std::vector<App> apps);
    void setColumns(int columns);
    void setLimit(size_t limit);
    // Updates the progress of the row for `package`, wherever it is in the
    // list; a negative value clears it. No row for the package does nothing.
    void setInstallProgress(const std::string& package, double progress);
    std::function<void(const App&)> onActivated;
    std::function<void(const App&)> onAction;
    // The label of a row's action: Install, Update, Open or Installed.
    std::function<std::string(const App&)> actionLabel;
    // Re-applies the action labels after the installed set changed.
    void refreshActions();

    Lingmo::ui::SizeF sizeHint() const override;
    double heightForWidth(double width) const override;

protected:
    void layout() override;

private:
    CatalogClient& m_client;
    std::string m_server;
    std::vector<App> m_apps;
    std::vector<AppListCell*> m_cells;
    // The progress each package shows, reapplied after the rows are rebound.
    std::map<std::string, double> m_progress;
    int columnsForWidth(double width) const;
    int m_columns = 2;
    size_t m_limit = 24;
};

// The application's screenshots, side by side, scrolled horizontally.
class ScreenshotStrip final : public Lingmo::ui::View
{
public:
    explicit ScreenshotStrip(CatalogClient& client);
    ~ScreenshotStrip() override;

    void setApp(const App& app, const std::string& server);
    bool hasScreenshots() const { return !m_images.empty(); }
    double heightForWidth(double width) const override;

protected:
    void layout() override;

private:
    class StripContent;
    class ScreenshotViewer;

    void openViewer(size_t index);
    void showViewer(size_t index);

    CatalogClient& m_client;
    Lingmo::ui::ScrollView* m_scroll;
    StripContent* m_row;
    std::vector<Lingmo::ui::ImageView*> m_images;
    std::vector<std::string> m_paths;
    std::string m_appName;
    size_t m_count = 0;
    size_t m_viewerIndex = 0;
    std::unique_ptr<Lingmo::ui::DialogWindow> m_viewer;
    ScreenshotViewer* m_viewerContent = nullptr;
    std::shared_ptr<int> m_alive = std::make_shared<int>(0);
};

// A block of wrapped text under a heading, tall enough for both.
class TextSection final : public Lingmo::ui::View
{
public:
    TextSection(std::string title, std::string note);

    void setText(std::string text);
    void setNote(std::string note);
    Lingmo::ui::SizeF sizeHint() const override;
    double heightForWidth(double width) const override;

protected:
    void layout() override;

private:
    SectionHeader* m_header;
    Lingmo::ui::Label* m_text;
};

// The structured "Information" block of an application page: the website as a
// clickable link, the tags as chips, and the license and supported languages
// where a source publishes them. Rows without data are hidden.
class InfoSection final : public Lingmo::ui::View
{
public:
    InfoSection();

    void setApp(const App& app);
    Lingmo::ui::SizeF sizeHint() const override;
    double heightForWidth(double width) const override;

protected:
    void layout() override;
    void paint(Lingmo::ui::Painter& painter) override;

private:
    class Row;
    Row* addRow(std::string title);
    void clear();

    SectionHeader* m_header;
    std::vector<Row*> m_rows;
};

// A page that scrolls its blocks vertically.
class ScrollPage : public Lingmo::ui::View
{
public:
    explicit ScrollPage(double gap = 18);

    // Vertically stacked blocks whose heights follow their width.
    class Body final : public Lingmo::ui::View
    {
    public:
        explicit Body(double gap);
        void addBlock(Lingmo::ui::View* block);

        Lingmo::ui::SizeF sizeHint() const override;
        double heightForWidth(double width) const override;

    protected:
        void layout() override;

    private:
        double m_gap;
        std::vector<Lingmo::ui::View*> m_blocks;
    };

    Body* body() const { return m_body; }
    // Returns the page to its first block, as after turning to a new page.
    void scrollToTop();

protected:
    void layout() override;

private:
    Lingmo::ui::ScrollView* m_scroll;
    Body* m_body;
};

} // namespace AppStore

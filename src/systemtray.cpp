// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "systemtray.h"

#include "base/event_loop.h"
#include "base/i18n.h"

#include <unistd.h>

namespace AppStore {
using namespace Lingmo::base::dbus;
namespace {
std::string tr(const char* text) { return Lingmo::I18n::tr(text); }

constexpr const char* kWatcher = "org.kde.StatusNotifierWatcher";
constexpr const char* kWatcherPath = "/StatusNotifierWatcher";
constexpr const char* kItemInterface = "org.kde.StatusNotifierItem";
constexpr const char* kItemPath = "/StatusNotifierItem";
constexpr const char* kMenuInterface = "com.canonical.dbusmenu";
constexpr const char* kMenuPath = "/org/lingmo/AppStore/TrayMenu";

// The menu's two rows; id 0 is the menu root.
constexpr int32_t kOpenItem = 1;
constexpr int32_t kQuitItem = 2;

// (sa(iiay)ss): a tooltip of a title, no icon, and no subtitle.
using ToolTip = std::tuple<std::string, std::vector<std::tuple<int32_t, int32_t, std::vector<uint8_t>>>, std::string,
                           std::string>;
}

SystemTray::SystemTray(Connection* bus, std::function<void()> onActivate, std::function<void()> onQuit)
    : m_bus(bus), m_item(bus, kItemPath, kItemInterface), m_onActivate(std::move(onActivate)),
      m_onQuit(std::move(onQuit))
{
    if (!bus)
        return;

    // The item's own service name, unique per process, so the watcher can
    // reach the item once its owner is on the bus.
    m_service = "org.kde.StatusNotifierItem-" + std::to_string(::getpid()) + "-1";

    // org.kde.StatusNotifierItem: the properties the tray reads, the clicks it
    // forwards, and the menu it opens on a right click.
    m_item.addProperty("Category", [] { return std::string("ApplicationStatus"); });
    m_item.addProperty("Id", [] { return std::string("lingmo-appstore"); });
    m_item.addProperty("Title", [] { return std::string(tr("App Store")); });
    m_item.addProperty("Status", [] { return std::string("Active"); });
    m_item.addProperty("IconName", [] { return std::string("lingmo-appstore"); });
    m_item.addProperty("ItemIsMenu", [] { return false; });
    m_item.addProperty("Menu", [] { return ObjectPath{kMenuPath}; });
    m_item.addProperty("ToolTip", [] { return ToolTip{tr("App Store"), {}, tr("App Store"), ""}; });

    m_item.addMethod("Activate", "ii", "", [this](MethodCall& call) {
        int32_t x = 0, y = 0;
        call.read(x, y);
        call.reply();
        if (m_onActivate)
            Lingmo::base::EventLoop::current()->post([onActivate = m_onActivate, alive = m_alive] {
                if (*alive) onActivate();
            });
    });
    m_item.addMethod("SecondaryActivate", "ii", "", [this](MethodCall& call) {
        int32_t x = 0, y = 0;
        call.read(x, y);
        call.reply();
        if (m_onActivate)
            Lingmo::base::EventLoop::current()->post([onActivate = m_onActivate, alive = m_alive] {
                if (*alive) onActivate();
            });
    });
    // A right click opens the exported menu below; nothing to show of our own.
    m_item.addMethod("ContextMenu", "ii", "", [](MethodCall& call) { call.reply(); });

    if (!m_item.publish())
        return;

    // The tray menu: two rows, opened by the compositor on a right click.
    m_menu = std::make_unique<Object>(bus, kMenuPath, kMenuInterface);
    m_menu->addProperty("Version", [] { return uint32_t(3); });
    m_menu->addProperty("TextDirection", [] { return std::string("ltr"); });
    m_menu->addProperty("Status", [] { return std::string("normal"); });
    m_menu->addProperty("IconThemePath", [] { return std::vector<std::string>(); });
    m_menu->addMethod("GetLayout", "iias", "u(ia{sv}av)", [](MethodCall& call) {
        int32_t parent = 0, depth = -1;
        std::vector<std::string> names;
        call.read(parent, depth, names);
        (void)names;
        auto props = [](const std::string& label) {
            VariantMap map;
            map["label"] = Variant(label);
            map["enabled"] = Variant(true);
            map["visible"] = Variant(true);
            return map;
        };
        std::vector<Variant> children;
        if (parent == 0 && depth != 0) {
            children.emplace_back(std::tuple<int32_t, VariantMap, std::vector<Variant>>{
                kOpenItem, props(tr("Open App Store")), {}});
            children.emplace_back(std::tuple<int32_t, VariantMap, std::vector<Variant>>{kQuitItem, props(tr("Quit")), {}});
        }
        call.reply(uint32_t(1),
                   std::tuple<int32_t, VariantMap, std::vector<Variant>>{parent, {}, std::move(children)});
    });
    m_menu->addMethod("GetGroupProperties", "aias", "a(ia{sv})", [](MethodCall& call) {
        std::vector<int32_t> ids;
        std::vector<std::string> names;
        call.read(ids, names);
        (void)names;
        std::vector<std::tuple<int32_t, VariantMap>> result;
        for (int32_t id : ids) {
            if (id == kOpenItem || id == kQuitItem) {
                VariantMap map;
                map["label"] = Variant(id == kOpenItem ? std::string(tr("Open App Store")) : std::string(tr("Quit")));
                result.emplace_back(id, std::move(map));
            }
        }
        call.reply(result);
    });
    m_menu->addMethod("Event", "isvu", "", [this](MethodCall& call) {
        int32_t id = 0;
        std::string event;
        call.read(id, event);
        call.reply();
        if (event != "clicked")
            return;
        std::function<void()> action;
        if (id == kOpenItem)
            action = m_onActivate;
        else if (id == kQuitItem)
            action = m_onQuit;
        if (action)
            Lingmo::base::EventLoop::current()->post([action = std::move(action), alive = m_alive] {
                if (*alive) action();
            });
    });
    m_menu->addMethod("AboutToShow", "i", "b", [](MethodCall& call) {
        int32_t id = 0;
        call.read(id);
        call.reply(id == 0 || id == kOpenItem || id == kQuitItem);
    });
    if (!m_menu->publish())
        return;

    // Own the item's service name, then register with the watcher. If the
    // name is already owned (a previous instance runs), show no second icon.
    if (!bus->requestName(m_service))
        return;
    Proxy watcher(bus, kWatcher, kWatcherPath, kWatcher);
    watcher.send("RegisterStatusNotifierItem", m_service);
}

SystemTray::~SystemTray()
{
    *m_alive = false;
    if (m_bus && !m_service.empty())
        m_bus->releaseName(m_service);
}

} // namespace AppStore

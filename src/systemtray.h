// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "base/dbus.h"

#include <functional>
#include <memory>
#include <string>

namespace AppStore {

// The application's tray icon, registered with the desktop's
// StatusNotifierWatcher. The window keeps running in the background while
// the icon is there; clicking it brings the window back, and the item's menu
// is the only way to quit for good.
class SystemTray
{
public:
    // `onActivate` runs when the item is clicked, `onQuit` when its "Quit"
    // menu entry is chosen.
    SystemTray(Lingmo::base::dbus::Connection* bus, std::function<void()> onActivate,
               std::function<void()> onQuit);
    ~SystemTray();

    SystemTray(const SystemTray&) = delete;
    SystemTray& operator=(const SystemTray&) = delete;

private:
    Lingmo::base::dbus::Connection* m_bus;
    Lingmo::base::dbus::Object m_item;
    std::unique_ptr<Lingmo::base::dbus::Object> m_menu;
    std::string m_service;
    std::function<void()> m_onActivate;
    std::function<void()> m_onQuit;
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
};

} // namespace AppStore

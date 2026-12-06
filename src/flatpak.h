// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "catalog.h"

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace AppStore::Flatpak {

// Whether the flatpak command line is installed.
bool available();

// The remote the store installs from.
std::string remoteName();

// Every desktop application the remote publishes, read from the AppStream
// metadata flatpak keeps for it. Empty when flatpak is absent or has no
// metadata yet.
std::vector<App> catalog();

// The same reader over given metadata, for tests.
std::vector<App> parseAppStream(std::string_view xml, const std::filesystem::path& iconDirectory);

struct Installed
{
    std::string id;
    std::string name;
    std::string version;
};

// "id<TAB>name<TAB>version" lines from `flatpak list`.
std::vector<Installed> parseInstalled(std::string_view output);

struct Update
{
    std::string id;
    std::string version;
};

// "id<TAB>version" lines from `flatpak remote-ls --updates`.
std::vector<Update> parseUpdates(std::string_view output);

std::vector<std::string> installArguments(const App& app);
std::vector<std::string> updateArguments(const std::string& id);
std::vector<std::string> uninstallArguments(const std::string& id);
// The download size of every application, from `flatpak remote-ls`.
std::map<std::string, std::string> parseSizes(std::string_view output);

} // namespace AppStore::Flatpak

// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "catalog.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace AppStore::Debian {

// Whether Debian's AppStream metadata is on disk.
bool available();

// The desktop applications of the Debian archive, read from the DEP-11
// metadata apt keeps. Their pictures are unpacked from the icons archive into
// `iconDirectory`, once.
std::vector<App> catalog(const std::filesystem::path& iconDirectory);

// The same reader over given metadata, for tests. `iconDirectory` may be
// empty, in which case the applications keep the cached icon names.
std::vector<App> parseComponents(std::string_view yaml);

} // namespace AppStore::Debian

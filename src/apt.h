// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "catalog.h"

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace AppStore::Apt {

// One binary package, as a repository index describes it.
struct Package
{
    std::string name;
    std::string version;
    std::string section;
    std::string summary;
    std::string homepage;
    std::string architecture;
    std::string suite;
    std::string depends;
    bool official = false;  // r2packages.lingmo.org
    bool debian = false;    // the Debian archive
    bool compatible = true;
};

// The contents of one Packages index.
struct Index
{
    std::vector<Package> packages;
    // Names the index carries for another architecture. A name that has no
    // native entry is one this machine cannot install.
    std::vector<std::string> foreign;
};

// Parses a Packages index. `official` marks the LingmoOS repository and
// `native` says whether the index is for this machine's architecture.
Index parseIndex(std::string_view text, bool official, bool native);

// Whether the package lists are there at all.
bool available();

// Every package of the two repositories, read once.
const std::map<std::string, Package>& packages();

// The desktop applications of the LingmoOS repository. Their icons are the
// ones the system has for the package, so nothing is downloaded.
std::vector<App> catalog();

// The repositories a package is published by.
std::vector<Source> sourcesOf(const std::string& name);

// Whether this system can install the package: right architecture, and not
// from a release newer than the one it runs.
bool compatible(const std::string& name);

// The Debian release the system is on, e.g. "trixie".
std::string systemRelease();

// The category key an archive section maps to.
std::string categoryForSection(const std::string& section);

} // namespace AppStore::Apt

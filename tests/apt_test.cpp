// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "appstream.h"
#include "apt.h"

#include <cassert>
#include <iostream>

using namespace AppStore;

int main()
{
    // A native index: every field is read, and the summary keeps the first
    // line of the description only.
    const std::string packages = "Package: lingmo-text-editor\n"
                                 "Version: 1.2.3+lingmo1\n"
                                 "Section: editors\n"
                                 "Architecture: amd64\n"
                                 "Depends: libc6 (>= 2.39),\n libqt6widgets6\n"
                                 "Homepage: https://lingmo.org\n"
                                 "Description: Lingmo OS text editor\n"
                                 " The long description follows here.\n"
                                 "\n"
                                 "Package: flameshot\n"
                                 "Version: 12.1\n"
                                 "Section: graphics\n"
                                 "Architecture: amd64\n"
                                 "Description: Powerful screenshot tool\n";
    const Apt::Index native = Apt::parseIndex(packages, false, true);
    assert(native.packages.size() == 2);
    assert(native.packages[0].name == "lingmo-text-editor");
    assert(native.packages[0].version == "1.2.3+lingmo1");
    assert(native.packages[0].section == "editors");
    assert(native.packages[0].summary == "Lingmo OS text editor");
    assert(native.packages[0].homepage == "https://lingmo.org");
    assert(native.packages[0].depends.find("libqt6widgets6") != std::string::npos);
    assert(!native.packages[0].official);
    assert(native.packages[0].debian);
    assert(native.foreign.empty());

    const Apt::Index official = Apt::parseIndex(packages, true, true);
    assert(official.packages[0].official);
    assert(!official.packages[0].debian);

    // An index for another architecture is read for its names alone.
    const Apt::Index foreign = Apt::parseIndex(packages, false, false);
    assert(foreign.packages.empty());
    assert(foreign.foreign.size() == 2);
    assert(foreign.foreign[1] == "flameshot");

    assert(Apt::categoryForSection("graphics") == "image_graphics");
    assert(Apt::categoryForSection("editors") == "office");
    assert(Apt::categoryForSection("net") == "network");
    assert(Apt::categoryForSection("games") == "games");
    assert(Apt::categoryForSection("nonsense") == "others");

    // AppStream: the C locale is the one shown, the icon is the cached name,
    // and a component that is not a desktop application is left out.
    const std::string yaml = "---\n"
                             "File: DEP-11\n"
                             "Version: '1.0'\n"
                             "---\n"
                             "Type: desktop-application\n"
                             "ID: org.gnome.gitg\n"
                             "Package: gitg\n"
                             "Name:\n"
                             "  de: gitg\n"
                             "  C: gitg\n"
                             "Summary:\n"
                             "  de: Ein GTK-Frontend\n"
                             "  C: Git repository viewer\n"
                             "Categories:\n"
                             "- Development\n"
                             "- RevisionControl\n"
                             "Icon:\n"
                             "  cached:\n"
                             "  - name: gitg_org.gnome.gitg.png\n"
                             "---\n"
                             "Type: generic\n"
                             "ID: some-library\n"
                             "Package: libfoo\n"
                             "Name:\n"
                             "  C: A library\n"
                             "---\n"
                             "Type: desktop-application\n"
                             "ID: org.gnome.Calculator\n"
                             "Package: gnome-calculator\n"
                             "Name:\n"
                             "  C: Calculator\n"
                             "Summary:\n"
                             "  C: Perform arithmetic, scientific or financial calculations\n"
                             "Categories:\n"
                             "- Utility\n"
                             "Icon:\n"
                             "  cached:\n"
                             "  - name: gnome-calculator_org.gnome.Calculator.png\n";

    const std::vector<App> apps = Debian::parseComponents(yaml);
    assert(apps.size() == 2);
    assert(apps[0].name == "gitg");
    assert(apps[0].package == "gitg");
    assert(apps[0].description == "Git repository viewer");
    assert(apps[0].category == "development");
    assert(apps[0].source == Source::Debian);
    assert(apps[0].sources.size() >= 1 && apps[0].sources.front() == Source::Debian);
    assert(apps[1].name == "Calculator");
    assert(apps[1].category == "tools");

    std::cout << "apt and AppStream parsing ok" << std::endl;
    return 0;
}

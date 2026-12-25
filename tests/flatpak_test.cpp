// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "flatpak.h"

#include <cassert>
#include <fstream>
#include <filesystem>
#include <string>

using namespace AppStore;

namespace {

const char* kAppStream = R"(<?xml version="1.0" encoding="UTF-8"?>
<components version="0.8" origin="flatpak">
  <component type="desktop-application">
    <id>org.example.Editor</id>
    <name xml:lang="de">Editor DE</name>
    <name>Editor</name>
    <summary xml:lang="de">Schreiben</summary>
    <summary>Write things</summary>
    <developer_name>Example Team</developer_name>
    <project_license>GPL-3.0-or-later</project_license>
    <description>
      <p>A small editor.</p>
      <ul><li>Fast</li><li>Light</li></ul>
    </description>
    <icon height="128" type="cached" width="128">org.example.Editor.png</icon>
    <icon height="128" type="remote" width="128">https://example.invalid/editor.png</icon>
    <categories>
      <category>Development</category>
      <category>TextEditor</category>
    </categories>
    <screenshots>
      <screenshot type="default">
        <image type="source">https://example.invalid/one.png</image>
        <image type="thumbnail">https://example.invalid/one-small.png</image>
      </screenshot>
      <screenshot>
        <image type="source">https://example.invalid/two.png</image>
      </screenshot>
    </screenshots>
    <releases>
      <release timestamp="1767225600" version="1.2.3"/>
    </releases>
  </component>
  <component type="addon">
    <id>org.example.Editor.Addon</id>
    <name>Addon</name>
  </component>
  <component type="desktop-application">
    <id>org.example.Puzzle</id>
    <name>Puzzle</name>
    <summary>Pass the time</summary>
    <categories><category>Game</category></categories>
    <icon type="remote">https://example.invalid/puzzle.png</icon>
  </component>
</components>
)";

void testCatalog()
{
    const auto apps = Flatpak::parseAppStream(kAppStream, "/nonexistent/icons");
    assert(apps.size() == 2);

    const App& editor = apps[0];
    assert(editor.source == Source::Flatpak);
    assert(editor.package == "org.example.Editor");
    assert(editor.name == "Editor");
    assert(editor.description == "Write things");
    assert(editor.author == "Example Team");
    assert(editor.category == "development");
    assert(editor.version == "1.2.3");
    assert(editor.updated == "2026-01-01");
    // The cached copy is missing, so the remote icon is used.
    assert(editor.iconUrl == "https://example.invalid/editor.png");
    assert(editor.screenshots.size() == 2);
    assert(editor.screenshots[0] == "https://example.invalid/one.png");
    assert(editor.details.find("A small editor.") != std::string::npos);
    assert(editor.details.find("Fast") != std::string::npos);
    assert(editor.license == "GPL-3.0-or-later");

    assert(apps[1].package == "org.example.Puzzle");
    assert(apps[1].category == "games");
}

void testCachedIcon()
{
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / "lingmo-flatpak-icon-test";
    std::filesystem::create_directories(directory);
    const auto icon = directory / "org.example.Editor.png";
    { std::ofstream(icon) << "png"; }
    const auto apps = Flatpak::parseAppStream(kAppStream, directory);
    assert(apps.size() == 2);
    assert(apps[0].iconUrl == icon.string());
    std::filesystem::remove_all(directory);
}

void testInstalled()
{
    const auto apps =
        Flatpak::parseInstalled("org.example.Editor\tEditor\t1.2.3\norg.example.Puzzle\tPuzzle\t\r\n");
    assert(apps.size() == 2);
    assert(apps[0].id == "org.example.Editor" && apps[0].name == "Editor" && apps[0].version == "1.2.3");
    assert(apps[1].id == "org.example.Puzzle" && apps[1].name == "Puzzle" && apps[1].version.empty());
}

void testSizes()
{
    // flatpak separates the number from its unit with a no-break space.
    const std::string output = "org.example.Editor\t12.3\xC2\xA0MB\norg.example.Puzzle\t0 bytes\n";
    const auto sizes = Flatpak::parseSizes(output);
    assert(sizes.size() == 1);
    assert(sizes.at("org.example.Editor") == "12.3 MB");

    const App app = [] {
        App value;
        value.package = "org.example.Editor";
        return value;
    }();
    const auto install = Flatpak::installArguments(app);
    assert(install.size() == 5);
    assert(install[0] == "install" && install[4] == "org.example.Editor");
    const auto uninstall = Flatpak::uninstallArguments("org.example.Editor");
    assert(uninstall[1] == "-y" && uninstall.back() == "org.example.Editor");
}

void testUpdates()
{
    const auto updates =
        Flatpak::parseUpdates("org.example.Editor\t1.3.0\r\norg.example.Puzzle\t\n\n");
    assert(updates.size() == 2);
    assert(updates[0].id == "org.example.Editor" && updates[0].version == "1.3.0");
    assert(updates[1].id == "org.example.Puzzle" && updates[1].version.empty());

    const auto arguments = Flatpak::updateArguments("org.example.Editor");
    assert(arguments.size() == 4);
    assert(arguments[0] == "update" && arguments[1] == "-y" && arguments.back() == "org.example.Editor");
}

} // namespace

int main()
{
    testCatalog();
    testCachedIcon();
    testInstalled();
    testSizes();
    testUpdates();
    return 0;
}

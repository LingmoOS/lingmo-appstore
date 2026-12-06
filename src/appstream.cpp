// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "appstream.h"

#include "apt.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

#include <zlib.h>

namespace fs = std::filesystem;

namespace AppStore::Debian {
namespace {

constexpr const char* kListsDirectory = "/var/lib/apt/lists";

std::string trim(std::string text)
{
    while (!text.empty() && (text.back() == '\r' || text.back() == ' ')) text.pop_back();
    size_t start = 0;
    while (start < text.size() && text[start] == ' ') ++start;
    text.erase(0, start);
    if (text.size() >= 2 && text.front() == '\'' && text.back() == '\'')
        text = text.substr(1, text.size() - 2);
    else if (text.size() >= 2 && text.front() == '"' && text.back() == '"')
        text = text.substr(1, text.size() - 2);
    return text;
}

// The DEP-11 files apt keeps for the archive, newest release last.
std::vector<fs::path> componentFiles()
{
    std::vector<fs::path> files;
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(kListsDirectory, error)) {
        const std::string name = entry.path().filename().string();
        if (!name.ends_with("_Components-amd64.yml.gz") && !name.ends_with("_Components-amd64.yml")) continue;
        if (name.find("_debian") == std::string::npos && name.find("debian-security") == std::string::npos) continue;
        files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    return files;
}

std::vector<fs::path> iconArchives()
{
    std::vector<fs::path> files;
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(kListsDirectory, error)) {
        const std::string name = entry.path().filename().string();
        if (!name.ends_with("_dep11_icons-64x64.tar.gz")) continue;
        if (name.find("_debian") == std::string::npos && name.find("debian-security") == std::string::npos) continue;
        files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    return files;
}

std::string readGzip(const fs::path& path)
{
    gzFile file = gzopen(path.c_str(), "rb");
    if (!file) return {};
    std::string data;
    char buffer[1 << 16];
    int read = 0;
    while ((read = gzread(file, buffer, sizeof(buffer))) > 0) data.append(buffer, size_t(read));
    gzclose(file);
    return data;
}

// Writes every picture of a DEP-11 icons archive into `directory`.
void unpackIcons(const fs::path& archive, const fs::path& directory)
{
    gzFile file = gzopen(archive.c_str(), "rb");
    if (!file) return;
    std::error_code error;
    fs::create_directories(directory, error);
    char header[512];
    std::vector<char> payload;
    while (true) {
        const int got = gzread(file, header, sizeof(header));
        if (got != int(sizeof(header))) break;
        const size_t nameLength = strnlen(header, 100);
        if (nameLength == 0) break;
        std::string name(header, nameLength);
        if (name.find('/') != std::string::npos) name = fs::path(name).filename().string();
        long size = std::strtol(std::string(header + 124, 12).c_str(), nullptr, 8);
        if (size < 0) size = 0;
        const char type = header[156];
        payload.resize(size_t(size));
        long remaining = size;
        size_t offset = 0;
        while (remaining > 0) {
            const int chunk = gzread(file, payload.data() + offset, unsigned(std::min<long>(remaining, 1 << 16)));
            if (chunk <= 0) break;
            offset += size_t(chunk);
            remaining -= chunk;
        }
        // Records start on a 512-byte boundary.
        const long padding = (512 - (size % 512)) % 512;
        if (padding > 0) {
            char skip[512];
            gzread(file, skip, unsigned(padding));
        }
        if ((type == '0' || type == 0) && !name.empty() && !payload.empty()) {
            std::ofstream out(directory / name, std::ios::binary);
            out.write(payload.data(), std::streamsize(payload.size()));
        }
    }
    gzclose(file);
}

std::string categoryFor(const std::vector<std::string>& categories)
{
    for (const std::string& category : categories) {
        if (category == "Graphics") return "image_graphics";
        if (category == "Video") return "video";
        if (category == "AudioVideo" || category == "Audio") return "music";
        if (category == "Game") return "games";
        if (category == "Office") return "office";
        if (category == "Network") return "network";
        if (category == "Development") return "development";
        if (category == "Education" || category == "Science") return "reading";
        if (category == "Utility") return "tools";
        if (category == "System") return "tools";
    }
    return "others";
}

struct Component
{
    std::string id;
    std::string package;
    std::string name;
    std::string summary;
    std::string icon;
    std::vector<std::string> categories;
};

} // namespace

bool available() { return !componentFiles().empty(); }

std::vector<App> parseComponents(std::string_view yaml)
{
    std::vector<App> apps;
    Component component;
    bool desktop = false;
    bool started = false;
    // The block whose indented values are being read.
    std::string block;
    bool cached = false;

    const auto flush = [&] {
        if (desktop && !component.package.empty() && !component.name.empty()) {
            App app;
            app.source = Source::Debian;
            app.sources = {Source::Debian};
            app.package = component.package;
            app.name = component.name;
            app.description = component.summary;
            app.details = component.summary;
            app.category = categoryFor(component.categories);
            app.iconUrl = component.icon;
            app.compatible = Apt::compatible(component.package);
            for (const Source source : Apt::sourcesOf(component.package))
                if (std::find(app.sources.begin(), app.sources.end(), source) == app.sources.end())
                    app.sources.push_back(source);
            apps.push_back(std::move(app));
        }
        component = Component();
        desktop = false;
        started = false;
        block.clear();
        cached = false;
    };

    size_t start = 0;
    while (start <= yaml.size()) {
        size_t end = yaml.find('\n', start);
        if (end == std::string_view::npos) end = yaml.size();
        const std::string line(yaml.substr(start, end - start));
        start = end + 1;
        if (line == "---") {
            if (started) flush();
            continue;
        }
        if (line.empty()) continue;
        started = true;
        if (line.front() == ' ') {
            if (block == "Name" || block == "Summary") {
                const size_t colon = line.find(':');
                if (colon == std::string::npos) continue;
                const std::string language = trim(line.substr(0, colon));
                if (language != "C") continue;
                if (block == "Name") component.name = trim(line.substr(colon + 1));
                else component.summary = trim(line.substr(colon + 1));
            } else if (block == "Icon") {
                if (line.find("cached:") != std::string::npos) {
                    cached = true;
                } else if (cached && component.icon.empty() && line.find("- name:") != std::string::npos) {
                    component.icon = trim(line.substr(line.find("- name:") + 7));
                }
            }
            continue;
        }
        if (line.starts_with("- ")) {
            if (block == "Categories") component.categories.push_back(trim(line.substr(2)));
            continue;
        }
        const size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        const std::string key = line.substr(0, colon);
        block.clear();
        if (key == "Type") {
            desktop = line.find("desktop-application") != std::string::npos;
        } else if (key == "ID") {
            component.id = trim(line.substr(colon + 1));
        } else if (key == "Package") {
            component.package = trim(line.substr(colon + 1));
        } else if (key == "Name" || key == "Summary" || key == "Icon" || key == "Categories") {
            block = key;
        }
    }
    flush();
    return apps;
}

std::vector<App> catalog(const fs::path& iconDirectory)
{
    std::vector<App> apps;
    if (!available()) return apps;

    // The pictures come out of the archive apt already downloaded, so the
    // store shows the applications offline as well.
    fs::path iconRoot;
    bool unpacked = false;
    if (!iconDirectory.empty()) {
        iconRoot = iconDirectory / "debian";
        std::error_code error;
        unpacked = fs::exists(iconRoot / ".unpacked", error);
        if (!unpacked) {
            for (const fs::path& archive : iconArchives()) unpackIcons(archive, iconRoot);
            std::ofstream(iconRoot / ".unpacked") << "1";
            unpacked = true;
        }
    }

    std::map<std::string, App> merged;
    for (const fs::path& file : componentFiles()) {
        const std::string text = file.extension() == ".gz" ? readGzip(file) : std::string();
        for (App& app : parseComponents(text)) {
            if (unpacked && !app.iconUrl.empty()) {
                const fs::path picture = iconRoot / app.iconUrl;
                app.iconUrl = fs::exists(picture) ? picture.string() : std::string();
            } else if (!unpacked) {
                app.iconUrl.clear();
            }
            // The same application can be listed by more than one suite.
            auto found = merged.find(app.package);
            if (found != merged.end()) continue;
            merged.emplace(app.package, std::move(app));
        }
    }
    apps.reserve(merged.size());
    for (auto& [package, app] : merged) apps.push_back(std::move(app));
    return apps;
}

} // namespace AppStore::Debian

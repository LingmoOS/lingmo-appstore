// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "apt.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>

#include <zlib.h>

namespace fs = std::filesystem;

namespace AppStore::Apt {
namespace {

constexpr const char* kListsDirectory = "/var/lib/apt/lists";

std::string lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}

std::string nativeArchitecture()
{
#if defined(__aarch64__)
    return "arm64";
#elif defined(__loongarch__)
    return "loong64";
#elif defined(__riscv)
    return "riscv64";
#else
    return "amd64";
#endif
}

// The repository an index file belongs to, by the host it was fetched from.
bool isOfficialIndex(const std::string& file)
{
    return file.find("r2packages.lingmo.org") != std::string::npos;
}

bool isDebianIndex(const std::string& file)
{
    return file.find("_debian_") != std::string::npos || file.find("debian-security") != std::string::npos
            || file.starts_with("deb.debian.org_");
}

// "..._dists_<suite>_<component>_binary-<arch>_Packages"
std::string suiteOfIndex(const std::string& file)
{
    const size_t at = file.find("_dists_");
    if (at == std::string::npos) return {};
    const size_t start = at + 7;
    const size_t end = file.find('_', start);
    if (end == std::string::npos) return {};
    return file.substr(start, end - start);
}

std::string architectureOfIndex(const std::string& file)
{
    const size_t at = file.find("_binary-");
    if (at == std::string::npos) return {};
    const size_t start = at + 8;
    const size_t end = file.find('_', start);
    if (end == std::string::npos) return {};
    return file.substr(start, end - start);
}

std::string readFile(const fs::path& path)
{
    if (path.extension() == ".gz") {
        gzFile file = gzopen(path.c_str(), "rb");
        if (!file) return {};
        std::string data;
        char buffer[1 << 16];
        int read = 0;
        while ((read = gzread(file, buffer, sizeof(buffer))) > 0) data.append(buffer, size_t(read));
        gzclose(file);
        return data;
    }
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return {};
    std::ostringstream contents;
    contents << stream.rdbuf();
    return contents.str();
}

// A release newer than the one the system runs is what "incompatible system
// version" means here; the archives only ever carry newer ones for a system
// that has added them.
int releaseRank(const std::string& suite)
{
    const std::string name = lower(suite);
    if (name.starts_with("experimental")) return 1000;
    if (name.starts_with("unstable") || name.starts_with("sid")) return 900;
    if (name.starts_with("forky")) return 14;
    if (name.starts_with("trixie")) return 13;
    if (name.starts_with("bookworm")) return 12;
    if (name.starts_with("bullseye")) return 11;
    if (name.starts_with("buster")) return 10;
    return 0;
}

// The running Debian release, from the base system's own version number.
std::string systemReleaseFromDisk()
{
    std::ifstream stream("/etc/debian_version");
    std::string version;
    if (!stream || !std::getline(stream, version)) return {};
    int major = std::atoi(version.c_str());
    switch (major) {
    case 10: return "buster";
    case 11: return "bullseye";
    case 12: return "bookworm";
    case 13: return "trixie";
    case 14: return "forky";
    default: return {};
    }
}

// Packages that are desktop applications, told by the name the LingmoOS
// repository gives them: the distribution's own applications, not the
// components the session is built from.
bool looksLikeApplication(const std::string& name)
{
    const std::string package = lower(name);
    if (package.starts_with("lib")) return false;
    if (!(package.starts_with("lingmo") || package.starts_with("dde") || package.starts_with("deepin")
          || package.starts_with("treeland") || package.starts_with("velora")))
        return false;
    // The session's own parts: a compositor, a settings daemon, a shell are
    // not things a store offers to install.
    static const std::set<std::string> kComponents = {
        "dde-account-faces", "dde-application-manager", "dde-crypto", "dde-desktop", "dde-shell",
        "deepin-app-store-runtime", "deepin-authenticate", "deepin-gettext-tools", "deepin-installer-timezones",
        "deepin-picker-cli", "deepin-pw-check", "deepin-settings-default", "deepin-settings-default-tuning",
        "lingmo-aurora", "lingmo-base-files", "lingmo-compositor", "lingmo-core", "lingmo-desktop-base",
        "lingmo-dm", "lingmo-framework", "lingmo-initial-setup", "lingmo-installer", "lingmo-kwin-scripts",
        "lingmo-kwin-wayland", "lingmo-kwin-x11", "lingmo-oobe", "lingmo-plymouth", "lingmo-sdk",
        "lingmo-search", "lingmo-shell-meta", "lingmo-wallpapers", "lingmo-xdgicon-convert", "treeland",
        "treeland-wallpaper-factory", "treeland-wayland-session",
    };
    if (kComponents.contains(package)) return false;
    static const char* const kParts[] = {"daemon", "plugin", "session", "service", "api",     "integration",
                                         "theme",  "icons",  "schemas", "config",  "protocol", "dev",
                                         "dbg",    "data",   "common",  "example", "test",    "doc",
                                         "helper", "agent",  "backend", "compat",  "wizard",  "meta",
                                         "wallpaper", "plymouth", "kwin", "compositor", "aurora", "base-files",
                                         "core",   "framework", "sdk",  "gettext", "timezone", "grub",
                                         "cursor", "fonts",  "sound-theme", "translations"};
    for (const char* part : kParts)
        if (package.find(part) != std::string::npos) return false;
    return true;
}

std::string displayName(const std::string& package)
{
    // The vendor's prefix is not part of the application's name.
    std::string name = package;
    for (const char* prefix : {"lingmo-", "deepin-", "dde-"}) {
        if (name.starts_with(prefix)) {
            name.erase(0, std::string(prefix).size());
            break;
        }
    }
    static const std::set<std::string> kAcronyms = {"ocr", "ui", "ide", "pdf", "ai", "gpu", "cpu", "db", "api"};
    std::string text;
    std::string word;
    const auto append = [&text](std::string value) {
        if (!text.empty()) text += ' ';
        text += value;
    };
    for (char c : name) {
        if (c == '-' || c == '_' || c == '.') {
            if (!word.empty()) {
                append(word);
                word.clear();
            }
            continue;
        }
        word += c;
    }
    if (!word.empty()) append(word);
    std::string result;
    size_t start = 0;
    while (start <= text.size()) {
        const size_t end = text.find(' ', start);
        const std::string part = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!part.empty()) {
            if (!result.empty()) result += ' ';
            if (kAcronyms.contains(lower(part)))
                result += [&] {
                    std::string upper = part;
                    std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) {
                        return char(std::toupper(c));
                    });
                    return upper;
                }();
            else {
                std::string capitalised = part;
                capitalised[0] = char(std::toupper(static_cast<unsigned char>(capitalised[0])));
                result += capitalised;
            }
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return result;
}

} // namespace

Index parseIndex(std::string_view text, bool official, bool native)
{
    Index index;
    Package current;
    bool have = false;
    // The field whose indented continuation lines are being read.
    std::string continuing;
    const auto flush = [&] {
        if (have && !current.name.empty()) {
            if (native) {
                if (current.architecture.empty()) current.architecture = "all";
                index.packages.push_back(current);
            } else {
                index.foreign.push_back(current.name);
            }
        }
        current = Package();
        have = false;
        continuing.clear();
    };

    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view line = text.substr(start, end - start);
        start = end + 1;
        if (line.empty()) {
            flush();
            continue;
        }
        // An index for another architecture is only read for its names: the
        // rest of it cannot be installed here.
        if (!native) {
            if (line.starts_with("Package: ")) {
                current.name = std::string(line.substr(9));
                have = true;
            }
            continue;
        }
        if (line.front() == ' ') {
            if (continuing == "Depends") current.depends += ' ' + std::string(line);
            continue;
        }
        continuing.clear();
        const size_t colon = line.find(": ");
        if (colon == std::string_view::npos) continue;
        const std::string key(line.substr(0, colon));
        const std::string value(line.substr(colon + 2));
        if (key == "Package") {
            current.name = value;
            have = true;
        } else if (key == "Version") {
            current.version = value;
        } else if (key == "Section") {
            current.section = value;
        } else if (key == "Architecture") {
            current.architecture = value;
        } else if (key == "Homepage") {
            current.homepage = value;
        } else if (key == "Depends") {
            current.depends = value;
            continuing = "Depends";
        } else if (key == "Description") {
            current.summary = value;
        }
        current.official = current.official || official;
        current.debian = current.debian || !official;
    }
    flush();
    return index;
}

bool available() { return fs::exists(kListsDirectory); }

std::string systemRelease()
{
    static const std::string release = systemReleaseFromDisk();
    return release;
}

const std::map<std::string, Package>& packages()
{
    static const std::map<std::string, Package> loaded = [] {
        std::map<std::string, Package> result;
        std::vector<std::string> foreign;
        const std::string native = nativeArchitecture();
        std::error_code error;
        for (const auto& entry : fs::directory_iterator(kListsDirectory, error)) {
            const std::string file = entry.path().filename().string();
            const bool indexes = file.ends_with("_Packages") || file.ends_with("_Packages.gz");
            if (!indexes) continue;
            const bool official = isOfficialIndex(file);
            if (!official && !isDebianIndex(file)) continue;
            const std::string architecture = architectureOfIndex(file);
            const bool nativeIndex = architecture.empty() || architecture == native || architecture == "all";
            const std::string text = readFile(entry.path());
            if (text.empty()) continue;
            Index index = parseIndex(text, official, nativeIndex);
            const std::string suite = suiteOfIndex(file);
            for (Package& package : index.packages) {
                package.suite = suite;
                package.compatible = releaseRank(suite) <= releaseRank(systemRelease());
                auto found = result.find(package.name);
                if (found == result.end()) {
                    result.emplace(package.name, std::move(package));
                    continue;
                }
                // The same package in both archives: keep the LingmoOS record,
                // which is the one this distribution maintains, and note the
                // other repository.
                Package& kept = found->second;
                kept.official = kept.official || package.official;
                kept.debian = kept.debian || package.debian;
                kept.compatible = kept.compatible && package.compatible;
            }
            foreign.insert(foreign.end(), index.foreign.begin(), index.foreign.end());
        }
        // A package only an alien architecture has cannot be installed here.
        for (const std::string& name : foreign) {
            auto found = result.find(name);
            if (found == result.end()) {
                Package package;
                package.name = name;
                package.architecture = nativeArchitecture() == "amd64" ? "i386" : "other";
                package.compatible = false;
                result.emplace(name, std::move(package));
            }
        }
        return result;
    }();
    return loaded;
}

std::vector<Source> sourcesOf(const std::string& name)
{
    std::vector<Source> sources;
    const auto& all = packages();
    const auto found = all.find(name);
    if (found == all.end()) return sources;
    if (found->second.official) sources.push_back(Source::Official);
    if (found->second.debian) sources.push_back(Source::Debian);
    return sources;
}

bool compatible(const std::string& name)
{
    const auto& all = packages();
    const auto found = all.find(name);
    return found == all.end() ? true : found->second.compatible;
}

std::string categoryForSection(const std::string& section)
{
    const std::string key = lower(section);
    if (key == "graphics") return "image_graphics";
    if (key == "sound" || key == "audio") return "music";
    if (key == "video") return "video";
    if (key == "games") return "games";
    if (key == "editors" || key == "office" || key == "text") return "office";
    if (key == "development" || key == "devel" || key == "libdevel") return "development";
    if (key == "net" || key == "web" || key == "mail" || key == "news") return "network";
    if (key == "chat" || key == "instant-messaging") return "chat";
    if (key == "education" || key == "science" || key == "math" || key == "reading") return "reading";
    if (key == "x11" || key == "gnome" || key == "kde" || key == "dde" || key == "deepin" || key == "lingmo")
        return "tools";
    if (key == "themes") return "themes";
    if (key == "utils" || key == "admin" || key == "misc" || key == "unknown") return "tools";
    return "others";
}

std::vector<App> catalog()
{
    std::vector<App> apps;
    for (const auto& [name, package] : packages()) {
        if (!package.official) continue;
        if (!looksLikeApplication(name)) continue;
        App app;
        app.source = Source::Official;
        app.sources = {Source::Official};
        if (package.debian) app.sources.push_back(Source::Debian);
        app.package = name;
        app.name = displayName(name);
        app.version = package.version;
        app.category = categoryForSection(package.section);
        app.description = package.summary;
        app.details = package.summary;
        app.website = package.homepage;
        app.author = "Lingmo OS";
        apps.push_back(std::move(app));
    }
    return apps;
}

} // namespace AppStore::Apt

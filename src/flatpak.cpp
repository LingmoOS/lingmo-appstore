// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "flatpak.h"

#include <zlib.h>

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <string_view>
#include <vector>

namespace AppStore::Flatpak {
namespace {

constexpr std::string_view kRemote = "flathub";

bool executableInPath(const std::string& name)
{
    const char* path = std::getenv("PATH");
    if (!path) return false;
    std::string_view rest(path);
    while (!rest.empty()) {
        const size_t colon = rest.find(':');
        const std::string_view directory = rest.substr(0, colon);
        if (!directory.empty()) {
            std::error_code error;
            if (std::filesystem::is_regular_file(std::filesystem::path(directory) / name, error)) return true;
        }
        if (colon == std::string_view::npos) break;
        rest.remove_prefix(colon + 1);
    }
    return false;
}

std::string flatpakArchitecture()
{
#if defined(__aarch64__)
    return "aarch64";
#elif defined(__loongarch__)
    return "loong64";
#elif defined(__riscv)
    return "riscv64";
#else
    return "x86_64";
#endif
}

std::vector<std::filesystem::path> installationRoots()
{
    std::vector<std::filesystem::path> roots{"/var/lib/flatpak"};
    if (const char* data = std::getenv("XDG_DATA_HOME"); data && *data)
        roots.emplace_back(std::filesystem::path(data) / "flatpak");
    else if (const char* home = std::getenv("HOME"); home && *home)
        roots.emplace_back(std::filesystem::path(home) / ".local/share/flatpak");
    return roots;
}

// The metadata file flatpak keeps for a remote, preferring the plain copy.
std::filesystem::path appStreamFile(const std::filesystem::path& active)
{
    std::error_code error;
    if (std::filesystem::is_regular_file(active / "appstream.xml", error)) return active / "appstream.xml";
    if (std::filesystem::is_regular_file(active / "appstream.xml.gz", error)) return active / "appstream.xml.gz";
    return {};
}

std::filesystem::path findAppStream()
{
    for (const std::filesystem::path& root : installationRoots()) {
        std::error_code error;
        const auto remote = root / "appstream" / kRemote / flatpakArchitecture() / "active";
        if (auto file = appStreamFile(remote); !file.empty()) return file;
        // A different remote name still gives a usable catalog.
        const auto appstream = root / "appstream";
        if (!std::filesystem::is_directory(appstream, error)) continue;
        for (const auto& entry : std::filesystem::directory_iterator(appstream, error)) {
            if (!entry.is_directory()) continue;
            const auto active = entry.path() / flatpakArchitecture() / "active";
            if (auto file = appStreamFile(active); !file.empty()) return file;
        }
    }
    return {};
}

std::string readFile(const std::filesystem::path& path)
{
    if (path.extension() == ".gz") {
        gzFile file = gzopen(path.c_str(), "rb");
        if (!file) return {};
        std::string text;
        char buffer[1 << 16];
        int read = 0;
        while ((read = gzread(file, buffer, sizeof(buffer))) > 0) text.append(buffer, size_t(read));
        gzclose(file);
        return text;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    in.seekg(0, std::ios::end);
    const auto size = in.tellg();
    in.seekg(0, std::ios::beg);
    std::string text;
    if (size > 0) {
        text.resize(size_t(size));
        in.read(text.data(), size);
    }
    return text;
}

bool startsTag(std::string_view block, size_t at, std::string_view tag)
{
    if (at + 1 + tag.size() > block.size()) return false;
    if (block[at] != '<' || block.compare(at + 1, tag.size(), tag) != 0) return false;
    const size_t after = at + 1 + tag.size();
    if (after >= block.size()) return false;
    const char next = block[after];
    return next == '>' || next == ' ' || next == '\t' || next == '\n' || next == '\r' || next == '/';
}

// The text of the untranslated copy of an element: AppStream repeats names and
// summaries once per language.
std::string elementText(std::string_view block, std::string_view tag)
{
    size_t at = 0;
    while ((at = block.find('<', at)) != std::string_view::npos) {
        if (!startsTag(block, at, tag)) {
            ++at;
            continue;
        }
        const size_t openEnd = block.find('>', at);
        if (openEnd == std::string_view::npos) return {};
        const std::string_view attributes = block.substr(at, openEnd - at);
        if (attributes.find("xml:lang") != std::string_view::npos || block[openEnd - 1] == '/') {
            at = openEnd;
            continue;
        }
        const size_t close = block.find("</" + std::string(tag) + ">", openEnd);
        if (close == std::string_view::npos) return {};
        return std::string(block.substr(openEnd + 1, close - openEnd - 1));
    }
    return {};
}

std::string attribute(std::string_view openTag, std::string_view name)
{
    const std::string needle = " " + std::string(name) + "=\"";
    const size_t at = openTag.find(needle);
    if (at == std::string_view::npos) return {};
    const size_t begin = at + needle.size();
    const size_t end = openTag.find('"', begin);
    if (end == std::string_view::npos) return {};
    return std::string(openTag.substr(begin, end - begin));
}

std::vector<std::string> childTexts(std::string_view block, std::string_view tag)
{
    std::vector<std::string> values;
    size_t at = 0;
    while ((at = block.find('<', at)) != std::string_view::npos) {
        if (!startsTag(block, at, tag)) {
            ++at;
            continue;
        }
        const size_t openEnd = block.find('>', at);
        if (openEnd == std::string_view::npos) break;
        const size_t close = block.find("</" + std::string(tag) + ">", openEnd);
        if (close == std::string_view::npos) break;
        values.push_back(std::string(block.substr(openEnd + 1, close - openEnd - 1)));
        at = close;
    }
    return values;
}

// A short plain text from the AppStream description, which is HTML.
std::string plainText(std::string_view html)
{
    std::string raw;
    bool inTag = false;
    for (size_t i = 0; i < html.size(); ++i) {
        const char c = html[i];
        if (c == '<') {
            const std::string_view rest = html.substr(i);
            if (rest.starts_with("<li"))
                raw += "\n• ";
            else if (rest.starts_with("<p") || rest.starts_with("</p"))
                raw += "\n\n";
            else if (rest.starts_with("<br"))
                raw += '\n';
            inTag = true;
            continue;
        }
        if (c == '>') {
            inTag = false;
            continue;
        }
        if (inTag) continue;
        // The metadata's own indentation carries no meaning.
        if (c == '\n' || c == '\r' || c == '\t') {
            if (!raw.empty() && raw.back() != ' ' && raw.back() != '\n') raw += ' ';
            continue;
        }
        raw += c;
    }
    // Entities the catalogs actually use.
    static const std::pair<std::string_view, std::string_view> entities[] = {
        {"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&#39;", "'"}, {"&apos;", "'"},
    };
    for (const auto& [entity, replacement] : entities) {
        size_t at = 0;
        while ((at = raw.find(entity, at)) != std::string::npos) {
            raw.replace(at, entity.size(), replacement);
            at += replacement.size();
        }
    }
    // No space before a break, at most one blank line, no stray ends.
    std::string cleaned;
    for (char c : raw) {
        if (c == '\n') {
            while (!cleaned.empty() && cleaned.back() == ' ') cleaned.pop_back();
            if (cleaned.empty()) continue;
            if (cleaned.size() >= 2 && cleaned[cleaned.size() - 2] == '\n' && cleaned.back() == '\n') continue;
            cleaned += '\n';
            continue;
        }
        if (c == ' ') {
            if (cleaned.empty() || cleaned.back() == ' ' || cleaned.back() == '\n') continue;
            cleaned += ' ';
            continue;
        }
        cleaned += c;
    }
    while (!cleaned.empty() && (cleaned.back() == ' ' || cleaned.back() == '\n')) cleaned.pop_back();
    if (cleaned.size() > 1500) {
        size_t cut = 0;
        int characters = 0;
        while (cut < cleaned.size() && characters < 700) {
            const unsigned char lead = static_cast<unsigned char>(cleaned[cut]);
            cut += lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
            ++characters;
        }
        cleaned.resize(std::min(cut, cleaned.size()));
        cleaned += "\u2026";
    }
    return cleaned;
}

std::string categoryKey(const std::vector<std::string>& categories)
{
    for (const std::string& category : categories) {
        if (category == "Audio" || category == "Music" || category == "Player" || category == "Recorder" ||
            category == "Sequencer")
            return "music";
        if (category == "Video" || category == "TV")
            return "video";
        if (category == "Graphics" || category == "Photography" || category == "Publishing" ||
            category == "2DGraphics" || category == "VectorGraphics" || category == "RasterGraphics")
            return "image_graphics";
        if (category == "Development" || category == "Building" || category == "Debugger" || category == "IDE" ||
            category == "GUIDesigner" || category == "Profiling" || category == "RevisionControl" ||
            category == "Translation" || category == "WebDevelopment")
            return "development";
        if (category.starts_with("Game") || category == "Emulator")
            return "games";
        if (category == "Chat" || category == "InstantMessaging" || category == "IRCClient" ||
            category == "VideoConference" || category == "Telephony")
            return "chat";
        if (category == "Network" || category == "WebBrowser" || category == "Email" || category == "FileTransfer" ||
            category == "P2P" || category == "RemoteAccess")
            return "network";
        if (category == "Office" || category == "Spreadsheet" || category == "WordProcessor" ||
            category == "Presentation" || category == "Calendar" || category == "ContactManagement" ||
            category == "Finance" || category == "ProjectManagement")
            return "office";
        if (category == "Education" || category == "Science" || category == "Math" || category == "Dictionary" ||
            category == "Literature" || category == "Languages")
            return "reading";
        if (category == "Utility" || category == "Settings" || category == "System" || category == "Security" ||
            category == "PackageManager" || category == "Compression" || category == "FileTools" ||
            category == "FileManager" || category == "TerminalEmulator" || category == "TextEditor")
            return "tools";
        if (category == "AudioVideo")
            return "video";
    }
    return "others";
}

std::string dateFromTimestamp(const std::string& timestamp)
{
    try {
        const long long seconds = std::stoll(timestamp);
        const std::time_t time = std::time_t(seconds);
        std::tm utc{};
        gmtime_r(&time, &utc);
        char text[16];
        std::strftime(text, sizeof(text), "%Y-%m-%d", &utc);
        return text;
    } catch (...) {
        return {};
    }
}

} // namespace

bool available() { return executableInPath("flatpak"); }

std::string remoteName() { return std::string(kRemote); }

std::vector<std::string> installArguments(const App& app)
{
    return {"install", "-y", "--noninteractive", remoteName(), app.package};
}

std::vector<std::string> updateArguments(const std::string& id)
{
    return {"update", "-y", "--noninteractive", id};
}

std::vector<std::string> uninstallArguments(const std::string& id)
{
    return {"uninstall", "-y", "--noninteractive", id};
}

std::vector<Update> parseUpdates(std::string_view output)
{
    std::vector<Update> updates;
    size_t at = 0;
    while (at < output.size()) {
        const size_t end = output.find('\n', at);
        std::string line(output.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at));
        at = end == std::string_view::npos ? output.size() : end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        const size_t tab = line.find('\t');
        Update update;
        update.id = line.substr(0, tab);
        if (update.id.empty()) continue;
        if (tab != std::string::npos) update.version = line.substr(tab + 1);
        updates.push_back(std::move(update));
    }
    return updates;
}

std::map<std::string, std::string> parseSizes(std::string_view output)
{
    std::map<std::string, std::string> sizes;
    size_t at = 0;
    while (at < output.size()) {
        const size_t end = output.find('\n', at);
        std::string line(output.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at));
        at = end == std::string_view::npos ? output.size() : end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t tab = line.find('\t');
        if (tab == std::string::npos) continue;
        std::string size = line.substr(tab + 1);
        // flatpak separates the number from the unit with a no-break space.
        std::string cleaned;
        for (size_t i = 0; i < size.size(); ++i) {
            const unsigned char c = static_cast<unsigned char>(size[i]);
            if (c == 0xC2 && i + 1 < size.size() && static_cast<unsigned char>(size[i + 1]) == 0xA0) {
                cleaned += ' ';
                ++i;
            } else {
                cleaned += char(c);
            }
        }
        if (cleaned.empty() || cleaned == "0 bytes") continue;
        sizes[line.substr(0, tab)] = cleaned;
    }
    return sizes;
}

std::vector<Installed> parseInstalled(std::string_view output)
{
    std::vector<Installed> apps;
    size_t at = 0;
    while (at < output.size()) {
        const size_t end = output.find('\n', at);
        const std::string_view line =
            output.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at);
        at = end == std::string_view::npos ? output.size() : end + 1;
        std::vector<std::string> fields;
        size_t begin = 0;
        while (true) {
            const size_t tab = line.find('\t', begin);
            std::string field(line.substr(begin, tab == std::string_view::npos ? std::string_view::npos : tab - begin));
            if (!field.empty() && field.back() == '\r') field.pop_back();
            fields.push_back(std::move(field));
            if (tab == std::string_view::npos) break;
            begin = tab + 1;
        }
        if (fields.empty() || fields[0].empty()) continue;
        Installed app;
        app.id = fields[0];
        app.name = fields.size() > 1 && !fields[1].empty() ? fields[1] : fields[0];
        if (fields.size() > 2) app.version = fields[2];
        apps.push_back(std::move(app));
    }
    return apps;
}

std::vector<App> parseAppStream(std::string_view xml, const std::filesystem::path& iconDirectory)
{
    std::vector<App> apps;
    size_t at = 0;
    while ((at = xml.find("<component", at)) != std::string_view::npos) {
        // The document's own <components> root is not a component.
        if (!startsTag(xml, at, "component")) {
            ++at;
            continue;
        }
        const size_t openEnd = xml.find('>', at);
        if (openEnd == std::string_view::npos) break;
        const std::string_view openTag = xml.substr(at, openEnd - at);
        const size_t close = xml.find("</component>", openEnd);
        if (close == std::string_view::npos) break;
        const std::string_view block = xml.substr(openEnd + 1, close - openEnd - 1);
        at = close + 12;
        // Addons, fonts and runtimes are not applications.
        if (openTag.find("type=\"desktop-application\"") == std::string_view::npos) continue;

        App app;
        app.source = Source::Flatpak;
        app.package = elementText(block, "id");
        if (app.package.empty()) continue;
        app.name = elementText(block, "name");
        if (app.name.empty()) app.name = app.package;
        app.description = elementText(block, "summary");
        app.author = elementText(block, "developer_name");
        if (app.author.empty()) {
            // Newer metadata puts the developer in its own element.
            const size_t developer = block.find("<developer");
            if (developer != std::string_view::npos) {
                const size_t close = block.find("</developer>", developer);
                if (close != std::string_view::npos)
                    app.author = elementText(block.substr(developer, close - developer), "name");
            }
        }
        // The homepage is the only link the application page shows.
        size_t urlAt = 0;
        while (app.website.empty() && (urlAt = block.find("<url", urlAt)) != std::string_view::npos) {
            const size_t urlEnd = block.find('>', urlAt);
            if (urlEnd == std::string_view::npos) break;
            const std::string_view tag = block.substr(urlAt, urlEnd - urlAt);
            const size_t textEnd = block.find("</url>", urlEnd);
            if (textEnd == std::string_view::npos) break;
            if (tag.find("type=\"homepage\"") != std::string_view::npos)
                app.website = std::string(block.substr(urlEnd + 1, textEnd - urlEnd - 1));
            urlAt = textEnd;
        }
        app.details = plainText(elementText(block, "description"));
        app.license = elementText(block, "project_license");
        app.category = categoryKey(childTexts(block, "category"));

        // A cached icon is already on disk; the remote one is a download.
        size_t iconAt = 0;
        while ((iconAt = block.find("<icon", iconAt)) != std::string_view::npos) {
            const size_t iconEnd = block.find('>', iconAt);
            if (iconEnd == std::string_view::npos) break;
            const std::string_view tag = block.substr(iconAt, iconEnd - iconAt);
            const size_t textEnd = block.find("</icon>", iconEnd);
            if (textEnd == std::string_view::npos) break;
            const std::string value(block.substr(iconEnd + 1, textEnd - iconEnd - 1));
            iconAt = textEnd;
            if (tag.find("type=\"cached\"") != std::string_view::npos) {
                const auto file = iconDirectory / value;
                std::error_code error;
                if (std::filesystem::is_regular_file(file, error)) {
                    app.iconUrl = file.string();
                    break;
                }
            } else if (tag.find("type=\"remote\"") != std::string_view::npos && app.iconUrl.empty()) {
                app.iconUrl = value;
            }
        }

        // The first release is the current one.
        if (const size_t release = block.find("<release "); release != std::string_view::npos) {
            const size_t releaseEnd = block.find('>', release);
            if (releaseEnd != std::string_view::npos) {
                const std::string_view tag = block.substr(release, releaseEnd - release);
                app.version = attribute(tag, "version");
                app.updated = dateFromTimestamp(attribute(tag, "timestamp"));
            }
        }

        size_t shotAt = 0;
        while (app.screenshots.size() < 4 &&
               (shotAt = block.find("<screenshot", shotAt)) != std::string_view::npos) {
            const size_t shotEnd = block.find("</screenshot>", shotAt);
            if (shotEnd == std::string_view::npos) break;
            const std::string_view shot = block.substr(shotAt, shotEnd - shotAt);
            shotAt = shotEnd + 13;
            size_t imageAt = 0;
            while ((imageAt = shot.find("<image", imageAt)) != std::string_view::npos) {
                const size_t imageEnd = shot.find('>', imageAt);
                if (imageEnd == std::string_view::npos) break;
                const std::string_view tag = shot.substr(imageAt, imageEnd - imageAt);
                const size_t textEnd = shot.find("</image>", imageEnd);
                if (textEnd == std::string_view::npos) break;
                const std::string url(shot.substr(imageEnd + 1, textEnd - imageEnd - 1));
                imageAt = textEnd;
                if (tag.find("type=\"source\"") == std::string_view::npos) continue;
                if (!url.starts_with("https://") && !url.starts_with("http://")) continue;
                app.screenshots.push_back(url);
                break;
            }
        }
        apps.push_back(std::move(app));
    }
    return apps;
}

std::vector<App> catalog()
{
    if (!available()) return {};
    const std::filesystem::path file = findAppStream();
    if (file.empty()) return {};
    const std::string xml = readFile(file);
    if (xml.empty()) return {};
    const auto icons = file.parent_path() / "icons" / "128x128";
    return parseAppStream(xml, icons);
}

} // namespace AppStore::Flatpak

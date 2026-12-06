# Lingmo App Store

The native Lingmo application store, built with Lingmo SDK. It shows two
catalogs side by side: Spark Store's architecture-specific `applist.json` and
per-application `app.json` endpoints, and the Flatpak applications of the
configured remote (Flathub by default), read from the AppStream metadata
flatpak keeps on disk. Spark packages are downloaded to the user's cache and
handed to `ssinstall`, which performs the repository hash check before
installation; Flatpak applications are installed and removed by `flatpak`
itself, which asks for authorization through polkit.

## Window

The window is a sidebar beside the content, with a glass sidebar and an opaque
content area. The sidebar holds the application's name, the search field and
the destinations (`SidebarList` from the SDK: Discover, Create, Work, Games,
Develop, Categories, Updates, Installed). The content area shows the current
page's title and actions; the title bar keeps only the window controls and the
local menu fallback.

| Page | Content |
| --- | --- |
| Discover | A featured application, two recommendations and a responsive editors' pick list |
| Create, Work, Games, Develop | The applications of the section's categories, twelve to a page with Previous/Next turners and the range (for example 1–12 / 30) under the total count |
| Categories | A responsive category grid and a picks list |
| Search results | Responsive cards with a preview picture, one column in a narrow window |
| Application | Icon and name, an Install/Update/Open primary action, Uninstall once installed, facts strip with the source, about section, screenshots that open in a lightbox |
| Updates | The applications with a newer version, a single update action, update all, and an up-to-date empty state |
| Installed | The installed applications with a page search, Open, Update and a confirmed Uninstall |

`src/appwindow.cpp` owns the window, the routing history, the catalog requests
and the global menu; `src/storepages.cpp` the pages; `src/storeviews.cpp` the
cells and cards they are built from; `src/catalog.cpp` the Spark Store URLs and
parsing; `src/flatpak.cpp` the AppStream reader, the installed list and the
flatpak command lines.

Typing filters the catalog that is already loaded and Enter searches the remote
catalog through `search-info`. The local matches stay visible while the remote
request runs, the remote results are merged in, and a failed request keeps the
local results with a Retry action. Catalogs are cached per section for the
session.

## Updates

The Updates page compares what the apt indexes carry with what is installed
(`Apt::packages()`, `compareVersions`) and asks Flatpak for its pending updates
with `flatpak remote-ls --updates --app --columns=application,version`. An apt
update runs `pkexec apt-get install -y --only-upgrade <package>`; a Flatpak
update runs `flatpak update -y --noninteractive <id>`. Update all runs the
single updates in order and stops at the first failure. The apt indexes are the
ones already on disk, so a candidate can be stale until the next `apt-get
update`; Flatpak depends on its local remote summary.

Only one install, update or uninstall runs at a time; a second request is
refused with a toast. A batch defers the installed and updates reload until it
ends. Downloads and Flatpak operations offer pause/cancel controls; a
pkexec/apt operation shows its busy state without claiming that its child
process tree can be safely paused or cancelled.

The installed set is read when the window opens and on Refresh, so catalog rows
and the application page offer Install, Update or Open as appropriate. Catalog
action buttons execute that action directly; clicking the rest of a row opens
its details. After a package operation the desktop registry is scanned again,
so a newly installed application reliably gains its Open action.
A package whose desktop file name differs from its package name
(`google-chrome-stable` ships `google-chrome.desktop`) is matched through the
program its desktop entry runs.

## Sources

A section holds every catalog, alternating entries so a page shows more than
the first source's share. An application page carries the origin badges of the
repositories that publish it:

| Badge | Repository | Icon |
| --- | --- | --- |
| Official | the Spark Store catalog and r2packages.lingmo.org — the same repository | the check mark in `data/verify.svg` |
| Debian | the Debian archive | `data/deb.svg` |
| Flatpak | the Flatpak remote (Flathub) | `data/flatpak.svg` |

The Debian and Flatpak badges are sub-badges of the official repository and
never stand alone. An application no repository knows is marked Unknown source,
and one this system cannot install — only another architecture, or a release
newer than the one it runs — Incompatible. The apt indexes of r2packages and
Debian are read for that (`src/apt.cpp`), and the archives' applications join
the store: the LingmoOS repository's own applications with the system's icon,
Debian's from its AppStream metadata (`src/appstream.cpp`), whose pictures are
unpacked from the icons archive apt already downloaded. Flatpak icons are the
pictures the AppStream metadata already cached, and their download sizes come
from `flatpak remote-ls` in the background. Without `flatpak` installed the
Flatpak
catalog is simply absent; the Spark catalog is unaffected.

## Build

Build and install `lingmo-sdk`, then configure this project with its package
directory in `CMAKE_PREFIX_PATH`:

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/lingmo-sdk/build
cmake --build build
ctest --test-dir build --output-on-failure
```

`appstore-catalog` tests the URL and JSON handling, `appstore-flatpak` the
AppStream reader, the category mapping and the flatpak command lines,
`appstore-apt` the Packages index and Debian's AppStream reader,
`appstore-ui-layout` the window's layout, sidebar switching, the application
page, the Updates and Installed pages and their search and actions; all run
headless.
The layout test calls `AppWindow::setOffline(true)` and feeds the window with
`useCatalog()`, so it never reaches the network.

The runtime needs `curl` and the Spark Store `ssinstall` helper for Spark
packages, and `flatpak` with a configured remote for Flatpak applications.

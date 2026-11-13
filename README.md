# Lingmo App Store

The native Lingmo application store, built with Lingmo SDK. The catalog uses
Spark Store's architecture-specific `applist.json` and per-application
`app.json` endpoints. Packages are downloaded to the user's cache and handed
to `ssinstall`, which performs the repository hash check before installation.

## Build

Build and install `lingmo-sdk`, then configure this project with its package
directory in `CMAKE_PREFIX_PATH`:

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/lingmo-sdk/build
cmake --build build
ctest --test-dir build --output-on-failure
```

The runtime needs `curl` and the Spark Store `ssinstall` helper for installation.

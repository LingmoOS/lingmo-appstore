// SPDX-FileCopyrightText: 2026 LingmoOS Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "appwindow.h"

#include "base/i18n.h"
#include "ui/application.h"

#include <cstdio>
#include <cstring>

#ifndef LINGMO_APPSTORE_VERSION
#define LINGMO_APPSTORE_VERSION "unknown"
#endif

int main(int argc, char** argv)
{
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--version") == 0 || std::strcmp(argv[i], "-v") == 0) {
            std::puts("lingmo-appstore " LINGMO_APPSTORE_VERSION);
            return 0;
        }
        if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            std::printf("Usage: %s [--version] [--help]\n", argv[0]);
            return 0;
        }
        std::fprintf(stderr, "Unknown argument: %s\n", argv[i]);
        return 2;
    }

    Lingmo::ui::Application application(argc, argv);
    application.setApplicationId("lingmo-appstore");
    Lingmo::I18n::setDomain("lingmo-appstore");
    AppStore::AppWindow window(application);
    window.show();
    return application.run();
}

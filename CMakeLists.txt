# SPDX-FileCopyrightText: 2026 LingmoOS Contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.16)
project(lingmo-appstore VERSION 1.0.11 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(GNUInstallDirs)
include(CTest)
find_package(LingmoSDK REQUIRED)

add_executable(lingmo-appstore
    src/main.cpp
    src/catalog.cpp
    src/catalogclient.cpp
    src/globalmenu.cpp
    src/appwindow.cpp
)
target_include_directories(lingmo-appstore PRIVATE src)
target_link_libraries(lingmo-appstore PRIVATE Lingmo::SDK)
target_compile_options(lingmo-appstore PRIVATE -Wall -Wextra -Wpedantic)

install(TARGETS lingmo-appstore RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
lingmo_add_translations(lingmo-appstore SOURCES src DESKTOP_FILES lingmo-appstore.desktop)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/lingmo-appstore.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)

if(BUILD_TESTING)
    add_executable(appstore-catalog-tests tests/catalog_test.cpp src/catalog.cpp)
    target_include_directories(appstore-catalog-tests PRIVATE src)
    target_link_libraries(appstore-catalog-tests PRIVATE Lingmo::SDKBase)
    add_test(NAME appstore-catalog COMMAND appstore-catalog-tests)

    add_executable(appstore-ui-layout-tests
        tests/ui_layout_test.cpp
        src/appwindow.cpp
        src/catalog.cpp
        src/catalogclient.cpp
        src/globalmenu.cpp
    )
    target_include_directories(appstore-ui-layout-tests PRIVATE src)
    target_link_libraries(appstore-ui-layout-tests PRIVATE Lingmo::SDK)
    add_test(NAME appstore-ui-layout COMMAND appstore-ui-layout-tests)
endif()

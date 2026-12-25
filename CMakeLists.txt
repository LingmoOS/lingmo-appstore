# SPDX-FileCopyrightText: 2026 LingmoOS Contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.16)
project(lingmo-appstore VERSION 1.8.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(GNUInstallDirs)
include(CTest)
find_package(LingmoSDK REQUIRED)
find_package(ZLIB REQUIRED)

# The badges' artwork, installed beside the application and read from there.
set(APPSTORE_DATA_DIR ${CMAKE_INSTALL_FULL_DATADIR}/lingmo-appstore CACHE PATH "The store's installed data")

# The catalog URL, overridable at build time and at run time.
set(LINGMO_APPSTORE_CATALOG_URL "" CACHE STRING "The store's catalog URL")
set(LINGMO_APPSTORE_STORE_HELPER "" CACHE STRING "The uninstaller for store-installed packages")

# The window, its pages and the catalog, shared by the application and the
# interface tests.
add_library(appstore-ui STATIC
    src/appwindow.cpp
    src/appstream.cpp
    src/apt.cpp
    src/catalog.cpp
    src/catalogclient.cpp
    src/flatpak.cpp
    src/globalmenu.cpp
    src/storepages.cpp
    src/storeviews.cpp
    src/systemtray.cpp
)
target_include_directories(appstore-ui PUBLIC src)
target_link_libraries(appstore-ui PUBLIC Lingmo::SDK)
target_link_libraries(appstore-ui PRIVATE ZLIB::ZLIB)
target_compile_definitions(appstore-ui PRIVATE APPSTORE_DATA_DIR="${APPSTORE_DATA_DIR}")
if(LINGMO_APPSTORE_CATALOG_URL)
    target_compile_definitions(appstore-ui PRIVATE LINGMO_APPSTORE_CATALOG_URL="${LINGMO_APPSTORE_CATALOG_URL}")
endif()
if(LINGMO_APPSTORE_STORE_HELPER)
    target_compile_definitions(appstore-ui PRIVATE LINGMO_APPSTORE_STORE_HELPER="${LINGMO_APPSTORE_STORE_HELPER}")
endif()
target_compile_options(appstore-ui PRIVATE -Wall -Wextra -Wpedantic)

add_executable(lingmo-appstore src/main.cpp)
target_link_libraries(lingmo-appstore PRIVATE appstore-ui)
target_compile_definitions(lingmo-appstore PRIVATE LINGMO_APPSTORE_VERSION="${PROJECT_VERSION}")
target_compile_options(lingmo-appstore PRIVATE -Wall -Wextra -Wpedantic)

install(TARGETS lingmo-appstore RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY data/ DESTINATION ${APPSTORE_DATA_DIR})
lingmo_add_translations(lingmo-appstore SOURCES src DESKTOP_FILES lingmo-appstore.desktop)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/lingmo-appstore.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)

if(BUILD_TESTING)
    add_executable(appstore-catalog-tests tests/catalog_test.cpp src/catalog.cpp src/catalogclient.cpp)
    target_include_directories(appstore-catalog-tests PRIVATE src)
    target_link_libraries(appstore-catalog-tests PRIVATE Lingmo::SDKBase)
    add_test(NAME appstore-catalog COMMAND appstore-catalog-tests)

    add_executable(appstore-flatpak-tests tests/flatpak_test.cpp src/catalog.cpp src/flatpak.cpp)
    target_include_directories(appstore-flatpak-tests PRIVATE src)
    target_link_libraries(appstore-flatpak-tests PRIVATE Lingmo::SDKBase ZLIB::ZLIB)
    add_test(NAME appstore-flatpak COMMAND appstore-flatpak-tests)

    add_executable(appstore-apt-tests tests/apt_test.cpp src/apt.cpp src/appstream.cpp src/catalog.cpp)
    target_include_directories(appstore-apt-tests PRIVATE src)
    target_link_libraries(appstore-apt-tests PRIVATE Lingmo::SDKBase ZLIB::ZLIB)
    add_test(NAME appstore-apt COMMAND appstore-apt-tests)

    add_executable(appstore-ui-layout-tests tests/ui_layout_test.cpp)
    target_link_libraries(appstore-ui-layout-tests PRIVATE appstore-ui)
    add_test(NAME appstore-ui-layout COMMAND appstore-ui-layout-tests)
endif()

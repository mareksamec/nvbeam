cmake_minimum_required(VERSION 3.20)
project(nvbeam VERSION 0.3.6 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)  # compile .qrc resources (app icons)

option(NVBEAM_TERMINAL "Build with embedded terminal" ON)
option(NVBEAM_SYSTEM_QTERMWIDGET
       "Link the system qtermwidget6 instead of building nvbeam's fork (no terminal images)" OFF)
option(NVBEAM_SYNTAX "Color code in review diffs (requires KF6SyntaxHighlighting)" ON)

include(FetchContent)
FetchContent_Declare(
    toml11
    GIT_REPOSITORY https://github.com/ToruNiina/toml11.git
    GIT_TAG        v4.2.0
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(toml11)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Widgets Concurrent)

# Code coloring inside the change review panel's diffs. Optional: without it
# the panel still colors added/removed/hunk lines itself.
if(NVBEAM_SYNTAX)
    find_package(KF6SyntaxHighlighting QUIET)
    if(NOT KF6SyntaxHighlighting_FOUND)
        # A warning rather than a status line: this option is ON by default, so
        # reaching here means a build (usually a package recipe) is dropping a
        # feature it asked for, and a status line is too quiet to notice.
        message(WARNING "KF6SyntaxHighlighting not found - diffs lose code coloring. "
                        "Install it (Arch: syntax-highlighting, Debian: "
                        "libkf6syntaxhighlighting-dev, Fedora: "
                        "kf6-syntax-highlighting-devel) or pass -DNVBEAM_SYNTAX=OFF "
                        "to silence this.")
        set(NVBEAM_SYNTAX OFF)
    endif()
endif()

# The terminal widget. By default nvbeam builds its fork of qtermwidget, which
# adds terminal image protocols; packagers who prefer the distribution's
# library can link that instead and lose the images.
if(NVBEAM_TERMINAL AND NVBEAM_SYSTEM_QTERMWIDGET)
    find_package(qtermwidget6 QUIET)
    if(NOT qtermwidget6_FOUND)
        # A warning, like the syntax library above: without qtermwidget the
        # terminal panel opens empty, which is easy to ship by accident.
        message(WARNING "qtermwidget6 not found - terminal panel disabled. "
                        "Install it (Arch: qtermwidget, Debian: qtermwidget6-dev, "
                        "Fedora: qtermwidget-devel), drop -DNVBEAM_SYSTEM_QTERMWIDGET=ON "
                        "to build the bundled fork, or pass -DNVBEAM_TERMINAL=OFF "
                        "to silence this.")
        set(NVBEAM_TERMINAL OFF)
    endif()
elseif(NVBEAM_TERMINAL)
    include(cmake/BundledQTermWidget.cmake)
endif()

# The parts that are plain data handling rather than UI: config and project
# files, git plumbing output, color schemes, persisted session state. They have
# no window and no Neovim connection, which is what makes them unit-testable,
# so they live in a library the test binaries can link against as well.
add_library(nvbeam_core STATIC
    src/config.cpp
    src/configreload.cpp
    src/session.cpp
    src/pinnedprojects.cpp
    src/gitstatus.cpp
    src/colorscheme.cpp
    src/documentlines.cpp
    src/diffbody.cpp
    src/reviewdiff.cpp
    src/pathinput.cpp
    src/pathindex.cpp
    src/theme.cpp
    src/logging.cpp
)

target_include_directories(nvbeam_core PUBLIC
    src
)

# Gui, not Widgets: these carry QFont/QColor but draw nothing.
target_link_libraries(nvbeam_core PUBLIC
    Qt6::Core
    Qt6::Gui
    toml11::toml11
)

add_executable(nvbeam
    src/main.cpp
    src/mainwindow.cpp
    src/nvimprocess.cpp
    src/gridwidget.cpp
    src/switcher.cpp
    src/branchswitcher.cpp
    src/uiwidgets.cpp
    src/changereview.cpp
    src/terminalpanel.cpp
    src/minimap.cpp
    src/imagerenderer.cpp
)

# Concurrent: the review panel parses large diffs and counts untracked files
# on a worker thread, so a big change set does not stall the UI.
# Network: QLocalSocket, to follow nvim to the new server after :restart.
target_link_libraries(nvbeam PRIVATE
    nvbeam_core
    Qt6::Network
    Qt6::Widgets
    Qt6::Concurrent
)

# --version reads the same version the packages carry, so a binary can be told
# apart from the release it came from.
target_compile_definitions(nvbeam PRIVATE NVBEAM_VERSION="${PROJECT_VERSION}")

if(NVBEAM_TERMINAL)
    target_compile_definitions(nvbeam PRIVATE NVBEAM_HAS_TERMINAL)
    target_link_libraries(nvbeam PRIVATE qtermwidget6)
endif()

if(NVBEAM_SYNTAX)
    target_compile_definitions(nvbeam PRIVATE NVBEAM_HAS_SYNTAX)
    target_link_libraries(nvbeam PRIVATE KF6::SyntaxHighlighting)
endif()

# --- Tests ---
# Off by default so a plain build (and every package recipe) does not need
# Qt6::Test. CI turns it on: cmake -DNVBEAM_TESTS=ON && ctest.
option(NVBEAM_TESTS "Build the unit tests (requires Qt6::Test)" OFF)
if(NVBEAM_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# --- Application icon ---
# PNG renderings of resources/icons/nvbeam.svg, committed to the repo so the
# build needs no SVG rasterizer; regenerate them with
# resources/icons/generate-pngs.sh after editing the SVG. They are embedded into
# the executable as a Qt resource for the window icon (no runtime Qt6::Svg
# dependency) and installed into the Linux hicolor icon theme below.
set(NVBEAM_ICON_DIR "${CMAKE_SOURCE_DIR}/resources/icons/png")
file(GLOB _icon_pngs "${NVBEAM_ICON_DIR}/nvbeam_*.png")
set(NVBEAM_ICON_SIZES "")
foreach(png IN LISTS _icon_pngs)
    string(REGEX REPLACE "^.*/nvbeam_([0-9]+)\\.png$" "\\1" size "${png}")
    list(APPEND NVBEAM_ICON_SIZES ${size})
    # Stable resource path main.cpp loads: :/icons/nvbeam_<size>.png
    set_source_files_properties("${png}" PROPERTIES
        QT_RESOURCE_ALIAS "icons/nvbeam_${size}.png")
endforeach()
qt6_add_resources(nvbeam "nvbeam_app_icons" PREFIX "/" FILES ${_icon_pngs})
# Let the source know which icon sizes were embedded so it can build the QIcon
# from the matching resource paths.
string(REPLACE ";" "," _icon_sizes_csv "${NVBEAM_ICON_SIZES}")
target_compile_definitions(nvbeam PRIVATE NVBEAM_ICON_SIZES=${_icon_sizes_csv})

# --- Install & packaging ---
install(TARGETS nvbeam RUNTIME DESTINATION bin)

# Runtime Lua scripts (minimap, bufferline, statusline feed data via
# nvim_exec_lua). These are required at runtime, not just build-time — without
# them the minimap/bufferline/statusline silently no-op. loadLua() in
# mainwindow.cpp resolves them relative to the executable, so for an installed
# /usr/bin/nvbeam this maps to /usr/share/nvbeam/lua.
install(DIRECTORY lua/ DESTINATION share/nvbeam/lua FILES_MATCHING PATTERN "*.lua")

# Terminal color schemes shipped with nvbeam (Neoblue, the default, plus
# OneDark and Dracula).
# TerminalPanel registers this directory with QTermWidget at startup; without
# it the terminal falls back to QTermWidget's built-in default scheme.
install(DIRECTORY resources/color-schemes/ DESTINATION share/nvbeam/color-schemes
        FILES_MATCHING PATTERN "*.colorscheme")

# Linux desktop integration: launcher entry + themed icons. The .desktop file's
# "Icon=nvbeam" resolves to the PNGs installed under hicolor/<size>x<size>/apps.
if(UNIX AND NOT APPLE)
    install(FILES packaging/nvbeam.desktop
            DESTINATION share/applications)

    # Install each PNG into its matching hicolor size directory.
    foreach(size IN LISTS NVBEAM_ICON_SIZES)
        install(FILES "${NVBEAM_ICON_DIR}/nvbeam_${size}.png"
                DESTINATION "share/icons/hicolor/${size}x${size}/apps"
                RENAME nvbeam.png)
    endforeach()

    # Also ship the SVG master into the scalable theme dir for environments
    # that prefer vector icons (rendered by the desktop, not by our app).
    install(FILES resources/icons/nvbeam.svg
            DESTINATION share/icons/hicolor/scalable/apps)
endif()

# Platform icon embedding for later (roadmap: Windows, macOS):
# if(WIN32)
#     target_sources(nvbeam PRIVATE packaging/nvbeam.rc)  # references .ico
# elseif(APPLE)
#     set(MACOSX_BUNDLE_ICON_FILE nvbeam.icns)
#     set_source_files_properties(resources/icons/nvbeam.icns PROPERTIES
#         MACOSX_PACKAGE_LOCATION Resources)
# endif()

set(CPACK_PACKAGE_NAME "nvbeam")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Fast native Neovim GUI client built with Qt6")
set(CPACK_PACKAGE_CONTACT "marek@samec.me")
set(CPACK_PACKAGE_LICENSE "MIT")

# The syntax library and qtermwidget are only runtime dependencies when the
# build actually linked them: a package built without one of them (Ubuntu
# before 25.04 has no KF6 build of the syntax library) must not require a
# package that does not exist.
if(NVBEAM_SYNTAX)
    set(_nvbeam_deb_syntax "libkf6syntaxhighlighting6, ")
    set(_nvbeam_rpm_syntax "kf6-syntax-highlighting, ")
endif()
if(NVBEAM_TERMINAL AND NVBEAM_SYSTEM_QTERMWIDGET)
    set(_nvbeam_deb_terminal "libqtermwidget6-2, ")
    set(_nvbeam_rpm_terminal "qtermwidget, ")
elseif(NVBEAM_TERMINAL AND UTF8PROC_FOUND)
    # The bundled qtermwidget is static; only its libutf8proc is shared. The
    # rpm picks that up automatically from the binary's linked libraries.
    set(_nvbeam_deb_terminal "libutf8proc3, ")
endif()

# DEB
set(CPACK_DEBIAN_PACKAGE_DEPENDS
    "libqt6core6, libqt6gui6, libqt6network6, libqt6widgets6, libqt6concurrent6, ${_nvbeam_deb_syntax}${_nvbeam_deb_terminal}neovim (>= 0.10)")
set(CPACK_DEBIAN_PACKAGE_SECTION "editors")

# RPM
set(CPACK_RPM_PACKAGE_REQUIRES "qt6-qtbase >= 6.0, ${_nvbeam_rpm_syntax}${_nvbeam_rpm_terminal}neovim >= 0.10")
set(CPACK_RPM_PACKAGE_LICENSE "MIT")

include(CPack)

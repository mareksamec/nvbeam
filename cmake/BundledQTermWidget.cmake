# Builds nvbeam's fork of qtermwidget (https://github.com/mareksamec/qtermwidget)
# as a static library named qtermwidget6, the same target name the system
# package exports, so the rest of the build links it the same way.
#
# The fork's own CMakeLists.txt is not used: it needs lxqt2-build-tools and Qt
# Linguist, installs headers, translations and a shared library, and bakes
# /usr/share/qtermwidget6 paths in, where a system qtermwidget installs the same
# files. nvbeam only needs the widget, so it compiles the sources directly and
# embeds the keyboard layouts and color schemes as Qt resources: no runtime
# files, nothing to collide with a system package, and a build-tree binary
# works without installing.

# Fork commit to build: upstream tag 2.5.0 plus Sixel images (branch "sixel").
# Bump together with the features nvbeam starts using.
# Not a cache variable: an existing build directory would keep the old commit
# after a bump. To build a local checkout of the fork instead, pass
# -DFETCHCONTENT_SOURCE_DIR_QTERMWIDGET=<path>.
set(NVBEAM_QTERMWIDGET_GIT_TAG "90173d967257b3468e44cf452ce67bf705225e65")

# SOURCE_SUBDIR points at a directory without a CMakeLists.txt, so
# FetchContent_MakeAvailable only downloads the sources and does not run the
# fork's own build.
FetchContent_Declare(
    qtermwidget
    GIT_REPOSITORY https://github.com/mareksamec/qtermwidget.git
    GIT_TAG        ${NVBEAM_QTERMWIDGET_GIT_TAG}
    SOURCE_SUBDIR  nvbeam-no-cmake
)
FetchContent_MakeAvailable(qtermwidget)

set(_qtw_src "${qtermwidget_SOURCE_DIR}")
set(_qtw_lib "${_qtw_src}/lib")
set(_qtw_gen "${qtermwidget_BINARY_DIR}/nvbeam-generated")

# Every .cpp in lib/ is part of the library (the fork's CMakeLists.txt lists
# exactly these); new files a later fork commit adds are picked up.
file(GLOB _qtw_sources CONFIGURE_DEPENDS "${_qtw_lib}/*.cpp")

add_library(qtermwidget6 STATIC ${_qtw_sources} "${_qtw_lib}/SearchBar.ui")
set_target_properties(qtermwidget6 PROPERTIES
    AUTOMOC ON
    AUTOUIC ON
    POSITION_INDEPENDENT_CODE ON
)
target_link_libraries(qtermwidget6 PUBLIC Qt6::Widgets)

# Generated headers the sources include: the export macros (empty for a
# static build) and the version header.
include(GenerateExportHeader)
generate_export_header(qtermwidget6
    BASE_NAME QTERMWIDGET
    EXPORT_FILE_NAME "${_qtw_gen}/qtermwidget_export.h"
)
target_compile_definitions(qtermwidget6 PUBLIC QTERMWIDGET_STATIC_DEFINE)

file(STRINGS "${_qtw_src}/CMakeLists.txt" _qtw_version_lines
     REGEX "set\\(QTERMWIDGET_VERSION_(MAJOR|MINOR|PATCH) ")
foreach(_line IN LISTS _qtw_version_lines)
    if(_line MATCHES "set\\((QTERMWIDGET_VERSION_[A-Z]+) \"([0-9]+)\"\\)")
        set(${CMAKE_MATCH_1} ${CMAKE_MATCH_2})
    endif()
endforeach()
set(QTERMWIDGET_VERSION
    "${QTERMWIDGET_VERSION_MAJOR}.${QTERMWIDGET_VERSION_MINOR}.${QTERMWIDGET_VERSION_PATCH}")
configure_file("${_qtw_lib}/qtermwidget_version.h.in"
               "${_qtw_gen}/qtermwidget_version.h" @ONLY)

target_include_directories(qtermwidget6 PUBLIC "${_qtw_lib}" "${_qtw_gen}")

# Data directories point into the embedded resources below. Translations are
# not bundled, so that directory does not exist and qtermwidget's few strings
# (search bar) stay English.
target_compile_definitions(qtermwidget6 PRIVATE
    "KB_LAYOUT_DIR=\":/qtermwidget/kb-layouts\""
    "COLORSCHEMES_DIR=\":/qtermwidget/color-schemes\""
    "TRANSLATIONS_DIR=\":/qtermwidget/translations\""
    HAVE_POSIX_OPENPT
    HAVE_SYS_TIME_H
)
if(APPLE)
    target_compile_definitions(qtermwidget6 PRIVATE HAVE_UTMPX UTMPX_COMPAT)
endif()
include(CheckFunctionExists)
check_function_exists(updwtmpx HAVE_UPDWTMPX)
if(HAVE_UPDWTMPX)
    target_compile_definitions(qtermwidget6 PRIVATE HAVE_UPDWTMPX)
endif()

# Character widths from libutf8proc when available, as the distribution
# packages build it (upstream's default is off). Without it qtermwidget falls
# back to its own, older width table.
list(APPEND CMAKE_MODULE_PATH "${_qtw_src}/cmake")
find_package(Utf8Proc QUIET)
if(UTF8PROC_FOUND)
    target_compile_definitions(qtermwidget6 PRIVATE HAVE_UTF8PROC)
    target_include_directories(qtermwidget6 PRIVATE ${UTF8PROC_INCLUDE_DIRS})
    target_link_libraries(qtermwidget6 PRIVATE ${UTF8PROC_LIBRARIES})
endif()

# Keyboard layouts (required: without them no key reaches the shell) and the
# fork's color schemes, embedded under :/qtermwidget/.
file(GLOB _qtw_keytabs "${_qtw_lib}/kb-layouts/*.keytab")
file(GLOB _qtw_schemes "${_qtw_lib}/color-schemes/*.colorscheme")
set(_qtw_resource_files)
foreach(_file IN LISTS _qtw_keytabs)
    get_filename_component(_name "${_file}" NAME)
    set_source_files_properties("${_file}" PROPERTIES QT_RESOURCE_ALIAS "kb-layouts/${_name}")
    list(APPEND _qtw_resource_files "${_file}")
endforeach()
foreach(_file IN LISTS _qtw_schemes)
    get_filename_component(_name "${_file}" NAME)
    set_source_files_properties("${_file}" PROPERTIES QT_RESOURCE_ALIAS "color-schemes/${_name}")
    list(APPEND _qtw_resource_files "${_file}")
endforeach()
qt6_add_resources(qtermwidget6 "qtermwidget_data"
    PREFIX "/qtermwidget"
    FILES ${_qtw_resource_files}
)

# Unit tests for nvbeam_core: the non-UI half of the app (config and project
# files, git output parsing, color schemes, session state), plus the RPC client
# against a stand-in for nvim. Nothing here starts a window or a real nvim, so
# the whole suite runs headless.
find_package(Qt6 REQUIRED COMPONENTS Test)

# Each file is one QTest class and one ctest case.
set(NVBEAM_TEST_SOURCES
    tst_config.cpp
    tst_configreload.cpp
    tst_fuzzy.cpp
    tst_gitstatus.cpp
    tst_colorscheme.cpp
    tst_session.cpp
    tst_pinnedprojects.cpp
    tst_terminalkeys.cpp
    tst_documentlines.cpp
    tst_diffbody.cpp
    tst_reviewdiff.cpp
    tst_pathinput.cpp
    tst_pathindex.cpp
    tst_theme.cpp
    tst_nvimprocess.cpp
)
# The bundled qtermwidget fork embeds the files the terminal needs at runtime;
# this checks they are reachable the way the widget looks them up.
# The Sixel tests exercise the fork's own code, which a system qtermwidget
# does not have.
set(NVBEAM_QTERMWIDGET_TESTS tst_bundledterminal tst_sixeldecoder tst_sixelemulation
    tst_sixeldisplay tst_sixelscaled)
if(NVBEAM_TERMINAL AND NOT NVBEAM_SYSTEM_QTERMWIDGET)
    foreach(test IN LISTS NVBEAM_QTERMWIDGET_TESTS)
        list(APPEND NVBEAM_TEST_SOURCES ${test}.cpp)
    endforeach()
endif()

foreach(src IN LISTS NVBEAM_TEST_SOURCES)
    get_filename_component(name "${src}" NAME_WE)
    add_executable(${name} ${src})
    target_link_libraries(${name} PRIVATE nvbeam_core Qt6::Test)
    if(name IN_LIST NVBEAM_QTERMWIDGET_TESTS)
        target_link_libraries(${name} PRIVATE qtermwidget6)
    endif()
    # Lets a test read files shipped in the source tree (color schemes).
    target_compile_definitions(${name} PRIVATE NVBEAM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    add_test(NAME ${name} COMMAND ${name})
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/home-${name}")
    # offscreen: the QGuiApplication a QFont needs must not require a display.
    # The home redirect keeps the tests that exercise QStandardPaths locations
    # (session.ini, projects.toml) out of the real config directory; it pairs
    # with QStandardPaths::setTestModeEnabled() in those tests.
    set_tests_properties(${name} PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${CMAKE_CURRENT_BINARY_DIR}/home-${name}")
endforeach()

# NvimProcess is not part of nvbeam_core, so its test compiles it in.
target_sources(tst_nvimprocess PRIVATE ${CMAKE_SOURCE_DIR}/src/nvimprocess.cpp)
target_link_libraries(tst_nvimprocess PRIVATE Qt6::Network)

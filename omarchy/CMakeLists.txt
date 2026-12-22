# SPDX-FileCopyrightText: 2026 Vladislav Janeček
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.21)
project(malachi-omarchy LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# The version the app reports; a release build passes the tag's.
set(MALACHI_VERSION "dev" CACHE STRING "Version of Malachi Mail")

# The tests and their helpers. A package build (scripts/build-omarchy.sh)
# turns them off: it builds and installs the app only.
option(MALACHI_OMARCHY_TESTS "Build the tests" ON)

# The repository this directory is part of: the catalogs (po/), the test
# data of the backend and the daemon a build leaves in build/.
get_filename_component(MALACHI_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(MALACHI_PO_DIR "${MALACHI_REPO_ROOT}/po")
# The catalogs of the texts only this client has (README.md, "Texts"): kept
# apart from po/, whose template the GTK sources generate.
set(MALACHI_OMARCHY_PO_DIR "${CMAKE_CURRENT_SOURCE_DIR}/po")

find_package(Qt6 REQUIRED COMPONENTS Core Concurrent DBus Gui Network Qml Quick QuickControls2 Test
  QuickTest WebEngineCore WebEngineQuick)

# --- core --------------------------------------------------------------------
# Everything that is not the window: the API, the transport, the daemon's
# supervisor, the ports of the Go UI's pure logic. No QML and no Qt Gui or
# Quick: it links Qt Core and Qt Network only, so its tests need no display.
# Sources are globbed, so a new file in src/core needs no line here. Headers
# are included from the src/ root: #include "core/catalog.h".
file(GLOB malachi_core_sources CONFIGURE_DEPENDS src/core/*.cpp src/core/*.h)
add_library(malachi_core STATIC ${malachi_core_sources})
target_include_directories(malachi_core PUBLIC src)
# Qt Concurrent: an attachment is decoded and written off the main thread.
# Qt D-Bus (which needs Qt Core only): desktop notifications go to
# org.freedesktop.Notifications on the session bus (src/core/notifdbus.h).
target_link_libraries(malachi_core PUBLIC Qt6::Core Qt6::Network Qt6::Concurrent Qt6::DBus)
target_compile_options(malachi_core PUBLIC -Wall -Wextra)

# --- webview -----------------------------------------------------------------
# The locked HTML view of a message (README.md, "The locked HTML view"): the
# browser engine's lockdown, the profile, the request gate, the scheme
# handlers and the QML component LockedMailView. The only part that links
# Qt WebEngine; the core stays free of it. #include "webview/lockedweb.h".
file(GLOB malachi_webview_sources CONFIGURE_DEPENDS src/webview/*.cpp src/webview/*.h)
add_library(malachi_webview STATIC ${malachi_webview_sources} src/webview/webview.qrc)
target_include_directories(malachi_webview PUBLIC src)
# The editor (README.md, "The editor") uses the core's ports of the GTK
# client's editor (src/core/editor*.h); the core still links no web engine.
target_link_libraries(malachi_webview PUBLIC
  malachi_core Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::WebEngineCore Qt6::WebEngineQuick)
target_compile_options(malachi_webview PRIVATE -Wall -Wextra)

# The same sources once more for the tests of the locked view alone, with
# the seams of the canary's control runs (an open gate, bare documents, an
# engine without the lockdown). The application and the tests of its
# window link malachi_webview, which has none of them: tst_binary looks.
add_library(malachi_webview_unlocked STATIC ${malachi_webview_sources} src/webview/webview.qrc)
target_include_directories(malachi_webview_unlocked PUBLIC src)
target_link_libraries(malachi_webview_unlocked PUBLIC
  malachi_core Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::WebEngineCore Qt6::WebEngineQuick)
target_compile_options(malachi_webview_unlocked PRIVATE -Wall -Wextra)
target_compile_definitions(malachi_webview_unlocked PUBLIC MALACHI_WEBVIEW_TESTING)

# --- the Go bridge -----------------------------------------------------------
# The Calendar and the Board are the GTK client's own Go code
# (ui/internal/calendar, calendarctl, calendardata, board), not a port:
# gobridge/ links it into one C archive, libomarchygo.a, with its header
# libomarchygo.h, both written into the build directory. GOWORK=off: the repository's go.work does not
# take this module. netgo and osusergo keep the archive off the C
# library's resolver and user database, so that it needs nothing but
# threads to link.
find_program(MALACHI_GO go REQUIRED)
set(MALACHI_GOBRIDGE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/gobridge")
set(MALACHI_GOBRIDGE_OUT "${CMAKE_BINARY_DIR}/gobridge")
set(MALACHI_GOBRIDGE_LIB "${MALACHI_GOBRIDGE_OUT}/libomarchygo.a")
set(MALACHI_GOBRIDGE_HEADER "${MALACHI_GOBRIDGE_OUT}/libomarchygo.h")
file(MAKE_DIRECTORY "${MALACHI_GOBRIDGE_OUT}")
# Rebuilt when the bridge or what it links of the GTK client changes (the
# tests of those packages are no part of it).
file(GLOB malachi_gobridge_sources CONFIGURE_DEPENDS
  gobridge/*.go gobridge/*.c gobridge/*.h
  ${MALACHI_REPO_ROOT}/ui/internal/calendar/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/calendarctl/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/calendardata/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/tasks/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/tasksctl/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/tasksdata/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/board/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/capabilities/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/client/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/jira/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/signin/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/undo/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/toolbar/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/assistant/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/assistantpanel/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/boardtriage/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/integrations/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/crm/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/mcpsetup/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/boardreply/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/apiassistant/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/chatgpt/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/accountservices/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/certtrust/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/composebody/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/contacts/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/contactsctl/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/conversation/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/recipients/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/signature/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/bulkmail/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/rules/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/rulesctl/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/printing/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/storagectl/*.go
  ${MALACHI_REPO_ROOT}/ui/internal/syncctl/*.go
  ${MALACHI_REPO_ROOT}/backend/pkg/api/*.go)
list(FILTER malachi_gobridge_sources EXCLUDE REGEX "_test\\.go$")
# GOROOT is the go found at configure time's own: a version manager (mise)
# that moves the shell's GOROOT to a newer Go would pair the cached go with
# another Go's compiler ("compile: version … does not match").
add_custom_command(
  OUTPUT "${MALACHI_GOBRIDGE_LIB}" "${MALACHI_GOBRIDGE_HEADER}"
  COMMAND ${CMAKE_COMMAND} -E env --unset=GOROOT GOWORK=off CGO_ENABLED=1
          "${MALACHI_GO}" build -buildmode=c-archive -tags netgo,osusergo
          -o "${MALACHI_GOBRIDGE_LIB}" .
  WORKING_DIRECTORY "${MALACHI_GOBRIDGE_DIR}"
  DEPENDS ${malachi_gobridge_sources} "${MALACHI_GOBRIDGE_DIR}/go.mod" "${MALACHI_GOBRIDGE_DIR}/go.sum"
  COMMENT "Building the Go bridge (libomarchygo.a)"
  VERBATIM)
add_custom_target(malachi_gobridge_build DEPENDS "${MALACHI_GOBRIDGE_LIB}" "${MALACHI_GOBRIDGE_HEADER}")
add_library(malachi_gobridge STATIC IMPORTED GLOBAL)
set_target_properties(malachi_gobridge PROPERTIES
  IMPORTED_LOCATION "${MALACHI_GOBRIDGE_LIB}"
  INTERFACE_INCLUDE_DIRECTORIES "${MALACHI_GOBRIDGE_OUT};${MALACHI_GOBRIDGE_DIR}")
find_package(Threads REQUIRED)
target_link_libraries(malachi_gobridge INTERFACE Threads::Threads ${CMAKE_DL_LIBS})

# --- app ---------------------------------------------------------------------
# Everything of the window but main.cpp, shared by the app and its tests, so
# each source compiles once: #include "app/theme.h".
file(GLOB malachi_app_sources CONFIGURE_DEPENDS src/app/*.cpp src/app/*.h)
list(REMOVE_ITEM malachi_app_sources ${CMAKE_CURRENT_SOURCE_DIR}/src/app/main.cpp)
add_library(malachi_app STATIC ${malachi_app_sources})
target_link_libraries(malachi_app PUBLIC
  malachi_core malachi_webview malachi_gobridge Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2)
# The archive and its header before the first source that includes it
# (src/app/gohost.cpp); every target that links the app links the
# archive with it.
add_dependencies(malachi_app malachi_gobridge_build)
# A run from the build directory has no installed catalogs and reads the
# repository's po/ instead; an installed copy finds its own first.
target_compile_definitions(malachi_app PRIVATE
  MALACHI_OMARCHY_SOURCE_PO_DIR="${MALACHI_PO_DIR}"
  MALACHI_OMARCHY_SOURCE_OWN_PO_DIR="${MALACHI_OMARCHY_PO_DIR}")

add_executable(malachi-omarchy src/app/main.cpp src/app/resources.qrc)
target_link_libraries(malachi-omarchy PRIVATE malachi_app)
target_compile_definitions(malachi-omarchy PRIVATE
  MALACHI_OMARCHY_VERSION="${MALACHI_VERSION}")


# --- install -----------------------------------------------------------------
# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr. The
# catalogs are the repository's po/*.po and this client's own
# omarchy/po/*.po, read at run time.
include(GNUInstallDirs)
install(TARGETS malachi-omarchy RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/malachi-omarchy.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/malachi-omarchy.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps)
install(DIRECTORY ${MALACHI_PO_DIR}/ DESTINATION ${CMAKE_INSTALL_DATADIR}/malachi-omarchy/locale
        FILES_MATCHING PATTERN "*.po")
install(DIRECTORY ${MALACHI_OMARCHY_PO_DIR}/ DESTINATION ${CMAKE_INSTALL_DATADIR}/malachi-omarchy/omarchy-locale
        FILES_MATCHING PATTERN "*.po")
install(FILES ${MALACHI_REPO_ROOT}/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/malachi-omarchy)
# The notice of the Omarchy app template, parts of which the app carries.
install(FILES LICENSE.omarchy-template DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/malachi-omarchy)

# Almanac Desktop: the companion app for the PC (Qt 6, C++17). See README.md.
#
# It links the firmware's own shared C code (file formats: .vcf, .ics, .json, .md) so the
# PC and the device always read and write the files the same way.
cmake_minimum_required(VERSION 3.21)
project(almanac_desktop VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug)
endif()

# The device OS repo, as a git submodule pinned to a commit (README: "The OS code").
set(ALMANAC_OS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/os CACHE PATH "Almanac OS checkout")
get_filename_component(PDA_ROOT ${ALMANAC_OS_DIR} ABSOLUTE)
if(NOT EXISTS ${PDA_ROOT}/firmware/shared.cmake)
    message(FATAL_ERROR "No Almanac OS code in ${PDA_ROOT}: run "
                        "'git submodule update --init os' (or set ALMANAC_OS_DIR)")
endif()
include(${PDA_ROOT}/firmware/shared.cmake)
if(NOT EXISTS ${PDA_ROOT}/third_party/sht4x-driver/src/sht4x.c)
    message(FATAL_ERROR "The OS's sensor drivers are missing: run 'git -C os submodule update "
                        "--init third_party/sht4x-driver third_party/bme280-driver "
                        "third_party/scd4x-driver'")
endif()

# Qt is LGPLv3: link it dynamically (the default for distro and official Qt builds).
find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets PrintSupport Network Bluetooth Xml Test)

# ---- The device's code, built for the PC ----------------------------------------------
# The shared sources plus a HAL for the PC: host folders for storage (sim/fs_posix.c),
# the unit tests' stub HAL for the rest, desktop_hal.c for the real clock, random
# numbers, a larger app heap and logging, and desktop_radio.c (no NFC or infrared).
set_source_files_properties(${PDA_ROOT}/tests/unit/fake_hal.c PROPERTIES
    COMPILE_DEFINITIONS PDA_HOST_REAL=1)
# The password hashing for encrypted backups runs 600,000 rounds: optimised even in a debug build.
set_source_files_properties(${PDA_ROOT}/firmware/os/crypto.c ${PDA_ROOT}/firmware/os/sha256.c
    ${PDA_ROOT}/firmware/os/x25519.c PROPERTIES COMPILE_OPTIONS -O2)
add_library(almanac_core STATIC
    ${PDA_SHARED_SOURCES}
    ${PDA_ROOT}/sim/fs_posix.c
    ${PDA_ROOT}/tests/unit/fake_hal.c
    core/desktop_hal.c
    core/desktop_radio.c  # no NFC or infrared on a PC
)
target_include_directories(almanac_core PUBLIC
    ${PDA_SHARED_INCLUDE_DIRS} ${PDA_ROOT}/sim ${CMAKE_CURRENT_SOURCE_DIR}/core)
target_compile_definitions(almanac_core PUBLIC ${PDA_SHARED_DEFINITIONS} PDA_FAT_MKFS)
target_compile_options(almanac_core PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
target_link_libraries(almanac_core PUBLIC m)

# ---- The app ---------------------------------------------------------------------------
# (a library, so that tests can use the whole window)
add_library(almanac_ui STATIC
    src/card.cpp
    src/mainwindow.cpp
    src/calendartab.cpp
    src/weekview.cpp
    src/printout.cpp
    src/cleanup.cpp
    src/doubles.cpp
    src/changes.cpp
    src/contactstab.cpp
    src/todotab.cpp
    src/memotab.cpp
    src/picturestab.cpp
    src/bookstab.cpp
    src/sync.cpp
    src/backup.cpp
    src/apps.cpp
    src/firmware.cpp
    src/dialogs.cpp
    src/link.cpp
    src/linksync.cpp
    src/devicepicker.cpp
    src/wifilink.cpp
    src/wifipicker.cpp
    src/devicetab.cpp
    src/cryptbackup.cpp
    src/transcribe.cpp
    src/dav.cpp
    src/davdialog.cpp
    src/voicetab.cpp
    src/transfer.cpp
    src/storeclient.cpp
    src/storewindow.cpp
    src/theme.cpp
    src/repeatedit.cpp
    src/history.cpp
    src/finder.cpp
    src/tab.h # header-only QObject: listed so moc sees it
)
target_include_directories(almanac_ui PUBLIC src)
target_compile_options(almanac_ui PRIVATE -Wall -Wextra)
target_compile_definitions(almanac_ui PRIVATE ALMANAC_DESKTOP_VERSION="${PROJECT_VERSION}")
target_link_libraries(almanac_ui PUBLIC almanac_core Qt6::Widgets Qt6::PrintSupport Qt6::Network Qt6::Bluetooth Qt6::Xml)
# Speech to text for voice memos, on this computer (whisper.cpp, MIT; src/transcribe.h). Built when
# its submodule is there; CPU only, portable code (no -march=native) so the downloads run anywhere.
option(ALMANAC_WHISPER "Transcribe voice memos with whisper.cpp" ON)
if(ALMANAC_WHISPER AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/third_party/whisper.cpp/CMakeLists.txt)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(WHISPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(WHISPER_BUILD_SERVER OFF CACHE BOOL "" FORCE)
    set(WHISPER_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
    set(GGML_NATIVE OFF CACHE BOOL "" FORCE)
    set(GGML_OPENMP OFF CACHE BOOL "" FORCE)
    set(GGML_METAL OFF CACHE BOOL "" FORCE) # CPU only on macOS too: no Metal library to ship
    add_subdirectory(third_party/whisper.cpp EXCLUDE_FROM_ALL)
    if(NOT MSVC) # speech recognition is many times slower unoptimised: -O2 in a debug build too
        foreach(t whisper ggml ggml-base ggml-cpu)
            if(TARGET ${t})
                target_compile_options(${t} PRIVATE -O2)
            endif()
        endforeach()
    endif()
    target_link_libraries(almanac_ui PUBLIC whisper)
    target_compile_definitions(almanac_ui PRIVATE ALMANAC_WHISPER)
    message(STATUS "Voice memos: transcribed with whisper.cpp")
else()
    message(STATUS "Voice memos: no transcribing (third_party/whisper.cpp missing)")
endif()

# `almanac`, the command-line tool (src/cli.cpp, docs/cli.md): the same code, no window.
add_executable(almanac src/cli.cpp)
target_link_libraries(almanac PRIVATE almanac_ui)
target_compile_definitions(almanac PRIVATE ALMANAC_DESKTOP_VERSION="${PROJECT_VERSION}")

add_executable(almanac-desktop src/main.cpp assets/icons.qrc)
if(WIN32) # no console window beside the app; its icon and version in Explorer
    enable_language(RC)
    configure_file(packaging/app.rc.in ${CMAKE_CURRENT_BINARY_DIR}/app.rc @ONLY)
    target_sources(almanac-desktop PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/app.rc)
    set_target_properties(almanac-desktop PROPERTIES WIN32_EXECUTABLE TRUE)
endif()
target_compile_options(almanac-desktop PRIVATE -Wall -Wextra)
target_compile_definitions(almanac-desktop PRIVATE
    ALMANAC_DESKTOP_VERSION="${PROJECT_VERSION}")
target_link_libraries(almanac-desktop PRIVATE almanac_ui)
if(APPLE)
    target_sources(almanac-desktop PRIVATE assets/icon.icns)
    set_source_files_properties(assets/icon.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    # A real .app (CI bundles Qt into it with macdeployqt), with the Bluetooth usage line
    # macOS requires.
    set_target_properties(almanac-desktop PROPERTIES
        MACOSX_BUNDLE TRUE
        OUTPUT_NAME "Almanac Desktop"
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/cmake/Info.plist.in
        MACOSX_BUNDLE_GUI_IDENTIFIER org.almanac.desktop
        MACOSX_BUNDLE_BUNDLE_NAME "Almanac Desktop"
        MACOSX_BUNDLE_ICON_FILE icon.icns
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}")
endif()

# ---- Tests -----------------------------------------------------------------------------
enable_testing()
add_executable(test_card tests/test_card.cpp src/card.cpp)
target_include_directories(test_card PRIVATE src)
target_link_libraries(test_card PRIVATE almanac_core Qt6::Widgets)
add_test(NAME desktop.card COMMAND test_card ${CMAKE_CURRENT_BINARY_DIR}/test-card)
add_executable(test_sync tests/test_sync.cpp src/sync.cpp src/card.cpp)
target_include_directories(test_sync PRIVATE src)
target_link_libraries(test_sync PRIVATE almanac_core Qt6::Core)
add_test(NAME desktop.sync COMMAND test_sync ${CMAKE_CURRENT_BINARY_DIR}/test-sync)
add_executable(test_backup tests/test_backup.cpp src/backup.cpp src/cryptbackup.cpp)
target_include_directories(test_backup PRIVATE src)
target_link_libraries(test_backup PRIVATE almanac_core Qt6::Core)
add_test(NAME desktop.backup COMMAND test_backup ${CMAKE_CURRENT_BINARY_DIR}/test-backup)
add_executable(test_transcribe tests/test_transcribe.cpp)
target_link_libraries(test_transcribe PRIVATE almanac_ui)
# Calendar and contacts accounts against a small CalDAV/CardDAV server in Python (when there is one).
find_package(Python3 COMPONENTS Interpreter)
add_executable(test_dav tests/test_dav.cpp)
target_link_libraries(test_dav PRIVATE almanac_ui)
if(Python3_Interpreter_FOUND)
    add_test(NAME desktop.dav COMMAND test_dav ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/dav_server.py
             ${CMAKE_CURRENT_BINARY_DIR}/test-dav)
endif()
add_executable(test_cli tests/test_cli.cpp)
target_link_libraries(test_cli PRIVATE Qt6::Core)
add_test(NAME desktop.cli COMMAND test_cli $<TARGET_FILE:almanac> ${CMAKE_CURRENT_BINARY_DIR}/test-cli)
add_test(NAME desktop.transcribe COMMAND test_transcribe ${CMAKE_CURRENT_BINARY_DIR}/test-transcribe)
# The speech check (whisper.cpp's sample) with a model given as ALMANAC_TEST_SPEECH_MODEL.
set_tests_properties(desktop.transcribe PROPERTIES ENVIRONMENT
    "ALMANAC_TEST_SPEECH_SAMPLE=${CMAKE_CURRENT_SOURCE_DIR}/third_party/whisper.cpp/samples/jfk.wav;QT_QPA_PLATFORM=offscreen")
add_executable(test_apps tests/test_apps.cpp src/apps.cpp src/backup.cpp src/firmware.cpp src/card.cpp)
target_include_directories(test_apps PRIVATE src)
target_link_libraries(test_apps PRIVATE almanac_core Qt6::Gui)
add_test(NAME desktop.apps COMMAND test_apps ${CMAKE_CURRENT_BINARY_DIR}/test-apps
         ${ALMANAC_OS_DIR}/sdk/examples)

add_executable(test_store tests/test_store.cpp src/storeclient.cpp src/apps.cpp src/backup.cpp src/card.cpp)
target_include_directories(test_store PRIVATE src)
target_link_libraries(test_store PRIVATE almanac_core Qt6::Gui Qt6::Network Qt6::Test)
add_test(NAME desktop.store COMMAND test_store ${CMAKE_CURRENT_BINARY_DIR}/test-store ${ALMANAC_OS_DIR})

# PDA Link: packets, and sync against the device simulator if one is built (the OS repo
# beside this one: ../Pico-PDA/build-sim/pda-sim, or set ALMANAC_PDA_SIM).
set(ALMANAC_PDA_SIM ${CMAKE_CURRENT_SOURCE_DIR}/../Pico-PDA/build-sim/pda-sim CACHE FILEPATH
    "pda-sim for the PDA Link test (empty: packets only)")
add_executable(test_linksync tests/test_linksync.cpp src/link.cpp src/linksync.cpp src/sync.cpp src/card.cpp
               src/wifilink.cpp)
target_include_directories(test_linksync PRIVATE src)
target_link_libraries(test_linksync PRIVATE almanac_core Qt6::Network Qt6::Bluetooth)
set(linksync_args ${CMAKE_CURRENT_BINARY_DIR}/test-linksync ${ALMANAC_OS_DIR})
if(ALMANAC_PDA_SIM AND EXISTS ${ALMANAC_PDA_SIM})
    list(APPEND linksync_args ${ALMANAC_PDA_SIM})
endif()
add_test(NAME desktop.linksync COMMAND test_linksync ${linksync_args})
set_tests_properties(desktop.linksync PROPERTIES TIMEOUT 180)

add_executable(test_transfer tests/test_transfer.cpp src/transfer.cpp src/card.cpp)
target_include_directories(test_transfer PRIVATE src)
target_link_libraries(test_transfer PRIVATE almanac_core Qt6::Core)
add_test(NAME desktop.transfer COMMAND test_transfer ${CMAKE_CURRENT_BINARY_DIR}/test-transfer)

# The window itself: repeats and reminders, undo, search, what a sync will do.
add_executable(test_window tests/test_window.cpp)
target_link_libraries(test_window PRIVATE almanac_ui Qt6::Test)
add_test(NAME desktop.window COMMAND test_window)
set_tests_properties(desktop.window PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

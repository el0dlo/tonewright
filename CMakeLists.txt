cmake_minimum_required(VERSION 3.16)
project(tonewright VERSION 0.7.0 LANGUAGES CXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
  message(FATAL_ERROR "Tonewright Studio is a Linux-only application (ALSA / PipeWire / JACK).")
endif()

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(PkgConfig REQUIRED)
pkg_check_modules(PA REQUIRED IMPORTED_TARGET portaudio-2.0)
pkg_check_modules(SNDFILE REQUIRED IMPORTED_TARGET sndfile)
pkg_check_modules(ALSA REQUIRED IMPORTED_TARGET alsa)
pkg_check_modules(X11 REQUIRED IMPORTED_TARGET x11)      # windows of outside plugins
pkg_check_modules(LILV IMPORTED_TARGET lilv-0 lv2)       # LV2 plugins; optional

add_executable(tonewright
  src/main.cpp
  src/instruments.cpp
  src/effects.cpp
  src/engine.cpp
  src/patches.cpp
  src/studio.cpp
  src/autosave.cpp
  src/midifile.cpp
  src/stretch.cpp
  src/mixer.cpp
  src/mcp.cpp src/edit.cpp src/metronome.cpp
  src/host.cpp
  src/host.h
  src/host_window.cpp
  src/host_clap.cpp
  src/host_lv2.cpp
  src/host_vst3.cpp
  src/plugin_dialog.cpp
  third_party/vst3/pluginterfaces/base/coreiids.cpp
  third_party/vst3/pluginterfaces/base/funknown.cpp
  src/widgets.cpp
  src/arrange.cpp
  src/pianoroll.cpp
  src/mainwindow.cpp
  src/controller.cpp
  src/selftest.cpp
  src/selftest_features.cpp
  src/studio.h
  src/ui.h
  data/icons/icons.qrc
)
target_include_directories(tonewright SYSTEM PRIVATE third_party/signalsmith third_party/clap third_party/vst3)
target_compile_options(tonewright PRIVATE -O2 -Wall -Wextra -Wno-unused-parameter)
target_link_libraries(tonewright PRIVATE Qt6::Widgets PkgConfig::PA PkgConfig::SNDFILE PkgConfig::ALSA PkgConfig::X11 pthread ${CMAKE_DL_LIBS})
if(LILV_FOUND)
  target_link_libraries(tonewright PRIVATE PkgConfig::LILV)
  target_compile_definitions(tonewright PRIVATE TONEWRIGHT_LV2)
else()
  message(STATUS "lilv not found: outside plugins work in the CLAP and VST3 formats only")
endif()
target_compile_definitions(tonewright PRIVATE TONEWRIGHT_VERSION="${PROJECT_VERSION}")
target_compile_definitions(tonewright PRIVATE $<IF:$<CONFIG:Debug>,DEVELOPMENT=1,RELEASE=1>)  # asked for by the VST3 headers
set_source_files_properties(third_party/vst3/pluginterfaces/base/coreiids.cpp third_party/vst3/pluginterfaces/base/funknown.cpp PROPERTIES COMPILE_OPTIONS "-w" SKIP_AUTOGEN ON)

# A small plugin used by the self-test (tests/); not installed
option(TONEWRIGHT_TESTS "Build the test plugin" ON)
if(TONEWRIGHT_TESTS)
  add_library(test_plugin MODULE tests/test_plugin.cpp)
  target_include_directories(test_plugin SYSTEM PRIVATE third_party/clap)
  set_target_properties(test_plugin PROPERTIES PREFIX "" SUFFIX ".clap" AUTOMOC OFF LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/test-plugins)
endif()

# Fast export and import, written in Rust (rust/). Without Cargo the C++ versions are used instead.
find_program(CARGO cargo)
option(TONEWRIGHT_RUST "Build the Rust export and import code" ON)
if(TONEWRIGHT_RUST AND CARGO)
  set(RUST_LIB ${CMAKE_BINARY_DIR}/rust/release/libtonewright_media.a)
  file(GLOB RUST_SRC CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/rust/src/*.rs)
  add_custom_command(OUTPUT ${RUST_LIB}
    COMMAND ${CARGO} build --release --locked --offline --quiet --manifest-path ${CMAKE_SOURCE_DIR}/rust/Cargo.toml --target-dir ${CMAKE_BINARY_DIR}/rust
    DEPENDS ${RUST_SRC} ${CMAKE_SOURCE_DIR}/rust/Cargo.toml ${CMAKE_SOURCE_DIR}/rust/Cargo.lock
    COMMENT "Building the Rust media library" VERBATIM)
  target_sources(tonewright PRIVATE src/media.cpp ${RUST_LIB})
  target_compile_definitions(tonewright PRIVATE TONEWRIGHT_RUST)
  target_link_libraries(tonewright PRIVATE ${RUST_LIB} ${CMAKE_DL_LIBS})
else()
  message(STATUS "Cargo not found or switched off: exporting and importing use the slower C++ code")
endif()

include(GNUInstallDirs)
install(TARGETS tonewright RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES data/tonewright.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(DIRECTORY data/icons/hicolor DESTINATION ${CMAKE_INSTALL_DATADIR}/icons)  # drawn by data/icons/make-icons.py
install(FILES data/tonewright-mime.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/mime/packages RENAME tonewright.xml)
install(FILES data/io.github.el0dlo.tonewright.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)

# Packages: cpack -G DEB | RPM | TGZ   (run inside the build directory, on the distribution you target)
set(CPACK_PACKAGE_NAME "tonewright")
set(CPACK_PACKAGE_VENDOR "Tonewright")
set(CPACK_PACKAGE_CONTACT "Tonewright Studio <tonewright@localhost>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Music studio: software instruments, effects, MIDI and audio recording")
set(CPACK_PACKAGE_FILE_NAME "tonewright-${PROJECT_VERSION}-linux-${CMAKE_SYSTEM_PROCESSOR}")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_STRIP_FILES ON)
set(CPACK_DEBIAN_PACKAGE_SECTION "sound")
set(CPACK_DEBIAN_PACKAGE_DEPENDS "libqt6widgets6, libportaudio2, libsndfile1, libasound2 | libasound2t64, libx11-6, liblilv-0-0, hicolor-icon-theme")
set(CPACK_RPM_PACKAGE_LICENSE "MIT")
set(CPACK_RPM_PACKAGE_GROUP "Applications/Multimedia")
set(CPACK_RPM_PACKAGE_REQUIRES "hicolor-icon-theme")  # the libraries are found by rpmbuild
set(CPACK_RPM_PACKAGE_AUTOREQ ON)
set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION /usr/share/icons /usr/share/icons/hicolor /usr/share/mime /usr/share/mime/packages /usr/share/metainfo)
foreach(size 16x16 22x22 24x24 32x32 48x48 64x64 128x128 256x256 512x512 scalable)
  list(APPEND CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION /usr/share/icons/hicolor/${size} /usr/share/icons/hicolor/${size}/apps /usr/share/icons/hicolor/${size}/mimetypes)
endforeach()
include(CPack)

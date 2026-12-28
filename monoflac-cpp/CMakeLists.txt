cmake_minimum_required(VERSION 3.20)
project(MonoFLAC VERSION 1.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network)
if(UNIX AND NOT APPLE)
    find_package(Qt6 REQUIRED COMPONENTS DBus)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET
    libavformat
    libavcodec
    libswresample
    libavutil
)

if(UNIX AND NOT APPLE)
    pkg_check_modules(ALSA REQUIRED IMPORTED_TARGET alsa)
endif()

set(CORE_SOURCES
    src/core/equalizer.cpp
    src/core/spatial_dsp.cpp
    src/core/lrc_parser.cpp
    src/core/metadata.cpp
    src/core/playlist_store.cpp
    src/core/audio_engine.cpp
    src/core/remote_server.cpp
    src/core/remote_server.hpp
)

set(APP_SOURCES
    src/main.cpp
    ${CORE_SOURCES}
    src/core/mpris.cpp
    src/core/mpris.hpp
    src/ui/eq_panel.cpp
    src/ui/eq_panel.hpp
    src/ui/lyrics_view.cpp
    src/ui/lyrics_view.hpp
    src/ui/remote_dialog.cpp
    src/ui/remote_dialog.hpp
    src/ui/track_hover_card.cpp
    src/ui/track_hover_card.hpp
    src/ui/widgets.cpp
    src/ui/widgets.hpp
    src/ui/main_window.cpp
    src/ui/main_window.hpp
)

if(WIN32)
    list(APPEND APP_SOURCES assets/monoflac.rc)
endif()

add_executable(MonoFLAC ${APP_SOURCES})
target_include_directories(MonoFLAC PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(MonoFLAC PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
    PkgConfig::FFMPEG
)

if(MSVC)
    target_compile_options(MonoFLAC PRIVATE /W4 /utf-8)
else()
    target_compile_options(MonoFLAC PRIVATE -Wall -Wextra)
endif()

if(WIN32)
    set_target_properties(MonoFLAC PROPERTIES
        WIN32_EXECUTABLE TRUE
        OUTPUT_NAME "MonoFLAC"
    )
    target_link_libraries(MonoFLAC PRIVATE ole32 mmdevapi uuid ksuser)
elseif(UNIX AND NOT APPLE)
    set_target_properties(MonoFLAC PROPERTIES OUTPUT_NAME "monoflac")
    target_compile_definitions(MonoFLAC PRIVATE MONOFLAC_ENABLE_MPRIS)
    target_link_libraries(MonoFLAC PRIVATE Qt6::DBus PkgConfig::ALSA pthread)
endif()

# Unit tests (headless core engine, EQ, ELRC, metadata, cover art, playlist, clipboard)
add_executable(test_core
    tests/test_core.cpp
    ${CORE_SOURCES}
)
target_include_directories(test_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(test_core PRIVATE
    Qt6::Core
    Qt6::Network
    PkgConfig::FFMPEG
)

if(MSVC)
    target_compile_options(test_core PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_core PRIVATE -Wall -Wextra)
endif()

if(WIN32)
    target_link_libraries(test_core PRIVATE ole32 mmdevapi uuid ksuser)
elseif(UNIX AND NOT APPLE)
    target_link_libraries(test_core PRIVATE PkgConfig::ALSA pthread)
endif()

enable_testing()
add_test(NAME core_tests COMMAND test_core)

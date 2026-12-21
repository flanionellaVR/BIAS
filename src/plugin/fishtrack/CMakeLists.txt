cmake_minimum_required(VERSION 3.10 FATAL_ERROR)

project(fishtrack_plugin)
if (POLICY CMP0020)
    cmake_policy(SET CMP0020 NEW)
endif()

# camera_window.hpp, which the plugin includes, needs ui_camera_window.h
set(
    fishtrack_plugin_FORMS
    ../../gui/camera_window.ui
    )

set(
    fishtrack_plugin_HEADERS
    fishtrack_plugin.hpp
    )

set(
    fishtrack_plugin_SOURCES
    fish_tracker.hpp
    fish_tracker.cpp
    fish_simulator.hpp
    fish_simulator.cpp
    fishtrack_config.hpp
    fishtrack_config.cpp
    fishtrack_plugin.cpp
    )

qt5_wrap_ui(fishtrack_plugin_FORMS_HEADERS ${fishtrack_plugin_FORMS})

qt5_wrap_cpp(fishtrack_plugin_HEADERS_MOC ${fishtrack_plugin_HEADERS})

add_library(
    fishtrack_plugin
    ${fishtrack_plugin_HEADERS}
    ${fishtrack_plugin_FORMS}
    ${fishtrack_plugin_HEADERS_MOC}
    ${fishtrack_plugin_FORMS_HEADERS}
    ${fishtrack_plugin_SOURCES}
    )

include_directories(${CMAKE_CURRENT_BINARY_DIR})
include_directories(.)
target_link_libraries(fishtrack_plugin ${QT_LIBRARIES} bias_plugin bias_utility bias_camera_facade)

qt5_use_modules(fishtrack_plugin Core Widgets Gui)

# Test and timing of the tracker alone: needs OpenCV only, no camera and no Qt
if (with_tests)
    add_executable(test_fish_tracker test_fish_tracker.cpp fish_tracker.cpp)
    target_link_libraries(test_fish_tracker ${OpenCV_LIBS})
    # The simulated fish (sprite library from tools/fish_sprites) against the tracker
    add_executable(test_fish_simulator test_fish_simulator.cpp fish_simulator.cpp fish_tracker.cpp)
    target_link_libraries(test_fish_simulator ${OpenCV_LIBS})
endif()

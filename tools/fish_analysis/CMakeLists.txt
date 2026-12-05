# Fish behaviour analysis of BIAS recordings (see README.md)
#
#   cmake -S tools/fish_analysis -B tools/fish_analysis/build -DOpenCV_DIR=<OpenCV build dir>
#   cmake --build tools/fish_analysis/build --config Release
cmake_minimum_required(VERSION 3.16)
project(fish_analysis CXX)
set(CMAKE_CXX_STANDARD 17)
find_package(OpenCV REQUIRED)
set(FISHTRACK ${CMAKE_CURRENT_SOURCE_DIR}/../../src/plugin/fishtrack)

add_executable(fish_measure fish_measure.cpp ${FISHTRACK}/fish_tracker.cpp)
target_include_directories(fish_measure PRIVATE ${FISHTRACK})
target_link_libraries(fish_measure ${OpenCV_LIBS})

add_executable(fish_behavior fish_behavior.cpp)
target_link_libraries(fish_behavior ${OpenCV_LIBS})

add_executable(fish_bout_details fish_bout_details.cpp)
target_link_libraries(fish_bout_details ${OpenCV_LIBS})

# Sprite library for the simulated fish of the FishTrack plugin (see README.md)
#
#   cmake -S tools/fish_sprites -B tools/fish_sprites/build -DOpenCV_DIR=<OpenCV build dir>
#   cmake --build tools/fish_sprites/build --config Release
cmake_minimum_required(VERSION 3.16)
project(fish_sprites CXX)
set(CMAKE_CXX_STANDARD 17)
find_package(OpenCV REQUIRED)
add_executable(fish_sprites fish_sprites.cpp)
target_link_libraries(fish_sprites ${OpenCV_LIBS})

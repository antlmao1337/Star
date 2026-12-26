cmake_minimum_required(VERSION 3.20)
project(Star LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(Star WIN32
    src/main.cpp
    src/ProcessMemory.cpp
    src/GameWorld.cpp
    src/ModFeatures.cpp
    src/StarData.cpp
    src/MenuUI.cpp
    src/OverlayWindow.cpp
)

target_include_directories(Star PRIVATE src)

if(MSVC)
    target_compile_options(Star PRIVATE /W4 /EHsc /permissive- /utf-8)
endif()

target_compile_definitions(Star PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

target_link_libraries(Star PRIVATE
    user32
    gdi32
    dwmapi
    d2d1
    dwrite
    ole32
    winmm
)

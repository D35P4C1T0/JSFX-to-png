cmake_minimum_required(VERSION 3.16)

project(jsfx-to-png VERSION 0.1.0 LANGUAGES CXX)

option(JSFX_TO_PNG_BUILD_CLI "Build the jsfx-to-png command line tool" ON)
option(JSFX_TO_PNG_BUILD_TESTS "Build tests" ON)

add_library(jsfx_to_png
    src/jsfx_to_png.cpp
    src/image_loader.hpp
    src/png_writer.cpp
    src/png_writer.hpp
    src/text_renderer.hpp
)

if(APPLE)
    enable_language(OBJCXX)
    target_sources(jsfx_to_png PRIVATE src/image_loader_macos.mm)
    target_sources(jsfx_to_png PRIVATE src/text_renderer_macos.mm)
    target_link_libraries(jsfx_to_png PRIVATE "-framework Foundation" "-framework CoreGraphics" "-framework CoreText" "-framework ImageIO")
else()
    target_sources(jsfx_to_png PRIVATE src/image_loader.cpp)
    target_sources(jsfx_to_png PRIVATE src/text_renderer.cpp)
endif()

target_compile_features(jsfx_to_png PUBLIC cxx_std_17)
target_include_directories(jsfx_to_png
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

if(MSVC)
    target_compile_options(jsfx_to_png PRIVATE /W4)
else()
    target_compile_options(jsfx_to_png PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_library(jsfx_to_png::jsfx_to_png ALIAS jsfx_to_png)

if(JSFX_TO_PNG_BUILD_CLI)
    add_executable(jsfx-to-png tools/jsfx_to_png_cli.cpp)
    target_link_libraries(jsfx-to-png PRIVATE jsfx_to_png)
endif()

if(JSFX_TO_PNG_BUILD_TESTS)
    enable_testing()
    add_executable(jsfx_to_png_smoke tests/smoke.cpp)
    target_link_libraries(jsfx_to_png_smoke PRIVATE jsfx_to_png)
    add_test(NAME smoke COMMAND jsfx_to_png_smoke ${CMAKE_CURRENT_SOURCE_DIR}/examples/simple-meter.jsfx)
endif()

cmake_minimum_required(VERSION 3.21)

project(Feusz
    VERSION 0.0.1
    DESCRIPTION "Scientific plotting application (Veusz successor)"
    HOMEPAGE_URL "https://github.com/feusz/feusz"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(FEUSZ_BUILD_APP "Build the Qt Widgets application" ON)
option(FEUSZ_BUILD_TESTS "Build the unit tests" ON)
option(FEUSZ_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

# Minimum supported Qt (D10: CI and releases track the latest stable Qt)
find_package(Qt6 6.8 REQUIRED COMPONENTS Core)
if(FEUSZ_BUILD_APP)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Gui Widgets)
endif()
if(FEUSZ_BUILD_TESTS)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Test)
    enable_testing()
endif()

qt_standard_project_setup()

function(feusz_set_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
        if(FEUSZ_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
        if(FEUSZ_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()

add_subdirectory(src/core)
if(FEUSZ_BUILD_APP)
    add_subdirectory(src/app)
endif()
if(FEUSZ_BUILD_TESTS)
    add_subdirectory(tests/core)
    if(FEUSZ_BUILD_APP)
        add_subdirectory(tests/app)
    endif()
endif()

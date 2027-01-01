cmake_minimum_required(VERSION 3.18)

# TWNS: a TV-style Twitch client for Nintendo Switch homebrew.

set(BOREALIS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/library/borealis)
set(BOREALIS_LIBRARY ${BOREALIS_DIR}/library)
# A plain highlight frame: the default one shimmers all the time, which would need
# a new frame every 16 ms even on a still screen.
set(SIMPLE_HIGHLIGHT ON CACHE BOOL "" FORCE)
include(${BOREALIS_LIBRARY}/cmake/commonOption.cmake)

if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "" FORCE)
endif ()

include(${BOREALIS_LIBRARY}/cmake/toolchain.cmake)

project(TWNS)
set(VERSION_MAJOR "1")
set(VERSION_MINOR "0")
set(VERSION_ALTER "0")
# A test build comes after a release: 1.0.0, then 1.0.0.t1, 1.0.0.t2.
set(VERSION_TEST "4")
option(TWNS_TEST "Build «TWNS тест», the app for trying changes, instead of TWNS" OFF)
set(APP_VERSION_STRING "${VERSION_MAJOR}.${VERSION_MINOR}.${VERSION_ALTER}")
set(PROJECT_AUTHOR "vanchyk-i, Claude")
if (TWNS_TEST)
    string(APPEND APP_VERSION_STRING ".t${VERSION_TEST}")
    set(PROJECT_DISPLAY_NAME "TWNS тест")
    set(PROJECT_ICON ${CMAKE_CURRENT_SOURCE_DIR}/resources/icon/icon_test.jpg)
else ()
    set(PROJECT_DISPLAY_NAME "TWNS")
    set(PROJECT_ICON ${CMAKE_CURRENT_SOURCE_DIR}/resources/icon/icon.jpg)
endif ()
set(PROJECT_RESOURCES ${CMAKE_CURRENT_SOURCE_DIR}/resources)

if (CUSTOM_RESOURCES_DIR)
    set(BRLS_RESOURCES_DIR ${CUSTOM_RESOURCES_DIR})
endif ()

file(GLOB_RECURSE MAIN_SRC "${PROJECT_SOURCE_DIR}/src/*.cpp")
if (PLATFORM_SWITCH)
    list(APPEND MAIN_SRC ${BOREALIS_LIBRARY}/lib/platforms/switch/switch_wrapper.c)
endif ()

add_subdirectory(library)

find_package(Threads REQUIRED)
list(APPEND APP_PLATFORM_LIB ${CMAKE_THREAD_LIBS_INIT})

if (PLATFORM_DESKTOP)
    find_package(CURL REQUIRED)
    list(APPEND APP_PLATFORM_LIB CURL::libcurl)
    find_package(PkgConfig REQUIRED)
    pkg_search_module(MPV REQUIRED mpv)
    list(APPEND APP_PLATFORM_INCLUDE ${MPV_INCLUDE_DIRS})
    list(APPEND APP_PLATFORM_LIB ${MPV_LIBRARIES})
else ()
    find_package(PkgConfig REQUIRED)
    pkg_search_module(MPV REQUIRED mpv)
    find_package(CURL REQUIRED)
    list(APPEND APP_PLATFORM_INCLUDE ${MPV_INCLUDE_DIRS})
    list(APPEND APP_PLATFORM_LIB CURL::libcurl ${MPV_LIBRARIES})
    link_directories(${MPV_LIBRARY_DIRS})
endif ()

# Animated WebP decoding for 7TV emotes.
pkg_check_modules(WEBP REQUIRED libwebpdemux libwebp)
list(APPEND APP_PLATFORM_INCLUDE ${WEBP_INCLUDE_DIRS})
list(APPEND APP_PLATFORM_LIB ${WEBP_LIBRARIES})
link_directories(${WEBP_LIBRARY_DIRS})

program_target(${PROJECT_NAME} "${MAIN_SRC}")
set_target_properties(${PROJECT_NAME} PROPERTIES CXX_STANDARD 17)
target_include_directories(${PROJECT_NAME} PRIVATE src ${APP_PLATFORM_INCLUDE})
target_compile_options(${PROJECT_NAME} PRIVATE -ffunction-sections -fdata-sections ${APP_PLATFORM_OPTION})
target_link_libraries(${PROJECT_NAME} PRIVATE borealis ${APP_PLATFORM_LIB})
target_compile_definitions(${PROJECT_NAME} PRIVATE
    TWNS_VERSION="${APP_VERSION_STRING}"
    $<$<BOOL:${TWNS_TEST}>:TWNS_TEST>
)

if (PLATFORM_DESKTOP)
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_directory ${PROJECT_RESOURCES} ${PROJECT_BINARY_DIR}/resources)
elseif (PLATFORM_SWITCH)
    add_custom_target(${PROJECT_NAME}.nro DEPENDS ${PROJECT_NAME}
        COMMAND ${NX_NACPTOOL_EXE} --create "${PROJECT_DISPLAY_NAME}" "${PROJECT_AUTHOR}" "${APP_VERSION_STRING}" ${PROJECT_NAME}.nacp
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_RESOURCES} ${CMAKE_BINARY_DIR}/resources
        COMMAND ${CMAKE_COMMAND} -E remove ${CMAKE_BINARY_DIR}/resources/font/switch_font.ttf
        # The icon is a part of the program's file already.
        COMMAND ${CMAKE_COMMAND} -E remove ${CMAKE_BINARY_DIR}/resources/icon/icon.jpg ${CMAKE_BINARY_DIR}/resources/icon/icon_test.jpg
        COMMAND ${NX_ELF2NRO_EXE} ${PROJECT_NAME}.elf ${PROJECT_NAME}.nro --icon=${PROJECT_ICON} --nacp=${PROJECT_NAME}.nacp --romfsdir=${CMAKE_BINARY_DIR}/resources
        ALL)
endif ()

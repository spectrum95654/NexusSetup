cmake_minimum_required(VERSION 3.21)
project(NexusSetup VERSION 0.2.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# CRT estático: debe ejecutarse en un Windows limpio.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
option(NEXUS_SETUP_BUILD_TESTS "Build manifest tests" OFF)

add_library(setup_manifest STATIC src/manifest.cpp)
target_include_directories(setup_manifest PUBLIC include)
if(MSVC)
  target_compile_options(setup_manifest PRIVATE /W4 /permissive- /utf-8)
endif()
if(NEXUS_SETUP_BUILD_TESTS)
  enable_testing()
  add_executable(manifest_tests tests/manifest_tests.cpp)
  target_link_libraries(manifest_tests PRIVATE setup_manifest)
  add_test(NAME manifest COMMAND manifest_tests)
endif()

if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  return()
endif()
if(NOT TARGET GDIEngine)
  include(FetchContent)
  FetchContent_Declare(GDIEngine
    GIT_REPOSITORY https://github.com/spectrum95654/GDIEngine.git
    GIT_TAG da4b610bf692352a4e0da130d04a2352de0a4666) # v0.9.24
  set(GDI_ENGINE_MODULES "toast;dialog;controls;widgets;action_buttons;window;input" CACHE STRING "" FORCE)
  FetchContent_MakeAvailable(GDIEngine)
endif()
set(NEXUS_UI_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../NexusUI" CACHE PATH "Local NexusUI checkout")
if(NOT EXISTS "${NEXUS_UI_SOURCE_DIR}/include/nexus/ui/dialogs.hpp")
  message(FATAL_ERROR "Set NEXUS_UI_SOURCE_DIR to a NexusUI checkout with nexus/ui/dialogs.hpp")
endif()
add_subdirectory("${NEXUS_UI_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/deps/NexusUI")

add_executable(NexusSetup WIN32 src/main.cpp src/installer.cpp)
target_compile_definitions(NexusSetup PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
target_compile_options(NexusSetup PRIVATE /W4 /permissive- /utf-8)
target_link_options(NexusSetup PRIVATE "/MANIFESTUAC:level='requireAdministrator' uiAccess='false'")
target_link_libraries(NexusSetup PRIVATE setup_manifest NexusUI::Shared GDIEngine
  advapi32 bcrypt ole32 oleaut32 shell32 uuid user32 wintrust comctl32 gdi32)

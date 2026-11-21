cmake_minimum_required(VERSION 3.25)
project(CueCut VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

# Shared warning policy. Applies to CueCut targets only, never to third-party code.
add_library(cuecut_warnings INTERFACE)
if(MSVC)
    target_compile_options(cuecut_warnings INTERFACE /W4 /WX)
else()
    target_compile_options(cuecut_warnings INTERFACE -Wall -Wextra -Wpedantic -Werror)
endif()

# Third-party dependencies (pinned; headers are SYSTEM includes).
include(FetchContent)

set(JSON_BuildTests OFF CACHE INTERNAL "")
set(JSON_Install OFF CACHE INTERNAL "")
FetchContent_Declare(nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG        v3.12.0
    GIT_SHALLOW    TRUE
    SYSTEM)

set(INSTALL_GTEST OFF CACHE INTERNAL "")
set(gtest_force_shared_crt ON CACHE INTERNAL "")
FetchContent_Declare(googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG        v1.15.2
    GIT_SHALLOW    TRUE
    SYSTEM)

FetchContent_MakeAvailable(nlohmann_json googletest)

enable_testing()

# Order is documentation only; the real direction is in each target_link_libraries.
add_subdirectory(engine)
add_subdirectory(importer)
add_subdirectory(api)
add_subdirectory(cli)
add_subdirectory(tests)

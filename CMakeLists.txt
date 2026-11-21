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

# Optional AddressSanitizer + UndefinedBehaviorSanitizer (preset: debug-asan).
# Applies to CueCut targets only; vcpkg dependencies stay uninstrumented.
option(CUECUT_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
if(CUECUT_SANITIZE)
    if(MSVC)
        message(FATAL_ERROR "CUECUT_SANITIZE supports GCC and Clang only")
    endif()
    set(_cuecut_san -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
    add_compile_options(${_cuecut_san})
    add_link_options(${_cuecut_san})
endif()

# Third-party dependencies come from vcpkg (see vcpkg.json; the toolchain file
# is set by CMakePresets.json). Versions are pinned there, not here.
find_package(nlohmann_json CONFIG REQUIRED)
find_package(GTest CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)
find_package(benchmark CONFIG REQUIRED)
find_package(Python3 COMPONENTS Interpreter)  # optional: bench CSV conversion and tools tests

enable_testing()

# Order is documentation only; the real direction is in each target_link_libraries.
add_subdirectory(engine)
add_subdirectory(importer)
add_subdirectory(api)
add_subdirectory(cli)
add_subdirectory(tests)

# Guard (ADR 0001): the engine may link only nlohmann_json, plus the warnings
# flags target. Anything else, spdlog included, fails the configure step.
get_target_property(_engine_links cuecut_engine LINK_LIBRARIES)
get_target_property(_engine_iface cuecut_engine INTERFACE_LINK_LIBRARIES)
foreach(_lib IN LISTS _engine_links _engine_iface)
    if(NOT _lib MATCHES "^(-NOTFOUND|.*-NOTFOUND|nlohmann_json::nlohmann_json|cuecut_warnings|\\$<LINK_ONLY:cuecut_warnings>)$")
        message(FATAL_ERROR "cuecut_engine must link only nlohmann_json, but links '${_lib}'")
    endif()
endforeach()

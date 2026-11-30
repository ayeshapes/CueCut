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
add_subdirectory(cli/common)  # exit codes and file reading shared by the commands
add_subdirectory(cli/validate)  # ticket M5-12: the `cuecut validate` command, as a library
add_subdirectory(cli/show)  # ticket X-01: the `cuecut show` command, as a library
add_subdirectory(cli)  # the `cuecut` executable: dispatcher plus the commands above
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

# Guard (ticket M4-22): the independent validator may link only the engine's data model, so it
# cannot pull in the search or any other library. Its sources are checked separately, by
# tools/check_validator_boundary.sh (a ctest test and a CI job).
get_target_property(_validator_links cuecut_validator LINK_LIBRARIES)
get_target_property(_validator_iface cuecut_validator INTERFACE_LINK_LIBRARIES)
foreach(_lib IN LISTS _validator_links _validator_iface)
    if(NOT _lib MATCHES "^(-NOTFOUND|.*-NOTFOUND|cuecut_engine|cuecut_warnings|\\$<LINK_ONLY:cuecut_warnings>)$")
        message(FATAL_ERROR "cuecut_validator must link only cuecut_engine, but links '${_lib}'")
    endif()
endforeach()

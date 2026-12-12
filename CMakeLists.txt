# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

cmake_minimum_required(VERSION 3.21)

project(ari VERSION 0.9.0 LANGUAGES C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)

add_compile_options(-Wall -Wextra)

# Honours SOURCE_DATE_EPOCH. Used for the AmigaOS $VER string.
string(TIMESTAMP ARI_BUILD_DATE "%d.%m.%Y" UTC)

# AMIGA is set by cmake/m68k-amigaos.cmake.
if(AMIGA)
    # docs/proposal.md, "Toolchain": AmigaPorts GCC 16.2 is the supported compiler.
    if(CMAKE_C_COMPILER_VERSION VERSION_LESS 16.2)
        message(WARNING
            "m68k-amigaos-gcc ${CMAKE_C_COMPILER_VERSION} is older than the "
            "supported 16.2; see scripts/toolchain for the pinned image.")
    endif()
endif()

# The API headers, and the portable core, which is the only part tested on
# the host.
add_subdirectory(include)
add_subdirectory(core)

enable_testing()
add_subdirectory(tests)

if(AMIGA)
    add_subdirectory(server)
    add_subdirectory(library)
    add_subdirectory(tools)
    add_subdirectory(ahi)
    add_subdirectory(examples)

    # Phase 0 benchmarks and probes; removed when Phase 0 ends.
    option(ARI_BUILD_PROTO "Build the Phase 0 benchmarks and prototypes" ON)
    if(ARI_BUILD_PROTO)
        add_subdirectory(bench)
        add_subdirectory(proto)
    endif()
endif()

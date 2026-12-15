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

    # Each function's stack frame (.su) and the call graph (.ci) beside the
    # objects, for scripts/stackcheck (docs/stack.md). Analysis output only:
    # the binaries are byte for byte the same without these.
    add_compile_options(-fstack-usage -fcallgraph-info=su,da)

    # The probe build: paints each task's stack and writes the high-water
    # marks to T:stackprobe.txt (include/ari/private/stackprobe.h;
    # scripts/stacktest). Never on in a release.
    option(ARI_STACKPROBE "Measure stack use at run time (not for release)" OFF)
    if(ARI_STACKPROBE)
        add_compile_definitions(ARI_STACKPROBE)
    endif()
endif()

# A program started from a Shell runs on the Shell's stack, 4 KB by default.
# One that declares libnix's `__stack` is moved to a stack of that size at
# start if the Shell's is smaller, but only if libnix's swapstack.o is
# linked, which nothing references by itself: this pulls it in. Every
# program a user runs from a Shell takes it (docs/stack.md).
function(ari_shell_stack target)
    if(AMIGA)
        target_link_options(${target} PRIVATE -Wl,-u,___stkinit)
    endif()
endfunction()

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

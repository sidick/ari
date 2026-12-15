# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# Portable core: plain C, no OS calls. Builds for the host and for m68k.

configure_file(include/ari/core/version.h.in include/ari/core/version.h @ONLY)

add_library(ari_core STATIC
    src/ahimode.c
    src/audiofile.c
    src/chmix.c
    src/engine.c
    src/fmt.c
    src/log.c
    src/mix.c
    src/mix_m68020.c
    src/names.c
    src/overload.c
    src/paula.c
    src/prefs.c
    src/report.c
    src/ring.c
    src/swap.c
)

# The driver interface's types (include/ari/driver.h).
target_link_libraries(ari_core PUBLIC ari_api)

target_include_directories(ari_core PUBLIC
    include
    ${CMAKE_CURRENT_BINARY_DIR}/include
)

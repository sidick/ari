# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# Portable core: plain C, no OS calls. Builds for the host and for m68k.

configure_file(include/ari/core/version.h.in include/ari/core/version.h @ONLY)

add_library(ari_core STATIC
    src/clip.c
    src/mix.c
)

target_include_directories(ari_core PUBLIC
    include
    ${CMAKE_CURRENT_BINARY_DIR}/include
)

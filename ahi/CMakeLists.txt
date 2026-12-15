# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# DEVS:AHI/ari.audio and its mode file DEVS:AudioModes/ARI. No startup
# code, like ari.library: ari_audio.c holds the ROMTag and function table.

add_executable(ari.audio ari_audio.c)
set_source_files_properties(ari_audio.c PROPERTIES COMPILE_OPTIONS -fno-toplevel-reorder)
target_link_options(ari.audio PRIVATE -nostartfiles)
target_link_libraries(ari.audio PRIVATE ari_api ari_core)

# DEVS:ahi.device: ARI's own AHI device (docs/phase6.md), in place of AHI's.
add_executable(ahi.device ahi_device.c ahi_requester.c)
set_source_files_properties(ahi_device.c PROPERTIES COMPILE_OPTIONS -fno-toplevel-reorder)
target_link_options(ahi.device PRIVATE -nostartfiles)
target_link_libraries(ahi.device PRIVATE ari_api ari_core)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/ARI
    COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/mkmodefile.py
            ${CMAKE_CURRENT_BINARY_DIR}/ARI
    DEPENDS mkmodefile.py
    COMMENT "Writing the ari.audio mode file")
add_custom_target(ari_audio_modes ALL DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/ARI)

# An AHI program with a known signal, for scripts/ahiaudiotest.
add_executable(ahiclient ahiclient.c)
target_include_directories(ahiclient PRIVATE ${PROJECT_SOURCE_DIR}/bench)
target_link_libraries(ahiclient PRIVATE ari_api)    # the probe header only

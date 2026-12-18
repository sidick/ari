# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# Tests for the portable core. One executable per test file. They are built
# for the host and for m68k; the m68k binaries run under volamos through
# scripts/amiga-test.

function(ari_add_test name)
    add_executable(test_${name} test_${name}.c)
    target_link_libraries(test_${name} PRIVATE ari_core)
    add_test(NAME ${name} COMMAND test_${name})
endfunction()

ari_add_test(clip)
ari_add_test(mix)
ari_add_test(chmix)
ari_add_test(ring)
ari_add_test(engine)
ari_add_test(audiofile)
ari_add_test(paula)
ari_add_test(ahimode)
ari_add_test(prefs)
ari_add_test(log)
ari_add_test(report)

# AriMixer's meter mapping, a pure function beside the tool.
add_executable(test_meter test_meter.c ${CMAKE_CURRENT_SOURCE_DIR}/../tools/meter.c)
if(NOT AMIGA)
    target_link_libraries(test_meter PRIVATE m)
endif()
add_test(NAME meter COMMAND test_meter)

# The 68020 assembler against the C, on the m68k only.
if(AMIGA)
    ari_add_test(mix_m68020)
endif()

# scripts/volamostest's launcher: not a test of its own (no test_ prefix, so
# scripts/amiga-test leaves it).
if(AMIGA)
    add_executable(volamos_launch volamos/launch.c)
    ari_shell_stack(volamos_launch)
endif()

# mix_vectors.h is checked in; fail if it no longer matches its generator.
if(NOT AMIGA)
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND)
        add_test(NAME mix_vectors_current
            COMMAND ${CMAKE_COMMAND}
                -DPYTHON=${Python3_EXECUTABLE}
                -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/check_vectors.cmake)
    endif()
endif()

# The API headers compile, and their frozen layouts hold.
add_library(api_check OBJECT api_check.c)
target_link_libraries(api_check PRIVATE ari_api ari_core)

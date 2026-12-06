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

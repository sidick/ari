# Host tests for the portable core. One executable per test file.

function(ari_add_test name)
    add_executable(test_${name} test_${name}.c)
    target_link_libraries(test_${name} PRIVATE ari_core)
    add_test(NAME ${name} COMMAND test_${name})
endfunction()

ari_add_test(clip)

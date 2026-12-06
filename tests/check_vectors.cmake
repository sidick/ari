# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# Regenerate mix_vectors.h and compare it with the checked-in copy.

execute_process(
    COMMAND ${PYTHON} ${SRC}/gen_vectors.py
    OUTPUT_VARIABLE generated
    RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "gen_vectors.py failed")
endif()

file(READ ${SRC}/mix_vectors.h checked_in)
if(NOT generated STREQUAL checked_in)
    message(FATAL_ERROR
        "tests/mix_vectors.h is stale: python3 tests/gen_vectors.py > tests/mix_vectors.h")
endif()

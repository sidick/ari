# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# The API headers (docs/api.md). On AmigaOS the clib, inline and proto
# headers for ari.library are generated from sfd/ari_lib.sfd by sfdc.

add_library(ari_api INTERFACE)
target_include_directories(ari_api INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})

if(AMIGA)
    find_program(SFDC sfdc REQUIRED)
    set(sfd ${PROJECT_SOURCE_DIR}/sfd/ari_lib.sfd)
    set(gen ${CMAKE_CURRENT_BINARY_DIR}/gen)
    set(headers ${gen}/clib/ari_protos.h ${gen}/inline/ari.h ${gen}/proto/ari.h)
    add_custom_command(
        OUTPUT ${headers}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${gen}/clib ${gen}/inline ${gen}/proto
        COMMAND ${SFDC} --quiet --target=m68k-amigaos --mode=clib -o ${gen}/clib/ari_protos.h ${sfd}
        COMMAND ${SFDC} --quiet --target=m68k-amigaos --mode=macros -o ${gen}/inline/ari.h ${sfd}
        COMMAND ${SFDC} --quiet --target=m68k-amigaos --mode=proto -o ${gen}/proto/ari.h ${sfd}
        DEPENDS ${sfd}
        COMMENT "Generating ari.library headers from ari_lib.sfd")
    add_custom_target(ari_api_headers DEPENDS ${headers})
    add_dependencies(ari_api ari_api_headers)
    target_include_directories(ari_api INTERFACE ${gen})
endif()

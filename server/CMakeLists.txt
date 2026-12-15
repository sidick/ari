# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# The server program, C:ARI.

add_executable(ARI
    clients.c
    log.c
    main.c
    output.c
    out_paula.c
    out_ahi.c
    proto.c
)

target_link_libraries(ARI PRIVATE ari_core)
ari_shell_stack(ARI)          # its __stack, server/server.h

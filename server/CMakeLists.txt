# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# The server program, C:ARI.

add_executable(ARI
    main.c
)

target_link_libraries(ARI PRIVATE ari_core)

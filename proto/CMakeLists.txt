# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# Phase 0 prototypes and probes (throwaway).

add_executable(adprobe adprobe/adprobe.c)
configure_file(adprobe/scenarios adprobe-scenarios COPYONLY)

add_executable(paularing paularing/paularing.c)
target_link_libraries(paularing PRIVATE ari_core)
configure_file(paularing/scenarios paularing-scenarios COPYONLY)

add_executable(ahicost ahicost/ahicost.c)
target_link_libraries(ahicost PRIVATE ari_core)
configure_file(ahicost/scenarios ahicost-scenarios COPYONLY)

# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# LIBS:ari.library. No startup code: library.c holds the ROMTag and the
# function table, and its first code returns -1 if it is run as a program.

add_executable(ari.library library.c)
set_source_files_properties(library.c PROPERTIES COMPILE_OPTIONS -fno-toplevel-reorder)
target_link_options(ari.library PRIVATE -nostartfiles)
# ari_core for its generated version.h; no core code is linked.
target_link_libraries(ari.library PRIVATE ari_api ari_core)

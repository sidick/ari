# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# Phase 0 benchmarks (throwaway).

add_executable(mixbench mixbench.c)
target_link_libraries(mixbench PRIVATE ari_core)

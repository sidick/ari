# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# AriPlay plays a WAV, 8SVX or AIFF file; AriCtl is the Shell command: it lists,
# sets by name or ID, keeps stream settings, starts, watches and quits.
# AriCtl links the core for the prefs format (ari/core/prefs.h).

# Each declares its own stack (__stack) and gets libnix's stack swap linked
# in by ari_shell_stack (the top-level CMakeLists.txt; docs/stack.md).
add_executable(AriPlay ariplay.c)
target_link_libraries(AriPlay PRIVATE ari_core ari_api)
ari_shell_stack(AriPlay)

add_executable(AriCtl arictl.c keep.c)
target_link_libraries(AriCtl PRIVATE ari_core ari_api)
ari_shell_stack(AriCtl)

# The mixer window, a ReAction commodity (OS 3.2, or 3.5/3.9).
add_executable(AriMixer arimixer.c keep.c meter.c)
target_link_libraries(AriMixer PRIVATE ari_core ari_api)
ari_shell_stack(AriMixer)

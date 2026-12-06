# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# Phase 1 tools: AriPlay plays a WAV or 8SVX file, AriCtl lists, sets,
# watches and quits.

add_executable(AriPlay ariplay.c)
target_link_libraries(AriPlay PRIVATE ari_core ari_api)

add_executable(AriCtl arictl.c)
target_link_libraries(AriCtl PRIVATE ari_core ari_api)

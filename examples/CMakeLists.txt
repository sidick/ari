# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# The example native client (userdocs/Developer-Guide.md). Uses only the public
# headers, as a program built outside this tree would.

add_executable(SimplePlay simpleplay.c)
target_link_libraries(SimplePlay PRIVATE ari_api)

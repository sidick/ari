/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* ARI server. Stub: prints its version and exits. */

#include <proto/dos.h>

#include <ari/core/version.h>

static const char version[] =
    "$VER: ARI " ARI_VERSION_STRING " (" ARI_BUILD_DATE ")";

int main(void)
{
    /* Skip the "$VER: " prefix. */
    PutStr(version + 6);
    PutStr("\n");
    return RETURN_OK;
}

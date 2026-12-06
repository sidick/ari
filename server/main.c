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

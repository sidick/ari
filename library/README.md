# library

`ari.library`, the stream and control API (`docs/api.md`; a walk-through
in `userdocs/Developer-Guide.md`). Built without startup code: `library.c` holds
the ROMTag and the function table, whose order must match
`sfd/ari_lib.sfd`. It talks to the server through the private protocol in
`include/ari/private/protocol.h`, and starts the server when a stream is
opened and it is not running.

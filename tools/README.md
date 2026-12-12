# tools

The user's tools, all clients of `ari.library` only:

| Program | Source | What it does |
| --- | --- | --- |
| `AriCtl` | `arictl.c` | The Shell command: lists outputs and streams; sets gain, pan, mute and output by name or ID; keeps stream settings (`SAVE`, `USE`); starts, watches, releases and quits the server |
| `AriPlay` | `ariplay.c` | Plays a WAV, 8SVX or AIFF file as one stream |
| `AriMixer` | `arimixer.c` | The mixer window: a ReAction commodity (OS 3.2, or 3.5/3.9) |

`keep.c` writes the Streams prefs file for `AriCtl` and `AriMixer`. Each
program's usage is in the comment at the top of its source; the user
guide (`userdocs/`, `ARI.guide` in the archive) covers them for users.

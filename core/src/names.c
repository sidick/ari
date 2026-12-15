/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <ari/core/engine.h>
#include <ari/core/names.h>

const char *ari_report_state(uint32_t state)
{
    switch (state) {
    case ARI_ST_WAITING:  return "waiting";
    case ARI_ST_PLAYING:  return "playing";
    case ARI_ST_UNDERRUN: return "underrun";
    case ARI_ST_DRAINED:  return "drained";
    case ARI_ST_DROPPED:  return "dropped";
    case ARI_ST_SILENCED: return "silenced";
    case ARI_ST_ACTIVE:   return "active";
    case ARI_ST_FAILED:   return "failed";
    case ARI_ST_REFUSED:  return "refused";
    case ARI_ST_STANDBY:  return "standby";
    case ARI_ST_RELEASED: return "released";
    case ARI_ST_TAKEN:    return "taken";
    default:              return "?";
    }
}

const char *ari_report_format(uint32_t format)
{
    switch (format) {
    case ARI_FMT_S8_MONO:    return "8-bit mono";
    case ARI_FMT_S8_STEREO:  return "8-bit stereo";
    case ARI_FMT_S16_MONO:   return "16-bit mono";
    case ARI_FMT_S16_STEREO: return "16-bit stereo";
    default:                 return "?";
    }
}

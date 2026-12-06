/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_DRIVER_H
#define ARI_DRIVER_H

/*
 * ARI output driver interface, version 1. See docs/api.md, "Driver
 * interface". In 1.0 the native drivers (null, file, Paula) are built into
 * the server; the interface is the same one a loadable driver will use, and
 * its layout is FROZEN from 1.0 (new members are appended and announced by
 * `size`).
 *
 * Portable C: no AmigaOS types, so drivers can be exercised on the host.
 *
 * Calling context: every call is made from the server's mix task, never from
 * an interrupt. A driver that needs an interrupt wakes the mix task with the
 * wake function it is given at open time.
 */

#include <stdint.h>

#define ARI_DRIVER_VERSION 1

/* Fixed-width types only, no enums or ints, so the layout and calling
 * convention do not depend on the compiler or its flags (-mshort,
 * -fshort-enums, SAS/C, VBCC). */

/* Output sample layouts a driver can ask the mixer for (uint32_t). */
#define ARI_OUT_S16_STEREO 1    /* plane[0]: interleaved int16 L/R, native order */
#define ARI_OUT_S8_SPLIT   2    /* plane[0] left, plane[1] right: int8 */
#define ARI_OUT_PAULA14    3    /* planes: left hi, left lo, right hi, right lo */

/* Driver states, as reported to clients (ARIS_ACTIVE and friends). */
#define ARI_DRV_ACTIVE  0
#define ARI_DRV_FAILED  1       /* failed to load or open */
#define ARI_DRV_REFUSED 2       /* refused, e.g. a mode that cannot be hosted */
/* Running without the hardware; the driver still takes blocks in real
 * time and discards them (ARIS_STANDBY, _RELEASED, _TAKEN). */
#define ARI_DRV_STANDBY  3      /* freed while idle, taken back on demand */
#define ARI_DRV_RELEASED 4      /* freed on request */
#define ARI_DRV_TAKEN    5      /* another program has it */

/* control() requests. */
#define ARI_DRVC_STATE   1      /* returns ARI_DRV_ACTIVE or one of the three above,
                                 * and the reason into `reason` if not NULL */
#define ARI_DRVC_STREAMS 2      /* value: streams on the output now (hold time) */
#define ARI_DRVC_RELEASE 3      /* value: 1 to free the hardware and keep it free, 0 to resume */
#define ARI_DRVC_UNDERRUNS 4    /* returns the times the hardware found nothing mixed */
#define ARI_DRVC_MISSED  5      /* returns the times the hardware played a stale buffer */

/* What the server asks for at open. */
struct ari_output_request {
    uint16_t version;           /* ARI_DRIVER_VERSION */
    uint16_t size;              /* sizeof this struct */
    uint32_t rate;              /* requested rate in Hz; the driver may round it */
    uint32_t quantum_ms;        /* requested mix quantum */
    const char *args;           /* driver-specific argument string, may be NULL */
    /* The driver calls wake(wake_data) from any context, including an
     * interrupt, when it can accept another block. */
    void (*wake)(void *wake_data);
    void *wake_data;
};

/* What the driver answers at open. */
struct ari_output_info {
    uint16_t version;
    uint16_t size;
    uint32_t rate;              /* the true rate the output plays at */
    uint32_t quantum;           /* frames per block the driver takes */
    uint32_t latency_us;        /* from commit to audible, at its ring depth */
    uint32_t layout;            /* ARI_OUT_ */
    char reason[64];            /* set when open fails or refuses */
    char name[32];              /* the output's name for clients; empty: the driver's */
};

/* One block to fill. */
struct ari_out_block {
    void *plane[4];             /* per layout, see ARI_OUT_ */
    uint32_t frames;            /* frames to write, equal to quantum */
};

struct ari_driver;              /* opaque per-instance state */

struct ari_driver_ops {
    uint16_t version;           /* ARI_DRIVER_VERSION */
    uint16_t size;              /* sizeof this struct */
    const char *name;           /* "null", "file", "paula", ... */

    /* Open an instance. On success return ARI_DRV_ACTIVE and fill `info`;
     * otherwise return ARI_DRV_FAILED or ARI_DRV_REFUSED with info->reason. */
    uint32_t (*open)(struct ari_driver **drv,
                     const struct ari_output_request *req,
                     struct ari_output_info *info);
    void (*close)(struct ari_driver *drv);

    int32_t (*start)(struct ari_driver *drv);   /* 0 on success */
    void (*stop)(struct ari_driver *drv);

    /* 1 and the next free block, or 0 if none is free yet (wait for wake). */
    int32_t (*get_block)(struct ari_driver *drv, struct ari_out_block *blk);
    /* Hand the block filled by the last get_block to the hardware. */
    void (*commit)(struct ari_driver *drv);

    /* Current latency from commit to audible, in µs. */
    uint32_t (*latency_us)(struct ari_driver *drv);

    /* ARI_DRVC_ requests; NULL for a driver whose hardware cannot be lost.
     * Unknown requests return 0. The server asks for ARI_DRVC_STATE after
     * every wake. */
    uint32_t (*control)(struct ari_driver *drv, uint32_t request, uint32_t value,
                        char reason[64]);
};

#endif /* ARI_DRIVER_H */

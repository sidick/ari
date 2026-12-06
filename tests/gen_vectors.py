#!/usr/bin/env python3
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

"""Generate tests/mix_vectors.h: golden vectors for core/src/mix.c and an
end-to-end case for core/src/engine.c.

This is an independent model of the mixer arithmetic described in
core/include/ari/core/mix.h, written from that description rather than from
the C. Python's >> on negative ints is an arithmetic (floor) shift, matching
what the C relies on.

    python3 tests/gen_vectors.py > tests/mix_vectors.h
"""

MIX_SHIFT = 12
FRAMES = 96  # source frames per channel in each input array


def lcg(state):
    return (state * 1664525 + 1013904223) & 0xFFFFFFFF


def s16(v):
    v &= 0xFFFF
    return v - 0x10000 if v & 0x8000 else v


def s8(v):
    v &= 0xFF
    return v - 0x100 if v & 0x80 else v


def clip16(v):
    return max(-32768, min(32767, v))


def noise(seed, count, conv, extremes):
    out = list(extremes)
    state = seed
    while len(out) < count:
        state = lcg(state)
        out.append(conv(state >> 16))
    return out


IN_S16 = noise(1, FRAMES * 2, s16, [32767, -32768, -32768, 32767, 0, -1, 1, 0])
IN_S8 = noise(2, FRAMES * 2, s8, [127, -128, -128, 127, 0, -1, 1, 0])


def lerp16(a, b, pos):
    diff = (b - a) >> 1
    frac = (pos & 0xFFFF) >> 1
    return a + ((diff * frac) >> 14)


def mix(fmt, channels, mode, gain_l, gain_r, pos, step, n, data=None):
    """mode: 'direct', 'linear' or 'nearest'."""
    if data is None:
        data = IN_S16 if fmt == "s16" else IN_S8
    conv = (lambda v: v) if fmt == "s16" else (lambda v: v * 256)
    acc = [0] * (n * 2)

    def sample(frame, ch):
        return conv(data[frame * channels + ch])

    if mode == "direct":
        first = pos >> 16
        for i in range(n):
            if channels == 2:
                l, r = sample(first + i, 0), sample(first + i, 1)
            else:
                l = r = sample(first + i, 0)
            acc[2 * i] += l * gain_l
            acc[2 * i + 1] += r * gain_r
        return acc, (pos + (n << 16)) & 0xFFFFFFFF

    first = pos >> 16
    rel = pos & 0xFFFF
    for i in range(n):
        f = first + (rel >> 16)
        if mode == "nearest":
            l = sample(f, 0)
            r = sample(f, 1) if channels == 2 else l
        elif channels == 2:
            l = lerp16(sample(f, 0), sample(f + 1, 0), rel)
            r = lerp16(sample(f, 1), sample(f + 1, 1), rel)
        else:
            l = r = lerp16(sample(f, 0), sample(f + 1, 0), rel)
        acc[2 * i] += l * gain_l
        acc[2 * i + 1] += r * gain_r
        rel += step
    return acc, ((pos & ~0xFFFF) + rel) & 0xFFFFFFFF


# (function name, format, channels, mode, gain_l, gain_r, pos, step, n)
MIX_CASES = []
for fmt in ("s16", "s8"):
    for channels, layout in ((2, "stereo"), (1, "mono")):
        name = f"ari_mix_{fmt}_{layout}"
        MIX_CASES += [
            (name, fmt, channels, "direct", 4096, 4096, 0, 0, 32),
            (name, fmt, channels, "direct", 32767, -32768, 3 << 16 | 0x1234, 0, 24),
        ]
        for mode in ("linear", "nearest"):
            MIX_CASES += [
                (f"{name}_{mode}", fmt, channels, mode, 4096, 4096, 0, 0x20000, 40),
                (f"{name}_{mode}", fmt, channels, mode, 3000, -5000, 0x8123, 0x18000, 40),
                (f"{name}_{mode}", fmt, channels, mode, 32767, 32767, 2 << 16 | 0xFFFF, 0x0C000, 48),
                (f"{name}_{mode}", fmt, channels, mode, -4096, 8192, 1 << 16, 0x1C0A0, 30),
            ]


def frames_needed(pos, step, n, mode):
    if n == 0 or mode == "direct":
        return 0
    span = ((pos + step * (n - 1)) >> 16) - (pos >> 16)
    return span + (2 if mode == "linear" else 1)


for c in MIX_CASES:
    _, _, _, mode, _, _, pos, step, n = c
    last = (pos >> 16) + (frames_needed(pos, step, n, mode) if mode != "direct" else n)
    assert last <= FRAMES, c


# Accumulator for the output stages: noise across the full 16-bit range at
# accumulator scale, plus values that clip and values at the rounding edges.
ACC_EDGES = [
    32767 << MIX_SHIFT, (32767 << MIX_SHIFT) + 4095, 32768 << MIX_SHIFT,
    -32768 << MIX_SHIFT, (-32768 << MIX_SHIFT) - 1, 0x7FFFFFFF, -0x80000000,
    0, -1, 4095, -4096, 1 << 20, -(1 << 20), 255 << MIX_SHIFT,
    -(256 << MIX_SHIFT), 3 << MIX_SHIFT,
]
ACC = list(ACC_EDGES)
_state = 3
while len(ACC) < 64 * 2:
    _state = lcg(_state)
    v = _state if _state < 0x80000000 else _state - 0x100000000
    ACC.append(v >> 2)  # about +-2^29: mostly in range, some clipping
OUT_FRAMES = len(ACC) // 2


def out_s16(acc):
    return [clip16(a >> MIX_SHIFT) for a in acc]


def xorshift32(x):
    x ^= (x << 13) & 0xFFFFFFFF
    x ^= x >> 17
    x ^= (x << 5) & 0xFFFFFFFF
    return x


def out_s8(acc, seed):
    """TPDF dither: one xorshift32 step per frame; the left channel's
    noise is byte 3 minus byte 2, the right's byte 1 minus byte 0."""
    left, right = [], []
    state = seed
    for i in range(OUT_FRAMES):
        l, r = acc[2 * i] >> MIX_SHIFT, acc[2 * i + 1] >> MIX_SHIFT
        if seed is not None:
            state = xorshift32(state)
            l += (state >> 24) - ((state >> 16) & 0xFF)
            r += ((state >> 8) & 0xFF) - (state & 0xFF)
        left.append(clip16(l) >> 8)
        right.append(clip16(r) >> 8)
    return left, right, state


def out_paula14(acc):
    out = ([], [], [], [])
    for i in range(OUT_FRAMES):
        l = clip16(acc[2 * i] >> MIX_SHIFT)
        r = clip16(acc[2 * i + 1] >> MIX_SHIFT)
        out[0].append(l >> 8)
        out[1].append((l >> 2) & 0x3F)
        out[2].append(r >> 8)
        out[3].append((r >> 2) & 0x3F)
    return out


# Engine: two streams on one output, mixed over several passes. The model
# mixes each stream in one continuous run, so it also checks that the
# engine's passes join without a seam. docs/api.md gives the pan law
# (balance: the far side is scaled by (4096 - |pan|) / 4096) and the master
# gain (floor(acc * gain / 4096), with acc clamped to +-2^27 first).
ENG_RATE = 22050
ENG_QUANTUM = 64
ENG_PASSES = 3
ENG_MASTER = 3000
ENG_IN_S16 = noise(4, 256 * 2, s16, [32767, -32768])
ENG_IN_S8 = noise(5, 256, s8, [127, -128])
# (format, channels, rate, gain, pan, data)
ENG_STREAMS = [
    ("s16", 2, 22050, 3000, -1024, ENG_IN_S16),
    ("s8", 1, 11025, 5000, 2048, ENG_IN_S8),
]


def pan_gains(gain, pan):
    l = r = gain
    if pan > 0:
        l = gain * (4096 - pan) // 4096
    elif pan < 0:
        r = gain * (4096 + pan) // 4096
    return l, r


def engine():
    n = ENG_QUANTUM * ENG_PASSES
    acc = [0] * (n * 2)
    for fmt, channels, rate, gain, pan, data in ENG_STREAMS:
        step = (rate << 16) // ENG_RATE
        mode = "direct" if step == 0x10000 else "linear"
        gl, gr = pan_gains(gain, pan)
        a, _ = mix(fmt, channels, mode, gl, gr, 0, step, n, data)
        acc = [x + y for x, y in zip(acc, a)]
    lim = 1 << 27
    acc = [(max(-lim, min(lim, a)) * ENG_MASTER) >> MIX_SHIFT for a in acc]
    return out_s16(acc)


def c_int32(v):
    # -2^31 has no literal form in C.
    return "(-2147483647 - 1)" if v == -0x80000000 else str(v)


def array(ctype, name, values, conv=str):
    lines = [f"static const {ctype} {name}[{len(values)}] = {{"]
    for i in range(0, len(values), 8):
        lines.append("    " + ", ".join(conv(v) for v in values[i:i + 8]) + ",")
    lines.append("};")
    return "\n".join(lines)


def main():
    out = [
        "/* This Source Code Form is subject to the terms of the Mozilla Public",
        " * License, v. 2.0. If a copy of the MPL was not distributed with this",
        " * file, You can obtain one at https://mozilla.org/MPL/2.0/. */",
        "",
        "/* Generated by tests/gen_vectors.py; do not edit. */",
        "",
        "#include <stdint.h>",
        "",
        f"#define VEC_FRAMES {FRAMES}",
        f"#define VEC_OUT_FRAMES {OUT_FRAMES}",
        f"#define VEC_DITHER_SEED 0x12345678u",
        "",
        array("int16_t", "vec_in_s16", IN_S16),
        array("int8_t", "vec_in_s8", IN_S8),
        "",
    ]

    for i, c in enumerate(MIX_CASES):
        acc, _ = mix(*c[1:])
        out.append(array("int32_t", f"vec_mix_{i}", acc, c_int32))

    out += [
        "",
        "struct mix_case {",
        "    const char *name;",
        "    void (*fn)(int32_t *, struct ari_mix_src *, uint32_t);",
        "    int is_s8;",
        "    int16_t gain_l, gain_r;",
        "    uint32_t pos, step, n, end_pos, needed;",
        "    int nearest;",
        "    const int32_t *expect;",
        "};",
        "",
        "static const struct mix_case mix_cases[] = {",
    ]
    for i, c in enumerate(MIX_CASES):
        name, fmt, _, mode, gl, gr, pos, step, n = c
        _, end = mix(*c[1:])
        needed = frames_needed(pos, step, n, mode)
        out.append(
            f'    {{ "{name} #{i}", {name}, {int(fmt == "s8")}, {gl}, {gr}, '
            f"0x{pos:x}u, 0x{step:x}u, {n}u, 0x{end:x}u, {needed}u, "
            f"{int(mode == 'nearest')}, vec_mix_{i} }},"
        )
    out += ["};", ""]

    left, right, end_state = out_s8(ACC, 0x12345678)
    tl, tr, _ = out_s8(ACC, None)
    p = out_paula14(ACC)
    out += [
        array("int32_t", "vec_acc", ACC, c_int32),
        array("int16_t", "vec_out_s16", out_s16(ACC)),
        array("int8_t", "vec_out_s8_trunc_l", tl),
        array("int8_t", "vec_out_s8_trunc_r", tr),
        array("int8_t", "vec_out_s8_dither_l", left),
        array("int8_t", "vec_out_s8_dither_r", right),
        f"#define VEC_DITHER_END 0x{end_state:08x}u",
        array("int8_t", "vec_out_p14_lh", p[0]),
        array("int8_t", "vec_out_p14_ll", p[1]),
        array("int8_t", "vec_out_p14_rh", p[2]),
        array("int8_t", "vec_out_p14_rl", p[3]),
    ]
    out += [
        "",
        f"#define ENG_RATE {ENG_RATE}",
        f"#define ENG_QUANTUM {ENG_QUANTUM}",
        f"#define ENG_PASSES {ENG_PASSES}",
        f"#define ENG_MASTER {ENG_MASTER}",
        array("int16_t", "eng_in_s16", ENG_IN_S16),
        array("int8_t", "eng_in_s8", ENG_IN_S8),
        array("int16_t", "eng_out", engine()),
    ]
    print("\n".join(out))


if __name__ == "__main__":
    main()

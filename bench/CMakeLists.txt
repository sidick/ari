# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# Phase 0 benchmarks (throwaway).

add_executable(mixbench mixbench.c)
target_link_libraries(mixbench PRIVATE ari_core)

# Idle-time counter for CPU figures of the server (docs/phase1.md).
add_executable(idlecpu idlecpu.c)

# The core engine alone, for cycle counts under volamos --clock-mhz.
add_executable(enginebench enginebench.c)
target_link_libraries(enginebench PRIVATE ari_core)

# The channel mixer alone, for cycle counts under volamos --clock-mhz
# (docs/phase6.md).
add_executable(chmixbench chmixbench.c)
target_link_libraries(chmixbench PRIVATE ari_core)

# Output latency under Copperline, against a mark on Paula channel 3
# (docs/phase4.md).
add_executable(latprobe latprobe.c)
target_link_libraries(latprobe PRIVATE ari_api)

# Ctrl-C breaking a blocking write and drain, for scripts/itest.
add_executable(blockwrite blockwrite.c)
target_link_libraries(blockwrite PRIVATE ari_api)

# Where running code's hunks are, for attributing Copperline's instruction
# samples to functions (scripts/perf profile, docs/phase7.md).
add_executable(segs segs.c)

# The cost of one memory operand (add to memory by long and by word, load
# and store), for checking an emulator's timing (docs/phase7.md).
add_executable(memop memop.c)

# A task that Forbid()s or Disable()s for a while, repeatedly, for
# scripts/forbidtest (docs/optimisation.md).
add_executable(forbidspin forbidspin.c)

# A client that exits without closing anything, for scripts/failtest.
add_executable(leaver leaver.c)
target_link_libraries(leaver PRIVATE ari_api)

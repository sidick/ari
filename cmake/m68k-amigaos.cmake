# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# CMake toolchain file for AmigaOS 3.x on 68020+ with AmigaPorts m68k-amigaos-gcc.
# The compiler is taken from PATH; scripts/toolchain runs a command inside the
# pinned toolchain image, where it is.

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR m68k)
set(AMIGA TRUE)

set(CMAKE_C_COMPILER m68k-amigaos-gcc)

# -m68020-60 avoids the integer instructions the 68060 lacks. The FPU is never
# required, so soft float is stated explicitly rather than left to the
# compiler's default (docs/proposal.md, "Toolchain").
set(CMAKE_C_FLAGS_INIT "-m68020-60 -msoft-float -noixemul")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-noixemul")

# Compiler checks must not need a working C runtime link.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)

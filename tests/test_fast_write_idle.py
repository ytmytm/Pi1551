#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Reproduce issue #6 through the production TCBM command and GPIO code."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SOURCES = [
    "tests/fast_write_idle_native.cpp", "tests/fatfs_posix.cpp",
    "tests/rtc_i2c_native.cpp", "src/tcbm_commands.cpp", "src/tcbm_bus.cpp",
    "src/tcbm2sd_protocol.cpp", "src/commands_base.cpp", "src/cbm_diskimage.cpp",
    "src/cbm_files.cpp", "src/DiskImage.cpp", "src/gcr.cpp", "src/prot.cpp",
    "src/options.cpp", "src/m6523.cpp",
]

with tempfile.TemporaryDirectory(prefix="pi1551-fast-write-") as temporary:
    card = Path(temporary)
    exe = card / "test-fast-write"
    env = dict(os.environ, UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1")
    subprocess.run(["gcc", "-O2", "-c", "src/lz.c", "-o", str(card / "lz.o")],
                   cwd=ROOT, check=True, env=env)
    subprocess.run([
        "g++", "-std=c++11", "-Ofast", "-g", "-DRPI3=1",
        "-DPI1551_NATIVE_TCBM_TEST", "-Wno-int-to-pointer-cast",
        "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
        "-ffunction-sections", "-fdata-sections", "-Isrc", "-Iuspi/include",
        *SOURCES, str(card / "lz.o"), "-Wl,--wrap=f_sync", "-Wl,--gc-sections", "-o", str(exe),
    ], cwd=ROOT, check=True, env=env)
    (card / "disk.d82").write_bytes(bytes(1066496))
    subprocess.run([exe, card], cwd=ROOT, check=True, env=env, timeout=60)
    # Track 1, sectors 0 and 1 are the only sectors written in this fixture.
    expected = bytearray(1066496)
    expected[:512] = bytes((i * 37 + 255) & 255 for i in range(512))
    expected[511] = 255
    assert (card / "disk.d82").read_bytes() == expected

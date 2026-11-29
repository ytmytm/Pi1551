#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check idle eligibility after fast activity and across timer wrap."""
import subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='pi1551-idle-') as temporary:
    exe=Path(temporary)/'idle'
    subprocess.run(['g++','-std=c++11','-Wall','-Wextra','-Werror','-Isrc','-Iuspi/include','tests/pi1551_idle_native.cpp','-o',exe],cwd=root,check=True)
    subprocess.run([exe],check=True)

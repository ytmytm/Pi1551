#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the private U0TEST fixture against the production Pi1551 backend."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
from vice_session import Session, read_symbols

root = Path(__file__).resolve().parents[1]
p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--image', type=Path, required=True)
p.add_argument('--vice-data', type=Path, required=True)
p.add_argument('--dos-rom', type=Path, required=True)
p.add_argument('--sd-delay-us', type=int, default=0)
p.add_argument('--idle-delay-us', type=int, default=1000)
a = p.parse_args()
out = root / 'build' / f'tcbm-blocks-vice-{a.sd_delay_us}-{a.idle_delay_us}'
out.mkdir(parents=True, exist_ok=True)
(out / 'result.json').unlink(missing_ok=True)
card = out / 'card'
card.mkdir(exist_ok=True)
original = a.image.read_bytes()
(card / 'TEST.D82').write_bytes(original)
prg, labels = out / 'host.prg', out / 'host.labels'
subprocess.run(['acme', '-f', 'cbm', '-l', labels, '-o', prg,
                root / 'tests/vice/tcbm_blocks_host.asm'], check=True)
session = Session(root / 'build/vice-browser/xplus4', a.vice_data, a.dos_rom, out,
                  env=dict(PI1551_TEST_ROOT=str(card),
                           PI1551_TEST_SD_DELAY_US=str(a.sd_delay_us),
                           PI1551_TEST_IDLE_DELAY_US=str(a.idle_delay_us)))
try:
    session.command(f'load "{prg}" 0')
    session.command('> $0700 00')
    session.run_until(0x7000, [read_symbols(labels)['finished']], seconds=60)
    marker = session.memory(0x700, 1)[0]
    screen = session.command('screen')
    assert marker == 0xa5 and 'ALL 64 TRIALS PASSED' in screen.upper(), screen
    assert 'RESTORE VERIFIED' in screen.upper(), screen
    assert (card / 'TEST.D82').read_bytes() == original
    result = dict(passed=True, trials=64, restored_image_identical=True,
                  sd_delay_us=a.sd_delay_us,
                  idle_delay_us=a.idle_delay_us,
                  image_sha256=hashlib.sha256(original).hexdigest(),
                  hardware_timing=False)
    (out / 'result.json').write_text(json.dumps(result, indent=2) + '\n')
    print('PASS U0TEST: all 64 trials, restore verified, entire image byte-identical')
except Exception:
    registers = out / 'last-registers.txt'
    if registers.exists():
        print(registers.read_text())
    raise
finally:
    session.close()

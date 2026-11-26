# Parobek with D64 fast hooks

These tests extend `PI1551-D64-FAST-HOOKS.md` using the current sources from
`/mnt/batibat/Maciejdev/plus4/burstcart/parobek/plus4-burstcart/src/`.
Both cartridge ROMs were assembled from a temporary copy of that directory;
the neighboring source tree and its existing binaries were not changed.
The 1551 uses this repository's `sdcard/dos1551-ram.bin` with RAMBOard enabled.
No production firmware changes were needed for these tests.

## What is exercised

VICE loads the freshly assembled 32 KiB cartridge into C1, chooses startup
option 3, and must install Parobek's LOAD vector at `$064C`. Breakpoints in
the freshly generated ACME labels verify the selected receiver and C1 bank.
The first application PRG is loaded through the real KERNAL LOAD vector,
not deposited into memory. Its complete payload must match the disk file.

For this D64/RAMBOard setup, Parobek chooses its **RAMBOard/HypaRAM loader**,
not its TCBM2SD receiver and not the KERNAL fallback. The TCBM2SD-patched
games subsequently issue their own U0 requests; those are handled by our
new hooks. These are separate paths and both are checked.

| Test | VIA | CPLD | Verified scope |
| --- | --- | --- | --- |
| Original Giana Sisters | PASS | PASS | Unpacked intro `$E00E`; same RAM hash as the prior no-cartridge reference |
| TCBM2SD Giana Sisters | PASS | PASS | Same intro/hash, actual U0 hook calls |
| Original Turbo Outrun | PASS | PASS | Intro `$A0C6`; same RAM hash as the prior reference |
| TCBM2SD Turbo Outrun | PASS | PASS | Same intro/hash, actual U0 hook calls |
| Original GEOS | PASS | PASS | Desktop `$C2F6`; empty stock drive 9 enabled for its unbounded probe |
| TCBM2SD GEOS | PASS | PASS | Desktop `$C2F6`, live image block reads and exact BAM bytes |
| Embedded Parobek browser | PASS | PASS | SYS1578, fast `$70` directory, matrix Down/Return, selected test PRG through Parobek RAMBOard LOAD, BASIC RUN marker `$0710=$5A` |
| Interleaved transfers | PASS | PASS | Parobek LOAD before/between/after U0 filename, `$70` file and `$70` directory; exact data and preserved resident code/vector |

Game coverage is startup/intro, not every level. GEOS coverage is startup
and desktop, not editing/saving every document type. The original and
patched variants are checked separately against their prior memory hashes.

The embedded browser is launched from Parobek's ROM with SYS1578; it is not
replaced with an external BOOT.T2SD. Its selected-file LOAD uses Parobek's
RAMBOard path, while its directory uses the intercepted `$70` protocol.
Both LOAD vector and resident instructions `$064C`–`$06EA` must survive.

## Test receiver corrections

The independent handshaking test previously used `$FA/$FB` as a receive
pointer. `$FB` is the KERNAL ROM-bank selector and cannot be overwritten
while testing an installed cartridge. It now uses the ordinary LOAD pointer
`$9D/$9E`.

A second detail appears after the RAMBOard loader returns: its last EOI
status can still be visible while the drive finishes its ROM tail. A new
KERNAL device-presence probe at that instant reports device-not-present.
The same immediately-after-return state was reproduced with stock VICE:
`FEF1=03, FEF2=40`, subsequently returning to `FEF1=00, FEF2=C0` without
changing the program or issuing another command. The independent receiver
therefore waits for status 0 and ACK high before its next OPEN. This is a
bus-readiness check, not a fixed delay or a firmware workaround.

## Reproduce

Use the same built native-backend VICE and matching data as in the D64 hook
document. The VICE build must support complete 32 KiB C1 images. BurstCart
hardware emulation is disabled (`-burstcart 0`): these cases use the 1551
TCBM interface, not the VIA/CPLD burst cable. The host CPU is the stock 8501.

```sh
python3 tools/build_parobek_test_roms.py --source "$PAROBEK_SRC"
python3 tools/test_d64_compat.py --cart-rom build/parobek-roms/parobek-via.bin --label parobek-giana-fast --image "$TCBM/Nowy folder/games/giana_sisters-tcbmfast.d64" --checkpoint e00e --vice-data "$VICE_DATA" --dos-rom sdcard/dos1551-ram.bin --c1541 "$VICE_BUILD/src/c1541"
python3 tools/test_parobek_transfers_vice.py --cart-rom build/parobek-roms/parobek-via.bin --label parobek-via-transfers --vice-data "$VICE_DATA" --dos-rom sdcard/dos1551-ram.bin --c1541 "$VICE_BUILD/src/c1541"
```

Repeat with `parobek-cpld.bin`. Other application paths/checkpoints are in
the D64 hook document; original GEOS also needs `--second-drive`.

For the embedded browser, first create the disposable BOOT.T2SD/SAVED test
image using `tools/test_d64_browser_vice.py` as documented there, then run:

```sh
python3 tools/test_parobek_browser_vice.py --cart-rom build/parobek-roms/parobek-via.bin --label parobek-via-browser --image build/d64-browser-fixture/browser.d64 --vice-data "$VICE_DATA" --dos-rom sdcard/dos1551-ram.bin
```

The ROM builder records input and output hashes and checks source immutability.
Application runs record cartridge hash, active LOAD vector, dispatch path,
boot payload size and execution checkpoint. Build folders retain monitor
transcripts and screenshots. `PI1551-PAROBEK-RESULTS.json` contains compact
results without redistributing cartridge ROMs or application images.

Cycle counts in this compatibility matrix are diagnostic counters. The
separate [paired cycle benchmark](PI1551-D64-BENCHMARK.md) measures equal
file transfers and original/patched game startup.
These are native functional tests, not Raspberry Pi GPIO timing or physical
VIA/CPLD cartridge measurements.

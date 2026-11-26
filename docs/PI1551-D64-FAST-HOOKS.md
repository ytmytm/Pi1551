# TCBM2SD hooks in full D64 emulation

The `feature/d64-emulation-fastloader-hooks` branch builds on the browser
backport (`f862b75`). D64 remains a running 1551 CPU/TPI/GCR mechanism. Only
recognized TCBM2SD transfers temporarily borrow the browser protocol engine.
The ROM images themselves are unchanged.

## ROM contract

`src/Pi1551FastHooks.cpp` owns the hooks and checks the dispatch, secondary
receive and return-epilogue byte signatures before using ROM addresses.
The shipped CBM DOS, RAMBOard DOS, Super DOS and Super DOS RAM ROMs pass the
signature and transparency tests.

- At `$C0C0`, a command-channel UNLISTEN can expose a complete binary U0
  request. `$C071` has already flushed the pending last byte through `$C0F6`,
  including its acknowledgement. Private loaders can immediately lower DAV
  for fast data. Waiting for the UNLISTEN edge a second time misses it.
- `$C230` mirrors ordinary file OPEN names for a subsequent fast TALK and
  supplies the later U0 fallback. A valid `U0>` is translated to the native
  `%8`/`%9` command; the ROM changes DOS state and DEV itself. Unknown/malformed
  U0, M-W and M-E remain ROM operations. Filename OPEN is never parsed as a
  command-channel U0 request.
- At `$C0E4`, TALK secondaries `$70`–`$7f` complete the secondary handshake,
  perform the fast transfer, restore the skipped TAY and continue at `$C143`.
  The ROM completes its real RTS. Jumping straight to the idle loop leaks a
  JSR frame and eventually corrupts GEOS's repeated block requests.
- U0 returns through `$C27E`, consumes the ready command and resets the
  ROM BAM-write control flag, matching the command prologue/exit path.
- At the status-generator RTS (`$E844`), a generated 73 response gains
  ` TCBM2SD`. Its existing CBM DOS/TDISK prefix, code, track/sector suffix,
  first-byte latch and output pointer are preserved. The extension cannot
  overwrite the following BAM flag. BOOT.T2SD can discover the capability.

Earlier experiments are recorded in `34295c4` (ROM unwinding), `76938b8`
(sector writes) and `b2c49f7` (revert). The decoded GCR writer is adapted from
`76938b8`; the handoff is qualified again using the current protocol engine.

## Live image and writes

Every handoff reads the inserted `DiskImage`, including unsaved GCR changes,
through a decoded-sector callback. It does not reopen a stale on-card D64.
Block reads advance across tracks. Block writes collect exactly 256 bytes,
replace the GCR data block with its checksum, and mark the image/track dirty
for the ordinary flush path. An incomplete sector is discarded. Read-only
images reject writes. Native tests cover readback, checksum, cross-track
writes, an aborted partial sector, bounds and protection.

The callback interface is also available for decoded G64 sectors; this
change's application compatibility matrix qualifies standard 35-track D64
fixtures. It does not qualify protected/custom G64 layouts.

## Verification

VICE supplies the Plus/4 CPU, TED, KERNAL, host TPI and keyboard. A separately
linked executable substitutes the production Pi1551 CPU, memory, TPI, GCR
mechanism, hooks, commands and GPIO interface for drive 8. FatFs uses a POSIX
adapter. The original VICE executable and neighboring repositories are never
modified. Private application images, extracted PRGs, RAM captures and
screenshots stay under ignored/untracked `build/`, not in Git.

The adapter yields once per emulated drive CPU cycle. During a synchronous
GPIO fast transfer it yields at timer reads, rather than artificially
inserting a CPU cycle at every GPIO sample. These are native functional
checks, not ARM execution or measurements of Raspberry Pi GPIO timing.
No physical-hardware test is claimed.

The additional [Parobek VIA/CPLD matrix](PI1551-PAROBEK-TESTS.md) uses the
current cartridge sources with the RAMBOard drive ROM. In those tests even
the initial boot file goes through the installed Parobek LOAD vector.

| Test | Result / actual scope |
| --- | --- |
| Stock DOS and RAMBOard DOS | Ordinary LOAD and full directory; U0 filename, OPEN/TKSA `$70` file, `$70` directory, U0 start track/sector; ordinary ROM LOAD and directory again after all four fast transfers |
| Transfer data | 56,003-byte fast file matches completely; 4,418-byte fast listing includes the last of 130 extra files; ordinary 1,025-byte payload matches |
| Giana Sisters, original and TCBM2SD | Both execute unpacked intro `$E00E`; RAM `$4000`–`$7fff` SHA-256 is identical; original also passes with hooks disabled and with stock VICE |
| Turbo Outrun, original and TCBM2SD | Both execute intro `$A0C6`; the same RAM range has identical SHA-256 |
| GEOS TCBM2SD | Desktop/main loop `$C2F6`, visible directory/icons; captured BAM at `$8200` matches image sector 18/0 exactly |
| GEOS original | Desktop/main loop `$C2F6` with hooks enabled; an empty second 1551 at #9 permits its unbounded device probe to finish |
| BOOT.T2SD | Browser displays its D64 directory, receives real matrix Down/Return, fast-loads a selected test PRG using `$70`, and BASIC RUN reaches `$2005` with marker `$0710 = $5a` |
| ROM guards | Four shipped ROM variants; status/track/sector preservation, ordinary OPEN, M-W/M-E, malformed U0, U0>, altered ROM signature |
| Native regressions | 17 protocol tests; GCR/decoded-sector read/write tests with ASan/UBSan |

Game checks above qualify startup/intro, not every level or a complete game.
GEOS qualifies startup/desktop and block reads; native tests independently
qualify the live-sector writer. The initial boot PRG is monitor-deposited;
subsequent application loads and all protocol-test transfers use the bus.

### Original GEOS bootstrap

`geos/geos_3_53.d64` contains a multi-line BASIC bootstrap saved at `$4001`.
It must be relocated/relinked at the initial BASIC start (`$1001`) as LOAD
with secondary 0 would do. Its GRAPHIC statement then moves it to `$4001`.
Jumping to the first SYS found in the file is incorrect: that SYS belongs
to a conditional warm restart. The runner executes BASIC RUN instead.

With only drive 8 present, this original GEOS blocks probing drive 9 (for
example at `$0CB7`), including with stock VICE. The neighboring repository's
`geos/disasm-efforts.txt` documents the same problem. `--second-drive`
enables an empty stock 1551 at #9; drive 8 still runs our actual backend.
The original image/program is not patched for the test. Stock VICE with
that same two-drive setup also reaches the desktop.

The [cycle benchmark](PI1551-D64-BENCHMARK.md) compares identical file
transfers and original/patched game startup using monitor counters.

## Reproduce

Prerequisites: host GCC/G++, ACME, Python 3, a built VICE xplus4/c1541 and
matching VICE data. Pass their paths explicitly:

```sh
python3 tools/build_browser_vice_test.py --emulation --vice-build "$VICE_BUILD"
python3 tests/test_d64_hooks.py sdcard/dos1551.bin sdcard/dos1551-ram.bin sdcard/super_dos_1551.rom sdcard/super_dos_ram.bin
python3 tests/test_d64_sector_io.py
python3 tests/test_tcbm2sd_protocol.py
python3 tools/test_browser_vice.py --emulation --vice-data "$VICE_DATA" --dos-rom sdcard/dos1551.bin --c1541 "$VICE_BUILD/src/c1541"
python3 tools/test_browser_vice.py --emulation --vice-data "$VICE_DATA" --dos-rom sdcard/dos1551-ram.bin --c1541 "$VICE_BUILD/src/c1541"
```

For private fixtures, `TCBM` denotes the root of `kicad-tcbm2sd`:

```sh
python3 tools/test_d64_compat.py --label giana-fast --image "$TCBM/Nowy folder/games/giana_sisters-tcbmfast.d64" --checkpoint e00e --vice-data "$VICE_DATA" --dos-rom sdcard/dos1551.bin --c1541 "$VICE_BUILD/src/c1541"
python3 tools/test_d64_compat.py --label geos-fast --image "$TCBM/Nowy folder/geos/geostcbm.d64" --boot geos --checkpoint c2f6 --vice-data "$VICE_DATA" --dos-rom sdcard/dos1551.bin --c1541 "$VICE_BUILD/src/c1541"
python3 tools/test_d64_compat.py --label geos-original --second-drive --image "$TCBM/geos/geos_3_53.d64" --boot 'geos 3.53' --checkpoint c2f6 --vice-data "$VICE_DATA" --dos-rom sdcard/dos1551.bin --c1541 "$VICE_BUILD/src/c1541"
python3 tools/test_d64_browser_vice.py --boot-t2sd "$TCBM/Nowy folder/loader/boot.t2sd" --vice-data "$VICE_DATA" --dos-rom sdcard/dos1551.bin --c1541 "$VICE_BUILD/src/c1541"
```

Other matrix entries use the same compatibility runner:

| Fixture relative to `TCBM` | Checkpoint |
| --- | --- |
| `Nowy folder/games/giana_sisters/giana_sisters.d64` | `e00e` |
| `Nowy folder/games/turbo_outrun/turbo_outrun.d64` | `a0c6` |
| `Nowy folder/games/turbo_outrun-tcbmfast.d64` | `a0c6` |

`--no-hooks` supplies the negative control; `--stock-vice "$VICE_BUILD/src/xplus4"`
supplies the independent reference. Allow the default 600-second watchdog:
native full GCR emulation is much slower than stock VICE. A run without
`--checkpoint` is a diagnostic capture and deliberately reports `passed:false`.
`--key row,col` injects a physical matrix key after the first checkpoint;
`--after-checkpoint` requires a further execution checkpoint.

The [DOS compatibility regression](PI1551-DOS-COMPATIBILITY.md) additionally
checks address changes and transfers at device 9.

Each completed run saves its source/boot hashes, memory hash, checkpoint,
monitor transcript, screenshot and native-vs-stock identity in its build
folder. Source image hashes are checked before/after; tests operate on copies.
`docs/PI1551-D64-FAST-RESULTS.json` retains the compact application evidence
without redistributing those images.

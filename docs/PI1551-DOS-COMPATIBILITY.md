# DOS address and text compatibility regression

## U0> in full emulation

The old hook deliberately passed `U0>` to the DOS ROM. The stock 1551 ROM
interprets U0 as a user-command-table operation; it does not implement the
TCBM2SD address-change extension. In VICE the request left the drive at #8.

A valid `U0>` plus binary 8/9 is now rewritten at the guarded command entry
`$C230` into `%8`/`%9`, the native 1551 device-change command. The actual ROM
updates `$66` and TPI DEV, preserving its return path and bus handshake.
The fast transfer engine borrows the current DOS address during a handoff;
it does not change the configured browser address.

The opt-in `PI1551_TEST_DYNAMIC_DEVICE` adapter routes the emulated GPIO DEV
output to the appropriate VICE host paddle. It enables both host windows but
runs one physical drive backend, rather than a second responding stock drive.
The default two-drive setup used by the GEOS tests is unchanged.

`tools/test_d64_device_vice.py` tests both the native `%9`/`%8` control and U0>:
change 8→9, read status, ROM LOAD and byte-compare a 129-byte file, U0 fast
LOAD and TKSA $70 LOAD at #9 (including the PRG address bytes), change 9→8,
then another status read and ROM LOAD. All four shipped ROMs passed: CBM DOS,
RAMBOard DOS, Super DOS and Super DOS RAM. This is functional emulation
coverage; GPIO electrical timing remains a physical-hardware TODO.

## CR handling

Pico-1551 commit `e53ee12` ("Align native DOS file commands with 1551")
introduced `dos_text_length` in `firmware/pico/host_files.cpp`.
The 1551 ROM routine `$C39D` checks for CR at the last **or penultimate**
byte. Pi1551 previously stripped trailing CR only, so `CHECK\rX` remained
an invalid filename. The native regression failed before the fix.

Pi1551 now applies that rule to DOS text commands, OPEN filenames and the
emulation OPEN mirror used by TKSA $70. Existing repeated trailing-CR
acceptance is retained. Binary M-*, P, U0 and clock/partition payloads keep
their bytes, including `$0D`. SD2IEC extension text keeps its existing
trailing-CR convention rather than inheriting native DOS's penultimate rule.
Directory responses remain tokenized BASIC lines with NUL terminators;
this change concerns incoming text, not extra CR bytes in listings.

`tests/test_browser_text.py` exercises the production classes against FAT
and VICE-created D64/D71/D80/D81/D82 images. It checks absent CR, CR, CR+byte
and repeated CR, actual file payloads, directory responses and rename.
D71/D80/D81/D82 also exercise `N0:CLEAR\rX` and verify the resulting header
and empty directory. D64 formatting stays a full-emulation ROM operation.
Binary command lengths and the emulation filename mirror are also checked.

`tools/test_browser_text_vice.py` uses real KERNAL OPEN/LOAD through the
browser GPIO adapter: no CR, CR and CR+byte on FAT/D71/D80/D81/D82 (15 cases).
Each checks file LOAD, directory LOAD, RENAME and LOAD of the renamed file.
FAT directory filtering is checked; mounted-image directory filtering is
currently missing and is recorded separately in the TODO.

## Reproduce

Set `VICE_BUILD` to the existing VICE build and `VICE_DATA` to matching data.
All fixtures are generated in temporary/build directories.

```sh
python3 tools/build_browser_vice_test.py --emulation --vice-build "$VICE_BUILD"
python3 tests/test_browser_text.py --c1541 "$VICE_BUILD/src/c1541"
python3 tests/test_d64_hooks.py sdcard/dos1551.bin sdcard/dos1551-ram.bin sdcard/super_dos_1551.rom sdcard/super_dos_ram.bin
python3 tests/test_tcbm2sd_protocol.py
python3 tools/test_d64_device_vice.py --label cbm --vice-data "$VICE_DATA" --dos-rom sdcard/dos1551.bin --c1541 "$VICE_BUILD/src/c1541"
# Repeat with dos1551-ram.bin, super_dos_1551.rom and super_dos_ram.bin.
python3 tools/build_browser_vice_test.py --vice-build "$VICE_BUILD"
python3 tools/test_browser_text_vice.py --vice-data "$VICE_DATA" --dos-rom sdcard/dos1551.bin --c1541 "$VICE_BUILD/src/c1541"
make -j4 RASPPI=3
```

Device runs retain `monitor.json`, `vice.log`, host programs/labels and
`result.json` under `build/d64-device/<label>`. Browser CR cases retain the
same evidence under `build/browser-text-vice/`. Compact results are retained
in [PI1551-DOS-COMPATIBILITY-RESULTS.json](PI1551-DOS-COMPATIBILITY-RESULTS.json).

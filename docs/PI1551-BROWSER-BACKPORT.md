# Browser image I/O backport from pico-1551

Source audit: pico-1551 snapshot `e5dadbf`, 26 November 2026. The relevant
history includes `16f8046` (SAVE and sequential writes), `6c6c16d` (PETSCII
names), `35011be` (BAM free blocks), `e53ee12` (DOS commands), `d25567f`
(validate), and `1f29bd3` (format). The implementation keeps Pi1551's existing
TCBM and GPIO code and adapts the sector writer and transaction pattern from
pico-1551. It does not import the Pico CPU, platform, storage or OLED engine.

## Behavior

- Browser SD files and D71/D80/D81/D82 containers support normal KERNAL
  transfers and TCBM2SD fast file/directory transfers, including immediate
  `U0` filename requests.
- SAVE and OPEN/PRINT#/CLOSE create PRG, SEQ and USR files in containers.
  OPEN/INPUT#/GET#/CLOSE can read them. Secondary 1 defaults to PRG write;
  other file channels default to read. Explicit `,S,W`, `,S,R`, `,P,W`,
  `,U,W` and `,W` are accepted. REL records and append are unsupported.
- UNLISTEN/UNTALK end a bus transfer while leaving an ordinary sequential
  channel open. TALK resumes the current read position. CLOSE owns the file
  lifetime. SAVE closes its write transaction when its transfer finishes.
- Each image read channel owns its sector buffer, so another channel or a
  directory read cannot overwrite unread file data.
- Directory transfers retain the complete listing instead of silently
  truncating it at the former 4096-byte capture limit.
- Image R/S/V/N operations use the same sector writer as SAVE, with the
  format-specific BAM layouts from pico-1551. D64/G64 sector emulation and
  its pending fastloader issues remain separate from this backport.

## Image transactions

A write or directory edit first clones the image beside its original path.
The completed clone replaces the original only after the file has been
closed successfully. The previous image is renamed to a backup while the
replacement is installed. If replacement fails, the code attempts to restore
that backup. Existing recovery files block a new transaction rather than
being overwritten. One image writer is allowed at a time; additional write
channels receive NO CHANNEL. Write protection applies to these operations.

The suffixes are `.p1551.tmp` and `.p1551.bak`. An interrupted operation may
leave these files for manual recovery. This rename sequence does not promise
power-loss atomicity for an SD card or its FAT filesystem.

## Micro Illustrator findings

The pico-1551 investigation identified two distinct issues:

1. An uppercase ASCII `PIC.` prefix on FAT can be rendered as shifted
   PETSCII. Micro Illustrator compares that prefix byte for byte and omits
   such a file from its index. `Lowercase ON` makes both original picture
   samples visible. Explicit loading can still work without that setting.
2. Micro Illustrator's initialization overwrites Parobek's resident bank
   byte at `$0640`, while its LOAD vector still points to `$064C`. This can
   cause Bad Load through the resident fastloader on FAT and native images.
   Issue `@Q` in BASIC before starting the application to restore stock LOAD.
   Restoring the bank byte also isolated the cause in the Pico investigation;
   this is a host RAM collision, outside the drive's protocol implementation.

The regression harness invokes the application's actual initialization,
SAVE, picture index, LOAD/header checks and Delete routines with monitor
input. Application binaries and pictures remain external, private fixtures.
The harness accepts their paths explicitly; it does not embed or publish
application code, ROMs or memory dumps.

## Reproduce

See [BUILD.md](../BUILD.md#browser-and-writable-image-regressions). The checks
are deliberately split:

- `test_tcbm2sd_protocol.py`: protocol decoding, edge ordering, image geometry
  and existing block I/O regressions.
- `test_cbm_image_io.py`: production image API with ASan/UBSan, transaction
  publication and rollback after injected write/rename failures, write
  protection, PRG/SEQ, interleaved readers with directory reads, and R/S/V.
- `test_cbm_writer_vice.py`: PRG/SEQ/USR payloads, directory extension and BAM
  counts verified using VICE c1541. Validate and quick/full format are checked
  byte for byte against c1541, including supported error maps.
- `test_browser_vice.py`: actual Plus/4 KERNAL against Pi1551 browser,
  protocol and GPIO code. Generated fixtures cover SAVE/LOAD, sequential
  read/write with bus release between operations, directories larger than
  4 KB, and 56003-byte fast file transfers through both secondary `$70` and
  immediate U0. Optional private fixtures add Micro Illustrator and samples.

VICE is relinked with a cooperative MMIO adapter; the original executable and
source tree are retained. Storage calls in this adapter use the POSIX FatFs
test adapter. It does not model physical SD delays, Raspberry Pi GPIO timing,
multicore scheduling or real hardware electrical behavior. These are functional
regressions, not a physical Pi1551 qualification.

Generated logs, monitor transcripts, disposable images and JSON results are
under `build/`. No physical Pi1551 test is claimed by this backport.

## Recorded validation, 26 November 2026

| Source | KERNAL SAVE and sequential I/O | 56003-byte U0 / `$70` | >4 KB directory | Micro Illustrator save/index/load/delete + two samples | U0 track/sector |
| --- | --- | --- | --- | --- | --- |
| SD directory | PASS | PASS | PASS | PASS | n/a |
| D71 | PASS | PASS | PASS | PASS | PASS |
| D80 | PASS | PASS | PASS | PASS | PASS |
| D81 | PASS | PASS | PASS | PASS | PASS |
| D82 | PASS | PASS | PASS | PASS | PASS |

Both P1 and PIC2 remain in the application's valid picture index after
TEST is deleted. The Micro Illustrator runs use stock KERNAL LOAD and
Lowercase ON. The Parobek RAM collision above is carried over from the
source investigation; this report does not claim a new Parobek ROM or
physical hardware qualification.

Also passed: 17 protocol tests; ASan/UBSan image transactions and channel
interleaving on D64/D71/D80/D81/D82; c1541 payload/BAM/validate/format oracle
checks on D71/D80/D81/D82; native host buffer retry/flush tests; native
SD2IEC/CD/clock/listing tests; GPIO differential checks; clean Raspberry Pi 3
firmware build; `git diff --check`. The code graph was rebuilt.

The broader OLED test runner stops at existing RTC UI link dependencies
(`m_TCBM_Commands`, wall-clock methods and `OledKernel*RTC` hooks) in its
FatFs storage fixture. That fixture and Pi1551Oled.cpp were not changed by
this backport. The relevant host-file and SD2IEC tests were built and run
separately with ASan/UBSan. See `build/oled-native.log` for the link failure.

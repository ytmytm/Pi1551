# D64 loader cycle benchmark

Measured in the VICE remote monitor using `stopwatch reset` and execution
breakpoints. Each configuration/variant uses three independent emulator sessions. Ratios are
baseline median divided by fast median, not wall-clock execution times.
The measured arrays and hashes are in `PI1551-D64-BENCHMARK.json` and,
for the additional plain-drive matrix, `PI1551-D64-PLAIN-BENCHMARK.json`.

## Identical 16 KiB file

Every method uses the same D64 bytes (SHA-256
`fadc40eaf768d047940ff0b8154fff5b8b12335c653766ae84f017f91fe8fbeb`)
and the same PRG: a two-byte `$1000` load address plus 16,384 payload bytes.
Every trial compares all payload bytes with the generated source.

All methods run with TED display blank, the single-clock override cleared,
and host interrupts disabled. Drive interrupts remain emulated. An identical
UI/status initialization precedes the measurement in each fresh session.
The timer starts at `measure_start` before SETNAM/SETLFS and includes file
lookup, transfer, channel cleanup and waiting for status 0/ACK high. It ends
at `measure_done`. Initial cartridge startup and device initialization are
outside this interval. The same reference receiver is used for U0 and `$70`.

| Drive ROM / host loader | Median cycles | Minimum–maximum | Gain over KERNAL LOAD with the same drive ROM |
| --- | ---: | ---: | ---: |
| CBM DOS: KERNAL LOAD | 32,892,134 | 32,892,134–32,892,134 | 1.00× |
| CBM DOS: U0 filename | 1,027,519 | 1,027,519–1,027,519 | 32.01× |
| CBM DOS: OPEN/TKSA `$70` | 2,192,733 | 2,192,733–2,192,733 | 15.00× |
| CBM DOS: Parobek VIA LOAD (no RAMBOard) | 13,102,032 | 13,102,032–13,102,032 | 2.51× |
| RAMBOard DOS: KERNAL LOAD | 17,629,529 | 17,629,529–17,629,529 | 1.00× |
| RAMBOard DOS: U0 filename | 1,027,783 | 1,027,783–1,027,783 | 17.15× |
| RAMBOard DOS: OPEN/TKSA `$70` | 2,885,731 | 2,885,731–2,885,731 | 6.11× |
| RAMBOard DOS: Parobek VIA LOAD | 4,298,891 | 4,264,388–4,335,400 | 4.10× |

The `$70` measurement includes the ordinary ROM OPEN before the accelerated
stream; immediate U0 bypasses that part. These are complete operations, not
just the inner byte receiver. Parobek's measured dispatch must enter its
RAMBOard/HypaRAM path in C1; the LOAD vector alone is not sufficient evidence.
All U0 and `$70` trials also require the corresponding production hook log.

## Games

Game measurements use Parobek VIA built from the supplied current source,
the RAMBOard drive ROM, and the original/TCBM2SD images from `kicad-tcbm2sd`.
The initial boot PRG is loaded through Parobek and byte-compared with the
image. A separate counter then measures `g $100D` to the same execution
checkpoint in the intro: `$E00E` for Giana Sisters, `$A0C6` for Turbo Outrun.
That interval includes the application's subsequent asset loading and
unpacking. All six runs of each game must produce an identical SHA-256 for
RAM `$4000`–`$7FFF`. This is startup-to-intro coverage, not complete gameplay.

| Game | Original median cycles | TCBM2SD median cycles | Gain |
| --- | ---: | ---: | ---: |
| Giana Sisters: bootstrap to intro | 40,871,932 | 9,052,431 | 4.52× |
| Giana Sisters: initial LOAD + bootstrap | 43,210,984 | 11,093,078 | 3.90× |
| Turbo Outrun: bootstrap to intro | 33,548,622 | 9,327,829 | 3.60× |
| Turbo Outrun: initial LOAD + bootstrap | 35,704,132 | 11,340,050 | 3.15× |

The latter rows add the preceding measured initial PRG LOAD to each trial,
then take the median of those sums. Device UI initialization and BASIC
command entry are excluded. The monitor performs no CPU instructions
between the measured LOAD return and `g $100D`, so its pauses add no cycles.

Ranges for the bootstrap-only interval:

- Giana Sisters: original 40,871,932–41,247,113; patched 9,052,431–9,065,443 cycles.
- Turbo Outrun: original 33,548,622–34,208,319; patched 9,327,829–9,340,828 cycles.

## Without RAMBOard, then without Parobek

The additional matrix uses the unmodified 16 KiB `sdcard/dos1551.bin`.
The native backend sets RAMBOard off for this ROM. The first configuration
retains Parobek VIA; its initial LOAD must select `HypaRAM_load` with the
plain-drive code-upload path rather than the RAMBOard ROM receiver. The
second configuration attaches no Parobek cartridge and must use ordinary
KERNAL LOAD for the initial PRG as well.

Both configurations use the same images and intro checkpoints as above,
with three fresh sessions per original/patched image. The initial PRG is
loaded over the bus (`--kernal-boot`), not monitor-deposited. Thus the totals
include the cost of the first KERNAL LOAD in the no-cartridge case. The new
raw samples and source hashes are in `PI1551-D64-PLAIN-BENCHMARK.json`.

| Configuration | Game | Original total cycles | TCBM2SD total cycles | Gain |
| --- | --- | ---: | ---: | ---: |
| Parobek, no RAMBOard | Giana Sisters | 45,736,315 | 14,080,793 | 3.25× |
| Parobek, no RAMBOard | Turbo Outrun | 37,269,122 | 13,402,992 | 2.78× |
| No Parobek, no RAMBOard | Giana Sisters | 50,040,043 | 18,384,520 | 2.72× |
| No Parobek, no RAMBOard | Turbo Outrun | 40,221,266 | 16,390,704 | 2.45× |

Totals are medians of initial PRG LOAD plus bootstrap-to-intro cycles,
with the same boundaries as the RAMBOard/Parobek totals above. All 24 new
application trials match the corresponding prior intro memory hash.
The patched trials each exercise U0; the originals use their own loader.

The patched bootstrap interval remains about 9.04–9.06 million cycles for
Giana and 9.29–9.33 million for Turbo. The lower total acceleration without
Parobek comes mainly from the slower initial KERNAL LOAD, not a requirement
for either add-on in the U0 hook. The earlier plain-ROM file rows already
measure U0 and `$70` without RAMBOard or a cartridge.

## Model and limits

All timings use the same relinked VICE executable with the actual Pi1551
CPU/TPI/GCR mechanism and hook/protocol code. Here “KERNAL LOAD” means the
unmodified loader protocol running against that backend; it is not a
comparison between two different VICE drive cores.

The native adapter skips the ROM motor-spinup delay in all configurations,
as in the functional tests. Its timer/GPIO cooperation determines virtual
handshake timing. Synchronous native C++ work, including decoded-sector
lookup, is not charged as emulated ARM execution time. These numbers therefore
establish acceleration in this VICE model; they are not measured Raspberry
Pi/GPIO performance or hardware transfer rates.

## Reproduce

Build the native VICE backend and, for Parobek cases, the cartridge ROMs
as described in `PI1551-D64-FAST-HOOKS.md` and `PI1551-PAROBEK-TESTS.md`.

```sh
python3 tools/benchmark_d64_vice.py --label stock-kernal --mode kernal --vice-data "$VICE_DATA" --dos-rom sdcard/dos1551.bin --c1541 "$VICE_BUILD/src/c1541"
python3 tools/benchmark_d64_vice.py --label stock-u0 --mode u0 --vice-data "$VICE_DATA" --dos-rom sdcard/dos1551.bin --c1541 "$VICE_BUILD/src/c1541"
python3 tools/benchmark_d64_vice.py --label stock-70 --mode 70 --vice-data "$VICE_DATA" --dos-rom sdcard/dos1551.bin --c1541 "$VICE_BUILD/src/c1541"
```

Repeat with `sdcard/dos1551-ram.bin` and distinct `ram-*` labels. The Parobek
row additionally uses `--cart-rom build/parobek-roms/parobek-via.bin` with
`--mode kernal`.

```sh
python3 tools/benchmark_d64_games.py --game giana_sisters --tcbm-root "$TCBM" --cart-rom build/parobek-roms/parobek-via.bin --vice-data "$VICE_DATA" --dos-rom sdcard/dos1551-ram.bin --c1541 "$VICE_BUILD/src/c1541"
python3 tools/benchmark_d64_games.py --game turbo_outrun --tcbm-root "$TCBM" --cart-rom build/parobek-roms/parobek-via.bin --vice-data "$VICE_DATA" --dos-rom sdcard/dos1551-ram.bin --c1541 "$VICE_BUILD/src/c1541"
```

Default repeat count is three. JSON results, exact monitor transcripts,
breakpoint labels and memory captures remain in `build/d64-benchmark/` and
`build/d64-compat/benchmark-*`.

For the plain-drive game comparisons, use unique output labels:

```sh
python3 tools/benchmark_d64_games.py --game giana_sisters --label plain-parobek-giana --tcbm-root "$TCBM" --cart-rom build/parobek-roms/parobek-via.bin --vice-data "$VICE_DATA" --dos-rom sdcard/dos1551.bin --c1541 "$VICE_BUILD/src/c1541"
python3 tools/benchmark_d64_games.py --game giana_sisters --label plain-stock-giana --tcbm-root "$TCBM" --vice-data "$VICE_DATA" --dos-rom sdcard/dos1551.bin --c1541 "$VICE_BUILD/src/c1541"
```

Repeat with `--game turbo_outrun` and the corresponding `*-turbo` labels.
For the plain-drive Parobek file measurement, use `--dos-rom sdcard/dos1551.bin`
and `--cart-rom build/parobek-roms/parobek-via.bin` with the file runner's
`--mode kernal`.

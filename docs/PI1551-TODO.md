# Remaining work

- Qualify the browser/image backport and D64 TCBM2SD hooks on physical Raspberry Pi
  GPIO: original and patched games, GEOS, BOOT.T2SD and Micro Illustrator;
  file reads/writes and transfers with/without RAMBOard and Parobek.
  Native VICE results do not qualify electrical timing. In particular, retest
  Turbo Outrun past the USA map with the default `fastloadByteDelayUs = 32`, and verify
  fast requests restart the five-second idle-sleep holdoff.
- Large cleanup: remove unused 1541/1581 code and debug HDMI output.
- Consider a persistent `options.txt` / OLED setting for disk-image listing mode.
  Runtime selection already exists: `XI0` lists images as files, `XI1` as DIR
  (the default), `XI2` as both. `DisableSD2IECCommands` / OLED “SD2IEC Cmds.”
  controls extended commands globally, not this individual setting.
- Add directory-query filtering inside mounted images: `$:pattern` currently
  returns their complete directory; FAT queries already filter entries.
- Consider automatic image fliplists and completing encoder/long-press control
  of actions currently assigned to buttons 4/5.
- HAT noise investigation: assess the old 100R resistor proposal before making
  hardware changes; the old note called these “parallel” resistors.
- Wi-Fi / OTA / downloads: retained as a wishlist item, **not planned**.
  Original reference: https://github.com/pottendo/pottendo-Pi1541.

# Verification and implementation references

- [Browser backport](PI1551-BROWSER-BACKPORT.md): D71/D80/D81/D82 SAVE,
  sequential OPEN read/write, directory browsing, image edits, Micro Illustrator.
- [D64 hooks](PI1551-D64-FAST-HOOKS.md) and
  [Parobek tests](PI1551-PAROBEK-TESTS.md): U0/$70 and original/patched programs.
- [Cycle benchmarks](PI1551-D64-BENCHMARK.md), including stock DOS without
  RAMBOard or Parobek.
- [Turbo Outrun map timing](PI1551-TURBO-OUTRUN-MAP.md): byte pacing and
  fast-activity idle holdoff; hardware retest remains above.
- [DOS compatibility regression](PI1551-DOS-COMPATIBILITY.md): U0> address
  changes in emulation and CR handling in commands / OPEN names.
- SD2IEC commands are confirmed working by the user; the generic pending check
  has been removed.

# Hardware notes retained from completed work

- /RESET_3_3V needs a pull-up to 3.3V.
- Bitfire needs external DIO1–8 pull-ups to 3.3V; Raspberry Pi internal pull-ups
  were insufficient. Check ST0/ST1/DAV/ACK pull-ups as well.
- HYPALOAD7 depends on the emulation loop's timing: `Update(16)` after the first
  CPU half, delay after the second half, strict 1MHz SYSTIMER pacing.

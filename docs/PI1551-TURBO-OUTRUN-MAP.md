# Turbo Outrun loading-map timing and fast activity

Hardware report: RAMBOard DOS with Parobek starts the TCBM2SD-patched D64,
passes the cracker and game intros, then stops drawing the yellow route
near Texas. Disabling idle sleep does not resolve it.

## Reproduction and cause

The new regression goes beyond the old `$A0C6` intro checkpoint. It uses
KERNAL LOAD, physical matrix Space events for both intros, and the actual
U0 loader to reach the map and load `MH`. The source D64 is copied, its hash
is checked, and the client program is not changed in ordinary test runs.

At the map, `MH` is 28,797 bytes including its PRG header. Its complete
28,795-byte payload at `$1001` matches the source file byte for byte, even
in the hanging run. The U0 requests are `MI` then `MH`; both complete and
the drive's command-entry stack pointer remains `$FD` with RAMBOard/Parobek.

The map's IRQ code at `$E8DD` effectively does:

```text
if load_pointer_high == last_drawn_page: return
last_drawn_page = load_pointer_high
advance route drawing
```

The code draws up to two route cells per update, skipping every fourth
update. It samples the high byte of the loader's destination pointer at
`$9F`; multiple page changes between IRQs do not produce multiple drawing
updates. Once all 140 cells are drawn, code at `$E905` initializes `$C1`
to 9. The IRQ then increases that counter, and the foreground loop at
`$E921` waits for it to reach `$B4` before unpacking the loaded game.

Without pacing, the file finishes while only 84 cells have been drawn.
One final IRQ catches up to page `$80`; subsequent IRQs see the same page
and return without drawing. `$C1` stays zero and `$E921` waits indefinitely.
The negative control confirms this after additional execution, with idle
sleep absent from the native adapter.

This explains why synchronous DAV/ACK does not prevent this hang: DAV/ACK
protects individual byte transfers, while the client also assumes enough
IRQ updates will occur during loading. There is no acknowledgement of the
animation's progress in the transfer protocol.

Two causal controls were exercised:

- Delaying only ACK in the native adapter lets the **unchanged D64** draw
  all 140 cells and reach the title after the map. Data still matches exactly.
- Diagnostically changing `$E8E1` from BNE to BCS in host RAM allows the
  drawing routine to run when the page stays equal. The already-loaded
  game then proceeds without reloading MH. This is an investigative control,
  not a game patch distributed by Pi1551.

## Production changes

`fastloadByteDelayUs` in `options.txt` adds an optional delay after data and
status are ready and before each TCBM2SD fast-read ACK. It affects file,
directory and block reads **inside mounted disk images**, including handoffs
during D64 emulation. It does not change direct SD browser reads, ordinary
ROM loaders or fast block writes. The default is **32 µs**, so Turbo Outrun
gets the compatibility delay without editing the configuration. The sample
`options.txt` entry is commented out and documents this default. Set it to
**0** and reboot to disable pacing inside images. No game image is patched.
There is currently no OLED setting for this startup option.

The production option, with the native ACK control disabled, completes the
map and reaches the following title on both plain CBM DOS without Parobek
and RAMBOard DOS with Parobek. The matched RAMBOard negative control uses
value 0 and reproduces the hang. `MH` matches in every case. See
[recorded results](PI1551-TURBO-OUTRUN-MAP-RESULTS.json).

Separately, each completed fast handoff refreshes the last-fast-activity
clock. Idle sleep requires five quiet seconds since that timestamp, in
addition to all existing ROM/bus/motor/channel conditions. A blocking fast
handoff does not run the idle decision at all. The native idle test covers
the delay boundary, subsequent activity, timer wrap and an active TALK.
The extra timer read is only made after the existing idle conditions pass.
The five-second quiet period gives fast operations a DOS-like interval
before sleep; the normal ROM/motor conditions still apply independently.

Physical GPIO timing and the selected delay still require a real-hardware
retest. The VICE results are functional evidence, not an electrical test.

## Reproduce

Use the VICE build/data paths documented in the other D64 regressions.
`TCBM` denotes the private kicad-tcbm2sd fixture root.

```sh
python3 tools/build_browser_vice_test.py --emulation --vice-build "$VICE_BUILD"
make test-pi1551-idle-native
python3 tools/test_turbo_map_vice.py --label turbo-negative --byte-delay-us 0 --expect-hang --image "$TCBM/Nowy folder/games/turbo_outrun-tcbmfast.d64" --vice-data "$VICE_DATA" --dos-rom sdcard/dos1551-ram.bin --cart-rom build/parobek-roms/parobek-via.bin --c1541 "$VICE_BUILD/src/c1541"
python3 tools/test_turbo_map_vice.py --label turbo-default --image "$TCBM/Nowy folder/games/turbo_outrun-tcbmfast.d64" --vice-data "$VICE_DATA" --dos-rom sdcard/dos1551-ram.bin --cart-rom build/parobek-roms/parobek-via.bin --c1541 "$VICE_BUILD/src/c1541"
```

Repeat the positive case with `sdcard/dos1551.bin` and without `--cart-rom`
for the plain configuration. `--byte-delay-us 0 --ack-delay 64` enables
the separate native ACK timing control;
`--byte-delay-us 0 --diagnostic-map-patch` enables the host-RAM control.
Neither flag is needed for the production option test. Screenshots, host
RAM captures, drive command traces and monitor transcripts are retained
under `build/turbo-map/<label>/`. A successful negative control explicitly
reports `passed:false, reproduced_hang:true` rather than a successful game.

## Default delay and direct SD reads

The default is now 32 µs and the delay is conditional on an active CBM image
mount. `tools/test_fast_pacing_scope_vice.py` compares an explicit override of
0 with the firmware default, for both U0 and TKSA $70. Every received payload
is checked byte for byte. For 2,051 bytes, monitor cycles from the receiving
loop to the end of transfer were:

| Medium | Protocol | Override 0 | Default 32 |
| --- | --- | ---: | ---: |
| Direct SD browser | $70 | 188154 | 188154 |
| Direct SD browser | U0 | 188303 | 188303 |
| D81 browser image | $70 | 191789 | 292423 |
| D81 browser image | U0 | 191939 | 292653 |

The direct SD cases have identical cycle counts. The default D64 regression
omits `--byte-delay-us`, so no test override selects the compatibility delay.
See [default/scope results](PI1551-FAST-PACING-SCOPE-RESULTS.json).

```sh
python3 tools/build_browser_vice_test.py --vice-build "$VICE_BUILD"
python3 tools/test_fast_pacing_scope_vice.py --vice-data "$VICE_DATA" --dos-rom sdcard/dos1551.bin --c1541 "$VICE_BUILD/src/c1541"
```

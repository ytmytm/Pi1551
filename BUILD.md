# Building Pi1551

Pi1551 is bare-metal Raspberry Pi firmware. It builds a `kernel.img` file that
is copied to the SD card root; it is not a host application.

## Hardware compatibility

For the best emulation compatibility, use a Raspberry Pi 3:

- Raspberry Pi 3A
- Raspberry Pi 3A+
- Raspberry Pi 3B
- Raspberry Pi 3B+

The 3A/3A+ are the smallest recommended boards. Raspberry Pi Zero 2 W has
also been tested and works with the same build **at 1200 MHz**. Carrion's
121 Colors demo, which uses the Bitfire fastloader, works with this setting;
it failed at the default 1000 MHz. Both repository `config.txt` files include
`arm_freq=1200` in a `[pi02]` section, together with the existing global
`force_turbo=1`. This changes only Zero 2 W's CPU clock. When upgrading an
existing Zero 2 W card, copy the updated `config.txt` as well as the kernel,
then restart the Pi. No separate kernel build is needed for overclocking.

Use the same `kernel.img` and `sdcard/config.txt` on Pi 3 and Zero 2 W. The
build still uses `RASPPI=3` for both boards; there is no separate Zero 2 W
target. First-generation Pi Zero and Raspberry Pi 1/2/4/5 targets are not
supported by this firmware.

## Toolchain Install

The build needs GNU Make and an ARM bare-metal cross toolchain whose programs
are named `arm-none-eabi-gcc`, `arm-none-eabi-g++`, `arm-none-eabi-ar`, and
`arm-none-eabi-objcopy`.

On Debian or Ubuntu:

```sh
sudo apt-get update
sudo apt-get install make gcc-arm-none-eabi binutils-arm-none-eabi \
  libnewlib-arm-none-eabi libstdc++-arm-none-eabi-dev \
  libstdc++-arm-none-eabi-newlib
```

On macOS with Homebrew, install the cross compiler. Apple Command Line Tools
`make` is sufficient; Homebrew `make` is optional and is usually invoked as
`gmake` unless you add its `gnubin` directory to `PATH`.

```sh
brew install arm-none-eabi-gcc
```

If you install Arm GNU Toolchain manually, add its `bin` directory to `PATH`.
For example:

```sh
export PATH="/Applications/ArmGNUToolchain/15.2.rel1/arm-none-eabi/bin:$PATH"
```

Verify the toolchain from the repository root:

```sh
arm-none-eabi-gcc --version
make --version
```

## Compile

From the repository root:

```sh
make clean
make
```

The default build is already `RASPPI=3`. Passing `make RASPPI=3` is equivalent
and may be useful in automation, including for Zero 2 W. Passing any other
`RASPPI` value is an error.

The build produces these root-level artifacts:

```text
kernel.img
kernel.elf
kernel.map
```

Copy `kernel.img` to the SD card root to install or upgrade the firmware on
either board. Keep the repository's `sdcard/config.txt` with it.

## Agent Build Checklist

For AI agents and CI scripts, the canonical build sequence is:

```sh
command -v arm-none-eabi-gcc
command -v arm-none-eabi-g++
command -v arm-none-eabi-objcopy
make clean
make RASPPI=3
test -f kernel.img
```

Do not try to run `kernel.img` on the build host.

## Browser and writable image regressions

The VICE tests require an existing Linux VICE source/build tree, its PLUS4
ROM/data directory, the 1551 DOS ROM, and ACME. Supply paths explicitly;
the tests relink VICE into this repository's ignored `build/` directory.
No ROM, application or picture fixture is committed by the test harness.

```sh
python3 tests/test_tcbm2sd_protocol.py
python3 tests/test_cbm_image_io.py --c1541 "$C1541"
python3 tools/test_cbm_writer_vice.py --vice "$XPLUS4"
python3 tools/build_browser_vice_test.py --vice-build "$VICE_BUILD"
python3 tools/test_browser_vice.py --vice-data "$VICE_DATA" \
  --dos-rom "$DOS1551_ROM" --c1541 "$C1541" \
  --micro-prg "$MICRO_ILLUSTRATOR" --picture "$PICTURE1" --picture "$PICTURE2"
```

Omit the optional Micro Illustrator/picture arguments to run only generated
fixtures. The VICE browser adapter executes the production Pi1551 command,
protocol and GPIO code using cooperative MMIO and a POSIX FatFs adapter.
It checks functionality; it does not qualify SD latency or physical Pi GPIO
timing. See [the validation notes](docs/PI1551-BROWSER-BACKPORT.md).

## D64 loading-map and idle regressions

`make test-pi1551-idle-native` checks the fast-activity sleep holdoff.
The [Turbo Outrun map regression](docs/PI1551-TURBO-OUTRUN-MAP.md) exercises
both Space transitions and checks the complete `MH` transfer, the loading
map and the title after it, with a negative timing control.

`tools/test_fast_pacing_scope_vice.py` uses the browser adapter to compare
U0/$70 receive cycles on direct SD files and in D81 images, with pacing
disabled and with the firmware default. See the same map regression document
for the command and recorded counts.

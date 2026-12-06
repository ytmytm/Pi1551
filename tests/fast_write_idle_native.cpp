// SPDX-License-Identifier: GPL-3.0-or-later
// Production fast-write state machine with a host that delays clearing DIO.
#include "tcbm_commands.h"
#include "cbm_diskimage.h"
#include "Pi1551Oled.h"
#include "options.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

Options options;
unsigned versionMajor = 2, versionMinor = 0;
int numberOfUSBMassStorageDevices = 0;
void Reboot_Pi() { abort(); }
void SwitchDrive(const char*) {}
void DisplayMessage(int, int, bool, const char*, u32, u32) {}
extern "C" void SetACTLed(int) {}
void FileBrowser::RefreshDevicesEntries(std::vector<BrowsableList::Entry>&, bool) {}
extern "C" FRESULT f_getfree(const TCHAR*, DWORD*, FATFS**) { return FR_DISK_ERR; }
bool Pi1551Oled::Enabled() { return true; }
extern void NativeFatFSRoot(const std::string&);

static u32 latch = 0, clockUs = 0;
static u8 hostData = 0;
static bool hostDav = true, writing = false;
static unsigned acknowledged = 0, advanceAfter = 0;
static std::vector<u8> payload;
extern "C" unsigned TimerGetTicks() { return clockUs; }
static const unsigned pins[] = {PIGPIO_DIO1, PIGPIO_DIO2, PIGPIO_DIO3, PIGPIO_DIO4,
                               PIGPIO_DIO5, PIGPIO_DIO6, PIGPIO_DIO7, PIGPIO_DIO8};

extern "C" u32 Pi1551NativeRead32(unsigned address)
{
    if (address == ARM_SYSTIMER_CLO) return ++clockUs;
    if (address != ARM_GPIO_GPLEV0) return 0;
    if (advanceAfter && !--advanceAfter)
    {
        hostData = payload[acknowledged];
        hostDav = !hostDav;
    }
    u32 value = PIGPIO_MASK_IN_RESET;
    if (hostDav) value |= PIGPIO_MASK_IN_DAV;
    for (unsigned i = 0; i < 8; ++i)
        if (hostData & (1u << i)) value |= 1u << pins[i];
    return value;
}

extern "C" void Pi1551NativeWrite32(unsigned address, u32 value)
{
    const u32 before = latch;
    if (address == ARM_GPIO_GPSET0) latch |= value;
    if (address == ARM_GPIO_GPCLR0) latch &= ~value;
    if (writing && ((before ^ latch) & PIGPIO_MASK_OUT_ACK))
    {
        if (bool(latch & PIGPIO_MASK_OUT_ACK) != hostDav || advanceAfter) abort();
        ++acknowledged;
        // Model the host sampling ACK before presenting the next byte. The
        // final byte deliberately stays on DIO across many idle polls.
        if (acknowledged < payload.size()) advanceAfter = 8;
        else writing = false;
    }
}
extern "C" void RPI_SetGpioPinFunction(rpi_gpio_pin_t, rpi_gpio_alt_function_t) {}
extern "C" void RPI_SetGpioInputPullUp(rpi_gpio_pin_t) {}

struct WriteProbe : TCBM_Commands
{
    u8 Poll() { return ReadTCBMCommandByte(); }
    void ResetMachine() { ResetStateMachine(); }
};

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL fast write:%d: %s\n", __LINE__, #x); return 1; } } while (0)

int main(int argc, char** argv)
{
    CHECK(argc == 2);
    NativeFatFSRoot(argv[1]);
    CHECK(cbm_image_mount("disk.d82"));
    // Cover every possible final value, single/multiple sectors, and three
    // ways of progressing after a command-valued final byte.
    for (unsigned count : {1u, 2u})
    for (unsigned final = 0; final < 256; ++final)
    for (unsigned resume = 0; resume < 3; ++resume)
    {
        WriteProbe commands;
        hostDav = true; hostData = 0;
        commands.Initialise(); commands.SimulateIECBegin();
        const u8 request[] = {'U', '0', 2, 1, 0, u8(count)};
        CHECK(commands.InterceptEmulationU0Command(request, sizeof(request)));
        CHECK(commands.GetState() == TCBM_Commands::TCBM_STATE_FAST_BLOCKWRITE);
        payload.resize(256 * count);
        for (unsigned i = 0; i < payload.size(); ++i) payload[i] = u8(i * 37 + final);
        payload.back() = final;
        hostData = payload[0]; hostDav = false;
        acknowledged = advanceAfter = 0; writing = true;
        commands.SimulateIECUpdate();
        CHECK(!writing && acknowledged == payload.size());
        CHECK(commands.GetState() == TCBM_Commands::TCBM_STATE_IDLE);
        CHECK(latch & PIGPIO_MASK_OUT_ACK);
        CHECK(hostDav && hostData == final);
        for (unsigned poll = 0; poll < 32; ++poll)
        {
            CHECK(commands.Poll() == 0);
            CHECK(latch & PIGPIO_MASK_OUT_ACK);
        }

        // The same code must be accepted after DIO clears, DAV drops, or reset.
        const u8 next = final >= 0x81 && final <= 0x84 ? final : 0x81;
        if (resume == 0) { hostData = 0; CHECK(commands.Poll() == 0); }
        if (resume == 1) { hostDav = false; CHECK(commands.Poll() == 0); }
        if (resume == 2) commands.ResetMachine();
        hostData = next; hostDav = true;
        CHECK(commands.Poll() == next);
        CHECK(!(latch & PIGPIO_MASK_OUT_ACK));

        u32 bytes = 0;
        CHECK(cbm_image_block_io_begin(1, 0, count, bytes, false));
        CHECK(bytes == payload.size());
        for (u8 expected : payload)
        {
            u8 actual = 0;
            CHECK(cbm_image_block_io_read_byte(actual) && actual == expected);
        }
        cbm_image_block_io_end();
    }
    cbm_image_unmount();
    puts("PASS: 1536 fast writes, all final bytes, exact readback, idle ACK, next command and reset");
}

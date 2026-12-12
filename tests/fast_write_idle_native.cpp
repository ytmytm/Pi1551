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
extern void NativeFatFSFail(const std::string&);

static u32 latch = 0, clockUs = 0;
static u8 hostData = 0;
static bool hostDav = true, writing = false;
static unsigned acknowledged = 0, advanceAfter = 0;
static std::vector<u8> payload;
static bool syncBeforeFinalAck = false;
extern "C" FRESULT __real_f_sync(FIL*);
extern "C" FRESULT __wrap_f_sync(FIL* file)
{
    syncBeforeFinalAck = writing && acknowledged + 1 == payload.size();
    return __real_f_sync(file);
}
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
    void RestoreBus() { PrepareBrowseIdleBus(); }
    const char* Status() { return errorMessage; }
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
    for (bool syncFailure : {false, true})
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
        syncBeforeFinalAck = false;
        if (syncFailure) NativeFatFSFail("sync");
        commands.SimulateIECUpdate();
        CHECK(!writing && acknowledged == payload.size());
        CHECK(syncBeforeFinalAck);
        if (syncFailure) CHECK(!strncmp(commands.Status(), "25,", 3));
        CHECK(commands.GetState() == TCBM_Commands::TCBM_STATE_IDLE);
        CHECK(commands.IsTransferActive() == (final >= 0x81 && final <= 0x84));
        CHECK(latch & PIGPIO_MASK_OUT_ACK);
        const u32 status = PIGPIO_MASK_OUT_STATUS1 | (syncFailure ? 0 : PIGPIO_MASK_OUT_STATUS0);
        commands.RestoreBus();
        CHECK((latch & (PIGPIO_MASK_OUT_STATUS0 | PIGPIO_MASK_OUT_STATUS1)) == status);
        CHECK(hostDav && hostData == final);
        for (unsigned poll = 0; poll < 32; ++poll)
        {
            CHECK(commands.Poll() == 0);
            CHECK(latch & PIGPIO_MASK_OUT_ACK);
            CHECK((latch & (PIGPIO_MASK_OUT_STATUS0 | PIGPIO_MASK_OUT_STATUS1)) == status);
        }

        // The same code must be accepted after DIO clears, DAV drops, or reset.
        const u8 next = final >= 0x81 && final <= 0x84 ? final : 0x81;
        CHECK(commands.NeedsFastPolling());
        if (resume == 0) {
            hostData = 0;
            CHECK(commands.Poll() == 0);
            if (final == 0) {
                // Grand Prix Circuit clears DIO to the same value as the
                // final byte. The first visible change is the KERNAL probe.
                CHECK(commands.NeedsFastPolling());
                hostData = 0x55;
                CHECK(commands.Poll() == 0);
                CHECK(!(latch & (PIGPIO_MASK_OUT_STATUS0 | PIGPIO_MASK_OUT_STATUS1)));
            }
        }
        if (resume == 1) { hostDav = false; CHECK(commands.Poll() == 0); }
        if (resume == 2) commands.ResetMachine();
        CHECK(!commands.NeedsFastPolling());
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
    puts("PASS: 3072 fast writes, sync before final ACK, held EOI/error, all final bytes, readback, next command and reset");
}

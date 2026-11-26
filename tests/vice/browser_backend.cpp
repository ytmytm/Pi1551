// SPDX-License-Identifier: GPL-3.0-or-later
// VICE KERNAL + actual Pi1551 browser/protocol/GPIO, cooperative native adapter.
// Each MMIO read yields to VICE. This models functionality, not Pi bus timing.
#include "tcbm_commands.h"
#include "Pi1551Oled.h"
#include "options.h"
#include <ucontext.h>
#include <cstdlib>
#include <string>
#include <vector>
extern "C" {
extern uint8_t plus4tcbm_outputa[2],plus4tcbm_outputb[2],plus4tcbm_outputc[2];
void plus4tcbm_update_pa(uint8_t,unsigned);
void plus4tcbm_update_pc(uint8_t,unsigned);
}
unsigned versionMajor=1,versionMinor=90;
int numberOfUSBMassStorageDevices=0;
Options options;
void Reboot_Pi() { abort(); }
void SwitchDrive(const char*) {}
void DisplayMessage(int,int,bool,const char*,u32,u32) {}
extern "C" void SetACTLed(int) {}
void FileBrowser::RefreshDevicesEntries(std::vector<BrowsableList::Entry>&,bool) {}
extern "C" FRESULT f_getfree(const TCHAR*,DWORD*,FATFS**) { return FR_DISK_ERR; }
extern void NativeFatFSRoot(const std::string&);
bool Pi1551Oled::Enabled() { return true; }
struct Probe:TCBM_Commands {
    void dump() {fprintf(stderr,"BROWSER state=%s cursor=%u sent=%u dir=%u\n",GetStateName(),channels[0].cursor,channels[0].bytesSent,unsigned(directoryStreams[0].size()));fprintf(stderr,"position=%lu dav=%u ack=%u expected=%u status=%u\n",static_cast<unsigned long>(f_tell(&channels[0].file)),unsigned(TCBM_Bus::IsDAVAsserted()),unsigned(TCBM_Bus::GetPI_ACK()),unsigned(fastCtx.sequence.expectedDav),unsigned(fastCtx.status));for(unsigned i=0;i<8;++i)fprintf(stderr,"%s\n",debugHistory[i]);}
};
static Probe* probe=nullptr;
static ucontext_t host,drive;
static char stack[1024*1024];
static uint32_t latch=0,directions=0;
static uint64_t ticks=0;
static bool ready=false;
static unsigned unit=0;
static const unsigned pins[]={PIGPIO_DIO1,PIGPIO_DIO2,PIGPIO_DIO3,PIGPIO_DIO4,PIGPIO_DIO5,PIGPIO_DIO6,PIGPIO_DIO7,PIGPIO_DIO8};
static void publish() {
    uint8_t data=0;
    for(unsigned i=0;i<8;++i)if(!(directions&(1u<<pins[i])) || (latch&(1u<<pins[i])))data|=1u<<i;
    plus4tcbm_update_pa(data,unit);
    uint8_t control=4;
    if(latch&PIGPIO_MASK_OUT_STATUS0)control|=1;
    if(latch&PIGPIO_MASK_OUT_STATUS1)control|=2;
    if(latch&PIGPIO_MASK_OUT_ACK)control|=8;
    plus4tcbm_update_pc(control,unit);
}
extern "C" u32 Pi1551NativeRead32(unsigned address) {
    if(probe && ticks%1000000==0)probe->dump();
    swapcontext(&drive,&host);
    if(address==ARM_SYSTIMER_CLO)return ticks/2;
    if(address!=ARM_GPIO_GPLEV0)return 0;
    uint32_t value=PIGPIO_MASK_IN_RESET;
    if(plus4tcbm_outputc[unit]&0x40)value|=PIGPIO_MASK_IN_DAV;
    const uint8_t data=plus4tcbm_outputa[unit];
    for(unsigned i=0;i<8;++i)if(data&(1u<<i))value|=1u<<pins[i];
    return (value&~directions)|(latch&directions);
}
extern "C" void Pi1551NativeWrite32(unsigned address,u32 value) {
    if(address==ARM_GPIO_GPSET0)latch|=value;
    if(address==ARM_GPIO_GPCLR0)latch&=~value;
    publish();
}
extern "C" void RPI_SetGpioPinFunction(rpi_gpio_pin_t pin,rpi_gpio_alt_function_t fn) {
    if(fn==FS_OUTPUT)directions|=1u<<pin;else directions&=~(1u<<pin);
    publish();
}
extern "C" void RPI_SetGpioInputPullUp(rpi_gpio_pin_t pin) { directions&=~(1u<<pin);publish(); }
extern "C" unsigned TimerGetTicks() { return ticks/2; }
static void run() {
    NativeFatFSRoot(getenv("PI1551_TEST_ROOT"));
    TCBM_Bus::ForceDevFromDeviceId(8+unit);
    Probe commands;probe=&commands;
    commands.SetLowercaseBrowseModeFilenames(getenv("PI1551_TEST_LOWERCASE") && *getenv("PI1551_TEST_LOWERCASE")=='1');
    commands.Initialise();commands.SimulateIECBegin();
    for(;;)commands.SimulateIECUpdate();
}
extern "C" void p1551_backend_step(uint64_t count) {
    if(!ready) {
        if(const char* v=getenv("P1551_DEVICE_NUMBER"))unit=atoi(v)==9;
        getcontext(&drive);drive.uc_stack.ss_sp=stack;drive.uc_stack.ss_size=sizeof(stack);drive.uc_link=&host;
        makecontext(&drive,run,0);ready=true;
    }
    for(uint64_t i=0;i<count;++i) { ++ticks;swapcontext(&host,&drive); }
}
extern "C" void p1551_backend_reset() {}
extern "C" void p1551_backend_attach(const char*) {}
extern "C" void p1551_backend_detach() {}

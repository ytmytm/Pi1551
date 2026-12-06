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
#include <fstream>
#ifdef PI1551_TEST_EMULATION
#include "Pi1551FastHooks.h"
#include "cbm_diskimage.h"
ROMs roms;
Pi1551 pi1551;
u8 s_u8Memory[0xc000];
extern u8 read6502_1551(u16);
extern void write6502_1551(u16,u8);
static bool emulationBlocking=false,resetPending=false;
static DiskImage disk;
#endif
extern "C" {
extern uint8_t plus4tcbm_outputa[2],plus4tcbm_outputb[2],plus4tcbm_outputc[2];
void keyboard_set_keyarr(int,int,int);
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
// Let the Plus/4 advance while the device is blocked on an SD synchronization.
extern "C" FRESULT __real_f_sync(FIL*);
extern "C" FRESULT __wrap_f_sync(FIL* file) {
    static const unsigned delay=getenv("PI1551_TEST_SD_DELAY_US")?atoi(getenv("PI1551_TEST_SD_DELAY_US")):0;
    for(unsigned i=0;i<delay*2;++i)swapcontext(&drive,&host);
    return __real_f_sync(file);
}
static bool ready=false;
static unsigned unit=0;
static const unsigned pins[]={PIGPIO_DIO1,PIGPIO_DIO2,PIGPIO_DIO3,PIGPIO_DIO4,PIGPIO_DIO5,PIGPIO_DIO6,PIGPIO_DIO7,PIGPIO_DIO8};
static void publish() {
    uint8_t data=0;
    for(unsigned i=0;i<8;++i)if(!(directions&(1u<<pins[i])) || (latch&(1u<<pins[i])))data|=1u<<i;
    const bool dynamic=getenv("PI1551_TEST_DYNAMIC_DEVICE");
    if(dynamic && (directions&PIGPIO_MASK_OUT_DEV)) {
        unsigned next=(latch&PIGPIO_MASK_OUT_DEV)?0:1;
        if(next!=unit)fprintf(stderr,"DEV -> %u ticks=%llu\n",8+next,(unsigned long long)ticks);
        unit=next;
        plus4tcbm_update_pa(255,unit^1);
        plus4tcbm_update_pc(255,unit^1);
    }
    plus4tcbm_update_pa(data,unit);
    uint8_t control=dynamic?((latch&PIGPIO_MASK_OUT_DEV)?4:0):4;
    if(latch&PIGPIO_MASK_OUT_STATUS0)control|=1;
    if(latch&PIGPIO_MASK_OUT_STATUS1)control|=2;
    if(latch&PIGPIO_MASK_OUT_ACK)control|=8;
    plus4tcbm_update_pc(control,unit);
}
extern "C" u32 Pi1551NativeRead32(unsigned address) {
    if(getenv("PI1551_TEST_TRACE") && probe && ticks%1000000==0)probe->dump();
#ifdef PI1551_TEST_EMULATION
    if(emulationBlocking && address==ARM_SYSTIMER_CLO)
#endif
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
#ifdef PI1551_TEST_EMULATION
    // Diagnostic control: emulate a slower device ACK without changing clients.
    static const unsigned delay=getenv("PI1551_TEST_FAST_ACK_DELAY")?atoi(getenv("PI1551_TEST_FAST_ACK_DELAY")):0;
    if(emulationBlocking && (address==ARM_GPIO_GPSET0 || address==ARM_GPIO_GPCLR0) && (value&PIGPIO_MASK_OUT_ACK))
        for(unsigned i=0;i<delay;++i)swapcontext(&drive,&host);
#endif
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
    if(const char* delay=getenv("PI1551_TEST_FASTLOAD_BYTE_DELAY_US")) {
        char setting[80];snprintf(setting,sizeof(setting),"fastloadByteDelayUs = %u\n",unsigned(atoi(delay)));
        options.Process(setting);
        if(options.FastloadByteDelayUs()!=unsigned(atoi(delay)))abort();
    }
    TCBM_Bus::ForceDevFromDeviceId(8+unit);
    Probe commands;probe=&commands;
    commands.SetLowercaseBrowseModeFilenames(getenv("PI1551_TEST_LOWERCASE") && *getenv("PI1551_TEST_LOWERCASE")=='1');
    commands.Initialise();commands.SimulateIECBegin();
#ifdef PI1551_TEST_EMULATION
    std::ifstream rom(getenv("PI1551_TEST_ROM"),std::ios::binary);
    rom.read(reinterpret_cast<char*>(roms.ROMImage1551[0]),32768);
    roms.ROM1551Sizes[0]=rom.gcount();
    options.SetRuntime(oled::Setting::RAM,rom.gcount()==32768);
    FIL file;UINT length=0;const char* path=getenv("PI1551_TEST_DISK");
    if(f_open(&file,path,FA_READ)!=FR_OK)abort();
    f_read(&file,DiskImage::readBuffer,1024*1024,&length);f_close(&file);
    FILINFO info{};f_stat(path,&info);if(!disk.OpenD64(&info,DiskImage::readBuffer,length))abort();
    pi1551.drive.SetTPI(&pi1551.TPI);pi1551.drive.Insert(&disk);
    TCBM_Bus::TPI=&pi1551.TPI;TCBM_Bus::port=pi1551.TPI.GetPortA();
    pi1551.Reset();pi1551.SetDeviceID(8+unit);
    pi1551.m6502.SetBusFunctions(read6502_1551,write6502_1551);
    commands.SetMountedDiskImagePath(path);
    for(unsigned boot=0;boot<1012787;++boot) {
        pi1551.m6502.Step();
        if(!(boot&1)) {pi1551.Update(16);pi1551.EndMicrosecond();}
        if(pi1551.m6502.SYNC() && pi1551.m6502.GetPC()==0xeabd)break;
    }
    resetPending=false;
    fprintf(stderr,"EMU ready pc=%04x rom=%u\n",pi1551.m6502.GetPC(),roms.Get1551ROMSize());
    unsigned cycle=0;bool hooks=!getenv("PI1551_TEST_NO_HOOKS");
    for(;;) {
        swapcontext(&drive,&host);
        if(resetPending) {pi1551.Reset();pi1551.m6502.Reset();resetPending=false;}
        TCBM_Bus::ReadEmulationMode1551();
        if(getenv("PI1551_TEST_TRACE") && pi1551.m6502.SYNC() && pi1551.m6502.GetPC()==0xf19d && s_u8Memory[2]&0x80)fprintf(stderr,"IRQ job=%02x motor=%u\n",s_u8Memory[2],pi1551.drive.IsMotorOn());
        if(pi1551.m6502.SYNC() && pi1551.m6502.GetPC()==0xfa33 && pi1551.m6502.GetA()==0xa7)pi1551.m6502.SetA(1);
        if(hooks && pi1551.m6502.SYNC()) {
            if(getenv("PI1551_TEST_TRACE_HOOKS")) {
                const u16 pc=pi1551.m6502.GetPC();
                if(pc==0xc0c0 || pc==0xc230 || pc==0xc0e4) {
                    u16 address;u8 sp,a,x,y,p;pi1551.m6502.GetRegs(address,sp,a,x,y,p);
                    fprintf(stderr,"HOOK entry pc=%04x sp=%02x y=%02x secondary=%02x length=%u command=",
                        pc,sp,y,s_u8Memory[0x7d],unsigned(s_u8Memory[0xa4]));
                    for(unsigned i=0;i<s_u8Memory[0xa4];++i)fprintf(stderr,"%02x",s_u8Memory[0x200+i]);
                    fprintf(stderr,"\n");
                    if(const char* dump=getenv("PI1551_TEST_DRIVE_RAM"))if(FILE* f=fopen(dump,"wb")) {
                        fwrite(s_u8Memory,1,sizeof(s_u8Memory),f);fclose(f);
                    }
                }
            }
            emulationBlocking=true;
            if(Pi1551FastHooks::Apply(pi1551,roms,commands,s_u8Memory))
                fprintf(stderr,"HOOK transfer complete pc=%04x\n",pi1551.m6502.GetPC());
            emulationBlocking=false;
        }
        pi1551.m6502.Step();TCBM_Bus::RefreshOuts1551();
        if(!(cycle&1))pi1551.Update(16);
        if(cycle++&1)pi1551.EndMicrosecond();
        if(cycle%1000000==0)if(const char* dump=getenv("PI1551_TEST_DRIVE_RAM")) {
            if(FILE* f=fopen(dump,"wb")) {fwrite(s_u8Memory,1,sizeof(s_u8Memory),f);fclose(f);}
        }
        if(getenv("PI1551_TEST_TRACE") && cycle%4000000==0)fprintf(stderr,"EMU pc=%04x hook=%u\n",pi1551.m6502.GetPC(),hooks);
        if(getenv("PI1551_TEST_TRACE") && cycle%4000000==0)fprintf(stderr,"DIAG p=%02x IRQ=%u motor=%u track=%u sector=%u job=%02x %02x %02x %02x CPU=%02x DDR=%02x C=%02x/%02x\n",pi1551.m6502.GetStatus(),pi1551.m6502.IRQ.IsAsserted(),pi1551.drive.IsMotorOn(),pi1551.drive.Track(),pi1551.drive.SectorPos(),s_u8Memory[2],s_u8Memory[3],s_u8Memory[4],s_u8Memory[5],pi1551.TPI.GetPortCPU()->GetOutput(),pi1551.TPI.GetPortCPU()->GetDirection(),pi1551.TPI.GetPortC()->GetInput(),pi1551.TPI.GetPortC()->GetOutput());
    }
#else
    const unsigned idleDelay=getenv("PI1551_TEST_IDLE_DELAY_US")?atoi(getenv("PI1551_TEST_IDLE_DELAY_US")):0;
    for(;;) {
        commands.SimulateIECUpdate();
        // Model the firmware's WFE between idle browser polls. Finishing a
        // write must stay active until the host has sampled the final ACK.
        if(!commands.IsTransferActive())
            for(unsigned i=0;i<idleDelay*2;++i)swapcontext(&drive,&host);
    }
#endif
}
// Same matrix injection as pico-1551's VICE adapter. VICE owns the host
// keyboard; this does not alter RAM, loader code, or the TCBM handshake.
static void pollKeyboard() {
    static const char* path=getenv("PI1551_TEST_KEY_FILE");
    static uint64_t release=0,next=0;
    static unsigned sequence=0;
    static int row=-1,col=0;
    if(!path)return;
    if(row>=0 && ticks>=release) {keyboard_set_keyarr(row,col,0);row=-1;}
    if(ticks<next)return;
    next=ticks+10000;
    if(FILE* f=fopen(path,"r")) {
        unsigned value;int r,c;
        bool valid=fscanf(f,"%u %d %d",&value,&r,&c)==3;fclose(f);
        if(valid && value!=sequence && r>=0 && r<8 && c>=0 && c<8) {
            if(row>=0)keyboard_set_keyarr(row,col,0);
            sequence=value;row=r;col=c;release=ticks+120000;
            keyboard_set_keyarr(row,col,1);
        }
    }
}
extern "C" void p1551_backend_step(uint64_t count) {
    if(!ready) {
        if(const char* v=getenv("P1551_DEVICE_NUMBER"))unit=atoi(v)==9;
        getcontext(&drive);drive.uc_stack.ss_sp=stack;drive.uc_stack.ss_size=sizeof(stack);drive.uc_link=&host;
        makecontext(&drive,run,0);ready=true;
    }
    for(uint64_t i=0;i<count;++i) { ++ticks;pollKeyboard();swapcontext(&host,&drive); }
}
extern "C" void p1551_backend_reset() {
#ifdef PI1551_TEST_EMULATION
resetPending=true;
#endif
}
extern "C" void p1551_backend_attach(const char*) {}
extern "C" void p1551_backend_detach() {}

// SPDX-License-Identifier: GPL-3.0-or-later
#include "Pi1551FastHooks.h"
#include "cbm_diskimage.h"
#include <cstring>

namespace {
bool signature(ROMs& roms,u16 address,const u8* bytes,unsigned count) {
    for(unsigned i=0;i<count;++i)if(roms.Read1551(address+i)!=bytes[i])return false;
    return true;
}
bool supported(ROMs& roms) {
    const u8 command[]={0xa9,0,0x8d,0xf9,2,0xad,0x8e,2,0x85,0x78};
    const u8 secondary[]={0xad,2,0x40,0x30,0xfb,0xba,0x86,0x5a,0xad,0,0x40,0x85,0x7d,0xa8};
    const u8 epilogue[]={0xad,2,0x40,0x10,0xfb,0x29,0xfc,0x8d,2,0x40,0x60};
    return signature(roms,0xc230,command,sizeof(command)) &&
        signature(roms,0xc0d6,secondary,sizeof(secondary)) &&
        signature(roms,0xc143,epilogue,sizeof(epilogue));
}
bool read_sector(void* context,u8 track,u8 sector,u8* data) {
    return static_cast<DiskImage*>(context)->GetDecodedSector(track,sector,data);
}
bool write_sector(void* context,u8 track,u8 sector,const u8* data) {
    return static_cast<DiskImage*>(context)->SetDecodedSector(track,sector,data);
}
bool mount(Pi1551& drive,TCBM_Commands& commands) {
    DiskImage* image=drive.drive.GetDiskImage();
    return image && cbm_image_mount_d64_sector_reader(commands.GetMountedDiskImagePath(),read_sector,image,write_sector);
}
void transfer(TCBM_Commands& commands,const u8* ram) {
    // DOS can change DEV temporarily without changing the browser preference.
    const u8 saved=commands.GetDeviceId();
    if(ram[0x66]==8 || ram[0x66]==9)commands.SetDeviceId(ram[0x66]);
    commands.RunBrowserModeTransferUntilIdle();
    commands.SetDeviceId(saved);
}

}
bool Pi1551FastHooks::Apply(Pi1551& drive,ROMs& roms,TCBM_Commands& commands,u8* ram) {
    const u16 pc=drive.m6502.GetPC();
    if(pc!=0xc230 && pc!=0xc0c0 && pc!=0xc0e4 && pc!=0xe844)return false;
    if(!supported(roms))return false;
    if(pc==0xe844) {
        // Extend the generated 73 message, preserving the DOS code and T/S.
        // $A6 already points at byte two; $0243 holds the first output byte.
        if(ram[0x2d5]=='7' && ram[0x2d6]=='3' && ram[0x249]>=0xdb && ram[0xf8]==0x88) {
            const unsigned length=ram[0x249]-0xd5+1;
            const char extension[]=" TCBM2SD";
            // Keep CBM DOS/TDISK (and its offsets) for original drive probes.
            // Never extend into $02F9, the ROM's BAM-control flag.
            if(length>=6 && length+sizeof(extension)-1<=36) {
                const unsigned start=0x2d5+length-6;
                memmove(ram+start+sizeof(extension)-1,ram+start,6);
                memcpy(ram+start,extension,sizeof(extension)-1);
                ram[0x249]+=sizeof(extension)-1;
            }
        }
        return false;
    }
    if(pc==0xc0c0) {
        // $C071 has committed the final command byte and acknowledged UNLISTEN.
        // Private clients can lower DAV for fast data before the ROM's
        // polling epilogue gets another turn, so prepare the transfer here.
        if(drive.m6502.GetY()!=0x3f || (ram[0x7d]&15)!=15)return false;
        const auto request=Tcbm2sdProtocol::ParseU0(ram+0x200,ram[0xa4],true);
        if(request.type==Tcbm2sdProtocol::FAST_REQUEST_NONE || request.type==Tcbm2sdProtocol::FAST_REQUEST_INVALID ||
            request.type==Tcbm2sdProtocol::FAST_REQUEST_SET_DEVICE)return false;
        if(!mount(drive,commands))return false;
        if(!commands.InterceptEmulationU0Command(ram+0x200,ram[0xa4]))return false;
        ram[0x5c]=0;ram[0x95]=0xff;ram[0x97]=8;ram[0x255]=0;
        // $C071 flushed the pending last data byte via JSR $C0F6; that
        // subroutine already acknowledged this UNLISTEN and saw DAV=1.
        // Do not wait for that edge twice: the client may now have DAV=0.
        transfer(commands,ram);
        // Match the skipped command prologue and its BAM-write control flag.
        ram[0x2f9]=0;ram[0x26c]=0;ram[0x78]=ram[0x28e];
        drive.m6502.SetPC(0xc27e);
        return true;
    }
    if(pc==0xc230) {
        const unsigned length=ram[0xa4];
        const u8 secondary=ram[0x7d];
        if((secondary&0x80) && (secondary&15)!=15) {
            commands.MirrorEmulationOpenCommand(secondary&15,ram+0x200,length);
            return false;
        }
        const auto request=Tcbm2sdProtocol::ParseU0(ram+0x200,length,true);
        if(request.type==Tcbm2sdProtocol::FAST_REQUEST_SET_DEVICE) {
            const u8 deviceHandler[]={0xae,0x74,2,0xca};
            if(roms.Read1551(0xf0c7)!='%' || roms.Read1551(0xf0d4)!=0xdd ||
                roms.Read1551(0xf0e1)!=0xc1 ||
                !signature(roms,0xc1dd,deviceHandler,sizeof(deviceHandler)))return false;
            // Let the native %8/%9 handler update both DOS $66 and TPI DEV.
            ram[0x200]='%';ram[0x201]='0'+request.device;ram[0xa4]=2;
            return false;
        }
        if(request.type==Tcbm2sdProtocol::FAST_REQUEST_NONE || request.type==Tcbm2sdProtocol::FAST_REQUEST_INVALID)return false;
        if(!mount(drive,commands))return false;
        if(!commands.InterceptEmulationU0Command(ram+0x200,length))return false;
        transfer(commands,ram);
        // Match the skipped command prologue and its BAM-write control flag.
        ram[0x2f9]=0;ram[0x26c]=0;ram[0x78]=ram[0x28e];
        drive.m6502.SetPC(0xc27e); // clear ready flag, consume command, then RTS
        return true;
    }
    const u8 secondary=ram[0x7d];
    if(!ram[0x5b] || (secondary&0xf0)!=0x70 || !mount(drive,commands))return false;
    ram[0x7c]=secondary&15;ram[0x97]=8;
    commands.CompleteEmulationSecondaryCommandAck();
    commands.HandleEmulationFastTalkHandoff(secondary&15);
    transfer(commands,ram);
    drive.m6502.SetY(secondary); // skipped TAY at $C0E4
    drive.m6502.SetPC(0xc143); // finish bus-idle epilogue and balance JSR $C022
    return true;
}

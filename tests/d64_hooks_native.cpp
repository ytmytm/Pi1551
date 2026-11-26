// SPDX-License-Identifier: GPL-3.0-or-later
#include "Pi1551FastHooks.h"
#include <cstdio>
#include <fstream>
#include <cstring>
extern Pi1551 pi1551;
extern ROMs roms;
extern u8 s_u8Memory[];
extern "C" {
uint8_t plus4tcbm_outputa[2]={255,255},plus4tcbm_outputb[2]={255,255},plus4tcbm_outputc[2]={255,255};
void keyboard_set_keyarr(int,int,int) {}
void plus4tcbm_update_pa(uint8_t,unsigned) {}
void plus4tcbm_update_pc(uint8_t,unsigned) {}
}
#define CHECK(x) do{if(!(x)){fprintf(stderr,"FAIL hooks:%d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(int argc,char** argv) {
 CHECK(argc>1);TCBM_Commands commands;
 for(int fixture=1;fixture<argc;++fixture) {
  std::ifstream input(argv[fixture],std::ios::binary);input.read(reinterpret_cast<char*>(roms.ROMImage1551[0]),32768);
  roms.ROM1551Sizes[0]=input.gcount();CHECK(input.gcount()==16384 || input.gcount()==32768);
  memset(s_u8Memory,0,0xc000);
  const char message[]="73,CBM DOS V2.6 TDISK,02,07";
  memcpy(s_u8Memory+0x2d5,message,sizeof(message)-1);s_u8Memory[0x249]=0xd5+sizeof(message)-2;
  s_u8Memory[0xf8]=0x88;s_u8Memory[0xa6]=0xd6;s_u8Memory[0xa7]=2;s_u8Memory[0x243]='7';s_u8Memory[0x2f9]=0xa5;
  pi1551.m6502.SetPC(0xe844);CHECK(!Pi1551FastHooks::Apply(pi1551,roms,commands,s_u8Memory));
  const char expected[]="73,CBM DOS V2.6 TDISK TCBM2SD,02,07";
  CHECK(!memcmp(s_u8Memory+0x2d5,expected,sizeof(expected)-1));
  CHECK(s_u8Memory[0x249]==0xd5+sizeof(expected)-2);CHECK(s_u8Memory[0x2f9]==0xa5);
  CHECK(s_u8Memory[0xa6]==0xd6 && s_u8Memory[0xa7]==2 && s_u8Memory[0x243]=='7');
  // Ordinary file OPEN and binary M-W/M-E remain ROM operations.
  const u8 ordinary[][8]={{'M','-','W',0,3,2,'U','0'},{'M','-','E',0,3,0,0,0},{'U','0',0x7f,0,0,0,0,0}};
  for(const auto& command:ordinary) {
   memcpy(s_u8Memory+0x200,command,8);s_u8Memory[0xa4]=8;s_u8Memory[0x7d]=0x6f;
   u8 before[0x800];memcpy(before,s_u8Memory,sizeof(before));pi1551.m6502.SetPC(0xc230);
   CHECK(!Pi1551FastHooks::Apply(pi1551,roms,commands,s_u8Memory));CHECK(!memcmp(before,s_u8Memory,sizeof(before)));
   pi1551.m6502.SetY(0x3f);pi1551.m6502.SetPC(0xc0c0);
   CHECK(!Pi1551FastHooks::Apply(pi1551,roms,commands,s_u8Memory));CHECK(!memcmp(before,s_u8Memory,sizeof(before)));
  }
  for(u8 device:{8,9}) {
   const u8 command[]={'U','0','>',device};
   memcpy(s_u8Memory+0x200,command,4);s_u8Memory[0xa4]=4;s_u8Memory[0x66]=8;
   s_u8Memory[0x7d]=0x6f;pi1551.m6502.SetY(0x3f);pi1551.m6502.SetPC(0xc0c0);
   CHECK(!Pi1551FastHooks::Apply(pi1551,roms,commands,s_u8Memory));
   CHECK(!memcmp(s_u8Memory+0x200,command,4));
   pi1551.m6502.SetPC(0xc230);
   CHECK(!Pi1551FastHooks::Apply(pi1551,roms,commands,s_u8Memory));
   CHECK(pi1551.m6502.GetPC()==0xc230 && s_u8Memory[0x66]==8);
   CHECK(s_u8Memory[0xa4]==2 && s_u8Memory[0x200]=='%' && s_u8Memory[0x201]=='0'+device);
  }
  pi1551.m6502.SetPC(0xc230);s_u8Memory[0x7d]=0xf0;memcpy(s_u8Memory+0x200,"U0FILE",6);s_u8Memory[0xa4]=6;
  CHECK(!Pi1551FastHooks::Apply(pi1551,roms,commands,s_u8Memory));CHECK(pi1551.m6502.GetPC()==0xc230);
  // A modified/unsupported ROM at the same PC must never be trapped.
  const unsigned offset=roms.Get1551ROMSize()==32768?0x4143:0x143;
  roms.ROMImage1551[0][offset]^=1;s_u8Memory[0x7d]=0x6f;
  memcpy(s_u8Memory+0x200,"U0\x1f" "FILE",7);s_u8Memory[0xa4]=7;
  u8 before[0x800];memcpy(before,s_u8Memory,sizeof(before));
  CHECK(!Pi1551FastHooks::Apply(pi1551,roms,commands,s_u8Memory));CHECK(!memcmp(before,s_u8Memory,sizeof(before)));
  memcpy(s_u8Memory+0x2d5,message,sizeof(message)-1);
  s_u8Memory[0x249]=0xd5+sizeof(message)-2;
  memcpy(before,s_u8Memory,sizeof(before));pi1551.m6502.SetPC(0xe844);
  CHECK(!Pi1551FastHooks::Apply(pi1551,roms,commands,s_u8Memory));CHECK(!memcmp(before,s_u8Memory,sizeof(before)));
  printf("PASS hooks: %s status/TS preservation, M-W/M-E, ordinary OPEN, ROM signature guard\n",argv[fixture]);
 }
}

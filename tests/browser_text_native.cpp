// SPDX-License-Identifier: GPL-3.0-or-later
#include "tcbm_commands.h"
#include "cbm_diskimage.h"
#include <string>
#include <vector>
#include <cstdio>
#include <cstring>
extern void NativeFatFSRoot(const std::string&);
extern "C" {
uint8_t plus4tcbm_outputa[2]={255,255},plus4tcbm_outputb[2]={255,255},plus4tcbm_outputc[2]={255,255};
void keyboard_set_keyarr(int,int,int) {}
void plus4tcbm_update_pa(uint8_t,unsigned) {}
void plus4tcbm_update_pc(uint8_t,unsigned) {}
}
#define CHECK(x) do{if(!(x)){fprintf(stderr,"FAIL DOS text:%d: %s\n",__LINE__,#x);return 1;}}while(0)
struct TextProbe:TCBM_Commands {
 void OpenText(const char* text) {
  EnterOpenState(0);channels[0].cursor=strlen(text);
  memcpy(channels[0].buffer,text,channels[0].cursor);FinaliseOpenState(0);
 }
 bool ReadCheck() {
  if(!PrepareLoadChannel(0,false) || !channels[0].open)return false;
  u8 bytes[131];UINT n=0;
  if(channels[0].imageFile) {
   while(n<sizeof(bytes) && cbm_image_read_channel_byte(0,bytes[n]))++n;
  } else if(f_read(&channels[0].file,bytes,sizeof(bytes),&n)!=FR_OK)return false;
  bool ok=n==131 && bytes[0]==0 && bytes[1]==0x50;
  for(unsigned i=0;i<129;++i)ok=ok && bytes[i+2]==i;
  channels[0].Close();return ok;
 }
 std::vector<u8> Listing(const char* query) {
  OpenText(query);PrepareDirectoryResponse(0,false);return directoryStreams[0];
 }
 const char* Status() {return errorMessage;}
 void SendCommand(const char* command) {
  EnterOpenState(15);channels[15].cursor=strlen(command);
  memcpy(channels[15].buffer,command,channels[15].cursor);FinaliseOpenState(15);
 }
 const char* Name() {return reinterpret_cast<const char*>(channels[0].command);}
 void Command(const char* text) {
  channels[15].cursor=strlen(text);memcpy(channels[15].buffer,text,channels[15].cursor);
  ProcessCommand();
 }
 unsigned Length() {return channels[15].cursor;}
};
static bool contains(const std::vector<u8>& bytes,const char* text) {
 auto normal=bytes;for(u8& c:normal)if(c>=0xc1 && c<=0xda)c-=0x80;
 return std::search(normal.begin(),normal.end(),text,text+strlen(text))!=normal.end();
}
int main(int argc,char** argv) {
 CHECK(argc==2);NativeFatFSRoot(argv[1]);
 TextProbe text;
 for(const char* suffix:{"","\r","\rX","\r\r"}) {
  std::string name=std::string("CHECK")+suffix;
  text.OpenText(name.c_str());CHECK(!strcmp(text.Name(),"CHECK"));
  text.MirrorEmulationOpenCommand(0,reinterpret_cast<const u8*>(name.data()),name.size());
  CHECK(!strcmp(text.Name(),"CHECK"));
  std::string command=std::string("I")+suffix;
  text.Command(command.c_str());CHECK(text.Length()==1);
 }
 // Binary payloads must retain CR both as a final byte and before a final byte.
 for(const char* binary:{"P\2\r","P\2\rX","M-W\1\3\1\r","U0>\t\r"}) {
  text.Command(binary);CHECK(text.Length()==strlen(binary));
 }

 for(const char* medium:{"fat","d64","d71","d80","d81","d82"}) {
  CHECK(f_chdir("/")==FR_OK);
  if(!strcmp(medium,"fat"))CHECK(f_chdir("fat")==FR_OK);
  else CHECK(cbm_image_mount((std::string("disk.")+medium).c_str()));
  for(const char* suffix:{"","\r","\rX","\r\r"}) {
   TextProbe io;
   io.OpenText((std::string("CHECK")+suffix).c_str());CHECK(io.ReadCheck());
   auto listing=io.Listing((std::string("$:CHECK")+suffix).c_str());
   CHECK(contains(listing,"CHECK"));if(!strcmp(medium,"fat"))CHECK(!contains(listing,"OTHER"));
   io.SendCommand((std::string("R0:RENAMED=CHECK")+suffix).c_str());
   if(strncmp(io.Status(),"00",2))fprintf(stderr,"%s suffix=%u rename status=%s\n",medium,unsigned(strlen(suffix)),io.Status());
   CHECK(!strncmp(io.Status(),"00",2));
   io.OpenText("RENAMED");CHECK(io.ReadCheck());
   io.SendCommand("R0:CHECK=RENAMED");CHECK(!strncmp(io.Status(),"00",2));
  }
  if(strcmp(medium,"fat") && strcmp(medium,"d64")) {
   TextProbe io;io.SendCommand("N0:CLEAR\rX");CHECK(!strncmp(io.Status(),"00",2));
   auto listing=io.Listing("$");CHECK(contains(listing,"CLEAR"));
   CHECK(!contains(listing,"CHECK"));CHECK(!contains(listing,"\rX"));
  }
  cbm_image_unmount();printf("PASS DOS text: %s, no CR / CR / CR+byte / repeated CR, LOAD, directory, rename\n",medium);
 }
}

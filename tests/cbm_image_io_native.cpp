// SPDX-License-Identifier: GPL-3.0-or-later
#include "cbm_diskimage.h"
#include "cbm_files.h"
#include <fstream>
#include <iterator>
#include <vector>
#include <string>
#include <cstdio>
extern void NativeFatFSFail(const std::string&);
extern void NativeFatFSFailNth(const std::string&,unsigned);
#define CHECK(x) do { if(!(x)){fprintf(stderr,"FAIL line %d: %s (DOS %d)\n",__LINE__,#x,cbm_image_error());return 1;} } while(0)
static std::vector<char> contents(const char* path){std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
int main(int argc,char** argv){
 CHECK(argc==2);CHECK(cbm_image_mount(argv[1]));
 auto original=contents(argv[1]);u8 first[1025],second[509];
 for(unsigned i=0;i<sizeof(first);++i)first[i]=i*17+3;
 for(unsigned i=0;i<sizeof(second);++i)second[i]=i*29+5;
 CHECK(cbm_image_open_write(4,"first",CBM_T_PRG));
 CHECK(!cbm_image_open_write(5,"second",CBM_T_SEQ));CHECK(cbm_image_error()==70);
 CHECK(cbm_image_write_channel(4,first,sizeof(first)));CHECK(contents(argv[1])==original);
 CHECK(cbm_image_finish_channel(4));CHECK(contents(argv[1])!=original);
 CHECK(cbm_image_open_write(5,"second",CBM_T_SEQ));CHECK(cbm_image_write_channel(5,second,sizeof(second)));CHECK(cbm_image_finish_channel(5));
 CHECK(!cbm_image_open_write(4,"first",CBM_T_PRG));CHECK(cbm_image_error()==63);
 cbm_image_set_write_protected(true);CHECK(!cbm_image_open_write(4,"blocked",CBM_T_PRG));CHECK(cbm_image_error()==26);cbm_image_set_write_protected(false);
 u32 size;CHECK(cbm_image_open_file(4,"first",size));CHECK(cbm_image_open_file(5,"second",size,CBM_T_SEQ));
 for(unsigned i=0;i<sizeof(first);++i){u8 byte;CHECK(cbm_image_read_channel_byte(4,byte));CHECK(byte==first[i]);
  if(i<sizeof(second)){CHECK(cbm_image_read_channel_byte(5,byte));CHECK(byte==second[i]);}
  if(i%97==0){CbmImageDirListEntry entries[8];CHECK(cbm_image_collect_dir_entries(entries,8)==2);}
 }
 CHECK(cbm_image_channel_at_eof(4));CHECK(cbm_image_channel_at_eof(5));cbm_image_close_all_channels();
 auto before=contents(argv[1]);CHECK(cbm_image_open_write(4,"failure",CBM_T_PRG));
 NativeFatFSFail("write");CHECK(!cbm_image_write_channel(4,first,sizeof(first)));CHECK(!cbm_image_finish_channel(4));CHECK(contents(argv[1])==before);
 CHECK(cbm_image_open_write(4,"failure",CBM_T_PRG));CHECK(cbm_image_write_channel(4,first,sizeof(first)));
 NativeFatFSFailNth("rename",2);CHECK(!cbm_image_finish_channel(4));CHECK(contents(argv[1])==before);
 unsigned deleted=0;CHECK(cbm_image_edit_command("R:RENAMED=FIRST",deleted));CHECK(cbm_image_edit_command("S:SEC?ND",deleted));CHECK(deleted==1);
 if(std::string(argv[1]).find(".d64")==std::string::npos)CHECK(cbm_image_edit_command("V",deleted));CHECK(cbm_image_open_file(4,"renamed",size));
 for(unsigned i=0;i<sizeof(first);++i){u8 byte;CHECK(cbm_image_read_channel_byte(4,byte));CHECK(byte==first[i]);}
 struct Reader:p1551::ImageReader {
  FIL file;
  bool read(size_t off,void* out,size_t n)override {UINT got=0;return f_lseek(&file,off)==FR_OK&&f_read(&file,out,n,&got)==FR_OK&&got==n;}
 } reader;
 CHECK(f_open(&reader.file,argv[1],FA_READ)==FR_OK);p1551::CbmFiles fs;unsigned free=0;
 CHECK(fs.mount(reader,f_size(&reader.file)));CHECK(fs.free_blocks(free));
 CHECK(unsigned(cbm_image_get_fs()->blocksfree)==free);CHECK(f_close(&reader.file)==FR_OK);
 cbm_image_unmount();puts("PASS transaction rollback, write protect, PRG/SEQ, interleaved readers and directory IO, R/S/V");
}

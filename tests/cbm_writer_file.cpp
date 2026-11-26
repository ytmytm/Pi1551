// SPDX-License-Identifier: GPL-3.0-or-later
#include "cbm_files.h"
#include <fstream>
#include <iterator>
#include <vector>
#include <cstring>
#include <cstdio>
struct Image:p1551::ImageWriter {
    std::vector<uint8_t> bytes;
    bool read(size_t off,void* out,size_t n)override{if(off>bytes.size()||n>bytes.size()-off)return false;memcpy(out,bytes.data()+off,n);return true;}
    bool write(size_t off,const void* in,size_t n)override{if(off>bytes.size()||n>bytes.size()-off)return false;memcpy(bytes.data()+off,in,n);return true;}
};
int main(int argc,char** argv){
    if(argc!=2&&argc!=3)return 2;std::ifstream input(argv[1],std::ios::binary);Image image;image.bytes={std::istreambuf_iterator<char>(input),{}};if(!input&&image.bytes.empty())return 2;
    if(argc==3){
        const bool quick=!strcmp(argv[2],"--quick-format");
        if(quick||!strcmp(argv[2],"--full-format")){
            p1551::CbmWriter editor;const uint8_t id[]={'N','W'};
            if(!editor.edit(image,image.bytes.size())||
               !editor.format_disk(quick?"QUICK":"FORMATTED",quick?nullptr:id))return 7;
            std::ofstream output(argv[1],std::ios::binary|std::ios::trunc);
            output.write((const char*)image.bytes.data(),image.bytes.size());return output?0:3;
        }
        if(!strcmp(argv[2],"--validate")||!strcmp(argv[2],"--damage")){
            p1551::CbmWriter editor;
            if(!strcmp(argv[2],"--validate")){
                if(!editor.edit(image,image.bytes.size())||!editor.validate())return 5;
            }else{
                p1551::CbmFiles fs;p1551::CbmFiles::Directory dir;p1551::CbmFiles::Entry entry;
                if(!fs.mount(image,image.bytes.size())||!fs.directory(dir))return 6;
                unsigned track=18,sector=0,counter=4;
                if(fs.format()==p1551::CbmFiles::Format::D81){track=40;sector=1;counter=16;}
                if(fs.format()==p1551::CbmFiles::Format::D80||fs.format()==p1551::CbmFiles::Format::D82){track=38;counter=6;}
                size_t offset;
                if(!fs.offset(track,sector,offset))return 6;
                image.bytes[offset+counter]=0;image.bytes[offset+counter+1]^=1;
                unsigned damaged=0;
                while(fs.next(dir,entry)>0){
                    if(!fs.offset(dir.chain.track,dir.chain.sector,offset))return 6;
                    const unsigned slot=32*(dir.slot-1);
                    if(!memcmp(entry.name,"RENAMED",7)){image.bytes[offset+slot+30]=99;++damaged;}
                    if(!memcmp(entry.name,"EXTRA8",6)){image.bytes[offset+slot+2]&=0x7f;++damaged;}
                }
                if(damaged!=2)return 6;
            }
            std::ofstream output(argv[1],std::ios::binary|std::ios::trunc);
            output.write((const char*)image.bytes.data(),image.bytes.size());return output?0:3;
        }
        if(!strcmp(argv[2],"--edit")){
            p1551::CbmWriter editor;unsigned deleted=0;
            if(!editor.edit(image,image.bytes.size())||
               !editor.rename_file("PWRITE","RENAMED")||
               !editor.scratch("SWR?TE",deleted)||deleted!=1)return 4;
            std::ofstream output(argv[1],std::ios::binary|std::ios::trunc);
            output.write((const char*)image.bytes.data(),image.bytes.size());return output?0:3;
        }
        if(strcmp(argv[2],"--free"))return 2;
        p1551::CbmFiles fs;unsigned count;
        if(!fs.mount(image,image.bytes.size())||!fs.free_blocks(count))return 3;
        printf("%u\n",count);return 0;
    }
    struct File {const char* name;uint8_t type;unsigned size,mul,add;};
    for(auto file:{File{"PWRITE",2,1025,17,3},File{"SWRITE",1,509,29,5},File{"UWRITE",3,1,7,9}}){
        p1551::CbmWriter writer;if(!writer.open(image,image.bytes.size(),(const uint8_t*)file.name,strlen(file.name),file.type))return 10+writer.error();
        std::vector<uint8_t> data(file.size);for(unsigned i=0;i<data.size();++i)data[i]=(i*file.mul+file.add)&255;
        for(unsigned pos=0;pos<data.size();){unsigned n=data.size()-pos;if(n>137)n=137;if(!writer.append(data.data()+pos,n))return 20+writer.error();pos+=n;}
        if(!writer.close())return 30+writer.error();
    }
    for(unsigned i=0;i<9;++i){char name[8];snprintf(name,sizeof(name),"EXTRA%u",i);uint8_t byte=i;
        p1551::CbmWriter writer;if(!writer.open(image,image.bytes.size(),(const uint8_t*)name,strlen(name),2)||!writer.append(&byte,1)||!writer.close())return 40+writer.error();}
    std::ofstream output(argv[1],std::ios::binary|std::ios::trunc);output.write((const char*)image.bytes.data(),image.bytes.size());return output?0:3;
}

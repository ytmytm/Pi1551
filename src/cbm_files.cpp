// SPDX-License-Identifier: GPL-3.0-or-later
// Geometry/CBM directory layout reimplemented from Pi1551 (THIRD_PARTY.md).
#include "cbm_files.h"
#include <string.h>
namespace p1551 {
unsigned CbmFiles::sectors(unsigned t)const{
    if(!t||t>track_count)return 0;
    if(kind==Format::D81)return 40;
    if(kind==Format::D71)t=(t-1)%35+1;
    if(kind==Format::D80||kind==Format::D82){t=(t-1)%77+1;return t<40?29:t<54?27:t<65?25:23;}
    return t<18?21:t<25?19:t<31?18:17;
}
unsigned CbmFiles::blocks()const{unsigned n=0;for(unsigned t=1;t<=track_count;++t)n+=sectors(t);return n;}
bool CbmFiles::offset(unsigned t,unsigned s,size_t& off)const{
    if(!sectors(t)||s>=sectors(t))return false;
    off=s;for(unsigned i=1;i<t;++i)off+=sectors(i);off*=256;return true;
}
bool CbmFiles::mount(ImageReader& reader,size_t size){
    source=nullptr;kind=Format::None;track_count=header_track=0;data_size=0;
    struct Geometry {size_t bytes;Format kind;unsigned tracks,header;bool errors;};
    const Geometry geometries[]={
        {174848,Format::D64,35,18,true},{196608,Format::D64,40,18,true},{205312,Format::D64,42,18,true},
        {349696,Format::D71,70,18,true},{819200,Format::D81,80,40,true},
        {533248,Format::D80,77,39,false},{1066496,Format::D82,154,39,false}};
    for(const auto& g:geometries)if(size==g.bytes||(g.errors&&size==g.bytes+g.bytes/256)){
        kind=g.kind;track_count=g.tracks;header_track=g.header;data_size=g.bytes;source=&reader;
        uint8_t header[256];if(read_sector(header_track,0,header)&&sectors(header[0])&&header[1]<sectors(header[0]))return true;
        source=nullptr;kind=Format::None;track_count=header_track=0;data_size=0;return false;
    }
    return false;
}
bool CbmFiles::read_sector(unsigned t,unsigned s,uint8_t* data){
    size_t off=0;return source&&data&&offset(t,s,off)&&off<data_size&&source->read(off,data,256);
}
bool CbmFiles::title(uint8_t* name,uint8_t* id){
    uint8_t header[256];if(!source||!read_sector(header_track,0,header))return false;
    unsigned start=kind==Format::D81?4:(kind==Format::D80||kind==Format::D82)?6:144;
    memcpy(name,header+start,16);unsigned idoff=kind==Format::D81?22:(kind==Format::D80||kind==Format::D82)?24:162;
    memcpy(id,header+idoff,2);return true;
}
bool CbmFiles::directory(Directory& dir){
    dir={};uint8_t header[256];if(!source||!read_sector(header_track,0,header))return false;
    if(kind==Format::D80||kind==Format::D82){dir.chain.track=39;dir.chain.sector=1;}
    else {dir.chain.track=header[0];dir.chain.sector=header[1];}
    dir.slot=0;return true;
}
int CbmFiles::next(Directory& dir,Entry& entry){
    uint8_t sector[256];
    while(dir.chain.track){
        if(!read_sector(dir.chain.track,dir.chain.sector,sector))return -1;
        if(dir.slot>=8){
            if(++dir.chain.hops>blocks())return -1;
            dir.chain.track=sector[0];dir.chain.sector=sector[1];dir.slot=0;continue;
        }
        unsigned off=32*dir.slot++;if(!(sector[off+2]&7))continue;
        entry.type=sector[off+2];entry.track=sector[off+3];entry.sector=sector[off+4];
        memcpy(entry.name,sector+off+5,16);entry.blocks=sector[off+30]|unsigned(sector[off+31])<<8;
        return 1;
    }
    return 0;
}
int CbmFiles::read(Chain& chain,uint8_t* data,unsigned capacity,unsigned& count){
    count=0;if(!capacity||!data)return -1;if(chain.end)return 0;
    uint8_t sector[256];
    while(count<capacity&&!chain.end){
        if(!chain.track||!read_sector(chain.track,chain.sector,sector))return -1;
        unsigned end=sector[0]?256:unsigned(sector[1])+1;
        if(chain.position<2||chain.position>end)return -1;
        unsigned n=end-chain.position;if(n>capacity-count)n=capacity-count;
        memcpy(data+count,sector+chain.position,n);chain.position+=n;count+=n;
        if(chain.position==end){
            if(!sector[0])chain.end=true;
            else {if(++chain.hops>=blocks())return -1;chain.track=sector[0];chain.sector=sector[1];chain.position=2;}
        }
    }
    return count?1:0;
}

bool CbmWriter::read_sector(unsigned track,unsigned sector,uint8_t* data){
    size_t offset=0;
    if(!image||!fs.offset(track,sector,offset)||!image->read(offset,data,256)){problem=Io;return false;}
    return true;
}
bool CbmWriter::write_sector(unsigned track,unsigned sector,const uint8_t* data){
    size_t offset=0;
    if(!image||!fs.offset(track,sector,offset)||!image->write(offset,data,256)){problem=Io;return false;}
    size_t plain=size_t(fs.blocks())*256;
    if(image_size==plain+fs.blocks()){const uint8_t good=1;if(!image->write(plain+offset/256,&good,1)){problem=Io;return false;}}
    return true;
}
static bool bam(const CbmFiles& fs,unsigned track,unsigned& bt,unsigned& bs,unsigned& bitmap,
                    unsigned& ct,unsigned& cs,unsigned& count){
    bt=ct=bs=cs=bitmap=count=0;
    switch(fs.format()){
    case CbmFiles::Format::D64:
        if(track>35)return false;
        bt=ct=18;bitmap=5+4*(track-1);count=bitmap-1;return true;
    case CbmFiles::Format::D71:
        if(track<=35){bt=ct=18;bitmap=5+4*(track-1);count=bitmap-1;return true;}
        if(track>70)return false;
        bt=53;bs=0;bitmap=3*(track-36);ct=18;cs=0;count=221+(track-36);return true;
    case CbmFiles::Format::D81:
        if(track>80)return false;
        bt=ct=40;bs=cs=track<=40?1:2;
        bitmap=17+6*((track-1)%40);count=bitmap-1;return true;
    case CbmFiles::Format::D80:
    case CbmFiles::Format::D82: {
        const unsigned starts[]={1,51,101,151},sectors[]={0,3,6,9};
        unsigned groups=fs.format()==CbmFiles::Format::D80?2:4,index=0;
        while(index+1<groups&&track>=starts[index+1])++index;
        if(index>=groups)return false;
        bt=ct=38;bs=cs=sectors[index];
        bitmap=7+5*(track-starts[index]);count=bitmap-1;return bitmap+3<256;
    }
    default:return false;
    }
}
bool CbmFiles::free_blocks(unsigned& count){
    count=0;
    uint8_t block[256];
    unsigned loaded_track=0,loaded_sector=0;
    for(unsigned t=1;t<=tracks();++t){
        // DOS excludes directory tracks, including the second D71 BAM track.
        if(t==header_track||(kind==Format::D71&&t==53))continue;
        unsigned bt,bs,bitmap,ct,cs,index;
        if(!bam(*this,t,bt,bs,bitmap,ct,cs,index))return false;
        if(ct!=loaded_track||cs!=loaded_sector){
            if(!read_sector(ct,cs,block))return false;
            loaded_track=ct;loaded_sector=cs;
        }
        count+=block[index];
    }
    return loaded_track!=0;
}
bool CbmWriter::set_allocation(unsigned track,unsigned sector,bool allocate){
    unsigned bt,bs,bitmap,ct,cs,count;
    if(!bam(fs,track,bt,bs,bitmap,ct,cs,count)||sector>=fs.sectors(track))return false;
    uint8_t block[256];if(!read_sector(bt,bs,block))return false;
    unsigned byte=bitmap+(sector>>3),mask=1u<<(sector&7);
    if(byte>=256||bool(block[byte]&mask)!=allocate)return false;
    block[byte]^=uint8_t(mask);
    auto adjust=[&](uint8_t& free){
        if(allocate?!free:free>=fs.sectors(track)){problem=BadImage;return false;}
        if(allocate)--free;else ++free;
        return true;
    };
    if(bt==ct&&bs==cs)return adjust(block[count])&&write_sector(bt,bs,block);
    if(!write_sector(bt,bs,block))return false;
    uint8_t counts[256];if(!read_sector(ct,cs,counts))return false;
    return adjust(counts[count])&&write_sector(ct,cs,counts);
}
bool CbmWriter::allocate(unsigned& track,unsigned& sector,bool directory_only){
    unsigned first=directory_only?directory_track:1,last=directory_only?directory_track:fs.tracks();
    for(unsigned t=first;t<=last;++t)for(unsigned s=0;s<fs.sectors(t);++s){
        if(set_allocation(t,s,true)){track=t;sector=s;return true;}
        if(problem!=Ok)return false;
    }
    problem=DiskFull;return false;
}
bool CbmWriter::find_directory(const uint8_t* name,unsigned length){
    if(!length||length>16){problem=BadImage;return false;}
    uint8_t directory[256];
    CbmFiles::Directory dir;if(!fs.directory(dir)){problem=BadImage;return false;}
    unsigned free_track=0,free_sector=0,free_slot=0,last_track=0,last_sector=0,guard=0;
    while(dir.chain.track){
        if(++guard>fs.blocks()||!read_sector(dir.chain.track,dir.chain.sector,directory))return false;
        last_track=dir.chain.track;last_sector=dir.chain.sector;
        for(unsigned slot=0;slot<8;++slot){unsigned off=32*slot;
            if(!(directory[off+2]&7)){if(!free_track){free_track=last_track;free_sector=last_sector;free_slot=slot;}continue;}
            unsigned n=0;while(n<16&&directory[off+5+n]!=0xa0)++n;
            if(n==length&&!memcmp(directory+off+5,name,length)){problem=Exists;return false;}
        }
        dir.chain.track=directory[0];dir.chain.sector=directory[1];
    }
    if(free_track){directory_track=free_track;directory_sector=free_sector;directory_slot=free_slot;return read_sector(free_track,free_sector,directory);}
    directory_track=last_track;unsigned new_track=0,new_sector=0;
    if(!allocate(new_track,new_sector,true))return false;
    if(!read_sector(last_track,last_sector,directory))return false;
    directory[0]=new_track;directory[1]=new_sector;if(!write_sector(last_track,last_sector,directory))return false;
    memset(directory,0,sizeof(directory));directory[1]=255;
    if(!write_sector(new_track,new_sector,directory))return false;
    directory_track=new_track;directory_sector=new_sector;directory_slot=0;return true;
}
bool CbmWriter::edit(ImageWriter& target,size_t size){
    *this=CbmWriter{};image=&target;image_size=size;
    if(!fs.mount(target,size)){problem=BadImage;return false;}
    return true;
}
bool CbmWriter::open(ImageWriter& target,size_t size,const uint8_t* name,unsigned length,uint8_t type){
    if(!edit(target,size))return false;
    if(type<1||type>3){problem=BadImage;return false;}
    file_type=type;
    if(!name||!length||length>16){problem=BadImage;return false;}
    memset(filename,0xa0,sizeof(filename));memcpy(filename,name,length);
    return find_directory(name,length);
}
static bool name_matches(const char* pattern,const CbmFiles::Entry& entry,bool wildcard){
    for(unsigned i=0;i<16;++i){
        if(wildcard&&*pattern=='*')return true;
        if(entry.name[i]==0xa0)return !*pattern;
        if(!*pattern||((!wildcard||*pattern!='?')&&uint8_t(*pattern)!=entry.name[i]))return false;
        ++pattern;
    }
    return !*pattern||(wildcard&&*pattern=='*');
}
bool CbmWriter::rename_file(const char* source,const char* target){
    const unsigned length=strlen(target);
    if(!length||length>16){problem=BadImage;return false;}
    CbmFiles::Directory dir;
    if(!fs.directory(dir)){problem=BadImage;return false;}
    CbmFiles::Entry entry;
    unsigned track=0,sector=0,slot=0;
    int rc;
    while((rc=fs.next(dir,entry))>0){
        if(name_matches(target,entry,false)){problem=Exists;return false;}
        if(!track&&name_matches(source,entry,false)){
            track=dir.chain.track;sector=dir.chain.sector;slot=dir.slot-1;
        }
    }
    if(rc<0){problem=BadImage;return false;}
    if(!track){problem=Missing;return false;}
    uint8_t directory[256];
    if(!read_sector(track,sector,directory))return false;
    uint8_t* name=directory+32*slot+5;
    memset(name,0xa0,16);memcpy(name,target,length);
    return write_sector(track,sector,directory);
}
bool CbmWriter::release_chain(unsigned track,unsigned sector){
    unsigned remaining=fs.blocks();
    while(track){
        uint8_t block[256];
        if(!remaining--){problem=BadImage;return false;}
        if(!read_sector(track,sector,block))return false;
        if(!set_allocation(track,sector,false)){
            if(problem==Ok)problem=BadImage;
            return false;
        }
        track=block[0];sector=block[1];
    }
    return true;
}
bool CbmWriter::scratch(const char* pattern,unsigned& deleted){
    CbmFiles::Directory dir;
    if(!fs.directory(dir)){problem=BadImage;return false;}
    CbmFiles::Entry entry;
    int rc;
    while((rc=fs.next(dir,entry))>0){
        if((entry.type&0x40)||!name_matches(pattern,entry,true))continue;
        if((entry.type&7)>3){problem=Unsupported;return false;}
        if(!release_chain(entry.track,entry.sector))return false;
        uint8_t directory[256];
        if(!read_sector(dir.chain.track,dir.chain.sector,directory))return false;
        directory[32*(dir.slot-1)+2]=0;
        if(!write_sector(dir.chain.track,dir.chain.sector,directory))return false;
        ++deleted;
    }
    if(rc<0){problem=BadImage;return false;}
    return true;
}
bool CbmWriter::mark_used(uint8_t* used,unsigned track,unsigned sector){
    size_t offset;
    if(!fs.offset(track,sector,offset)){problem=BadImage;return false;}
    const unsigned index=offset/256, mask=1u<<(index%8);
    if(used[index/8]&mask){problem=BadImage;return false;}
    used[index/8]|=uint8_t(mask);
    return true;
}
bool CbmWriter::mark_chain(uint8_t* used,unsigned track,unsigned sector,unsigned& count){
    uint8_t block[256];
    count=0;
    while(track){
        if(!mark_used(used,track,sector)||!read_sector(track,sector,block))return false;
        ++count;track=block[0];sector=block[1];
    }
    return true;
}
bool CbmWriter::rebuild_bam(const uint8_t* used){
    uint8_t bitmap[256], split_counts[256];
    unsigned loaded_track=0,loaded_sector=0,index=0;
    bool split=false;
    const unsigned bytes=fs.format()==CbmFiles::Format::D81?5:
        (fs.format()==CbmFiles::Format::D80||fs.format()==CbmFiles::Format::D82)?4:3;
    for(unsigned track=1;track<=fs.tracks();++track){
        unsigned bt,bs,bits,ct,cs,free_offset;
        if(!bam(fs,track,bt,bs,bits,ct,cs,free_offset)){problem=BadImage;return false;}
        if(bt!=loaded_track||bs!=loaded_sector){
            if(loaded_track&&!write_sector(loaded_track,loaded_sector,bitmap))return false;
            if(!read_sector(bt,bs,bitmap))return false;
            loaded_track=bt;loaded_sector=bs;
        }
        const bool separate=bt!=ct||bs!=cs;
        if(separate&&!split){
            if(!read_sector(ct,cs,split_counts))return false;
            split=true;
        }
        memset(bitmap+bits,0,bytes);
        unsigned count=0;
        for(unsigned s=0;s<fs.sectors(track);++s,++index){
            if(used[index/8]&(1u<<(index%8)))continue;
            bitmap[bits+s/8]|=uint8_t(1u<<(s%8));++count;
        }
        (separate?split_counts:bitmap)[free_offset]=uint8_t(count);
    }
    return write_sector(loaded_track,loaded_sector,bitmap)&&
           (!split||write_sector(18,0,split_counts)); // D71 second-side counts
}
bool CbmWriter::validate(){
    const auto format=fs.format();
    const bool pet=format==CbmFiles::Format::D80||format==CbmFiles::Format::D82;
    if(!pet&&format!=CbmFiles::Format::D71&&format!=CbmFiles::Format::D81){
        problem=Unsupported;return false;
    }
    constexpr unsigned MaxSectors=4166; // D82
    uint8_t used[(MaxSectors+7)/8]{}, block[256];
    const unsigned header=pet?39:format==CbmFiles::Format::D81?40:18;
    if(!mark_used(used,header,0)||!read_sector(header,0,block))return false;
    if(!pet&&!memcmp(block+0xad,"GEOS format V1.",15)){problem=Unsupported;return false;}
    if(pet){
        // Use the same standard BAM layout as the writer. Verify the
        // linked ranges before overwriting counters in those sectors.
        const unsigned groups=format==CbmFiles::Format::D80?2:4;
        if(block[0]!=38||block[1]!=0){problem=Unsupported;return false;}
        for(unsigned i=0;i<groups;++i){
            if(!mark_used(used,38,3*i)||!read_sector(38,3*i,block))return false;
            const bool last=i+1==groups;
            if(block[4]!=50*i+1||block[5]!=(last?fs.tracks()+1:50*(i+1)+1)||
               block[0]!=(last?39:38)||block[1]!=(last?1:3*(i+1))){
                problem=Unsupported;return false;
            }
        }
    }else if(format==CbmFiles::Format::D81){
        if(!mark_used(used,40,1)||!mark_used(used,40,2))return false;
    }else{
        for(unsigned s=0;s<fs.sectors(53);++s)if(!mark_used(used,53,s))return false;
    }
    CbmFiles::Directory dir;
    if(!fs.directory(dir)){problem=BadImage;return false;}
    unsigned count;
    if(!mark_chain(used,dir.chain.track,dir.chain.sector,count))return false;
    unsigned track=dir.chain.track,sector=dir.chain.sector;
    while(track){
        if(!read_sector(track,sector,block))return false;
        bool changed=false;
        for(unsigned slot=0;slot<8;++slot){
            uint8_t* entry=block+32*slot;
            unsigned type=entry[2]&7;
            if(type>3){problem=Unsupported;return false;}
            if(!type)continue;
            if(!(entry[2]&0x80)){entry[2]=0;changed=true;continue;}
            if(!mark_chain(used,entry[3],entry[4],count))return false;
            if(count!=(entry[30]|unsigned(entry[31])<<8)){
                entry[30]=uint8_t(count);entry[31]=uint8_t(count>>8);changed=true;
            }
        }
        if(changed&&!write_sector(track,sector,block))return false;
        track=block[0];sector=block[1];
    }
    return rebuild_bam(used);
}
bool CbmWriter::format_disk(const char* name,const uint8_t* new_id){
    const auto format=fs.format();
    const bool pet=format==CbmFiles::Format::D80||format==CbmFiles::Format::D82;
    const bool d81=format==CbmFiles::Format::D81;
    if(!pet&&!d81&&format!=CbmFiles::Format::D71){problem=Unsupported;return false;}
    const size_t length=strlen(name);
    if(!length||length>16){problem=BadImage;return false;}
    const unsigned track=pet?39:d81?40:18;
    const unsigned first_dir=d81?3:1;
    const unsigned name_offset=pet?6:d81?4:144;
    uint8_t sector[256]{},id[2];
    if(new_id){
        memcpy(id,new_id,2);
        // Write sequentially, then reset any optional per-sector error map.
        const size_t data_size=size_t(fs.blocks())*sizeof(sector);
        for(size_t offset=0;offset<data_size;offset+=sizeof(sector)){
            if(!image->write(offset,sector,sizeof(sector))){problem=Io;return false;}
        }
        if(image_size>data_size){
            memset(sector,1,sizeof(sector));
            for(size_t offset=data_size;offset<image_size;offset+=sizeof(sector)){
                const size_t remaining=image_size-offset;
                if(!image->write(offset,sector,remaining<sizeof(sector)?remaining:sizeof(sector))){
                    problem=Io;return false;
                }
            }
        }
    }else if(!fs.title(sector,id)){problem=Io;return false;}

    memset(sector,0,sizeof(sector));
    sector[0]=pet?38:track;
    sector[1]=pet?0:first_dir;
    sector[2]=pet?'C':d81?'D':'A';
    if(format==CbmFiles::Format::D71)sector[3]=0x80;
    memset(sector+name_offset,0xa0,d81?25:27);
    memcpy(sector+name_offset,name,length);
    memcpy(sector+name_offset+18,id,2);
    sector[name_offset+21]=d81?'3':'2';
    sector[name_offset+22]=sector[2];
    if(!write_sector(track,0,sector))return false;

    memset(sector,0,sizeof(sector));
    sector[1]=255;
    if(!write_sector(track,first_dir,sector))return false;

    memset(sector,0,sizeof(sector));
    if(pet){
        const unsigned groups=format==CbmFiles::Format::D80?2:4;
        sector[2]='C';
        for(unsigned i=0;i<groups;++i){
            const bool last=i+1==groups;
            sector[0]=last?39:38;sector[1]=last?1:3*(i+1);
            sector[4]=50*i+1;sector[5]=last?fs.tracks()+1:50*(i+1)+1;
            if(!write_sector(38,3*i,sector))return false;
        }
    }else if(d81){
        sector[0]=40;sector[1]=2;sector[2]='D';sector[3]=0xbb;
        memcpy(sector+4,id,2);sector[6]=0xc0;
        if(!write_sector(40,1,sector))return false;
        sector[0]=0;sector[1]=255;
        if(!write_sector(40,2,sector))return false;
    }else if(!write_sector(53,0,sector))return false;
    return validate();
}
bool CbmWriter::flush_full(){
    if(payload_length!=sizeof(payload)){problem=BadImage;return false;}
    unsigned t=current_track,s=current_sector;if(!t&&!allocate(t,s))return false;
    if(!first_track){first_track=t;first_sector=s;}
    unsigned next_track=0,next_sector=0;if(!allocate(next_track,next_sector))return false;
    uint8_t sector[256];sector[0]=next_track;sector[1]=next_sector;memcpy(sector+2,payload,sizeof(payload));
    if(!write_sector(t,s,sector))return false;
    current_track=next_track;current_sector=next_sector;payload_length=0;++blocks;return true;
}
bool CbmWriter::append(const uint8_t* data,unsigned length){
    if(problem!=Ok||!image||(!data&&length))return false;
    while(length){if(payload_length==sizeof(payload)&&!flush_full())return false;
        unsigned n=sizeof(payload)-payload_length;if(n>length)n=length;
        memcpy(payload+payload_length,data,n);payload_length+=n;data+=n;length-=n;
    }
    return true;
}
bool CbmWriter::close(){
    if(problem!=Ok||!image)return false;
    unsigned t=current_track,s=current_sector;if(!t&&!allocate(t,s))return false;
    if(!first_track){first_track=t;first_sector=s;}
    uint8_t sector[256]{};sector[1]=uint8_t(payload_length+1);memcpy(sector+2,payload,payload_length);
    if(!write_sector(t,s,sector))return false;
    ++blocks;
    uint8_t directory[256];if(!read_sector(directory_track,directory_sector,directory))return false;
    unsigned off=32*directory_slot;memset(directory+off,0,32);directory[off+2]=0x80|file_type;
    directory[off+3]=first_track;directory[off+4]=first_sector;memset(directory+off+5,0xa0,16);
    memcpy(directory+off+5,filename,16);
    directory[off+30]=blocks;directory[off+31]=blocks>>8;
    return write_sector(directory_track,directory_sector,directory);
}
}

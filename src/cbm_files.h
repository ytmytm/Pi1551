// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stddef.h>
#include <stdint.h>
namespace p1551 {
struct ImageReader {
    virtual bool read(size_t offset,void* data,size_t bytes)=0;
protected:
    ~ImageReader()=default;
};
}
namespace p1551 {
// Read-only sector-backed CBM filesystem. Geometry follows Pi1551's
// cbm_diskimage.cpp; each operation uses one sector, not a full image buffer.
class CbmFiles {
public:
    enum class Format {None,D64,D71,D81,D80,D82};
    struct Chain {uint8_t track=0,sector=0;uint16_t position=2,hops=0;bool end=false;};
    struct Entry {uint8_t type=0,track=0,sector=0,name[16]{};uint16_t blocks=0;};
    struct Directory {Chain chain;unsigned slot=8;};
    bool mount(ImageReader& reader,size_t size);
    unsigned sectors(unsigned track)const;
    unsigned tracks()const{return track_count;}
    unsigned blocks()const;
    bool free_blocks(unsigned& count);
    bool offset(unsigned track,unsigned sector,size_t& offset)const;
    bool read_sector(unsigned track,unsigned sector,uint8_t* data);
    bool title(uint8_t* name16,uint8_t* id2);
    bool directory(Directory& dir);
    // 1: entry/byte, 0: clean EOF, -1: malformed/truncated chain or IO failure.
    int next(Directory& dir,Entry& entry);
    int read(Chain& file,uint8_t* data,unsigned capacity,unsigned& count);
    Format format()const{return kind;}
private:
    ImageReader* source=nullptr;
    Format kind=Format::None;unsigned track_count=0,header_track=0;
    size_t data_size=0;
};

// Sequential writer and directory editor for images handled by CbmFiles.
// The caller owns transactionality (firmware writes a temporary copy).
// Geometry and BAM layout follow VICE vdrive-bam; REL is deliberately absent.
struct ImageWriter:ImageReader {
    virtual bool write(size_t offset,const void* data,size_t bytes)=0;
};
class CbmWriter {
public:
    enum Error {Ok,Io,Exists,DiskFull,BadImage,Missing,Unsupported};
    bool open(ImageWriter& image,size_t size,const uint8_t* name,unsigned length,uint8_t type);
    bool append(const uint8_t* data,unsigned length);
    bool close();
    bool edit(ImageWriter& image,size_t size);
    bool rename_file(const char* source,const char* target);
    bool scratch(const char* pattern,unsigned& deleted);
    bool validate();
    bool format_disk(const char* name,const uint8_t* new_id);
    Error error()const{return problem;}
private:
    ImageWriter* image=nullptr;CbmFiles fs;Error problem=Ok;size_t image_size=0;
    uint8_t payload[254]{},filename[16]{};
    unsigned directory_track=0,directory_sector=0,directory_slot=0,payload_length=0,blocks=0;
    uint8_t current_track=0,current_sector=0,first_track=0,first_sector=0,file_type=2;
    bool read_sector(unsigned track,unsigned sector,uint8_t* data);
    bool write_sector(unsigned track,unsigned sector,const uint8_t* data);
    bool set_allocation(unsigned track,unsigned sector,bool allocate);
    bool release_chain(unsigned track,unsigned sector);
    bool mark_used(uint8_t* used,unsigned track,unsigned sector);
    bool mark_chain(uint8_t* used,unsigned track,unsigned sector,unsigned& count);
    bool rebuild_bam(const uint8_t* used);
    bool allocate(unsigned& track,unsigned& sector,bool directory_only=false);
    bool flush_full();
    bool find_directory(const uint8_t* name,unsigned length);
};
}

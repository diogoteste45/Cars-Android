#pragma once
#include "cars/pe.hpp"
#include <algorithm>
#include <initializer_list>
namespace fixture {
inline std::vector<cars::u8> make() {
    using namespace cars; std::vector<u8> b(0xc00);
    auto w16=[&](std::size_t p,u16 v){for(unsigned i=0;i<2;++i)b[p+i]=u8(v>>(8*i));};
    auto w32=[&](std::size_t p,u32 v){for(unsigned i=0;i<4;++i)b[p+i]=u8(v>>(8*i));};
    auto str=[&](std::size_t p,const char* s){while(*s)b[p++]=u8(*s++);};
    auto code=[&](std::size_t p,std::initializer_list<u8> v){std::copy(v.begin(),v.end(),b.begin()+p);};
    w16(0,0x5a4d);w32(0x3c,0x80);w32(0x80,0x4550);w16(0x84,0x14c);w16(0x86,4);w16(0x94,224);w16(0x96,0x102);
    const std::size_t o=0x98;w16(o,0x10b);w32(o+16,0x1000);w32(o+28,0x400000);w32(o+32,0x1000);w32(o+36,0x200);w32(o+56,0x5000);w32(o+60,0x400);w32(o+92,16);
    auto dir=[&](unsigned i,u32 r,u32 size){w32(o+96+i*8,r);w32(o+100+i*8,size);};dir(0,0x2040,0x40);dir(1,0x2080,40);dir(5,0x3000,12);
    auto sec=[&](unsigned i,const char* n,u32 r,u32 raw,u32 flags){auto p=o+224+i*40;str(p,n);w32(p+8,0x200);w32(p+12,r);w32(p+16,0x200);w32(p+20,raw);w32(p+36,flags);};
    sec(0,".text",0x1000,0x400,0x60000020);sec(1,".rdata",0x2000,0x600,0x40000040);sec(2,".reloc",0x3000,0x800,0x42000040);sec(3,".pdata",0x4000,0xa00,0x40000040);
    // CALL direto, CALL IAT, CALL EAX, JNZ, RET, JMP [EAX*4+0x402020].
    code(0x400,{0xe8,0x1b,0,0,0,0xff,0x15,0xc0,0x20,0x40,0,0xff,0xd0,0x75,1,0xc3,0xff,0x24,0x85,0x20,0x20,0x40,0});
    for(auto p:{0x420,0x430,0x440,0x450,0x460,0x470})b[p]=0xc3;
    w32(0x600,0x401030);w32(0x800,0x2000);w32(0x804,12);w16(0x808,0x3004);w32(0x604,0x401040);
    w32(0x640+20,1);w32(0x640+28,0x2068);w32(0x668,0x1050);
    w32(0x680,0x20b0);w32(0x68c,0x20d0);w32(0x690,0x20c0);w32(0x6b0,0x20e0);w32(0x6c0,0x20e0);str(0x6d0,"KERNEL32.dll");str(0x6e2,"Sleep");
    w32(0xa00,0x1060);w32(0xa04,0x1061);return b;
}
}

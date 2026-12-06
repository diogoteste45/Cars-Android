// Standalone x86-64 hardware experiment; independent of the vector oracle
// and generated runtime. No proprietary input.
#include <cstdint>
#include <cstdio>
struct Ext80 {std::uint64_t sig;std::uint16_t exp;};
struct Result {std::uint16_t sw{};Ext80 one{},tan{};};
static Result probe(Ext80 x,std::uint16_t cw){
    Result r;
    asm volatile("fninit; fldcw %[cw]; fldt %[x]; fptan; fnstsw %[sw]; "
                 "fstpt %[one]; fstpt %[tan]; fninit"
      : [sw]"=m"(r.sw),[one]"=m"(r.one),[tan]"=m"(r.tan)
      : [cw]"m"(cw),[x]"m"(x) : "memory","st","st(1)");
    return r;
}
static std::uint16_t stack_fault(bool overflow){
    std::uint16_t sw=0;
    if(overflow){
        asm volatile("fninit; fld1; fld1; fld1; fld1; fld1; fld1; fld1; fld1; "
                     "fptan; fnstsw %0; fninit":"=m"(sw)::"memory","st","st(1)","st(2)","st(3)","st(4)","st(5)","st(6)","st(7)");
    }else{
        asm volatile("fninit; fptan; fnstsw %0; fninit":"=m"(sw)::"memory","st","st(1)");
    }
    return sw;
}
int main(){
    bool rounded_up=false, ok=true;
    const Ext80 inputs[]={{0,0},{0x8000000000000000ull,0x3fff},
        {0x8000000000000000ull,0xbfff},{1,0},
        {0xc000000000000001ull,0x7fff},{0x8000000000000001ull,0x7fff}};
    const unsigned pcs[]={0,2,3};
    for(unsigned pc:pcs)for(unsigned rc=0;rc<4;++rc){
        auto cw=std::uint16_t(0x7f|(pc<<8)|(rc<<10));
        for(unsigned i=0;i<sizeof(inputs)/sizeof(inputs[0]);++i){
            auto x=inputs[i];auto r=probe(x,cw);
            std::printf("FPTAN pc=%u rc=%u input=%04x:%016llx sw=%04x one=%04x:%016llx tan=%04x:%016llx\n",
                pc,rc,unsigned(x.exp),static_cast<unsigned long long>(x.sig),unsigned(r.sw),
                unsigned(r.one.exp),static_cast<unsigned long long>(r.one.sig),
                unsigned(r.tan.exp),static_cast<unsigned long long>(r.tan.sig));
            if(i==0)ok=ok&&!(r.sw&0x027f)&&r.one.exp==0x3fff&&r.one.sig==0x8000000000000000ull&&r.tan.exp==0&&r.tan.sig==0;
            if(i==1||i==2){
                ok=ok&&!(r.sw&0x41)&&(r.sw&0x20);
                rounded_up|=(r.sw&0x200)!=0;
            }
        }
    }
    auto under=stack_fault(false),over=stack_fault(true);
    std::printf("FPTAN stack underflow sw=%04x overflow sw=%04x\n",unsigned(under),unsigned(over));
    ok=ok&&(under&0x241)==0x041&&(over&0x241)==0x241&&rounded_up;
    return ok?0:1;
}

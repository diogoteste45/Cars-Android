#include "cars_runtime.hpp"
#include "adpcm_pair.hpp"
#include "byte_loops.hpp"
#include "group_math.hpp"
#include "query_pacing.hpp"
#include "transform_group.hpp"
#include "vertex_batch.hpp"
#include <iostream>
#include <random>
using namespace cars::hle;

template<CarsSse op>
static bool compare_scalar(std::uint32_t a,std::uint32_t b,std::uint32_t control){
    X86Context ref{};
    ref.xmm[2]={a,1,2,3};
    ref.mxcsr=control;
    auto actual=ref;
    cars_sse_binary(ref,2,CarsVec{b,0,0,0},op);
    scalar_group<op>(actual,2,b);
    return ref.xmm==actual.xmm&&ref.mxcsr==actual.mxcsr;
}

int main(){
    QueryPacing q;
    for(int i=0;i<15;++i)if(q.poll(10,true))return 1;
    if(q.poll(11,true)||q.poll(11,false))return 2;
    for(int i=0;i<32;++i)if(q.poll(11,true)!=(i%16==15))return 3;
    if(q.pending!=48||q.polls!=49)return 4;

    AdpcmSample sample{};
    if(!adpcm_sample(0,0,7,-1,0,sample)||sample.pcm||sample.index)return 5;
    if(!adpcm_sample(10,2,16,8,15,sample)||sample.pcm!=-20||sample.index!=10)return 6;
    if(adpcm_sample(32767,0,7,8,7,sample)||adpcm_sample(0,88,1,8,7,sample))return 7;

    X86Dispatch table{};
    table.permanent[0]={0x1000,0x3000};
    X86Context c{};c.dispatch=&table;
    std::vector<std::uint8_t> data(0x3000);
    auto* p=data.data();
    std::memcpy(p+0x1000,"aBCx",5);
    std::memcpy(p+0x2000,"AbCY",5);
    c.ecx=0x12345678;
    if(cars::byte_loops::ascii_prefix(c,p,0x1000,0x2000)!=3||c.ecx!=0x12345620)return 8;
    if(cars::byte_loops::ascii_prefix(c,p,0x2000,0x1000)!=3||c.ecx!=0x12345600)return 9;
    p[0x1fff]='A';
    if(cars::byte_loops::ascii_prefix(c,p,0x1fff,0x2000))return 10;
    p[0x1000]='[';p[0x2000]='{';
    if(cars::byte_loops::ascii_prefix(c,p,0x1000,0x2000))return 11;

    std::mt19937 gen(87);
    const std::uint32_t edge[]={0,0x80000000,1,0x007fffff,0x00800000,
        0x7f7fffff,0x7f800000,0x7fc00123,0x3f800000,0xbf800000};
    for(unsigned i=0;i<50000;++i){
        const std::uint32_t a=i<100?edge[i/10]:gen(),b=i<100?edge[i%10]:gen();
        const auto control=i<25000?0x1fa0u:0x1f80u|((i%4)<<13);
        if(!compare_scalar<CarsSse::addss>(a,b,control)||
           !compare_scalar<CarsSse::subss>(a,b,control)||
           !compare_scalar<CarsSse::mulss>(a,b,control))return 12;
    }
#if defined(CARS_SOFTFLOAT)
    VertexStream stream;
    auto draw=[&](unsigned change){
        stream.reset();
        for(unsigned i=0;i<64;++i){
            auto& input=stream.items[2*i].in;
            input={};input.control=0x37f;
            if(i==21){
                if(change==1)input.matrix[3]=0x40;
                if(change==2)input.top=3;
                if(change==3)input.control=0x77f;
                if(change==4){
                    stream.secondary[i]=true;
                    stream.items[2*i+1].in=input;
                }
                if(change==5)input.vertex[3]=0x40;
            }
        }
        stream.submit(64,2);
        for(unsigned i=0;i<64;++i){
            auto* v=stream.get(i,false);
            if(!v||!v->valid)return false;
        }
        return bool(stream.get(21,true))==(change==4);
    };
    for(unsigned i=0;i<=5;++i){
        if(!draw(i)||stream.reused_vertices!=64*i)return 14;
        if(!draw(i)||stream.reused_vertices!=64*(i+1))return 15;
    }
    // Compare the exact product and status for every precision/rounding
    // combination. The transform rejects nonfinite and subnormal inputs.
    auto finite=[&]()->std::uint32_t{
        const std::uint32_t bits=gen(),exponent=bits&0x7f800000u;
        return (!exponent||exponent==0x7f800000u)?bits&0x80000000u:bits;
    };
    for(unsigned i=0;i<65536;++i){
        const std::uint32_t a=finite(),b=finite();
        c.x87_control=0x7f|((i%16)<<8);
        CarsX87Host scope(c);
        const auto ref=extF80_mul(f32_to_extF80(float32_t{a}),f32_to_extF80(float32_t{b}));
        const auto flags=softfloat_exceptionFlags;
        softfloat_exceptionFlags=0;
        const auto result=cars_affine_product(a,b,c.x87_control);
        if(result.signif!=ref.signif||result.signExp!=ref.signExp||
           softfloat_exceptionFlags!=flags)return 13;
    }
#endif
    std::cout<<"Query pacing, ADPCM, ASCII folding and 150000 scalar comparisons passed\n";
}

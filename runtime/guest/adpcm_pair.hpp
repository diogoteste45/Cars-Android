#pragma once
#include <cstdint>

namespace cars::hle {
// Integer IMA ADPCM, using the caller's step and index tables. Reject
// saturation so the original decoder handles every clipping edge case.
struct AdpcmSample {
    int index,pcm,difference;
};
inline bool adpcm_sample(int predictor,int index,int step,int index_delta,
                         unsigned nibble,AdpcmSample& out){
    if(predictor < -32768 || predictor>32767 || index<0 || index>88 ||
       step<1 || step>32767 || index_delta < -1 || index_delta>8)return false;
    const int next=index+index_delta;
    if(next>88)return false;
    const int delta=(step>>3)+((nibble&4)?step:0)+((nibble&2)?step>>1:0)+
                    ((nibble&1)?step>>2:0);
    const int pcm=predictor+((nibble&8)?-delta:delta);
    if(pcm < -32768 || pcm>32767)return false;
    out={next<0?0:next,pcm,delta};
    return true;
}
}

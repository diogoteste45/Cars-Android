#pragma once
#include <cstdint>
namespace cars::hle {
struct QueryPacing {
    std::uint32_t last=0,streak=0,polls=0,pending=0,yields=0;
    void reset(){streak=0;}
    bool poll(std::uint32_t id,bool pending_flush){
        ++polls;
        if(!pending_flush){reset();return false;}
        ++pending;
        if(id!=last){last=id;reset();}
        if(++streak<16)return false;
        reset();
        return true;
    }
};
}

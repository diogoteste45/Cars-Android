#pragma once
#include <bit>
#include <cstdint>
#include <cfenv>

namespace cars::hle {
// A rounded binary32 result is observable through both XMM and MXCSR.
// Use hardware only when the precision flag is already sticky, exceptions
// are masked, and neither the operands nor the result need special handling.
template<CarsSse op>
inline void scalar_group(X86Context& c,unsigned dst,std::uint32_t rhs) {
    using U=std::uint32_t;
    static_assert(op==CarsSse::addss||op==CarsSse::subss||op==CarsSse::mulss);
    auto& lhs=c.xmm[dst][0];
    auto normal=[](U bits){
        const U exponent=bits&0x7f800000u;
        return (bits&0x7fffffffu)==0 || (exponent && exponent!=0x7f800000u);
    };
    if ((c.mxcsr&0xffe0u)==0x1fa0u && normal(lhs) && normal(rhs) &&
        std::fegetround()==FE_TONEAREST) {
        const float a=std::bit_cast<float>(lhs),b=std::bit_cast<float>(rhs);
        const float y=op==CarsSse::mulss?a*b:op==CarsSse::addss?a+b:a-b;
        const auto bits=std::bit_cast<U>(y);
        // Subnormals, cancellation, underflow and overflow use the full path.
        if ((bits&0x7fffffffu)>0x00800000u && (bits&0x7f800000u)!=0x7f800000u) {
            lhs=bits;
            return;
        }
    }
    cars_sse_binary(c,dst,CarsVec{rhs,0,0,0},op);
}
}

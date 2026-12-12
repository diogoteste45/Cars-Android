#pragma once
#include <array>
#include <cstdint>

namespace cars::hle::pad {
// Bit positions are shared with ProbeActivity. Merge with physical keys.
enum Button : unsigned {
    Up=1, Down=2, Left=4, Right=8, LT=16, X=32, Y=64, A=128, B=256, View=512,
    RT=1024, RB=2048, LB=4096
};
inline void apply(unsigned mask, std::array<std::uint8_t,256>& dik,
                  std::array<std::uint8_t,256>& vk) {
    struct Key { unsigned bit, scan, virt; };
    static constexpr Key keys[] = {
        {Up,0xc8,0x26}, {Down,0xd0,0x28}, {Left,0xcb,0x25}, {Right,0xcd,0x27},
        {LT,0x20,'D'}, {X,0x1e,'A'}, {Y,0x1f,'S'},
        {A,0x1c,0x0d}, {B,0x01,0x1b}, {View,0x0f,0x09},
        {RT,0x39,0x20}, {RB,0x2e,'C'}, {LB,0x2a,0x10}
    };
    for (auto key : keys) if (mask & key.bit) {
        dik[key.scan] = vk[key.virt] = 0x80;
    }
}
}

#include "pad_keyboard.hpp"
#include <algorithm>

int main() {
    // Reference order from the Android mask contract.
    constexpr unsigned scans[]={200,208,203,205,32,30,31,28,1,15};
    constexpr unsigned keys[]={38,40,37,39,'D','A','S',13,27,9};
    for (unsigned mask=0; mask<1024; ++mask) {
        std::array<std::uint8_t,256> dik{}, vk{};
        dik[0x39]=vk[0x20]=0x80; // space on a physical keyboard
        cars::hle::pad::apply(mask,dik,vk);
        int pressed=1;
        for (unsigned i=0; i<10; ++i) {
            const bool down=mask & (1u<<i);
            pressed+=down;
            if (dik[scans[i]]!=(down?128:0) || vk[keys[i]]!=(down?128:0)) return 1;
        }
        if (dik[0x39]!=128 || vk[0x20]!=128 ||
            std::count(dik.begin(),dik.end(),128)!=pressed ||
            std::count(vk.begin(),vk.end(),128)!=pressed) return 2;
    }
}

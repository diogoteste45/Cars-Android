#pragma once

#include <array>
#include <cstdint>
#include <cstring>

// Pure instruction oracle for the desktop diagnostic. Preserve the host
// FP/SIMD environment and seed only the guest state FSQRT can observe.
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
inline std::uint16_t cars_fsqrt_hardware_status(
    std::uint16_t control, std::uint16_t status, bool occupied,
    const std::array<std::uint8_t,10>& operand) {
    struct alignas(16) FxState { std::array<std::uint8_t,512> bytes{}; };
    FxState old_state, guest;
    const auto put = [&guest](unsigned offset, auto value) {
        std::memcpy(guest.bytes.data()+offset,&value,sizeof(value));
    };
    put(0,control);
    put(2,status);
    guest.bytes[4]=occupied?static_cast<std::uint8_t>(1u<<((status>>11)&7)):0;
    put(24,std::uint32_t{0x1f80});
    std::memcpy(guest.bytes.data()+32,operand.data(),operand.size());
    __asm__ volatile("fxsave %0; fxrstor %1; fsqrt; fnstsw %2; fxrstor %0"
                     : "=&m"(old_state), "+m"(guest), "=am"(status)
                     : : "memory", "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)");
    return status;
}
#endif

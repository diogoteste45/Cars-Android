#pragma once
#include <array>
#include <cstdint>
#include <memory>

namespace cars::hle {
// Session-local coverage only. No guest bytes or decoded instructions.
// Split a 32-bit address into 9 directory bits, 9 page bits and 14 bit indices.
class VisitedAddresses {
    using Page = std::array<std::uint64_t,256>;
    using Directory = std::array<std::unique_ptr<Page>,512>;
    std::array<std::unique_ptr<Directory>,512> root{};
    std::size_t count = 0;
public:
    bool mark(std::uint32_t ip) {
        auto& directory = root[ip >> 23];
        if (!directory) directory = std::make_unique<Directory>();
        auto& page = (*directory)[(ip >> 14) & 511u];
        if (!page) page = std::make_unique<Page>();
        auto& word = (*page)[(ip >> 6) & 255u];
        const auto bit = std::uint64_t{1} << (ip & 63u);
        if (word & bit) return false;
        word |= bit;
        ++count;
        return true;
    }
    std::size_t size() const { return count; }
};
}

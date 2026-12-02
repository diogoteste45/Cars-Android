#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>
namespace cars {
using u8 = std::uint8_t; using u16 = std::uint16_t; using u32 = std::uint32_t; using u64 = std::uint64_t;
struct Section { std::string name; u32 rva, virtual_size, raw_offset, raw_size, characteristics; bool executable() const { return (characteristics & 0x20000000u)!=0; } };
struct Directory { u32 rva{}, size{}; };
struct Import { u32 iat_va{}; std::string dll, name; };
class Pe {
    std::vector<u8> bytes_;
    u32 headers_size_{};
public:
    u32 image_base{}, image_size{}, entry_rva{};
    bool dll{};
    std::vector<Section> sections;
    std::array<Directory,16> directories{};
    std::vector<std::string> warnings;
    std::vector<u32> exports, relocations;
    std::vector<Import> imports;
    static Pe load(const std::filesystem::path& path);
    static Pe parse(std::vector<u8> bytes);
    std::optional<u32> va(u32 rva) const;
    std::optional<u32> rva(u32 va) const;
    std::span<const u8> view(u32 rva) const;
    std::optional<u32> read32(u32 rva) const;
    bool code(u32 va) const;
    std::span<const u8> code_view(u32 va) const;
private:
    void parse_exports(); void parse_relocs(); void parse_imports();
    std::optional<std::string> string_at(u32 rva) const;
};
std::string hex(u32 value);
}

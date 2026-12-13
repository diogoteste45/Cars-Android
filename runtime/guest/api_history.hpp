#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

namespace cars::hle {
// Take the snapshot while guest arguments are live. Keep storage across wraps
// and defer decimal conversion until equivalence output or a missing edge.
class ApiHistory {
    using Word = std::uint32_t;
    struct Call {
        std::string key;
        Word ip{}, sp{};
        std::vector<std::optional<Word>> args;
        void write(std::ostream& out) const {
            out << "api\t" << key;
            for (auto value : args) {
                out << '\t';
                if (value) out << *value;
                else out << '?';
            }
        }
    };
    std::array<Call, 50> entries;
    std::size_t next{}, size{};
public:
    template<class Read>
    void record(const std::string& key, Word ip, Word sp, std::optional<unsigned> words,
                Read read, std::ostream* equivalence) {
        auto& call = entries[next];
        call.key = key;
        call.ip = ip;
        call.sp = sp;
        call.args.clear();
        if (!words) call.args.emplace_back();
        else for (unsigned i = 0; i < *words; ++i) {
            const auto addr = std::uint64_t(sp) + 4 + 4ull*i;
            call.args.push_back(addr > 0xfffffffcull ? std::nullopt : read(Word(addr)));
        }
        next = (next + 1) % entries.size();
        if (size < entries.size()) ++size;
        if (equivalence) {
            call.write(*equivalence);
            *equivalence << '\n';
        }
    }
    void dump(std::ostream& out) const {
        const auto flags = out.flags();
        out << std::dec;
        for (std::size_t i = 0; i < size; ++i) {
            const auto& call = entries[(next + entries.size() - size + i) % entries.size()];
            out << "[RECENT-API] ";
            call.write(out);
            out << " eip=" << call.ip << " esp=" << call.sp << '\n';
        }
        out.flags(flags);
    }
};
}

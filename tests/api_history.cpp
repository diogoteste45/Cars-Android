#include "api_history.hpp"
#include <sstream>
#include <stdexcept>
int main() {
    cars::hle::ApiHistory history;
    std::ostringstream events, recent, expected;
    unsigned reads=0;
    auto read=[&](std::uint32_t addr)->std::optional<std::uint32_t>{
        ++reads;
        if (addr != 104) return std::nullopt;
        return 42;
    };
    history.record("known", 1, 100, 2, read, &events);
    history.record("unknown", 2, 100, std::nullopt, read, &events);
    history.record("wrap", 3, 0xfffffffc, 1, read, &events);
    history.record("none", 4, 100, 0, read, &events);
    if (reads!=2 || events.str()!="api\tknown\t42\t?\napi\tunknown\t?\napi\twrap\t?\napi\tnone\n")
        throw std::runtime_error("argument snapshot or equivalence mismatch");
    for (unsigned i=0; i<105; ++i) {
        history.record("test", i, 10, 1, [&](auto){return std::optional<unsigned>(i);}, nullptr);
        if(i>=55) expected<<"[RECENT-API] api\ttest\t"<<i<<" eip="<<i<<" esp=10\n";
    }
    recent<<std::hex;
    history.dump(recent);
    recent<<16;
    if(recent.str()!=expected.str()+"10")throw std::runtime_error("history ordering or stream flags");
}

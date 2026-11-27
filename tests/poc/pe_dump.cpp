#include "dfd/pe.hpp"
#include <iostream>
int main(int, char** argv) {
    auto pe = dfd::Pe::load(argv[1]);
    std::cout << "base " << dfd::hex(pe.image_base) << " entry " << dfd::hex(pe.image_base + pe.entry_rva) << " size " << dfd::hex(pe.image_size) << "\n";
    for (auto& s : pe.sections) std::cout << s.name << " rva " << dfd::hex(s.rva) << " exec " << s.executable() << "\n";
    for (auto& i : pe.imports) std::cout << "IAT " << dfd::hex(i.iat_va) << " " << i.dll << "!" << i.name << "\n";
    for (auto& w : pe.warnings) std::cout << "AVISO " << w << "\n";
}

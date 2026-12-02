#include "cars/pe.hpp"
#include <iostream>
int main(int, char** argv) {
    auto pe = cars::Pe::load(argv[1]);
    std::cout << "base " << cars::hex(pe.image_base) << " entry " << cars::hex(pe.image_base + pe.entry_rva) << " size " << cars::hex(pe.image_size) << "\n";
    for (auto& s : pe.sections) std::cout << s.name << " rva " << cars::hex(s.rva) << " exec " << s.executable() << "\n";
    for (auto& i : pe.imports) std::cout << "IAT " << cars::hex(i.iat_va) << " " << i.dll << "!" << i.name << "\n";
    for (auto& w : pe.warnings) std::cout << "AVISO " << w << "\n";
}

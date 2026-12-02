#include "fixture.hpp"
#include <iostream>
#include <stdexcept>
void check(bool ok,const char* msg){if(!ok)throw std::runtime_error(msg);}
int main(){try {
    auto b=fixture::make(); auto p=cars::Pe::parse(b);check(p.image_base==0x400000,"base");check(p.entry_rva==0x1000,"entry");check(p.sections.size()==4,"seções");check(p.code(0x401000)&&!p.code(0x402000),"permissões");check(p.exports==std::vector<cars::u32>{0x401050},"exports");check(p.relocations==std::vector<cars::u32>{0x2004},"reloc");check(p.read32(0x2004)==0x401040,"HIGHLOW");check(p.imports.size()==1 && p.imports[0].iat_va==0x4020c0 && p.imports[0].name=="Sleep","IAT");check(!p.read32(0x5000),"fora da imagem");check(!p.read32(0x11ff),"leitura cruzando seção");
    auto reject=[](std::vector<cars::u8> data){try{(void)cars::Pe::parse(std::move(data));}catch(const std::runtime_error&){return;}throw std::runtime_error("PE inválido aceito");};
    auto x=b;x[0]=0;reject(x);x=b;x[0x84]=0x64;x[0x85]=0x86;reject(x);x=b;x[0x98]=0x0b;x[0x99]=2;reject(x);x=b;x.resize(0x500);reject(x);x=b;x[0x3f]=0xff;reject(x);x=b;x[0x98+224+40+12]=0;x[0x98+224+40+13]=0x10;reject(x);
    x=b;x[0x804]=1;auto bad=cars::Pe::parse(x);check(!bad.warnings.empty(),"reloc inválida sem aviso");
    std::cout<<"Parser PE32: validações positivas e negativas aprovadas\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}

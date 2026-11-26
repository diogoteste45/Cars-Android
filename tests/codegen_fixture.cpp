#include "fixture.hpp"
#include "dfd/codegen.hpp"
#include <algorithm>
#include <iostream>
int main(int argc,char** argv){try {
 if(argc!=2)return 2;
 auto b=fixture::make();
 // mov eax, 0x12345678; mov ecx, eax; nop; ret
 const unsigned char code[]={0xb8,0x78,0x56,0x34,0x12,0x89,0xc1,0x83,0xc0,0x01,0x90,0xc3};
 std::copy(std::begin(code),std::end(code),b.begin()+0x400);
 b[0x420]=0x31; b[0x421]=0xc0; // XOR ainda não implementado
 const unsigned char stack[]={0x55,0x89,0xe5,0x50,0x5a,0x5d,0xc2,0x08,0x00};
 std::copy(std::begin(stack),std::end(stack),b.begin()+0x440);
 auto pe=dfd::Pe::parse(std::move(b));dfd::Analysis a;dfd::Function f;f.instructions={0x401000,0x401005,0x401007,0x40100a,0x40100b};a.functions.emplace(0x401000,std::move(f));
 dfd::Function unsupported;unsupported.instructions={0x401020};a.functions.emplace(0x401020,std::move(unsupported));
 dfd::Function stack_fn;stack_fn.instructions={0x401040,0x401041,0x401043,0x401044,0x401045,0x401046};a.functions.emplace(0x401040,std::move(stack_fn));
 auto s=dfd::generate_cpp(pe,a,argv[1]);if(s.functions!=3 || s.unsupported!=1)return 3;
 return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}

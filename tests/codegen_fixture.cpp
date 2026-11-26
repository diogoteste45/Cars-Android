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
 const unsigned char caller[]={0xe8,0x1b,0,0,0,0x83,0xc0,0x01,0xc3};
 const unsigned char callee[]={0xb8,0x29,0,0,0,0xc3};
 std::copy(std::begin(caller),std::end(caller),b.begin()+0x480);
 std::copy(std::begin(callee),std::end(callee),b.begin()+0x4a0);
 const unsigned char missing[]={0xe8,0x0b,0,0,0};std::copy(std::begin(missing),std::end(missing),b.begin()+0x4c0);
 auto pe=dfd::Pe::parse(std::move(b));dfd::Analysis a;dfd::Function f;f.instructions={0x401000,0x401005,0x401007,0x40100a,0x40100b};a.functions.emplace(0x401000,std::move(f));
 dfd::Function unsupported;unsupported.instructions={0x401020};a.functions.emplace(0x401020,std::move(unsupported));
 dfd::Function stack_fn;stack_fn.instructions={0x401040,0x401041,0x401043,0x401044,0x401045,0x401046};a.functions.emplace(0x401040,std::move(stack_fn));
 dfd::Function caller_fn;caller_fn.instructions={0x401080,0x401085,0x401088};caller_fn.direct_calls={0x4010a0};a.functions.emplace(0x401080,std::move(caller_fn));
 dfd::Function callee_fn;callee_fn.instructions={0x4010a0,0x4010a5};a.functions.emplace(0x4010a0,std::move(callee_fn));
 dfd::Function missing_fn;missing_fn.instructions={0x4010c0};a.functions.emplace(0x4010c0,std::move(missing_fn));
 auto s=dfd::generate_cpp(pe,a,argv[1]);if(s.functions!=6 || s.unsupported!=2)return 3;
 return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}

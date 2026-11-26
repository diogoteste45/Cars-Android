#include "dfd_runtime.hpp"
#include <array>
#include <iostream>
extern "C" void __imp__sub_00401000(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401020(X86Context&, std::uint8_t*);
int main(){std::array<std::uint8_t,256> mem{};mem[32]=0x78;mem[33]=0x56;mem[34]=0x34;mem[35]=0x12;X86Context c;c.esp=32;c.cf=1;__imp__sub_00401000(c,mem.data());if(c.eax!=0x12345678 || c.ecx!=c.eax || c.esp!=36 || c.eip_atual!=0x12345678 || c.cf!=1){std::cerr<<"Estado x86 incorreto\n";return 1;}try {__imp__sub_00401020(c,mem.data());return 2;} catch(const std::runtime_error&) {if(c.eip_atual!=0x401020)return 3;}return 0;}

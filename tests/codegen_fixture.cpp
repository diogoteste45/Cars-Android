#include "fixture.hpp"
#include "cars/codegen.hpp"
#include <algorithm>
#include <iostream>
#include <fstream>
int main(int argc,char** argv){try {
 if(argc!=2)return 2;
 auto b=fixture::make();
 // Abre mais uma página de arquivo na seção .text desta fixture.
 b.insert(b.begin()+0x600,0xe00,0);
 auto w32=[&](std::size_t offset, std::uint32_t value) {
  for(unsigned i=0;i<4;++i) b[offset+i]=static_cast<std::uint8_t>(value>>(i*8));
 };
 constexpr std::size_t section=0x98+224;
 w32(section+8,0x1000); w32(section+16,0x1000);
 for(unsigned i=1;i<4;++i) w32(section+i*40+20,0x1200+i*0x200);
 // mov eax, 0x12345678; mov ecx, eax; nop; ret
 const unsigned char code[]={0xb8,0x78,0x56,0x34,0x12,0x89,0xc1,0x83,0xc0,0x01,0x90,0xc3};
 std::copy(std::begin(code),std::end(code),b.begin()+0x400);
 b[0x420]=0x0f; b[0x421]=0x0b; // UD2 ainda não implementado
 const unsigned char stack[]={0x55,0x89,0xe5,0x50,0x5a,0x5d,0xc2,0x08,0x00};
 std::copy(std::begin(stack),std::end(stack),b.begin()+0x440);
 const unsigned char caller[]={0xe8,0x1b,0,0,0,0x83,0xc0,0x01,0xc3};
 const unsigned char callee[]={0xb8,0x29,0,0,0,0xc3};
 std::copy(std::begin(caller),std::end(caller),b.begin()+0x480);
 std::copy(std::begin(callee),std::end(callee),b.begin()+0x4a0);
 const unsigned char missing[]={0xe8,0x2b,0x03,0,0};std::copy(std::begin(missing),std::end(missing),b.begin()+0x4c0);
 const unsigned char memory[]={0x89,0x44,0x8b,0xfc,0x8b,0x54,0x8b,0xfc,0xc3};
 const unsigned char indirect[]={0xff,0xd0,0xc3};
 std::copy(std::begin(memory),std::end(memory),b.begin()+0x500);
 std::copy(std::begin(indirect),std::end(indirect),b.begin()+0x520);
 const unsigned char branch[]={0x74,0x06,0xb8,0x01,0,0,0,0xc3,0xb8,0x02,0,0,0,0xc3};
 std::copy(std::begin(branch),std::end(branch),b.begin()+0x540);
 const unsigned char cmp[]={0x83,0xf8,0xff,0x74,0x06,0xb9,0x01,0,0,0,0xc3,0x31,0xc9,0xc3};
 const unsigned char logic[]={0x21,0xc8,0x09,0xd0,0x85,0xc0,0xc3};
 std::copy(std::begin(cmp),std::end(cmp),b.begin()+0x560);
 std::copy(std::begin(logic),std::end(logic),b.begin()+0x580);
 b[0x590]=0x40;b[0x591]=0xc3; // inc eax; ret
 b[0x5a0]=0x48;b[0x5a1]=0xc3; // dec eax; ret
 const unsigned char lea[]={0x8d,0x44,0x8b,0xfc,0xc3};std::copy(std::begin(lea),std::end(lea),b.begin()+0x5b0);
 b[0x5c0]=0xc9;b[0x5c1]=0xc3; // leave; ret
 const unsigned char negnot[]={0xf7,0xd8,0xf7,0xd0,0xc3};std::copy(std::begin(negnot),std::end(negnot),b.begin()+0x5f0);
 b[0x5d0]=0x93;b[0x5d1]=0x99;b[0x5d2]=0xc3; // xchg eax,ebx; cdq; ret
 const unsigned char flagops[]={0xf9,0xfd,0xf5,0xfc,0xc3};std::copy(std::begin(flagops),std::end(flagops),b.begin()+0x5e0);
 const unsigned char memarith_bytes[]={0x03,0x03,0x3b,0x03,0xc3};std::copy(std::begin(memarith_bytes),std::end(memarith_bytes),b.begin()+0x5e5);
 const unsigned char shifts[]={0xd1,0xe0,0xd3,0xfa,0xc3};std::copy(std::begin(shifts),std::end(shifts),b.begin()+0x5ea);
 const unsigned char multiply[]={0x0f,0xaf,0xc1,0xc3};std::copy(std::begin(multiply),std::end(multiply),b.begin()+0x5f5);
 const unsigned char low16[]={0x66,0x89,0xc8,0x0f,0xbf,0xd0,0xc3};std::copy(std::begin(low16),std::end(low16),b.begin()+0x550);
 const unsigned char mem8[]={0x8a,0x03,0x88,0x43,0x01,0xc3};std::copy(std::begin(mem8),std::end(mem8),b.begin()+0x558);
 const unsigned char high8[]={0xb4,0xab,0x0f,0xb6,0xcc,0xc3};std::copy(std::begin(high8),std::end(high8),b.begin()+0x5f9);
 const unsigned char extmem[]={0x0f,0xbe,0x03,0x0f,0xb7,0x4b,0x02,0xc3};std::copy(std::begin(extmem),std::end(extmem),b.begin()+0x410);
 const unsigned char math8[]={0x04,0x01,0x80,0xfc,0x80,0xc3};std::copy(std::begin(math8),std::end(math8),b.begin()+0x422);
 const unsigned char math16[]={0x66,0x83,0xc0,0x01,0xc3};std::copy(std::begin(math16),std::end(math16),b.begin()+0x42b);
 b[0x428]=0x02;b[0x429]=0x03;b[0x42a]=0xc3; // add al,[ebx]; ret
 const unsigned char logic8[]={0x30,0xc0,0x84,0xc0,0xc3};std::copy(std::begin(logic8),std::end(logic8),b.begin()+0x430);
 const unsigned char logic16[]={0x66,0x21,0xc8,0xc3};std::copy(std::begin(logic16),std::end(logic16),b.begin()+0x438);
 const unsigned char setz[]={0x0f,0x94,0xc0,0xc3};std::copy(std::begin(setz),std::end(setz),b.begin()+0x40c);
 // adc eax, ecx; sbb ah, dl; ret
 const unsigned char carry[]={0x11,0xc8,0x18,0xd4,0xc3};
 std::copy(std::begin(carry),std::end(carry),b.begin()+0x4d0);
 // cmovz ax, [ebx]; cmovnz edx, eax; ret
 const unsigned char cmov[]={0x66,0x0f,0x44,0x03,0x0f,0x45,0xd0,0xc3};
 std::copy(std::begin(cmov),std::end(cmov),b.begin()+0x4e0);
 { const unsigned char code[]={0x80,0x3b,0xff,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x460); }
 { const unsigned char code[]={0x66,0x83,0x3b,0xff,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x465); }
 { const unsigned char code[]={0x83,0x3b,0xff,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x46a); }
 { const unsigned char code[]={0x38,0x23,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x46e); }
 { const unsigned char code[]={0x66,0x39,0x03,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x471); }
 { const unsigned char code[]={0x39,0x03,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x475); }
 { const unsigned char code[]={0xf6,0x03,0x80,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x478); }
 { const unsigned char code[]={0x66,0xf7,0x03,0x00,0x80,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x490); }
 { const unsigned char code[]={0xf7,0x03,0x00,0x00,0x00,0x80,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x4a8); }
 { const unsigned char code[]={0x84,0x23,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x4b0); }
 { const unsigned char code[]={0x66,0x85,0x03,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x4b3); }
 { const unsigned char code[]={0x85,0x03,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x4b7); }
 { const unsigned char code[]={0x80,0x0b,0x80,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x47c); }
 { const unsigned char code[]={0x66,0x83,0x0b,0x80,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x496); }
 { const unsigned char code[]={0x83,0x0b,0x80,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x4c5); }
 { const unsigned char code[]={0x08,0x23,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x4ca); }
 { const unsigned char code[]={0x66,0x09,0x03,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x4d5); }
 { const unsigned char code[]={0x09,0x03,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x4d9); }
 { const unsigned char code[]={0x64,0xa1,0x00,0x00,0x00,0x00,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x44a); }
 { const unsigned char code[]={0x64,0xa3,0x00,0x00,0x00,0x00,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x452); }
 { const unsigned char code[]={0x64,0x8d,0x43,0x9b,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x45a); }
 { const unsigned char code[]={0x64,0x8f,0x05,0x00,0x00,0x00,0x00,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x50a); }
 { const unsigned char code[]={0x8f,0x04,0x24,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x512); }
 { const unsigned char code[]={0x80,0x23,0x7f,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x4e8); }
 { const unsigned char code[]={0x66,0x21,0x03,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x4ec); }
 { const unsigned char code[]={0x83,0x23,0x00,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x4f0); }
 { const unsigned char code[]={0x30,0x23,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x4f4); }
 { const unsigned char code[]={0x66,0x83,0x33,0xff,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x4f7); }
 { const unsigned char code[]={0x31,0x03,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x4fc); }
 { const unsigned char code[]={0x80,0x03,0xff,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x516); }
 { const unsigned char code[]={0x66,0x29,0x03,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x524); }
 { const unsigned char code[]={0x83,0x13,0xff,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x528); }
 { const unsigned char code[]={0x83,0x1b,0xff,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x52c); }
 { const unsigned char code[]={0x83,0x23,0xff,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x530); }
 { const unsigned char code[]={0xfe,0x03,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x534); }
 { const unsigned char code[]={0x66,0xff,0x03,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x538); }
 { const unsigned char code[]={0xff,0x03,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x53c); }
 { const unsigned char code[]={0xfe,0x0b,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x570); }
 { const unsigned char code[]={0x66,0xff,0x0b,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x574); }
 { const unsigned char code[]={0xff,0x0b,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x578); }
 { const unsigned char code[]={0xf6,0x1b,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x57c); }
 { const unsigned char code[]={0x66,0xf7,0x1b,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x587); }
 { const unsigned char code[]={0xf7,0x1b,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x58b); }
 { const unsigned char code[]={0xf6,0x13,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x592); }
 { const unsigned char code[]={0x66,0xf7,0x13,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x596); }
 { const unsigned char code[]={0xf7,0x13,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x59a); }
 { const unsigned char code[]={0xfe,0xc4,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x51a); }
 { const unsigned char code[]={0xf6,0xd4,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x51d); }
 { const unsigned char code[]={0xf3,0xa5,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x5a2); }
 { const unsigned char code[]={0xf3,0xaa,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x5a5); }
 { const unsigned char code[]={0xf3,0xa6,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x5a8); }
 { const unsigned char code[]={0xf2,0xae,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x5ab); }
 { const unsigned char code[]={0x66,0xad,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x5bb); }
 b[0x5ae]=0xff; b[0x5af]=0x23; // jmp [ebx], resolved explicitly in synthetic fixture
 b[0x7b0]=0xff; b[0x7b1]=0xe0; // unresolved JMP eax
 b[0x7c0]=0xd7;b[0x7c1]=0xc3; // xlat; ret
 b[0x7c8]=0x64;b[0x7c9]=0xd7;b[0x7ca]=0xc3; // FS: xlat; ret
 { const unsigned char code[]={0x60,0x61,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x5c3); }
 { const unsigned char code[]={0x66,0x60,0x66,0x61,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x5c7); }
 { const unsigned char code[]={0x9c,0x58,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x5cc); }
 { const unsigned char code[]={0x50,0x9d,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x5d4); }
 { const unsigned char code[]={0x9f,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x5d8); }
 { const unsigned char code[]={0x9e,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x5dc); }
 { const unsigned char code[]={0xf0,0xff,0x0b,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x600); }
 { const unsigned char code[]={0xf0,0x66,0x83,0x03,0xff,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x608); }
 { const unsigned char code[]={0xf0,0x83,0x13,0xff,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x610); }
 { const unsigned char code[]={0xf0,0x80,0x23,0xff,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x618); }
 { const unsigned char code[]={0x86,0x23,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x620); }
 { const unsigned char code[]={0x66,0x87,0x03,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x628); }
 { const unsigned char code[]={0x87,0x03,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x630); }
 { const unsigned char code[]={0xd3,0xc8,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x640); }
 { const unsigned char code[]={0xd2,0xc0,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x648); }
 { const unsigned char code[]={0x66,0xd3,0xd8,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x650); }
 { const unsigned char code[]={0xd3,0xd0,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x658); }
 { const unsigned char code[]={0x0f,0xa3,0xc8,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x660); }
 { const unsigned char code[]={0x0f,0xba,0xe8,0xa1,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x668); }
 { const unsigned char code[]={0x66,0x0f,0xb3,0xc8,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x670); }
 { const unsigned char code[]={0x0f,0xba,0xf8,0xff,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x678); }
 { const unsigned char code[]={0xf3,0x90,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x680); }
 { const unsigned char code[]={0xe2,0x00,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x688); }
 { const unsigned char code[]={0xe1,0x00,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x690); }
 { const unsigned char code[]={0xe0,0x00,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x698); }
 { const unsigned char code[]={0xc0,0xe0,0x03,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x6a0); }
 { const unsigned char code[]={0x66,0xc1,0xe8,0x1f,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x6a8); }
 { const unsigned char code[]={0xd3,0xf8,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x6b0); }
 { const unsigned char code[]={0xc0,0x2b,0x03,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x6b8); }
 { const unsigned char code[]={0x66,0xd3,0x3b,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x6c0); }
 { const unsigned char code[]={0xd3,0x0b,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x6c8); }
 { const unsigned char code[]={0x0f,0xbc,0xc0,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x6d0); }
 { const unsigned char code[]={0x66,0x0f,0xbd,0x03,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x6d8); }
 b[0x6e0]=0x0f; b[0x6e1]=0xa2; b[0x6e2]=0xc3;
 b[0x6e8]=0x0f; b[0x6e9]=0x31; b[0x6ea]=0xc3;
 { const unsigned char code[]={0xf0,0x0f,0xc1,0x03,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x700); }
 { const unsigned char code[]={0x66,0x0f,0xc1,0x03,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x708); }
 { const unsigned char code[]={0x0f,0xc0,0xe0,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x710); }
 { const unsigned char code[]={0xf0,0x0f,0xb1,0x0b,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x718); }
 { const unsigned char code[]={0x66,0x0f,0xb1,0xc8,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x720); }
 { const unsigned char code[]={0x0f,0xb0,0x0b,0xc3};
   std::copy(std::begin(code),std::end(code),b.begin()+0x728); }
 b[0x730]=0x0f; b[0x731]=0xc8; b[0x732]=0xc3;
 b[0x738]=0x0f; b[0x739]=0xcb; b[0x73a]=0xc3;
 const unsigned char redirect_caller[]={0xe8,0x0b,0,0,0,0xb8,0xad,0xde,0,0,0xc3};
 const unsigned char redirect_callee[]={0xc7,0x04,0x24,0x60,0x13,0x40,0x00,0xc3};
 const unsigned char redirect_target[]={0xb8,0x2a,0,0,0,0xc3};
 std::copy(std::begin(redirect_caller),std::end(redirect_caller),b.begin()+0x740);
 std::copy(std::begin(redirect_callee),std::end(redirect_callee),b.begin()+0x750);
 std::copy(std::begin(redirect_target),std::end(redirect_target),b.begin()+0x760);
 b[0x768]=0x90;
 const unsigned char split_target[]={0xb8,0x2b,0,0,0,0xc3};
 const unsigned char split_cond[]={0x74,0xe7,0xb8,0x2c,0,0,0,0xc3};
 std::copy(std::begin(split_target),std::end(split_target),b.begin()+0x769);
 std::copy(std::begin(split_cond),std::end(split_cond),b.begin()+0x780);
 b[0x778]=0xeb; b[0x779]=0xef;
 const unsigned char floating[]={0xdd,0x03,0xd9,0xfa,0xdc,0x73,0x08,0xdc,0x4b,0x08,0xdc,0x6b,0x10,0xdd,0x5b,0x18,0xdd,0x43,0x18,0xdc,0x5b,0x20,0xdf,0xe0,0xc3};
 std::copy(std::begin(floating),std::end(floating),b.begin()+0x790);
 static constexpr const char* sse_forms[]={
#define X(name, bytes) bytes,
#include "sse_cases.inc"
#undef X
 };
 static_assert(std::size(sse_forms)<=259);
 const auto extra_raw=b.size();
 b.resize(extra_raw+0x1000);
 b[0x86]=5; b[0x87]=0; w32(0x98+56,0x6000);
 const auto extra_section=section+4*40;
 const char extra_name[]=".sse2";
 std::copy(std::begin(extra_name),std::end(extra_name),b.begin()+extra_section);
 w32(extra_section+8,0x1000);w32(extra_section+12,0x5000);w32(extra_section+16,0x1000);
 w32(extra_section+20,static_cast<std::uint32_t>(extra_raw));w32(extra_section+36,0x60000020);
 for(std::size_t i=0;i<std::size(sse_forms);++i){
  const std::string hex=sse_forms[i];const auto off=i<99?0x800+i*16:extra_raw+(i-99)*16;
  for(std::size_t j=0;j<hex.size()/2;++j)b[off+j]=static_cast<cars::u8>(std::stoul(hex.substr(j*2,2),nullptr,16));
  b[off+hex.size()/2]=0xc3;
 }
 static constexpr const char* x87_forms[]={
#define X(name, bytes, delta) bytes,
#include "x87_cases.inc"
#undef X
 };
 static_assert(std::size(x87_forms)<=81);
 for(std::size_t i=0;i<std::size(x87_forms);++i){
  const std::string hex=x87_forms[i];const auto off=i<49?0xe40+i*16:extra_raw+0xa00+(i-49)*16;
  for(std::size_t j=0;j<hex.size()/2;++j)b[off+j]=static_cast<cars::u8>(std::stoul(hex.substr(j*2,2),nullptr,16));
  b[off+hex.size()/2]=0xc3;
 }
 static constexpr const char* alu_forms[]={
#define X(name, width, bytes) bytes,
#include "alu_cases.inc"
#undef X
 };
 static_assert(std::size(alu_forms)<=100);
 for(std::size_t i=0;i<std::size(alu_forms);++i){
  const std::string hex=alu_forms[i];const auto off=i<36?0x1160+i*16:extra_raw+0xc00+(i-36)*16;
  for(std::size_t j=0;j<hex.size()/2;++j)b[off+j]=static_cast<cars::u8>(std::stoul(hex.substr(j*2,2),nullptr,16));
  b[off+hex.size()/2]=0xc3;
 }
 const unsigned char segment_stack[]={0x16,0x17,0x66,0x16,0x66,0x17,0xc3};
 std::copy(std::begin(segment_stack),std::end(segment_stack),b.begin()+0x7e0);
 auto pe=cars::Pe::parse(std::move(b));cars::Analysis a;cars::Function f;f.instructions={0x401000,0x401005,0x401007,0x40100a,0x40100b};a.functions.emplace(0x401000,std::move(f));
 cars::Function unsupported;unsupported.instructions={0x401020};a.functions.emplace(0x401020,std::move(unsupported));
 cars::Function stack_fn;stack_fn.instructions={0x401040,0x401041,0x401043,0x401044,0x401045,0x401046};a.functions.emplace(0x401040,std::move(stack_fn));
 cars::Function caller_fn;caller_fn.instructions={0x401080,0x401085,0x401088};caller_fn.direct_calls={0x4010a0};a.functions.emplace(0x401080,std::move(caller_fn));
 cars::Function callee_fn;callee_fn.instructions={0x4010a0,0x4010a5};a.functions.emplace(0x4010a0,std::move(callee_fn));
 cars::Function missing_fn;missing_fn.instructions={0x4010c0};a.functions.emplace(0x4010c0,std::move(missing_fn));
 cars::Function memfn;memfn.instructions={0x401100,0x401104,0x401108};a.functions.emplace(0x401100,std::move(memfn));
 cars::Function indirectfn;indirectfn.instructions={0x401120,0x401122};a.functions.emplace(0x401120,std::move(indirectfn));
 cars::Function branchfn;branchfn.instructions={0x401140,0x401142,0x401147,0x401148,0x40114d};a.functions.emplace(0x401140,std::move(branchfn));
 cars::Function cmpfn;cmpfn.instructions={0x401160,0x401163,0x401165,0x40116a,0x40116b,0x40116d};a.functions.emplace(0x401160,std::move(cmpfn));
 cars::Function logicfn;logicfn.instructions={0x401180,0x401182,0x401184,0x401186};a.functions.emplace(0x401180,std::move(logicfn));
 cars::Function incfn;incfn.instructions={0x401190,0x401191};a.functions.emplace(0x401190,std::move(incfn));
 cars::Function decfn;decfn.instructions={0x4011a0,0x4011a1};a.functions.emplace(0x4011a0,std::move(decfn));
 cars::Function leafn;leafn.instructions={0x4011b0,0x4011b4};a.functions.emplace(0x4011b0,std::move(leafn));
 cars::Function leavefn;leavefn.instructions={0x4011c0,0x4011c1};a.functions.emplace(0x4011c0,std::move(leavefn));
 cars::Function negfn;negfn.instructions={0x4011f0,0x4011f2,0x4011f4};a.functions.emplace(0x4011f0,std::move(negfn));
 cars::Function exchange;exchange.instructions={0x4011d0,0x4011d1,0x4011d2};a.functions.emplace(0x4011d0,std::move(exchange));
 cars::Function flagfn;flagfn.instructions={0x4011e0,0x4011e1,0x4011e2,0x4011e3,0x4011e4};a.functions.emplace(0x4011e0,std::move(flagfn));
 cars::Function memarith;memarith.instructions={0x4011e5,0x4011e7,0x4011e9};a.functions.emplace(0x4011e5,std::move(memarith));
 cars::Function shiftsfn;shiftsfn.instructions={0x4011ea,0x4011ec,0x4011ee};a.functions.emplace(0x4011ea,std::move(shiftsfn));
 cars::Function mulfn;mulfn.instructions={0x4011f5,0x4011f8};a.functions.emplace(0x4011f5,std::move(mulfn));
 cars::Function lowfn;lowfn.instructions={0x401150,0x401153,0x401156};a.functions.emplace(0x401150,std::move(lowfn));
 cars::Function mem8fn;mem8fn.instructions={0x401158,0x40115a,0x40115d};a.functions.emplace(0x401158,std::move(mem8fn));
 cars::Function highfn;highfn.instructions={0x4011f9,0x4011fb,0x4011fe};a.functions.emplace(0x4011f9,std::move(highfn));
 cars::Function extfn;extfn.instructions={0x401010,0x401013,0x401017};a.functions.emplace(0x401010,std::move(extfn));
 cars::Function math8fn;math8fn.instructions={0x401022,0x401024,0x401027};a.functions.emplace(0x401022,std::move(math8fn));
 cars::Function math16fn;math16fn.instructions={0x40102b,0x40102f};a.functions.emplace(0x40102b,std::move(math16fn));
 cars::Function m8mem;m8mem.instructions={0x401028,0x40102a};a.functions.emplace(0x401028,std::move(m8mem));
 cars::Function logic8fn;logic8fn.instructions={0x401030,0x401032,0x401034};a.functions.emplace(0x401030,std::move(logic8fn));
 cars::Function logic16fn;logic16fn.instructions={0x401038,0x40103b};a.functions.emplace(0x401038,std::move(logic16fn));
 cars::Function setfn;setfn.instructions={0x40100c,0x40100f};a.functions.emplace(0x40100c,std::move(setfn));
 a.functions[0x4010d0].instructions={0x4010d0,0x4010d2,0x4010d4};
 a.functions[0x4010e0].instructions={0x4010e0,0x4010e4,0x4010e7};
 a.functions[0x401060].instructions={0x401060,0x401063};
 a.functions[0x401065].instructions={0x401065,0x401069};
 a.functions[0x40106a].instructions={0x40106a,0x40106d};
 a.functions[0x40106e].instructions={0x40106e,0x401070};
 a.functions[0x401071].instructions={0x401071,0x401074};
 a.functions[0x401075].instructions={0x401075,0x401077};
 a.functions[0x401078].instructions={0x401078,0x40107b};
 a.functions[0x401090].instructions={0x401090,0x401095};
 a.functions[0x4010a8].instructions={0x4010a8,0x4010ae};
 a.functions[0x4010b0].instructions={0x4010b0,0x4010b2};
 a.functions[0x4010b3].instructions={0x4010b3,0x4010b6};
 a.functions[0x4010b7].instructions={0x4010b7,0x4010b9};
 a.functions[0x40107c].instructions={0x40107c,0x40107f};
 a.functions[0x401096].instructions={0x401096,0x40109a};
 a.functions[0x4010c5].instructions={0x4010c5,0x4010c8};
 a.functions[0x4010ca].instructions={0x4010ca,0x4010cc};
 a.functions[0x4010d5].instructions={0x4010d5,0x4010d8};
 a.functions[0x4010d9].instructions={0x4010d9,0x4010db};
 a.functions[0x40104a].instructions={0x40104a,0x401050};
 a.functions[0x401052].instructions={0x401052,0x401058};
 a.functions[0x40105a].instructions={0x40105a,0x40105e};
 a.functions[0x40110a].instructions={0x40110a,0x401111};
 a.functions[0x401112].instructions={0x401112,0x401115};
 a.functions[0x4010e8].instructions={0x4010e8,0x4010eb};
 a.functions[0x4010ec].instructions={0x4010ec,0x4010ef};
 a.functions[0x4010f0].instructions={0x4010f0,0x4010f3};
 a.functions[0x4010f4].instructions={0x4010f4,0x4010f6};
 a.functions[0x4010f7].instructions={0x4010f7,0x4010fb};
 a.functions[0x4010fc].instructions={0x4010fc,0x4010fe};
 a.functions[0x401116].instructions={0x401116,0x401119};
 a.functions[0x401124].instructions={0x401124,0x401127};
 a.functions[0x401128].instructions={0x401128,0x40112b};
 a.functions[0x40112c].instructions={0x40112c,0x40112f};
 a.functions[0x401130].instructions={0x401130,0x401133};
 a.functions[0x401134].instructions={0x401134,0x401136};
 a.functions[0x401138].instructions={0x401138,0x40113b};
 a.functions[0x40113c].instructions={0x40113c,0x40113e};
 a.functions[0x401170].instructions={0x401170,0x401172};
 a.functions[0x401174].instructions={0x401174,0x401177};
 a.functions[0x401178].instructions={0x401178,0x40117a};
 a.functions[0x40117c].instructions={0x40117c,0x40117e};
 a.functions[0x401187].instructions={0x401187,0x40118a};
 a.functions[0x40118b].instructions={0x40118b,0x40118d};
 a.functions[0x401192].instructions={0x401192,0x401194};
 a.functions[0x401196].instructions={0x401196,0x401199};
 a.functions[0x40119a].instructions={0x40119a,0x40119c};
 a.functions[0x40111a].instructions={0x40111a,0x40111c};
 a.functions[0x40111d].instructions={0x40111d,0x40111f};
 a.functions[0x4011a2].instructions={0x4011a2,0x4011a4};
 a.functions[0x4011a5].instructions={0x4011a5,0x4011a7};
 a.functions[0x4011a8].instructions={0x4011a8,0x4011aa};
 a.functions[0x4011ab].instructions={0x4011ab,0x4011ad};
 a.functions[0x4011bb].instructions={0x4011bb,0x4011bd};
 a.functions[0x4011ae].instructions={0x4011ae};
 a.functions[0x4011ae].switch_targets[0x4011ae]={0x4010a0};
 a.functions[0x4013b0].instructions={0x4013b0};
 a.functions[0x4013c0].instructions={0x4013c0,0x4013c1};
 a.functions[0x4013c8].instructions={0x4013c8,0x4013ca};
 a.functions[0x4011c3].instructions={0x4011c3,0x4011c4,0x4011c5};
 a.functions[0x4011c7].instructions={0x4011c7,0x4011c9,0x4011cb};
 a.functions[0x4011cc].instructions={0x4011cc,0x4011cd,0x4011ce};
 a.functions[0x4011d4].instructions={0x4011d4,0x4011d5,0x4011d6};
 a.functions[0x4011d8].instructions={0x4011d8,0x4011d9};
 a.functions[0x4011dc].instructions={0x4011dc,0x4011dd};
 a.functions[0x401200].instructions={0x401200,0x401203};
 a.functions[0x401208].instructions={0x401208,0x40120d};
 a.functions[0x401210].instructions={0x401210,0x401214};
 a.functions[0x401218].instructions={0x401218,0x40121c};
 a.functions[0x401220].instructions={0x401220,0x401222};
 a.functions[0x401228].instructions={0x401228,0x40122b};
 a.functions[0x401230].instructions={0x401230,0x401232};
 a.functions[0x401240].instructions={0x401240,0x401242};
 a.functions[0x401248].instructions={0x401248,0x40124a};
 a.functions[0x401250].instructions={0x401250,0x401253};
 a.functions[0x401258].instructions={0x401258,0x40125a};
 a.functions[0x401260].instructions={0x401260,0x401263};
 a.functions[0x401268].instructions={0x401268,0x40126c};
 a.functions[0x401270].instructions={0x401270,0x401274};
 a.functions[0x401278].instructions={0x401278,0x40127c};
 a.functions[0x401280].instructions={0x401280,0x401282};
 a.functions[0x401288].instructions={0x401288,0x40128a};
 a.functions[0x401290].instructions={0x401290,0x401292};
 a.functions[0x401298].instructions={0x401298,0x40129a};
 a.functions[0x4012a0].instructions={0x4012a0,0x4012a3};
 a.functions[0x4012a8].instructions={0x4012a8,0x4012ac};
 a.functions[0x4012b0].instructions={0x4012b0,0x4012b2};
 a.functions[0x4012b8].instructions={0x4012b8,0x4012bb};
 a.functions[0x4012c0].instructions={0x4012c0,0x4012c3};
 a.functions[0x4012c8].instructions={0x4012c8,0x4012ca};
 a.functions[0x4012d0].instructions={0x4012d0,0x4012d3};
 a.functions[0x4012d8].instructions={0x4012d8,0x4012dc};
 a.functions[0x4012e0].instructions={0x4012e0,0x4012e2};
 a.functions[0x4012e8].instructions={0x4012e8,0x4012ea};
 a.functions[0x401300].instructions={0x401300,0x401304};
 a.functions[0x401308].instructions={0x401308,0x40130c};
 a.functions[0x401310].instructions={0x401310,0x401313};
 a.functions[0x401318].instructions={0x401318,0x40131c};
 a.functions[0x401320].instructions={0x401320,0x401324};
 a.functions[0x401328].instructions={0x401328,0x40132b};
 a.functions[0x401330].instructions={0x401330,0x401332};
 a.functions[0x401338].instructions={0x401338,0x40133a};
 a.functions[0x401340].instructions={0x401340,0x401345,0x40134a};
 a.functions[0x401340].direct_calls={0x401350};
 a.functions[0x401350].instructions={0x401350,0x401357};
 a.functions[0x401360].instructions={0x401360,0x401365};
 a.functions[0x401368].instructions={0x401368};
 a.functions[0x401369].instructions={0x401369,0x40136e};
 a.functions[0x401378].instructions={0x401378};
 a.functions[0x401380].instructions={0x401380,0x401382,0x401387};
 a.functions[0x401390].instructions={0x401390,0x401392,0x401394,0x401397,0x40139a,0x40139d,0x4013a0,0x4013a3,0x4013a6,0x4013a8};
 for(std::size_t i=0;i<std::size(sse_forms);++i){
  const auto va=i<99?0x401400u+static_cast<cars::u32>(i)*16u:0x405000u+static_cast<cars::u32>(i-99)*16u;
  a.functions[va].instructions={va,va+static_cast<cars::u32>(std::string_view(sse_forms[i]).size()/2)};
 }
 for(std::size_t i=0;i<std::size(x87_forms);++i){
  const auto va=i<49?0x401a40u+static_cast<cars::u32>(i)*16u:0x405a00u+static_cast<cars::u32>(i-49)*16u;
  a.functions[va].instructions={va,va+static_cast<cars::u32>(std::string_view(x87_forms[i]).size()/2)};
 }
 for(std::size_t i=0;i<std::size(alu_forms);++i){
  const auto va=i<36?0x401d60u+static_cast<cars::u32>(i)*16u:0x405c00u+static_cast<cars::u32>(i-36)*16u;
  a.functions[va].instructions={va,va+static_cast<cars::u32>(std::string_view(alu_forms[i]).size()/2)};
 }
 a.functions[0x4013e0].instructions={0x4013e0,0x4013e1,0x4013e2,0x4013e4,0x4013e6};
 auto s=cars::generate_cpp(pe,a,argv[1]);if(s.functions!=142+std::size(sse_forms)+std::size(x87_forms)+std::size(alu_forms) || s.unsupported!=2) {
  std::cerr<<"Funções: "<<s.functions<<"; traps: "<<s.unsupported<<'\n';
  std::cerr<<std::ifstream(std::filesystem::path(argv[1])/"instrucoes_nao_suportadas.txt").rdbuf();
  return 3;
 }
 std::ifstream log(std::filesystem::path(argv[1])/"instrucoes_nao_suportadas.txt");std::string text((std::istreambuf_iterator<char>(log)),{});if(text.find("0x00401020")==std::string::npos || text.find("ud2")==std::string::npos || text.find("0x004010C0")==std::string::npos) return 4;
 return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}

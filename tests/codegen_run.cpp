#include "cars_runtime.hpp"
#include <array>
#include <iostream>
#include <string_view>
#include <utility>
extern "C" void __imp__sub_00401000(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401020(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401040(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401080(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004010C0(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401100(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401120(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401140(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401160(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401180(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401190(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004011A0(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004011B0(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004011C0(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004011F0(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004011D0(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004011E0(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004011E5(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004011EA(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004011F5(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401150(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401158(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004011F9(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401010(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401022(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_0040102B(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401028(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401030(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401038(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_0040100C(X86Context&, std::uint8_t*);
void hook(X86Context& c,std::uint8_t* mem) {c.eax=99;c.eip_atual=cars_load32(mem,c.esp);c.esp+=4;}
extern "C" void __imp__sub_00401060(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401065(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_0040106A(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_0040106E(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401071(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401075(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401078(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401090(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004010A8(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004010B0(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004010B3(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004010B7(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_0040107C(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401096(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004010C5(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004010CA(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004010D5(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004010D9(X86Context&, std::uint8_t*);

extern "C" void __imp__sub_0040104A(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401052(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_0040105A(X86Context&, std::uint8_t*);

extern "C" void __imp__sub_0040110A(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401112(X86Context&, std::uint8_t*);

extern "C" void __imp__sub_004010E8(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004010EC(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004010F0(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004010F4(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004010F7(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004010FC(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401116(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401124(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401128(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_0040112C(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401130(X86Context&, std::uint8_t*);

extern "C" void __imp__sub_00401134(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401138(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_0040113C(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401170(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401174(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401178(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_0040117C(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401187(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_0040118B(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401192(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401196(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_0040119A(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_0040111A(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_0040111D(X86Context&, std::uint8_t*);

extern "C" void __imp__sub_004011A2(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004011A5(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004011A8(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004011AB(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004011BB(X86Context&, std::uint8_t*);

extern "C" void __imp__sub_004011C3(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004011C7(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004011CC(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004011D4(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004011D8(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004011DC(X86Context&, std::uint8_t*);

extern "C" void __imp__sub_00401200(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401208(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401210(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401218(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401220(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401228(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401230(X86Context&, std::uint8_t*);

extern "C" void __imp__sub_00401240(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401248(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401250(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401258(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401260(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401268(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401270(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401278(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401280(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401288(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401290(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401298(X86Context&, std::uint8_t*);

extern "C" void __imp__sub_004012A0(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004012A8(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004012B0(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004012B8(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004012C0(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004012C8(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004012D0(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004012D8(X86Context&, std::uint8_t*);

extern "C" void __imp__sub_00401300(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401308(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401310(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401318(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401320(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401328(X86Context&, std::uint8_t*);

extern "C" void __imp__sub_00401330(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401338(X86Context&, std::uint8_t*);
static int testar_flags_memoria() {
 const auto funcoes=std::array{__imp__sub_00401060,__imp__sub_00401065,__imp__sub_0040106A,__imp__sub_0040106E,__imp__sub_00401071,__imp__sub_00401075,__imp__sub_00401078,__imp__sub_00401090,__imp__sub_004010A8,__imp__sub_004010B0,__imp__sub_004010B3,__imp__sub_004010B7,__imp__sub_0040107C,__imp__sub_00401096,__imp__sub_004010C5,__imp__sub_004010CA,__imp__sub_004010D5,__imp__sub_004010D9,__imp__sub_0040104A,__imp__sub_00401052,__imp__sub_0040105A,__imp__sub_0040110A,__imp__sub_00401112,__imp__sub_004010E8,__imp__sub_004010EC,__imp__sub_004010F0,__imp__sub_004010F4,__imp__sub_004010F7,__imp__sub_004010FC,__imp__sub_00401116,__imp__sub_00401124,__imp__sub_00401128,__imp__sub_0040112C,__imp__sub_00401130,__imp__sub_00401134,__imp__sub_00401138,__imp__sub_0040113C,__imp__sub_00401170,__imp__sub_00401174,__imp__sub_00401178,__imp__sub_0040117C,__imp__sub_00401187,__imp__sub_0040118B,__imp__sub_00401192,__imp__sub_00401196,__imp__sub_0040119A,__imp__sub_0040111A,__imp__sub_0040111D,__imp__sub_004011A2,__imp__sub_004011A5,__imp__sub_004011A8,__imp__sub_004011AB,__imp__sub_004011BB,__imp__sub_004011C3,__imp__sub_004011C7,__imp__sub_004011CC,__imp__sub_004011D4,__imp__sub_004011D8,__imp__sub_004011DC,__imp__sub_00401200,__imp__sub_00401208,__imp__sub_00401210,__imp__sub_00401218,__imp__sub_00401220,__imp__sub_00401228,__imp__sub_00401230,__imp__sub_00401240,__imp__sub_00401248,__imp__sub_00401250,__imp__sub_00401258,__imp__sub_00401260,__imp__sub_00401268,__imp__sub_00401270,__imp__sub_00401278,__imp__sub_00401280,__imp__sub_00401288,__imp__sub_00401290,__imp__sub_00401298,__imp__sub_004012A0,__imp__sub_004012A8,__imp__sub_004012B0,__imp__sub_004012B8,__imp__sub_004012C0,__imp__sub_004012C8,__imp__sub_004012D0,__imp__sub_004012D8,__imp__sub_00401300,__imp__sub_00401308,__imp__sub_00401310,__imp__sub_00401318,__imp__sub_00401320,__imp__sub_00401328,__imp__sub_00401330,__imp__sub_00401338};
 unsigned forma, flags;
 std::uint32_t eax, dado;
 while(std::cin>>forma>>eax>>dado>>flags) {
  if(forma>=funcoes.size()) return 1;
  X86Context ctx{};
  alignas(4) std::array<std::uint8_t,256> mem{};
  if(forma==56) eax=(eax & 0x240cd5u)|0x202u;
  ctx.eax=eax; ctx.ebx=forma>=59?104:101; ctx.esp=32; ctx.fs_base=64;
  const unsigned endereco=forma==22 ? ctx.esp+4 : (forma>=18 && forma<=21) ? ctx.fs_base : ctx.ebx;
  ctx.esi=101; ctx.edi=125; ctx.ecx=(eax>>8)&(((forma>=66 && forma<=73)||forma>=78)?63:3); ctx.df=(eax>>10)&1;
  ctx.cf=flags&1; ctx.pf=(flags>>2)&1; ctx.af=(flags>>4)&1;
  ctx.zf=(flags>>6)&1; ctx.sf=(flags>>7)&1; ctx.of=(flags>>11)&1;
  for(unsigned i=0;i<4;++i) mem[endereco+i]=static_cast<std::uint8_t>(dado>>(8*i));
  cars_store32(mem.data(),125,(eax & 0x800u)?~eax:eax);
  if(forma==21 || forma==22) cars_store32(mem.data(),ctx.esp,eax);
  funcoes[forma](ctx,mem.data());
  const unsigned resultado=ctx.cf|(ctx.pf<<2)|(ctx.af<<4)|(ctx.zf<<6)|(ctx.sf<<7)|(ctx.of<<11);
  std::cout<<ctx.eax<<' '<<cars_load_n(mem.data(),endereco,4)<<' '<<resultado<<' '<<ctx.ebx<<' '<<ctx.esp
           <<' '<<ctx.esi<<' '<<ctx.edi<<' '<<ctx.ecx<<' '<<unsigned(ctx.df)
           <<' '<<cars_load32(mem.data(),125)<<' '<<cars_load32(mem.data(),121)
           <<' '<<cars_load32(mem.data(),129)<<' '<<cars_load32(mem.data(),117);
  for(unsigned i=0;i<32;i+=4) std::cout<<' '<<cars_load32(mem.data(),i);
  std::cout<<'\n';
 }
 return 0;
}

extern "C" void __imp__sub_004013B0(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004013C0(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004013C8(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004011AE(X86Context&, std::uint8_t*);
static int testar_salto() {
 std::array<std::uint8_t,256> mem{};
 X86Dispatch table;
 cars_registrar_funcoes(table);
 X86Context ctx{};
 ctx.dispatch=&table;ctx.esp=32;ctx.ebx=101;
 cars_store32(mem.data(),ctx.esp,0x400ff0);
 cars_store32(mem.data(),ctx.ebx,0x4010a0);
 __imp__sub_004011AE(ctx,mem.data());
 std::cout<<ctx.eax<<' '<<ctx.eip_atual<<' '<<ctx.esp<<' '<<ctx.ebx<<'\n';
 return 0;
}
extern "C" void __imp__sub_004012E0(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_004012E8(X86Context&, std::uint8_t*);
static int testar_cpu() {
 std::array<std::uint8_t,64> mem{};
 X86Context c{};
 for(const std::uint32_t leaf : {0u,1u,0x80000000u,0x80000001u}) {
  c.esp=32; c.eax=leaf; c.cf=1; c.df=1;
  __imp__sub_004012E0(c,mem.data());
  std::cout<<c.eax<<' '<<c.ebx<<' '<<c.ecx<<' '<<c.edx<<' '<<unsigned(c.cf)<<' '<<unsigned(c.df)<<' '<<c.esp<<'\n';
 }
 c.esp=32;
 __imp__sub_004012E8(c,mem.data());
 const auto first=(std::uint64_t(c.edx)<<32)|c.eax;
 c.esp=32;
 __imp__sub_004012E8(c,mem.data());
 const auto second=(std::uint64_t(c.edx)<<32)|c.eax;
 return first<=second && c.esp==36 && c.cf && c.df ? 0 : 1;
}
extern "C" void __imp__sub_00401340(X86Context&, std::uint8_t*);
static int testar_retorno_redirecionado() {
 std::array<std::uint8_t,256> mem{};
 X86Dispatch table;
 cars_registrar_funcoes(table);
 X86Context ctx{};
 ctx.dispatch=&table; ctx.esp=32;
 cars_store32(mem.data(),ctx.esp,0x400ff0);
 __imp__sub_00401340(ctx,mem.data());
 if(ctx.eip_atual!=0x401360 || ctx.esp!=32) return 1;
 x86_icall(ctx,mem.data(),ctx.eip_atual);
 std::cout<<ctx.eax<<' '<<ctx.eip_atual<<' '<<ctx.esp<<'\n';
 return 0;
}
extern "C" void __imp__sub_00401368(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401378(X86Context&, std::uint8_t*);
extern "C" void __imp__sub_00401380(X86Context&, std::uint8_t*);
static int testar_divisao_de_bloco() {
 std::array<std::uint8_t,256> mem{};
 X86Dispatch table;
 cars_registrar_funcoes(table);
 for(const auto [fn,zf] : std::array<std::pair<X86Handler,unsigned>,4>{{
      {__imp__sub_00401368,0}, {__imp__sub_00401378,0},
      {__imp__sub_00401380,0}, {__imp__sub_00401380,1}}}) {
  X86Context ctx{};
  ctx.dispatch=&table; ctx.esp=32; ctx.zf=zf;
  cars_store32(mem.data(),ctx.esp,0x400ff0);
  fn(ctx,mem.data());
  std::cout<<ctx.eax<<' '<<ctx.eip_atual<<' '<<ctx.esp<<' '<<unsigned(ctx.zf)<<'\n';
 }
 return 0;
}
extern "C" void __imp__sub_00401390(X86Context&, std::uint8_t*);
static int testar_x87() {
 std::array<std::uint8_t,256> mem{};
 for(const auto [first,second,third,reference] : std::array<std::array<double,4>,3>{{
     {{4.0,2.0,10.0,4.0}},{{9.0,2.0,0.0,0.0}},{{16.0,4.0,9.0,0.0}}}}) {
  X86Context ctx{};
  ctx.esp=32; ctx.ebx=96; ctx.eax=0xabcdef00;
  const auto init=[&](unsigned off,double value) {
   const auto bits=std::bit_cast<std::uint64_t>(value);
   cars_store32(mem.data(),96+off,std::uint32_t(bits));
   cars_store32(mem.data(),100+off,std::uint32_t(bits>>32));
  };
  init(0,first); init(8,second); init(16,third); init(32,reference);
  __imp__sub_00401390(ctx,mem.data());
  const auto bits=std::uint64_t(cars_load32(mem.data(),120))|(std::uint64_t(cars_load32(mem.data(),124))<<32);
  std::cout<<ctx.eax<<' '<<bits<<' '<<unsigned(ctx.x87_used)<<' '<<ctx.esp<<'\n';
 }
 return 0;
}
static int testar_sse(bool golden=false) {
 X86Dispatch dispatch;cars_registrar_funcoes(dispatch);
 unsigned form,flags;
 while(std::cin>>form>>flags){
  X86Context c; c.dispatch=&dispatch;c.esp=32;c.ebx=128;if(golden)std::cin>>c.mxcsr;std::cin>>c.eax;
  cars_set_status_flags(c,flags);c.of=(flags>>11)&1;c.df=(flags>>10)&1;
  for(auto& v:c.xmm)for(auto& word:v)std::cin>>word;
  std::array<std::uint8_t,256> mem{};
  for(unsigned i=0;i<4;++i){std::uint32_t v;std::cin>>v;cars_store32(mem.data(),128+i*4,v);}
  auto fn=cars_lookup(c,form<99?0x401400u+form*16u:0x405000u+(form-99)*16u);if(!fn)return 99;
  try{fn(c,mem.data());}catch(const std::exception& e){if(golden){std::cout<<"TRAP "<<form<<'\n';continue;}std::cerr<<form<<": "<<e.what()<<'\n';return 98;}
  std::cout<<c.eax<<' '<<(cars_flags(c)&0x8d5u);if(golden)std::cout<<' '<<c.mxcsr;
  for(auto& v:c.xmm)for(auto word:v)std::cout<<' '<<word;
  for(unsigned i=0;i<4;++i)std::cout<<' '<<cars_load32(mem.data(),128+i*4);
  std::cout<<'\n';
 }
 return 0;
}
static int testar_x87_table() {
 X86Dispatch dispatch;cars_registrar_funcoes(dispatch);
 unsigned form,flags;std::uint32_t eax;std::uint64_t x,y,data;
 while(std::cin>>form>>flags>>eax>>x>>y>>data){
  X86Context c;c.dispatch=&dispatch;c.esp=32;c.ebx=128;c.eax=eax;
  cars_set_status_flags(c,flags);c.of=(flags>>11)&1;
  cars_x87_push(c,cars_x87_from_double(std::bit_cast<double>(y)));cars_x87_push(c,cars_x87_from_double(std::bit_cast<double>(x)));
  std::array<std::uint8_t,256> mem{};
  cars_store32(mem.data(),128,std::uint32_t(data));cars_store32(mem.data(),132,std::uint32_t(data>>32));
  auto fn=cars_lookup(c,form<49?0x401a40u+form*16u:0x405a00u+(form-49)*16u);if(!fn)return 99;
  try{fn(c,mem.data());}catch(const std::exception& e){std::cerr<<form<<": "<<e.what()<<'\n';return 98;}
  const auto count=std::popcount(c.x87_used);
  std::cout<<c.eax<<' '<<(cars_flags(c)&0x8d5u)<<' '<<cars_x87_status(c)<<' '<<c.x87_control<<' '<<count<<' '<<(std::uint64_t(cars_load32(mem.data(),128))|(std::uint64_t(cars_load32(mem.data(),132))<<32));
  for(unsigned i=0;i<static_cast<unsigned>(count);++i)std::cout<<' '<<std::bit_cast<std::uint64_t>(cars_x87_to_double(cars_x87_get(c,i)));
  std::cout<<'\n';
 }
 return 0;
}
static int testar_alu_table(){
 X86Dispatch dispatch;cars_registrar_funcoes(dispatch);
 unsigned form,flags;std::uint32_t eax,ecx,edx,data;
 while(std::cin>>form>>flags>>eax>>ecx>>edx>>data){
  X86Context c;c.dispatch=&dispatch;c.esp=32;c.ebx=128;c.eax=eax;c.ecx=ecx;c.edx=edx;
  cars_set_status_flags(c,flags);c.of=(flags>>11)&1;
  std::array<std::uint8_t,256> mem{};cars_store32(mem.data(),128,data);
  auto fn=cars_lookup(c,form<36?0x401d60u+form*16u:0x405c00u+(form-36)*16u);if(!fn)return 99;
  std::uint32_t fault=0;
  try{fn(c,mem.data());}catch(const CarsGuestFault& e){fault=e.code;}catch(const std::exception& e){std::cerr<<form<<": "<<e.what()<<'\n';return 98;}
  std::cout<<fault<<' '<<c.eax<<' '<<c.ecx<<' '<<c.edx<<' '<<(cars_flags(c)&0x8d5u)<<' '<<cars_load32(mem.data(),128)<<'\n';
 }return 0;
}
static int testar_x87_golden(){
 X86Dispatch dispatch;cars_registrar_funcoes(dispatch);
 unsigned form,flags,cw,top,xe,ye;std::uint32_t eax;std::uint64_t xs,ys,data;
 while(std::cin>>form>>flags>>eax>>cw>>top>>xs>>xe>>ys>>ye>>data){
#if defined(CARS_SOFTFLOAT) || (defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__)))
  X86Context c;c.dispatch=&dispatch;c.esp=32;c.ebx=128;c.eax=eax;
  c.x87_control=static_cast<std::uint16_t>(cw);c.x87_top=static_cast<std::uint8_t>(top);
  c.x87_used=static_cast<std::uint8_t>((1u<<top)|(1u<<((top+1)&7)));
  cars_set_status_flags(c,flags);c.of=(flags>>11)&1;
  c.x87[top]=cars_x87_from_raw(xs,static_cast<std::uint16_t>(xe));c.x87[(top+1)&7]=cars_x87_from_raw(ys,static_cast<std::uint16_t>(ye));
  std::array<std::uint8_t,256> mem{};cars_store32(mem.data(),128,std::uint32_t(data));cars_store32(mem.data(),132,std::uint32_t(data>>32));
  auto fn=cars_lookup(c,form<49?0x401a40u+form*16u:0x405a00u+(form-49)*16u);if(!fn)return 99;
  try{fn(c,mem.data());}catch(const std::exception&){std::cout<<"TRAP "<<form<<'\n';continue;}
  std::cout<<c.eax<<' '<<(cars_flags(c)&0x8d5u)<<' '<<cars_x87_status(c)<<' '<<c.x87_control<<' '<<unsigned(c.x87_used)<<' '<<(std::uint64_t(cars_load32(mem.data(),128))|(std::uint64_t(cars_load32(mem.data(),132))<<32));
  for(unsigned i=0;i<8;++i){auto index=(c.x87_top+i)&7;if(!(c.x87_used&(1u<<index)))continue;const auto raw=cars_x87_raw(c.x87[index]);std::cout<<' '<<raw.sig<<' '<<raw.exp;}
  std::cout<<'\n';
#else
  // No binary128 substitution for ext80. Until SoftFloat is integrated this gate must fail.
  std::cout<<"TRAP "<<form<<'\n';
#endif
 }return 0;
}
int main(int argc,char** argv) {
 if(argc==2 && std::string_view(argv[1])=="--unresolved-jmp"){
  X86Dispatch t;cars_registrar_funcoes(t);X86Context c;c.dispatch=&t;c.eax=0x4010a0;c.esp=32;
  std::array<std::uint8_t,256> mem{};
  cars_store32(mem.data(),32,0x400ff0);__imp__sub_004013B0(c,mem.data());if(c.eax!=41||c.esp!=36||c.eip_atual!=0x400ff0)return 1;
  c.eax=0xffffffffu;c.esp=32;try{__imp__sub_004013B0(c,mem.data());return 2;}catch(const std::runtime_error&){return c.eip_atual==0x4013b0&&c.indirect_target==0xffffffffu&&c.esp==32?0:3;}
 }
 if(argc==2 && std::string_view(argv[1])=="--sse-golden")return testar_sse(true);
 if(argc==2 && std::string_view(argv[1])=="--x87-golden")return testar_x87_golden();
 if(argc==2 && std::string_view(argv[1])=="--alu-table")return testar_alu_table();
 if(argc==2 && std::string_view(argv[1])=="--x87-table")return testar_x87_table();
 if(argc==2 && std::string_view(argv[1])=="--sse")return testar_sse();
 if(argc==2 && std::string_view(argv[1])=="--x87") return testar_x87();
 if(argc==2 && std::string_view(argv[1])=="--blocos-separados") return testar_divisao_de_bloco();
 if(argc==2 && std::string_view(argv[1])=="--retorno-redirecionado") return testar_retorno_redirecionado();
 if(argc==2 && std::string_view(argv[1])=="--cpu") return testar_cpu();
 if(argc==2 && std::string_view(argv[1])=="--salto-memoria") return testar_salto();
 if(argc==2) return testar_flags_memoria();
std::array<std::uint8_t,256> mem{};mem[32]=0x78;mem[33]=0x56;mem[34]=0x34;mem[35]=0x12;X86Context c;c.esp=32;c.cf=1;__imp__sub_00401000(c,mem.data());if(c.eax!=0x12345679 || c.ecx!=0x12345678 || c.esp!=36 || c.eip_atual!=0x12345678 || c.cf!=0 || c.zf!=0 || c.sf!=0 || c.of!=0 || c.pf!=0){std::cerr<<"Estado x86 incorreto\n";return 1;}X86Context t;t.esp=32;t.ebp=0xaabbccddu;t.eax=0x13579bdfu;t.zf=1;__imp__sub_00401040(t,mem.data());if(t.esp!=44 || t.eip_atual!=0x12345678 || t.ebp!=0xaabbccddu || t.edx!=0x13579bdfu || t.zf!=1 || mem[24]!=0xdf || mem[27]!=0x13) return 4;X86Context call;call.esp=32;__imp__sub_00401080(call,mem.data());if(call.eax!=42 || call.esp!=36 || call.eip_atual!=0x12345678 || mem[28]!=0x85 || mem[29]!=0x10 || mem[30]!=0x40 || mem[31]!=0) return 5;
{
 X86Context segments; segments.esp=64;
 cars_store32(mem.data(),60,0xa5a5a5a5u);
 cars_store32(mem.data(),64,0x12345678u);
 __imp__sub_004013E0(segments,mem.data());
 if(segments.esp!=68 || segments.eip_atual!=0x12345678u ||
    cars_load32(mem.data(),60)!=0x00100010u)return 113;
}
X86Context memory;memory.esp=32;memory.eax=0xdeadbeefu;memory.ebx=64;memory.ecx=2;__imp__sub_00401100(memory,mem.data());if(memory.edx!=0xdeadbeefu || mem[68]!=0xef || mem[71]!=0xde || memory.esp!=36)return 8;
X86Context yes;yes.esp=32;yes.zf=1;__imp__sub_00401140(yes,mem.data());if(yes.eax!=2 || yes.esp!=36)return 13;
X86Context no;no.esp=32;no.zf=0;__imp__sub_00401140(no,mem.data());if(no.eax!=1 || no.esp!=36)return 14;
X86Context eq;eq.esp=32;eq.eax=0xffffffffu;eq.ecx=42;__imp__sub_00401160(eq,mem.data());if(eq.eax!=0xffffffffu || eq.ecx!=0 || eq.zf!=1 || eq.cf!=0 || eq.pf!=1)return 15;
X86Context ne;ne.esp=32;ne.eax=0;__imp__sub_00401160(ne,mem.data());if(ne.ecx!=1 || ne.cf!=1 || ne.zf!=0)return 16;
X86Context logic;logic.esp=32;logic.eax=0x88;logic.ecx=0x0f;logic.edx=0x40;logic.cf=1;logic.of=1;__imp__sub_00401180(logic,mem.data());if(logic.eax!=0x48 || logic.zf!=0 || logic.cf!=0 || logic.of!=0 || logic.pf!=1)return 17;
X86Context inc;inc.esp=32;inc.eax=0x7fffffffu;inc.cf=1;__imp__sub_00401190(inc,mem.data());if(inc.eax!=0x80000000u || inc.of!=1 || inc.sf!=1 || inc.cf!=1 || inc.zf!=0)return 18;
X86Context dec;dec.esp=32;dec.eax=0x80000000u;dec.cf=1;__imp__sub_004011A0(dec,mem.data());if(dec.eax!=0x7fffffffu || dec.of!=1 || dec.sf!=0 || dec.cf!=1 || dec.zf!=0)return 19;
X86Context lea;lea.esp=32;lea.ebx=0xffffffffu;lea.ecx=2;lea.zf=1;lea.cf=1;__imp__sub_004011B0(lea,mem.data());if(lea.eax!=3 || lea.zf!=1 || lea.cf!=1)return 20;
mem[64]=0xef;mem[65]=0xbe;mem[66]=0xad;mem[67]=0xde;mem[68]=0x44;mem[69]=0x33;mem[70]=0x22;mem[71]=0x11;X86Context leave;leave.ebp=64;leave.esp=16;__imp__sub_004011C0(leave,mem.data());if(leave.esp!=72 || leave.ebp!=0xdeadbeefu || leave.eip_atual!=0x11223344u)return 21;
X86Context neg;neg.esp=32;neg.eax=0x80000000u;__imp__sub_004011F0(neg,mem.data());if(neg.eax!=0x7fffffffu || neg.cf!=1 || neg.of!=1 || neg.sf!=1 || neg.zf!=0)return 22;
X86Context exchange;exchange.esp=32;exchange.eax=123;exchange.ebx=0x80000001u;exchange.zf=1;__imp__sub_004011D0(exchange,mem.data());if(exchange.eax!=0x80000001u || exchange.ebx!=123 || exchange.edx!=0xffffffffu || exchange.zf!=1)return 23;
X86Context flags;flags.esp=32;flags.cf=0;flags.df=1;flags.zf=1;__imp__sub_004011E0(flags,mem.data());if(flags.cf!=0 || flags.df!=0 || flags.zf!=1)return 24;
mem[80]=1;mem[81]=0;mem[82]=0;mem[83]=0;X86Context ar;ar.esp=32;ar.eax=0xffffffffu;ar.ebx=80;__imp__sub_004011E5(ar,mem.data());if(ar.eax!=0 || ar.cf!=1 || ar.zf!=0 || ar.sf!=1)return 25;
X86Context shift;shift.esp=32;shift.eax=0x80000001u;shift.edx=0x80000000u;shift.ecx=1;__imp__sub_004011EA(shift,mem.data());if(shift.eax!=2 || shift.edx!=0xc0000000u || shift.cf!=0 || shift.of!=0 || shift.sf!=1)return 26;
X86Context zero;zero.esp=32;zero.eax=0x80000000u;zero.edx=0x80000000u;zero.ecx=0;__imp__sub_004011EA(zero,mem.data());if(zero.eax!=0 || zero.edx!=0x80000000u || zero.cf!=1 || zero.of!=1 || zero.zf!=1)return 27;
X86Context mul;mul.esp=32;mul.eax=0x80000000u;mul.ecx=2;mul.zf=1;__imp__sub_004011F5(mul,mem.data());if(mul.eax!=0 || mul.cf!=1 || mul.of!=1 || mul.zf!=1)return 28;
X86Context mul2;mul2.esp=32;mul2.eax=0xfffffff9u;mul2.ecx=3;__imp__sub_004011F5(mul2,mem.data());if(mul2.eax!=0xffffffebu || mul2.cf!=0 || mul2.of!=0)return 29;
X86Context low;low.esp=32;low.eax=0xaaaa0000u;low.ecx=0xff80;__imp__sub_00401150(low,mem.data());if(low.eax!=0xaaaaff80u || low.edx!=0xffffff80u)return 30;
mem[90]=0xe2;X86Context byte;byte.esp=32;byte.eax=0x12345678;byte.ebx=90;__imp__sub_00401158(byte,mem.data());if(byte.eax!=0x123456e2 || mem[91]!=0xe2)return 31;
X86Context high;high.esp=32;high.eax=0x12345678;__imp__sub_004011F9(high,mem.data());if(high.eax!=0x1234ab78 || high.ecx!=0xab)return 32;
mem[100]=0x80;mem[102]=0xcd;mem[103]=0xab;X86Context ext;ext.esp=32;ext.ebx=100;__imp__sub_00401010(ext,mem.data());if(ext.eax!=0xffffff80u || ext.ecx!=0xabcdu)return 33;
X86Context m8;m8.esp=32;m8.eax=0x000080ffu;__imp__sub_00401022(m8,mem.data());if(m8.eax!=0x00008000u || m8.zf!=1 || m8.cf!=0)return 34;
X86Context m16;m16.esp=32;m16.eax=0x1234ffffu;__imp__sub_0040102B(m16,mem.data());if(m16.eax!=0x12340000u || m16.zf!=1 || m16.cf!=1 || m16.af!=1 || m16.pf!=1)return 35;
mem[111]=2;X86Context byteadd;byteadd.esp=32;byteadd.eax=0xabcdef7fu;byteadd.ebx=111;__imp__sub_00401028(byteadd,mem.data());if(byteadd.eax!=0xabcdef81u || byteadd.of!=1 || byteadd.sf!=1 || byteadd.cf!=0)return 36;
X86Context m16over;m16over.esp=32;m16over.eax=0x12347fffu;__imp__sub_0040102B(m16over,mem.data());if(m16over.eax!=0x12348000u || m16over.of!=1 || m16over.sf!=1 || m16over.cf!=0)return 37;
X86Context l8;l8.esp=32;l8.eax=0x12345678u;l8.cf=1;l8.of=1;__imp__sub_00401030(l8,mem.data());if(l8.eax!=0x12345600u || l8.zf!=1 || l8.pf!=1 || l8.cf!=0 || l8.of!=0)return 38;
X86Context l16;l16.esp=32;l16.eax=0xabcdffffu;l16.ecx=0x8000u;__imp__sub_00401038(l16,mem.data());if(l16.eax!=0xabcd8000u || l16.sf!=1 || l16.zf!=0 || l16.cf!=0)return 39;
X86Context set;set.esp=32;set.eax=0xabcdef55u;set.zf=1;set.cf=1;__imp__sub_0040100C(set,mem.data());if(set.eax!=0xabcdef01u || set.zf!=1 || set.cf!=1)return 40;
X86Context carry;
carry.esp=32; carry.eax=0xffffffffu; carry.ecx=0; carry.edx=0xff; carry.cf=1;
__imp__sub_004010D0(carry,mem.data());
if(carry.eax!=0 || carry.cf!=1 || carry.zf!=1 || carry.af!=1 || carry.of!=0) return 41;
for (const auto zf : {0,1}) {
    X86Context cmov;
    cmov.esp=32; cmov.ebx=114; cmov.eax=0xabcd1234u; cmov.edx=7; cmov.zf=zf; cmov.cf=1;
    mem[114]=0x78; mem[115]=0x56;
    __imp__sub_004010E0(cmov,mem.data());
    if(cmov.eax!=(zf ? 0xabcd5678u : 0xabcd1234u) ||
       cmov.edx!=(zf ? 7u : 0xabcd1234u) || cmov.cf!=1 || cmov.zf!=zf) return 42;
}
// XLAT preserves high EAX bytes and flags, including FS override.
 {X86Context x;x.esp=32;x.eax=0x12345603u;x.ebx=80;x.cf=1;x.of=1;x.zf=1;mem[83]=0xe7;
  __imp__sub_004013C0(x,mem.data());if(x.eax!=0x123456e7u||x.cf!=1||x.of!=1||x.zf!=1||x.esp!=36)return 91;
  x.esp=32;x.eax=0xabcdef03u;x.fs_base=40;mem[123]=0x5a;
  __imp__sub_004013C8(x,mem.data());if(x.eax!=0xabcdef5au||x.cf!=1||x.of!=1||x.zf!=1||x.esp!=36)return 92;}
 X86Dispatch table;cars_registrar_funcoes(table);X86Context indirect;indirect.dispatch=&table;indirect.esp=32;indirect.eax=0x4010a0;__imp__sub_00401120(indirect,mem.data());if(indirect.eax!=41 || indirect.esp!=36)return 9;
cars_register(table,0x4010a0,&hook);X86Context patch;patch.dispatch=&table;patch.esp=32;__imp__sub_00401080(patch,mem.data());if(patch.eax!=100 || patch.esp!=36)return 10;
X86Context missing;missing.dispatch=&table;missing.esp=32;missing.eax=0x123;try {__imp__sub_00401120(missing,mem.data());return 11;} catch(const std::runtime_error&) {if(missing.eip_atual!=0x123)return 12;}
try {__imp__sub_004010C0(call,mem.data());return 6;} catch(const std::runtime_error&) {if(call.eip_atual!=0x4010c0)return 7;}
try {__imp__sub_00401020(c,mem.data());return 2;} catch(const std::runtime_error&) {if(c.eip_atual!=0x401020)return 3;}return 0;}

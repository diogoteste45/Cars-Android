#pragma once
// Initial direct-context integer instruction coverage. This is NOT yet a
// universal x86 interpreter. No JIT, generated code, Unicorn or protection
// bypass. Only raw-backed .text instructions matching the original PE.
#include "hle.hpp"
#include <Zydis/Zydis.h>
#include "cars/direct_forms.hpp"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <ostream>
#include <limits>
namespace cars::hle {
class DirectContext {
 Runtime& rt;
 ZydisDecoder decoder{};
 static inline std::atomic<DirectContext*> current{nullptr};
 std::set<u32> seen;
 using Op=ZydisDecodedOperand;
 using Ins=ZydisDecodedInstruction;
 struct Register {u32* ptr;unsigned shift,width;};
 static Register reg(X86Context& c,ZydisRegister id) {
  u32* p[]={&c.eax,&c.ecx,&c.edx,&c.ebx,&c.esp,&c.ebp,&c.esi,&c.edi};
  if(id>=ZYDIS_REGISTER_EAX&&id<=ZYDIS_REGISTER_EDI)return {p[id-ZYDIS_REGISTER_EAX],0,32};
  if(id>=ZYDIS_REGISTER_AX&&id<=ZYDIS_REGISTER_DI)return {p[id-ZYDIS_REGISTER_AX],0,16};
  if(id>=ZYDIS_REGISTER_AL&&id<=ZYDIS_REGISTER_BL)return {p[id-ZYDIS_REGISTER_AL],0,8};
  if(id>=ZYDIS_REGISTER_AH&&id<=ZYDIS_REGISTER_BH)return {p[id-ZYDIS_REGISTER_AH],8,8};
  x86_trap(c,c.eip_atual,"direct context: unsupported register");
 }
 static u32 mask(unsigned w){return w==32?0xffffffffu:(1u<<w)-1u;}
 static u32 get(X86Context& c,ZydisRegister id){
  auto r=reg(c,id);return (*r.ptr>>r.shift)&mask(r.width);
 }
 static void put(X86Context& c,ZydisRegister id,u32 value){
  auto r=reg(c,id);auto m=mask(r.width)<<r.shift;
  *r.ptr=(*r.ptr&~m)|((value&mask(r.width))<<r.shift);
 }
 static u32 effective(X86Context& c,const Op& o,bool segment=true){
  auto a=static_cast<u32>(o.mem.disp.value);
  if(o.mem.base!=ZYDIS_REGISTER_NONE)a+=get(c,o.mem.base);
  if(o.mem.index!=ZYDIS_REGISTER_NONE)a+=get(c,o.mem.index)*o.mem.scale;
  if(segment){
   if(o.mem.segment==ZYDIS_REGISTER_FS)a+=cars_fs_base(c);
   else if(o.mem.segment!=ZYDIS_REGISTER_DS&&o.mem.segment!=ZYDIS_REGISTER_ES&&
     o.mem.segment!=ZYDIS_REGISTER_SS&&o.mem.segment!=ZYDIS_REGISTER_CS&&
     o.mem.segment!=ZYDIS_REGISTER_NONE)x86_trap(c,c.eip_atual,"direct context: segment");
  }
  return a;
 }
 void memory(X86Context& c,u32 address,unsigned n,bool writing){
  if(!n||std::uint64_t(address)+n>0x100000000ull||!rt.mapped||!rt.mapped(address,n))
   x86_trap(c,c.eip_atual,"direct context: unmapped memory");
  if(writing)for(const auto& region:rt.code_regions)
   if(std::uint64_t(address)<region.end&&std::uint64_t(address)+n>region.first)
    x86_trap(c,c.eip_atual,"direct context: executable write rejected");
 }
 static unsigned width(X86Context& c,const Op& o){
  if(o.size!=8&&o.size!=16&&o.size!=32)x86_trap(c,c.eip_atual,"direct context: operand width");
  return o.size;
 }
 u32 read(X86Context& c,const Op& o){
  switch(o.type){
  case ZYDIS_OPERAND_TYPE_REGISTER:return get(c,o.reg.value);
  case ZYDIS_OPERAND_TYPE_IMMEDIATE:return static_cast<u32>(o.imm.is_signed?o.imm.value.s:o.imm.value.u);
  case ZYDIS_OPERAND_TYPE_MEMORY:{
   auto n=width(c,o)/8,a=effective(c,o);memory(c,a,n,false);return cars_load_n(rt.base,a,n);}
  default:x86_trap(c,c.eip_atual,"direct context: operand read");
  }
 }
 void write(X86Context& c,const Op& o,u32 value){
  if(o.type==ZYDIS_OPERAND_TYPE_REGISTER){put(c,o.reg.value,value);return;}
  if(o.type==ZYDIS_OPERAND_TYPE_MEMORY){auto n=width(c,o)/8,a=effective(c,o);memory(c,a,n,true);cars_store_n(rt.base,a,value,n);return;}
  x86_trap(c,c.eip_atual,"direct context: operand write");
 }
 void push(X86Context& c,u32 v){const auto a=c.esp-4;memory(c,a,4,true);cars_store32(rt.base,a,v);c.esp=a;}
 u32 pop(X86Context& c){memory(c,c.esp,4,false);auto v=cars_load32(rt.base,c.esp);c.esp+=4;return v;}
 static bool condition(X86Context& c,ZydisMnemonic m,bool& known){
  known=true;
  switch(m){
   case ZYDIS_MNEMONIC_JZ:return c.zf;case ZYDIS_MNEMONIC_JNZ:return !c.zf;
   case ZYDIS_MNEMONIC_JB:return c.cf;case ZYDIS_MNEMONIC_JNB:return !c.cf;
   case ZYDIS_MNEMONIC_JBE:return c.cf||c.zf;case ZYDIS_MNEMONIC_JNBE:return !c.cf&&!c.zf;
   case ZYDIS_MNEMONIC_JL:return c.sf!=c.of;case ZYDIS_MNEMONIC_JNL:return c.sf==c.of;
   case ZYDIS_MNEMONIC_JLE:return c.zf||c.sf!=c.of;case ZYDIS_MNEMONIC_JNLE:return !c.zf&&c.sf==c.of;
   case ZYDIS_MNEMONIC_JO:return c.of;case ZYDIS_MNEMONIC_JNO:return !c.of;
   case ZYDIS_MNEMONIC_JS:return c.sf;case ZYDIS_MNEMONIC_JNS:return !c.sf;
   case ZYDIS_MNEMONIC_JP:return c.pf;case ZYDIS_MNEMONIC_JNP:return !c.pf;
   case ZYDIS_MNEMONIC_JECXZ:return c.ecx==0;
   default:known=false;return false;
  }
 }
 u32 target(X86Context& c,const Ins& ins,const Op& o,u32 ip){
  if(o.type==ZYDIS_OPERAND_TYPE_IMMEDIATE&&o.imm.is_relative){
   ZyanU64 absolute{};
   if(!ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&ins,&o,ip,&absolute)))x86_trap(c,ip,"direct context: invalid branch");
   return static_cast<u32>(absolute);
  }
  if(o.size!=32)x86_trap(c,ip,"direct context: far/16-bit control transfer");
  return read(c,o);
 }
 bool mmx(X86Context& c,const Ins& ins,const Op* o){
  if(!cars::direct::mmx_supported(ins,o))return false;
  const std::string_view name=ZydisMnemonicGetString(ins.mnemonic);
  if(name=="emms"){cars_mmx_emms(c);return true;}
  auto get64=[&](const Op& p)->std::uint64_t{
   if(cars::direct::mmreg(p))return cars_mmx_read(c,unsigned(p.reg.value-ZYDIS_REGISTER_MM0));
   if(p.type==ZYDIS_OPERAND_TYPE_MEMORY){auto n=p.size/8u,a=effective(c,p);memory(c,a,n,false);return cars_mmx_load(rt.base,a,n);}
   return read(c,p);
  };
  auto v=get64(o[1]);
  if(cars::direct::mmreg(o[0])){
   auto d=unsigned(o[0].reg.value-ZYDIS_REGISTER_MM0);
   if(name=="movq"||name=="movd"){cars_mmx_write(c,d,v);return true;}
   if(name=="punpcklbw"){cars_mmx_binary(c,d,v,CarsMmx::punpcklbw);return true;}
   if(name=="punpcklwd"){cars_mmx_binary(c,d,v,CarsMmx::punpcklwd);return true;}
   if(name=="punpckldq"){cars_mmx_binary(c,d,v,CarsMmx::punpckldq);return true;}
   if(name=="punpckhbw"){cars_mmx_binary(c,d,v,CarsMmx::punpckhbw);return true;}
   if(name=="punpckhwd"){cars_mmx_binary(c,d,v,CarsMmx::punpckhwd);return true;}
   if(name=="punpckhdq"){cars_mmx_binary(c,d,v,CarsMmx::punpckhdq);return true;}
   if(name=="pand"){cars_mmx_binary(c,d,v,CarsMmx::pand);return true;}
   if(name=="pandn"){cars_mmx_binary(c,d,v,CarsMmx::pandn);return true;}
   if(name=="por"){cars_mmx_binary(c,d,v,CarsMmx::por);return true;}
   if(name=="pxor"){cars_mmx_binary(c,d,v,CarsMmx::pxor);return true;}
   if(name=="paddb"){cars_mmx_binary(c,d,v,CarsMmx::paddb);return true;}
   if(name=="paddw"){cars_mmx_binary(c,d,v,CarsMmx::paddw);return true;}
   if(name=="paddd"){cars_mmx_binary(c,d,v,CarsMmx::paddd);return true;}
   if(name=="psubb"){cars_mmx_binary(c,d,v,CarsMmx::psubb);return true;}
   if(name=="psubw"){cars_mmx_binary(c,d,v,CarsMmx::psubw);return true;}
   if(name=="psubd"){cars_mmx_binary(c,d,v,CarsMmx::psubd);return true;}
   if(name=="pcmpeqb"){cars_mmx_binary(c,d,v,CarsMmx::pcmpeqb);return true;}
   if(name=="pcmpeqw"){cars_mmx_binary(c,d,v,CarsMmx::pcmpeqw);return true;}
   if(name=="pcmpeqd"){cars_mmx_binary(c,d,v,CarsMmx::pcmpeqd);return true;}
   if(name=="pcmpgtb"){cars_mmx_binary(c,d,v,CarsMmx::pcmpgtb);return true;}
   if(name=="pcmpgtw"){cars_mmx_binary(c,d,v,CarsMmx::pcmpgtw);return true;}
   if(name=="pcmpgtd"){cars_mmx_binary(c,d,v,CarsMmx::pcmpgtd);return true;}
   if(name=="pmullw"){cars_mmx_binary(c,d,v,CarsMmx::pmullw);return true;}
   if(name=="pmulhw"){cars_mmx_binary(c,d,v,CarsMmx::pmulhw);return true;}
   if(name=="pmaddwd"){cars_mmx_binary(c,d,v,CarsMmx::pmaddwd);return true;}
   if(name=="paddsb"){cars_mmx_binary(c,d,v,CarsMmx::paddsb);return true;}
   if(name=="paddsw"){cars_mmx_binary(c,d,v,CarsMmx::paddsw);return true;}
   if(name=="psubsb"){cars_mmx_binary(c,d,v,CarsMmx::psubsb);return true;}
   if(name=="psubsw"){cars_mmx_binary(c,d,v,CarsMmx::psubsw);return true;}
   if(name=="paddusb"){cars_mmx_binary(c,d,v,CarsMmx::paddusb);return true;}
   if(name=="paddusw"){cars_mmx_binary(c,d,v,CarsMmx::paddusw);return true;}
   if(name=="psubusb"){cars_mmx_binary(c,d,v,CarsMmx::psubusb);return true;}
   if(name=="psubusw"){cars_mmx_binary(c,d,v,CarsMmx::psubusw);return true;}
   if(name=="packsswb"){cars_mmx_binary(c,d,v,CarsMmx::packsswb);return true;}
   if(name=="packssdw"){cars_mmx_binary(c,d,v,CarsMmx::packssdw);return true;}
   if(name=="packuswb"){cars_mmx_binary(c,d,v,CarsMmx::packuswb);return true;}
   if(name=="psllw"){cars_mmx_binary(c,d,v,CarsMmx::psllw);return true;}
   if(name=="pslld"){cars_mmx_binary(c,d,v,CarsMmx::pslld);return true;}
   if(name=="psllq"){cars_mmx_binary(c,d,v,CarsMmx::psllq);return true;}
   if(name=="psrlw"){cars_mmx_binary(c,d,v,CarsMmx::psrlw);return true;}
   if(name=="psrld"){cars_mmx_binary(c,d,v,CarsMmx::psrld);return true;}
   if(name=="psrlq"){cars_mmx_binary(c,d,v,CarsMmx::psrlq);return true;}
   if(name=="psraw"){cars_mmx_binary(c,d,v,CarsMmx::psraw);return true;}
   if(name=="psrad"){cars_mmx_binary(c,d,v,CarsMmx::psrad);return true;}
   return false;
  }
  if(o[0].type==ZYDIS_OPERAND_TYPE_MEMORY){auto n=o[0].size/8u,a=effective(c,o[0]);memory(c,a,n,true);cars_mmx_enter(c);cars_mmx_store(rt.base,a,v,n);return true;}
  cars_mmx_enter(c);write(c,o[0],std::uint32_t(v));return true;
 }

public:
 std::ostream* log=nullptr;
 std::uint64_t instructions=0;
 explicit DirectContext(Runtime& r):rt(r){
  if(!ZYAN_SUCCESS(ZydisDecoderInit(&decoder,ZYDIS_MACHINE_MODE_LEGACY_32,ZYDIS_STACK_WIDTH_32)))
   throw std::runtime_error("Cannot initialize x86 decoder");
 }
 struct Session {
  DirectContext& engine;
  explicit Session(DirectContext& d):engine(d){DirectContext* expected=nullptr;
   if(!current.compare_exchange_strong(expected,&engine))throw std::runtime_error("Direct context already active");
  }
  ~Session(){current.store(nullptr);}
  Session(const Session&)=delete;
 };
 static void dispatch(X86Context& c,std::uint8_t* b){
  auto* self=current.load();
  if(!self||b!=self->rt.base)x86_trap(c,c.eip_atual,"direct context unavailable");
  self->step(c,c.indirect_target);
 }
 void step(X86Context& c,u32 ip){
  const auto from=c.eip_atual;
  c.eip_atual=ip;
  const auto region=std::find_if(rt.code_regions.begin(),rt.code_regions.end(),
    [ip](const auto& r){return ip>=r.first&&ip<r.end;});
  const auto name=region==rt.code_regions.end()?std::string("outside-PE"):region->name;
  if(seen.insert(ip).second&&log){*log<<from<<'\t'<<ip<<'\t'<<name<<'\n';log->flush();}
  if(region==rt.code_regions.end()||region->name!=".text")
   x86_trap(c,ip,"direct context: target outside raw .text");
  const auto offset=std::size_t(ip-region->first);
  if(offset>=region->original.size())x86_trap(c,ip,"direct context: no file-backed instruction");
  Ins ins{};Op ops[ZYDIS_MAX_OPERAND_COUNT]{};
  const auto size=std::min<std::size_t>(15,std::min(region->original.size()-offset,std::size_t(region->end-ip)));
  // Decode from immutable PE bytes, then compare every actual instruction byte.
  if(!ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder,region->original.data()+offset,size,&ins,ops)))
   x86_trap(c,ip,"direct context: invalid/truncated PE instruction");
  if(!rt.mapped||!rt.mapped(ip,ins.length)||
     std::memcmp(rt.base+ip,region->original.data()+offset,ins.length)!=0)
   x86_trap(c,ip,"direct context: PE bytes changed");
  if(!cars::direct::supported(ins,ops)){
   if(log){*log<<from<<'\t'<<ip<<"\t.text:unsupported:"<<cars::direct::form(ins,ops)<<'\n';log->flush();}
   throw CarsGuestFault(ip,0xc000001du);
  }
  const auto next=ip+ins.length;
  if(mmx(c,ins,ops)){c.eip_atual=next;++instructions;return;}
  auto m=ins.mnemonic;
  switch(m){
  case ZYDIS_MNEMONIC_CWDE:c.eax=std::uint32_t(cars_signed(c.eax,16u));break;
  case ZYDIS_MNEMONIC_CBW:c.eax=(c.eax&0xffff0000u)|(std::uint32_t(cars_signed(c.eax,8u))&65535u);break;
  case ZYDIS_MNEMONIC_CWD:c.edx=(c.edx&0xffff0000u)|((c.eax&0x8000u)?65535u:0u);break;
  case ZYDIS_MNEMONIC_CDQ:c.edx=(c.eax&0x80000000u)?0xffffffffu:0u;break;
  case ZYDIS_MNEMONIC_NOP:break;
  case ZYDIS_MNEMONIC_MOV:write(c,ops[0],read(c,ops[1]));break;
  case ZYDIS_MNEMONIC_MOVZX:write(c,ops[0],read(c,ops[1]));break;
  case ZYDIS_MNEMONIC_MOVSX:{
   auto w=width(c,ops[1]),v=read(c,ops[1]);auto sign=1u<<(w-1);
   write(c,ops[0],(v^sign)-sign);break;}
  case ZYDIS_MNEMONIC_LEA:write(c,ops[0],effective(c,ops[1],false));break;
  case ZYDIS_MNEMONIC_ADD:case ZYDIS_MNEMONIC_ADC:case ZYDIS_MNEMONIC_SUB:
  case ZYDIS_MNEMONIC_SBB:case ZYDIS_MNEMONIC_CMP:{
   auto lhs=read(c,ops[0]),rhs=read(c,ops[1]);auto w=width(c,ops[0]);
   auto v=cars_arit_n(c,lhs,rhs,w,m==ZYDIS_MNEMONIC_SUB||m==ZYDIS_MNEMONIC_SBB||m==ZYDIS_MNEMONIC_CMP,m==ZYDIS_MNEMONIC_ADC||m==ZYDIS_MNEMONIC_SBB);
   if(m!=ZYDIS_MNEMONIC_CMP)write(c,ops[0],v);
   break;}
  case ZYDIS_MNEMONIC_AND:case ZYDIS_MNEMONIC_OR:case ZYDIS_MNEMONIC_XOR:case ZYDIS_MNEMONIC_TEST:{
   auto lhs=read(c,ops[0]),rhs=read(c,ops[1]);auto w=width(c,ops[0]);
   auto v=cars_logic_n(c,m==ZYDIS_MNEMONIC_OR?(lhs|rhs):m==ZYDIS_MNEMONIC_XOR?(lhs^rhs):(lhs&rhs),w);
   if(m!=ZYDIS_MNEMONIC_TEST)write(c,ops[0],v);
   break;}
  case ZYDIS_MNEMONIC_INC:case ZYDIS_MNEMONIC_DEC:{
   auto old_cf=c.cf;auto v=cars_arit_n(c,read(c,ops[0]),1,width(c,ops[0]),m==ZYDIS_MNEMONIC_DEC);c.cf=old_cf;write(c,ops[0],v);break;}
  case ZYDIS_MNEMONIC_NEG:{auto v=cars_arit_n(c,0,read(c,ops[0]),width(c,ops[0]),true);write(c,ops[0],v);break;}
  case ZYDIS_MNEMONIC_NOT:write(c,ops[0],~read(c,ops[0]));break;
  case ZYDIS_MNEMONIC_PUSH:
   if(ins.operand_width!=32)x86_trap(c,ip,"direct context: stack width");
   push(c,read(c,ops[0]));break;
  case ZYDIS_MNEMONIC_POP:{
   if(ins.operand_width!=32)x86_trap(c,ip,"direct context: stack width");
   auto v=pop(c);write(c,ops[0],v);break;}
  case ZYDIS_MNEMONIC_LEAVE:
   if(ins.operand_width!=32)x86_trap(c,ip,"direct context: stack width");
   c.esp=c.ebp;c.ebp=pop(c);break;
  case ZYDIS_MNEMONIC_CALL:case ZYDIS_MNEMONIC_JMP:{
   if(ins.operand_width!=32)x86_trap(c,ip,"direct context: branch width");
   auto t=target(c,ins,ops[0],ip);if(m==ZYDIS_MNEMONIC_CALL)push(c,next);
   c.eip_atual=t;++instructions;return;}
  case ZYDIS_MNEMONIC_RET:{
   if(ins.operand_width!=32)x86_trap(c,ip,"direct context: return width");
   auto t=pop(c);if(ins.operand_count_visible)c.esp+=static_cast<u32>(ops[0].imm.value.u);
   c.eip_atual=t;++instructions;return;}
  case ZYDIS_MNEMONIC_CLC:c.cf=0;break;
  case ZYDIS_MNEMONIC_STC:c.cf=1;break;
  case ZYDIS_MNEMONIC_CMC:c.cf^=1;break;
  case ZYDIS_MNEMONIC_CLD:c.df=0;break;
  case ZYDIS_MNEMONIC_STD:c.df=1;break;
  default:{
   bool known=false;auto taken=condition(c,m,known);
   if(!known)x86_trap(c,ip,ZydisMnemonicGetString(m));
   c.eip_atual=taken?target(c,ins,ops[0],ip):next;++instructions;return;}
  }
  c.eip_atual=next;++instructions;
 }
 std::size_t unique_addresses()const{return seen.size();}
};
}

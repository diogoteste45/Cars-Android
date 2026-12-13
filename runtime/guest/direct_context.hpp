#include "frame_profile.hpp"
#pragma once
// Initial direct-context integer instruction coverage. This is NOT yet a
// universal x86 interpreter. No JIT, generated code, Unicorn or protection
// bypass. Read-only code is verified against the PE. Writable executable
// regions are interpreted from live memory. No persistent instruction cache.
#include "hle.hpp"
#include "vertex_batch.hpp"
#include "group_math.hpp"
#include "missing_collector.hpp"
#include "visited_addresses.hpp"
#include <Zydis/Zydis.h>
#include "cars/direct_forms.hpp"
#include <algorithm>
#include <array>
#include <vector>
#include <atomic>
#include <bit>
#include <cstring>
#include <ostream>
#include <limits>
#include <thread>
#include <mutex>
#include <condition_variable>
namespace cars::hle {
class DirectContext {
 Runtime& rt;
 std::uint64_t code_limit=0;
 ZydisDecoder decoder{};
 static inline std::atomic<DirectContext*> current{nullptr};
 VisitedAddresses seen;
 using Op=ZydisDecodedOperand;
 using Ins=ZydisDecodedInstruction;
 // Decoded operands only, never register values or effective addresses.
 // Recheck mapped live bytes on every writable-region dispatch.
 enum class Family : std::uint8_t { Integer, String, Mmx, Sse, X87 };
 struct Decoded {
  Ins ins;
  Op ops[ZYDIS_MAX_OPERAND_COUNT];
  bool supported;
  Family family;
 };
 struct Slot {
  Decoded decoded;
  std::array<std::uint8_t,ZYDIS_MAX_INSTRUCTION_LENGTH> bytes;
  u32 ip;
  bool valid;
  bool visited;
 };
 // Session-local L1. The backing vectors have stable storage after prepare().
 // A tag alone is insufficient: a backing slot can be reassigned.
 enum class Fast : std::uint8_t { Generic, Copy, Constant, Load, Store, Address,
     Push, Pop, Add, Sub, Compare, Test, Xor, And, Or, Branch, Call, Jump, Return, PushImm, Inc, Dec, ScalarLoad, ScalarStore, ScalarCopy, ScalarMath, StoreImm, CompareImm, Shift, IndexedLoad, IndexedStore, IndexedAddress };
 struct Recent {
  u32 ip=0;
  Fast op=Fast::Generic;
  std::uint8_t dst=0,src=0,length=0;
  Slot* entry=nullptr;
  u32 immediate=0,offset=0;
  ZydisMnemonic branch=ZYDIS_MNEMONIC_INVALID;
  bool literal=false,memory_source=false;
  std::uint8_t index=0,scale=0;
 };
 std::uint64_t compact_hits=0;
 std::uint64_t recent_hits=0;
 static constexpr unsigned recent_index(u32 ip){return (ip^(ip>>17))&131071u;}
 std::vector<Recent> recent=std::vector<Recent>(131072);
 static bool permanent(const X86Context& c,u32 a,unsigned n){
#if defined(__ANDROID__) && defined(CARS_AOT_ONLY)
  if(c.dispatch){
   const auto end=std::uint64_t(a)+n;
   for(const auto& [lo,hi]:c.dispatch->permanent){
    if(!hi)break;
    if(a>=lo&&end<=hi)return true;
   }
  }
#endif
  return false;
 }
 static bool same_bytes(const Slot& slot,const std::uint8_t* live){
  const auto n=slot.decoded.ins.length;
  const auto* ref=slot.bytes.data();
  // Constant lengths let ARM64 compare unaligned words without overreading.
  switch(n){
  case 1:return *live==*ref;
  case 2:return !std::memcmp(live,ref,2);
  case 3:return !std::memcmp(live,ref,3);
  case 4:return !std::memcmp(live,ref,4);
  case 5:return !std::memcmp(live,ref,5);
  case 6:return !std::memcmp(live,ref,6);
  case 7:return !std::memcmp(live,ref,7);
  case 8:return !std::memcmp(live,ref,8);
  default:return !std::memcmp(live,ref,n);
  }
 }
 // Four choices per set keep unrelated hot paths from repeatedly
 // evicting one another. Keep tags together and validate bytes on every hit.
 static constexpr unsigned sets=16384, ways=8;
 struct Tags {std::array<u32,ways> ip{};unsigned used=0,next=0;};
 std::vector<Tags> tags=std::vector<Tags>(sets);
 // Allocate slabs only as the working set grows. All L1 pointers stay stable.
 std::vector<std::unique_ptr<Slot[]>> cache=std::vector<std::unique_ptr<Slot[]>>(sets*ways/32);
 static_assert(sizeof(Slot)*sets*ways<=192*1024*1024);
 Slot& cached_slot(unsigned index){
  auto& slab=cache[index/32];
  if(!slab)slab=std::make_unique<Slot[]>(32);
  return slab[index%32];
 }
 // A small open-addressed directory keeps frequently reused decodes
 // independent of the associative fallback. Zero denotes an empty bucket.
 std::vector<std::uint16_t> buckets;
 std::vector<Slot> startup;
 unsigned bucket(u32 ip) const {
  unsigned k=(ip*2654435761u)>>16;
  while(buckets[k]&&startup[buckets[k]-1].ip!=ip)k=(k+1)&65535u;
  return k;
 }
 Slot& slot_for(u32 ip){
  if(!buckets.empty()){
   const auto id=buckets[bucket(ip)];
   if(id)return startup[id-1];
  }
  const auto set=(ip*2654435761u)>>18;
  auto& t=tags[set];
  for(unsigned i=0;i<t.used;++i)
   if(t.ip[i]==ip)return cached_slot(i*sets+set);
  const auto i=t.used<ways?t.used++:t.next++%ways;
  t.ip[i]=ip;
  return cached_slot(i*sets+set);
 }
 bool decode(Slot& slot,u32 ip,const std::uint8_t* bytes,std::size_t size){
   if(slot.valid){
    auto& old=recent[recent_index(slot.ip)];
    if(old.entry==&slot)old={};
   }
   return decode_one(decoder,slot,ip,bytes,size);
 }
 static bool decode_one(const ZydisDecoder& decoder,Slot& slot,u32 ip,const std::uint8_t* bytes,std::size_t size){
   auto& result=slot.decoded;
   slot.valid=false;
   result={};
   if(!size||!ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder,bytes,size,&result.ins,result.ops)))
    return false;
   result.supported=cars::direct::supported(result.ins,result.ops);
   if(result.supported){
    const auto& i=result.ins;
    const auto& o=result.ops;
    result.family=cars::direct::string_op(i)?Family::String:
      cars::direct::mmx_supported(i,o)?Family::Mmx:
      cars::direct::sse_supported(i,o)?Family::Sse:
      cars::direct::x87_supported(i,o)?Family::X87:Family::Integer;
   }
   std::memcpy(slot.bytes.data(),bytes,result.ins.length);
   slot.ip=ip;
   slot.valid=true;
   return true;
 }
#if defined(__ANDROID__) && defined(CARS_AOT_ONLY)
 // One producer reads only the original immutable PE span. The interpreter
 // owns all register state, writable memory, coverage and dispatch decisions.
 struct Lookahead {
  static constexpr unsigned limit=32768;
  std::span<const std::uint8_t> image;
  u32 first;
  std::vector<std::atomic<Slot*>> index=std::vector<std::atomic<Slot*>>(65536);
  std::deque<Slot> saved;
  std::mutex mutex;
  std::condition_variable changed;
  std::array<u32,128> queue{};
  unsigned head=0,count=0;
  std::atomic<bool> done{false};
  std::atomic<unsigned> prepared{0};
  std::uint64_t hits=0;
  std::vector<std::uint8_t> requested;
  std::thread worker;
  explicit Lookahead(const Runtime::CodeRegion& r):
    image(r.original),first(r.first),requested((image.size()+127)/128),
    worker([this]{run();}){}
  ~Lookahead(){
   {std::lock_guard lock(mutex);done=true;}
   changed.notify_one();worker.join();
  }
  auto& cell(u32 ip){return index[(ip*2654435761u)>>16];}
  void offer(u32 ip){
   const u32 off=ip-first;
   if(off>=image.size()||requested[off/128]||done.load(std::memory_order_relaxed))return;
   std::unique_lock lock(mutex,std::try_to_lock);
   if(!lock||count==queue.size())return;
   requested[off/128]=1;
   queue[(head+count++)%queue.size()]=ip;
   lock.unlock();changed.notify_one();
  }
  void run() noexcept {
   try{
    ZydisDecoder local{};
    if(!ZYAN_SUCCESS(ZydisDecoderInit(&local,ZYDIS_MACHINE_MODE_LEGACY_32,ZYDIS_STACK_WIDTH_32))){done=true;return;}
    while(!done.load()&&saved.size()<limit){
     std::unique_lock lock(mutex);
     changed.wait(lock,[this]{return done.load()||count;});
     if(done.load())return;
     u32 ip=queue[head];head=(head+1)%queue.size();--count;
     lock.unlock();
     for(unsigned n=0;n<48&&saved.size()<limit;++n){
      auto off=u32(ip-first);
      if(off>=image.size())break;
      auto& dst=cell(ip);
      if(auto* old=dst.load(std::memory_order_relaxed);old&&old->ip==ip)break;
      auto& slot=saved.emplace_back();
      if(!decode_one(local,slot,ip,image.data()+off,std::min<std::size_t>(15,image.size()-off))){
       saved.pop_back();break;
      }
      const auto& ins=slot.decoded.ins;
      dst.store(&slot,std::memory_order_release);
      ip+=ins.length;
      if(ins.meta.category==ZYDIS_CATEGORY_RET||ins.meta.category==ZYDIS_CATEGORY_UNCOND_BR)break;
     }
     prepared.store(unsigned(saved.size()),std::memory_order_relaxed);
    }
   }catch(...){/* Allocation failure leaves already published slots valid. */}
   done=true;
  }
 };
 std::unique_ptr<Lookahead> ahead;
#endif
 struct Register {u32* ptr;unsigned shift,width;};
 static Register reg(X86Context& c,ZydisRegister id) {
  static constexpr u32 X86Context::*p[]={&X86Context::eax,&X86Context::ecx,&X86Context::edx,&X86Context::ebx,&X86Context::esp,&X86Context::ebp,&X86Context::esi,&X86Context::edi};
  if(id>=ZYDIS_REGISTER_EAX&&id<=ZYDIS_REGISTER_EDI)return {&(c.*p[id-ZYDIS_REGISTER_EAX]),0,32};
  if(id>=ZYDIS_REGISTER_AX&&id<=ZYDIS_REGISTER_DI)return {&(c.*p[id-ZYDIS_REGISTER_AX]),0,16};
  if(id>=ZYDIS_REGISTER_AL&&id<=ZYDIS_REGISTER_BL)return {&(c.*p[id-ZYDIS_REGISTER_AL]),0,8};
  if(id>=ZYDIS_REGISTER_AH&&id<=ZYDIS_REGISTER_BH)return {&(c.*p[id-ZYDIS_REGISTER_AH]),8,8};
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
  if(!n||std::uint64_t(address)+n>0x100000000ull||(!permanent(c,address,n)&&(!rt.mapped||!rt.mapped(address,n))))
   x86_trap(c,c.eip_atual,"direct context: unmapped memory");
  if(!writing)return;
  if(address>=code_limit)return;
  const auto end=std::uint64_t(address)+n;
  for(const auto& region:rt.code_regions){
   if(address>=region.end||end<=region.first)continue;
   if(!region.writable||cars_admitted_overlap(address,end))
    x86_trap(c,c.eip_atual,"direct context: write overlaps read-only or AOT code");
  }
 }
 static unsigned width(X86Context& c,const Op& o){
  if(o.size!=8&&o.size!=16&&o.size!=32)x86_trap(c,c.eip_atual,"direct context: operand width");
  return o.size;
 }
 // The interpreter has already validated the complete access in memory().
 // Use unaligned little-endian loads/stores once, without another TLS lookup.
 u32 read_word(X86Context& c,u32 a,unsigned n){
  memory(c,a,n,false);
  u32 v=0;
  switch(n){
   case 1:return rt.base[a];
   case 2:std::memcpy(&v,rt.base+a,2);return v;
   case 4:std::memcpy(&v,rt.base+a,4);return v;
   default:x86_trap(c,c.eip_atual,"direct context: load width");
  }
 }
 void write_word(X86Context& c,u32 a,u32 v,unsigned n){
  memory(c,a,n,true);
  cars_check_code_write(a,n);
  switch(n){
   case 1:rt.base[a]=std::uint8_t(v);return;
   case 2:std::memcpy(rt.base+a,&v,2);return;
   case 4:std::memcpy(rt.base+a,&v,4);return;
   default:x86_trap(c,c.eip_atual,"direct context: store width");
  }
 }
 u32 read(X86Context& c,const Op& o){
  switch(o.type){
  case ZYDIS_OPERAND_TYPE_REGISTER:return get(c,o.reg.value);
  case ZYDIS_OPERAND_TYPE_IMMEDIATE:return static_cast<u32>(o.imm.is_signed?o.imm.value.s:o.imm.value.u);
  case ZYDIS_OPERAND_TYPE_MEMORY:{
   auto n=width(c,o)/8,a=effective(c,o);return read_word(c,a,n);}
  default:x86_trap(c,c.eip_atual,"direct context: operand read");
  }
 }
 void write(X86Context& c,const Op& o,u32 value){
  if(o.type==ZYDIS_OPERAND_TYPE_REGISTER){put(c,o.reg.value,value);return;}
  if(o.type==ZYDIS_OPERAND_TYPE_MEMORY){auto n=width(c,o)/8,a=effective(c,o);write_word(c,a,value,n);return;}
  x86_trap(c,c.eip_atual,"direct context: operand write");
 }
 void push(X86Context& c,u32 v){const auto a=c.esp-4;write_word(c,a,v,4);c.esp=a;}
 u32 pop(X86Context& c){auto v=read_word(c,c.esp,4);c.esp+=4;return v;}
 // Cache operand shapes, never the content of a register or an address
 // computed from it. Only scalar unprefixed 32-bit forms use this path.
 static void specialize(Recent& line,Slot& slot,u32 ip){
  line.ip=ip;line.entry=&slot;
  const auto& d=slot.decoded;
  const auto& i=d.ins;
  line.length=i.length;
  if(d.family==Family::Sse&&i.address_width==32&&
     (i.mnemonic==ZYDIS_MNEMONIC_MOVSS||i.mnemonic==ZYDIS_MNEMONIC_MULSS||
      i.mnemonic==ZYDIS_MNEMONIC_ADDSS||i.mnemonic==ZYDIS_MNEMONIC_SUBSS)&&
     i.operand_count_visible==2&&i.raw.prefix_count==1){
   const auto& a=d.ops[0];const auto& b=d.ops[1];
   const auto xmm=[](const Op& o){return cars::direct::xmm(o)&&o.reg.value<=ZYDIS_REGISTER_XMM7;};
   const auto mem=[](const Op& o){
    return o.type==ZYDIS_OPERAND_TYPE_MEMORY&&o.size==32&&
      (o.mem.segment==ZYDIS_REGISTER_DS||o.mem.segment==ZYDIS_REGISTER_SS)&&
      o.mem.base>=ZYDIS_REGISTER_EAX&&o.mem.base<=ZYDIS_REGISTER_EDI&&o.mem.index==ZYDIS_REGISTER_NONE;
   };
   if(i.mnemonic!=ZYDIS_MNEMONIC_MOVSS){
    if(!xmm(a)||(!mem(b)&&!xmm(b)))return;
    line.op=Fast::ScalarMath;
    line.dst=a.reg.value-ZYDIS_REGISTER_XMM0;
    line.branch=i.mnemonic;
    if(mem(b)){
     line.src=b.mem.base-ZYDIS_REGISTER_EAX;
     line.immediate=u32(b.mem.disp.value);
    }else line.src=b.reg.value-ZYDIS_REGISTER_XMM0;
    line.memory_source=mem(b);
   }else if(xmm(a)&&mem(b)){
    line.op=Fast::ScalarLoad;line.dst=a.reg.value-ZYDIS_REGISTER_XMM0;
    line.src=b.mem.base-ZYDIS_REGISTER_EAX;line.immediate=u32(b.mem.disp.value);
   }else if(mem(a)&&xmm(b)){
    line.op=Fast::ScalarStore;line.src=b.reg.value-ZYDIS_REGISTER_XMM0;
    line.dst=a.mem.base-ZYDIS_REGISTER_EAX;line.immediate=u32(a.mem.disp.value);
   }else if(xmm(a)&&xmm(b)){
    line.op=Fast::ScalarCopy;line.dst=a.reg.value-ZYDIS_REGISTER_XMM0;line.src=b.reg.value-ZYDIS_REGISTER_XMM0;
   }
   return;
  }
  if(d.family!=Family::Integer||i.operand_width!=32||i.address_width!=32||
     i.raw.prefix_count)return;
  if(i.mnemonic==ZYDIS_MNEMONIC_RET){
   line.op=Fast::Return;
   if(i.operand_count_visible)line.immediate=u32(d.ops[0].imm.value.u);
   return;
  }
  if(!i.operand_count_visible)return;
  const auto& a=d.ops[0];
  const auto& b=d.ops[1];
  if(a.type==ZYDIS_OPERAND_TYPE_IMMEDIATE){
   if(a.imm.is_relative){
    ZyanU64 absolute{};
    if(!ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&i,&a,ip,&absolute)))return;
    line.immediate=u32(absolute);
    if(i.mnemonic==ZYDIS_MNEMONIC_CALL)line.op=Fast::Call;
    else if(i.mnemonic==ZYDIS_MNEMONIC_JMP)line.op=Fast::Jump;
    else if(i.meta.category==ZYDIS_CATEGORY_COND_BR){
     X86Context empty{};bool known=false;
     condition(empty,i.mnemonic,known);
     if(known){line.op=Fast::Branch;line.branch=i.mnemonic;}
    }
   }else if(i.mnemonic==ZYDIS_MNEMONIC_PUSH){
    line.immediate=u32(a.imm.value.u);line.op=Fast::PushImm;
   }
   return;
  }
  const auto gpr=[](const Op& o){
   return o.type==ZYDIS_OPERAND_TYPE_REGISTER&&o.size==32&&
          o.reg.value>=ZYDIS_REGISTER_EAX&&o.reg.value<=ZYDIS_REGISTER_EDI;
  };
  const auto simple=[](const Op& o){
   return o.type==ZYDIS_OPERAND_TYPE_MEMORY&&o.size==32&&
          (o.mem.segment==ZYDIS_REGISTER_DS||o.mem.segment==ZYDIS_REGISTER_SS)&&
          o.mem.base>=ZYDIS_REGISTER_EAX&&o.mem.base<=ZYDIS_REGISTER_EDI&&
          o.mem.index==ZYDIS_REGISTER_NONE;
  };
  // Predecode base + scaled index + displacement. Read all operands
  // before updating the destination, which may also be the index.
  if(i.operand_count_visible==2&&(i.mnemonic==ZYDIS_MNEMONIC_MOV||i.mnemonic==ZYDIS_MNEMONIC_LEA)){
   const bool store=a.type==ZYDIS_OPERAND_TYPE_MEMORY;
   const auto& m=store?a:b;
   const auto& reg=store?b:a;
   if(m.type==ZYDIS_OPERAND_TYPE_MEMORY&&m.size==32&&gpr(reg)&&
      (!store||i.mnemonic==ZYDIS_MNEMONIC_MOV)&&
      (m.mem.segment==ZYDIS_REGISTER_DS||m.mem.segment==ZYDIS_REGISTER_SS)&&
      m.mem.base>=ZYDIS_REGISTER_EAX&&m.mem.base<=ZYDIS_REGISTER_EDI&&
      m.mem.index>=ZYDIS_REGISTER_EAX&&m.mem.index<=ZYDIS_REGISTER_EDI){
    line.dst=reg.reg.value-ZYDIS_REGISTER_EAX;
    line.src=m.mem.base-ZYDIS_REGISTER_EAX;
    line.index=m.mem.index-ZYDIS_REGISTER_EAX;
    line.scale=m.mem.scale;
    line.immediate=u32(m.mem.disp.value);
    line.op=store?Fast::IndexedStore:(i.mnemonic==ZYDIS_MNEMONIC_LEA?Fast::IndexedAddress:Fast::IndexedLoad);
    return;
   }
  }
  if(simple(a)&&b.type==ZYDIS_OPERAND_TYPE_IMMEDIATE&&i.operand_count_visible==2&&
     (i.mnemonic==ZYDIS_MNEMONIC_MOV||i.mnemonic==ZYDIS_MNEMONIC_CMP)){
   line.dst=a.mem.base-ZYDIS_REGISTER_EAX;
   line.offset=u32(a.mem.disp.value);line.immediate=u32(b.imm.value.u);
   line.op=i.mnemonic==ZYDIS_MNEMONIC_MOV?Fast::StoreImm:Fast::CompareImm;
   return;
  }
  if(i.mnemonic==ZYDIS_MNEMONIC_MOV&&simple(a)&&gpr(b)){
   line.dst=a.mem.base-ZYDIS_REGISTER_EAX;line.src=b.reg.value-ZYDIS_REGISTER_EAX;
   line.immediate=u32(a.mem.disp.value);line.op=Fast::Store;return;
  }
  if(!gpr(a))return;
  line.dst=a.reg.value-ZYDIS_REGISTER_EAX;
  if(i.mnemonic==ZYDIS_MNEMONIC_PUSH){line.op=Fast::Push;return;}
  if(i.mnemonic==ZYDIS_MNEMONIC_POP){line.op=Fast::Pop;return;}
  if(i.mnemonic==ZYDIS_MNEMONIC_INC){line.op=Fast::Inc;return;}
  if(i.mnemonic==ZYDIS_MNEMONIC_DEC){line.op=Fast::Dec;return;}
  if(i.operand_count_visible!=2)return;
  if(i.mnemonic==ZYDIS_MNEMONIC_MOV&&b.type==ZYDIS_OPERAND_TYPE_IMMEDIATE){
   line.immediate=u32(b.imm.value.u);line.op=Fast::Constant;return;
  }
  if((i.mnemonic==ZYDIS_MNEMONIC_MOV||i.mnemonic==ZYDIS_MNEMONIC_LEA)&&simple(b)){
   line.src=b.mem.base-ZYDIS_REGISTER_EAX;line.immediate=u32(b.mem.disp.value);
   line.op=i.mnemonic==ZYDIS_MNEMONIC_LEA?Fast::Address:Fast::Load;return;
  }
  if(simple(b)){
   line.memory_source=true;line.src=b.mem.base-ZYDIS_REGISTER_EAX;
   line.offset=u32(b.mem.disp.value);
  }else if(gpr(b))line.src=b.reg.value-ZYDIS_REGISTER_EAX;
  else if(b.type==ZYDIS_OPERAND_TYPE_IMMEDIATE){
   line.immediate=u32(b.imm.value.u);line.literal=true;
  }else return;
  switch(i.mnemonic){
   case ZYDIS_MNEMONIC_SHL:case ZYDIS_MNEMONIC_SHR:case ZYDIS_MNEMONIC_SAR:
    if(line.literal){line.op=Fast::Shift;line.branch=i.mnemonic;}
    break;
   case ZYDIS_MNEMONIC_MOV:line.op=Fast::Copy;break;
   case ZYDIS_MNEMONIC_ADD:line.op=Fast::Add;break;
   case ZYDIS_MNEMONIC_SUB:line.op=Fast::Sub;break;
   case ZYDIS_MNEMONIC_CMP:line.op=Fast::Compare;break;
   case ZYDIS_MNEMONIC_TEST:line.op=Fast::Test;break;
   case ZYDIS_MNEMONIC_AND:line.op=Fast::And;break;
   case ZYDIS_MNEMONIC_OR:line.op=Fast::Or;break;
   case ZYDIS_MNEMONIC_XOR:line.op=Fast::Xor;break;
   default:break;
  }
 }
 void compact(X86Context& c,const Recent& line){
  static constexpr u32 X86Context::*regs[]={&X86Context::eax,&X86Context::ecx,&X86Context::edx,&X86Context::ebx,
      &X86Context::esp,&X86Context::ebp,&X86Context::esi,&X86Context::edi};
  auto& dst=c.*regs[line.dst];
  u32 src=line.literal?line.immediate:c.*regs[line.src];
  if(line.memory_source&&line.op!=Fast::ScalarMath)src=read_word(c,src+line.offset,4);
  u32 next=line.ip+line.length;
  switch(line.op){
   case Fast::Inc:case Fast::Dec:{
    const auto carry=c.cf;
    dst=cars_arit_n(c,dst,1,32,line.op==Fast::Dec);c.cf=carry;break;
   }
   case Fast::Branch:{bool known=false;if(condition(c,line.branch,known))next=line.immediate;break;}
   case Fast::Return:next=pop(c);c.esp+=line.immediate;break;
   case Fast::Call:push(c,next);next=line.immediate;break;
   case Fast::Jump:next=line.immediate;break;
   case Fast::PushImm:push(c,line.immediate);break;
   case Fast::And:dst=cars_logic_n(c,dst&src,32);break;
   case Fast::Or:dst=cars_logic_n(c,dst|src,32);break;
   case Fast::ScalarMath:{
    const auto rhs=line.memory_source?read_word(c,src+line.immediate,4):c.xmm[line.src][0];
    if(line.branch==ZYDIS_MNEMONIC_ADDSS)scalar_group<CarsSse::addss>(c,line.dst,rhs);
    else if(line.branch==ZYDIS_MNEMONIC_SUBSS)scalar_group<CarsSse::subss>(c,line.dst,rhs);
    else scalar_group<CarsSse::mulss>(c,line.dst,rhs);
    break;
   }
   case Fast::ScalarLoad:c.xmm[line.dst]={read_word(c,src+line.immediate,4),0,0,0};break;
   case Fast::ScalarStore:write_word(c,dst+line.immediate,c.xmm[line.src][0],4);break;
   case Fast::ScalarCopy:c.xmm[line.dst][0]=c.xmm[line.src][0];break;
   case Fast::Shift:dst=cars_shift(c,dst,src,line.branch==ZYDIS_MNEMONIC_SHL?0u:
       line.branch==ZYDIS_MNEMONIC_SHR?1u:2u,32);break;
   case Fast::Copy:dst=src;break;
   case Fast::Constant:dst=line.immediate;break;
   case Fast::IndexedLoad:case Fast::IndexedStore:case Fast::IndexedAddress:{
    const u32 addr=src+(c.*regs[line.index])*line.scale+line.immediate;
    if(line.op==Fast::IndexedStore)write_word(c,addr,dst,4);
    else dst=line.op==Fast::IndexedLoad?read_word(c,addr,4):addr;
    break;
   }
   case Fast::Load:dst=read_word(c,src+line.immediate,4);break;
   case Fast::StoreImm:write_word(c,dst+line.offset,line.immediate,4);break;
   case Fast::CompareImm:cars_arit_n(c,read_word(c,dst+line.offset,4),line.immediate,32,true);break;
   case Fast::Store:write_word(c,dst+line.immediate,src,4);break;
   case Fast::Address:dst=src+line.immediate;break;
   case Fast::Push:push(c,dst);break;
   case Fast::Pop:dst=pop(c);break;
   case Fast::Add:dst=cars_arit_n(c,dst,src,32,false);break;
   case Fast::Sub:dst=cars_arit_n(c,dst,src,32,true);break;
   case Fast::Compare:cars_arit_n(c,dst,src,32,true);break;
   case Fast::Xor:dst=cars_logic_n(c,dst^src,32);break;
   case Fast::Test:cars_logic_n(c,dst&src,32);break;
   default:x86_trap(c,line.ip,"invalid compact operand");
  }
  c.eip_atual=next;
  ++compact_hits;++instructions;
 }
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
 std::uint64_t instructions=0, decode_hits=0;
 explicit DirectContext(Runtime& r):rt(r){
  // Executable regions are fixed at PE admission, before the session.
  for(const auto& region:rt.code_regions)
   code_limit=std::max<std::uint64_t>(code_limit,region.end);
  if(!ZYAN_SUCCESS(ZydisDecoderInit(&decoder,ZYDIS_MACHINE_MODE_LEGACY_32,ZYDIS_STACK_WIDTH_32)))
   throw std::runtime_error("Cannot initialize x86 decoder");
#if defined(__ANDROID__) && defined(CARS_AOT_ONLY)
  for(const auto& r:rt.code_regions)if(!r.writable&&r.name==".text"&&!r.original.empty()){
   try{ahead=std::make_unique<Lookahead>(r);}catch(const std::exception&){}
   break;
  }
#endif
 }
 // Only file-backed bytes may be decoded ahead of entry. Dynamic code
 // stays interpreted and all slots remain subject to the live-byte check.
 std::size_t prepare(const u32* addresses,std::size_t count){
  if(!count||count>32768||!buckets.empty())return 0;
  startup.reserve(count);
  buckets.resize(65536);
  // Preserve collision order. Only the owner checks guest mappings.
  struct Job { Slot* dst; const std::uint8_t* source; std::size_t size; };
  std::vector<Job> jobs;
  jobs.reserve(count);
  for(std::size_t j=0;j<count;++j){
   const u32 ip=addresses[j];
   const auto k=bucket(ip);
   if(buckets[k])continue;
   for(const auto& region:rt.code_regions){
    if(ip<region.first||ip>=region.end||(!region.writable&&region.name!=".text"))continue;
    auto& slot=startup.emplace_back();
    slot.ip=ip;
    buckets[k]=static_cast<std::uint16_t>(startup.size());
    const auto off=std::size_t(ip-region.first);
    if(off>=region.original.size())break;
    const auto n=std::min<std::size_t>(15,region.original.size()-off);
    if(!rt.mapped||!rt.mapped(ip,n)||std::memcmp(rt.base+ip,region.original.data()+off,n))break;
    jobs.push_back({&slot,region.original.data()+off,n});
    break;
   }
  }
  // Frozen image spans and disjoint, preallocated output slots.
  struct Batch { ZydisDecoder decoder; Job* jobs; } batch{decoder,jobs.data()};
  ParallelRanges pool;
  pool.run(&batch,[](void* ptr,unsigned first,unsigned last) noexcept {
   const auto& b=*static_cast<const Batch*>(ptr);
   auto local=b.decoder;
   for(unsigned i=first;i<last;++i){
    const auto& j=b.jobs[i];
    decode_one(local,*j.dst,j.dst->ip,j.source,j.size);
   }
  },static_cast<unsigned>(jobs.size()),rt.window?rt.window->vertex_budget():1u);
#ifdef __ANDROID__
  std::fprintf(stderr,"[PREP-CPU] jobs=%zu lanes=%u cpu_mask=%x us=%llu\n",
    jobs.size(),pool.max_lanes,pool.cores.load(),(unsigned long long)pool.batch_us);
#endif
  return std::count_if(jobs.begin(),jobs.end(),[](const Job& j){
   return j.dst->valid&&j.dst->decoded.supported;
  });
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
 // Batch local branches as well as straight-line code. Preserve the
 // scheduler checkpoint on each back edge and stop at installed handlers.
 static void dispatch_batch(X86Context& c,std::uint8_t* b){
  cars::perf::Scope interpret89(cars::perf::Interpreter);
  auto* self=current.load();
  if(!self||b!=self->rt.base)x86_trap(c,c.eip_atual,"direct context unavailable");
  u32 ip=c.indirect_target;
  for(unsigned count=1;;++count){
   self->step(c,ip);
   const auto next=c.eip_atual;
   if(count==64||next==c.block_end||cars_lookup(c,next))return;
   if(next<=ip){
    if(!c.checkpoint||c.observe_icall||c.observe_edge||self->rt.missing_collector)return;
    c.checkpoint(c);
    if(c.eip_atual!=next||cars_lookup(c,next))return;
   }
   c.indirect_target=ip=next;
  }
 }
 static void dispatch_aot_gap(X86Context& c,std::uint8_t* b){
  auto* self=current.load();
  if(!self||b!=self->rt.base)x86_trap(c,c.eip_atual,"direct context unavailable");
  self->step(c,c.indirect_target,true);
 }
 void x87_step(X86Context& c,const Ins& i,const Op* o){
  const auto m=i.mnemonic;
  const auto n=i.operand_count_visible;
  const auto st=[](const Op& p){return unsigned(p.reg.value-ZYDIS_REGISTER_ST0);};
  const auto addr=[&](bool writing){const auto a=effective(c,o[0]);memory(c,a,o[0].size/8,writing);return a;};
  const auto load=[&](){return cars::direct::st(o[0])?cars_x87_get(c,st(o[0])):
   cars_x87_load(c,rt.base,addr(false),o[0].size/8);};
  const auto int_load=[&](){const auto bytes=o[0].size/8;return cars_x87_int_value(cars_load_n(rt.base,addr(false),bytes),bytes);};
  switch(m){
  case ZYDIS_MNEMONIC_FLD:cars_x87_push(c,load());return;
  case ZYDIS_MNEMONIC_FST:case ZYDIS_MNEMONIC_FSTP:
   if(cars::direct::st(o[0]))cars_x87_set(c,st(o[0]),cars_x87_get(c,0));
   else cars_x87_store(c,rt.base,addr(true),o[0].size/8);
   if(m==ZYDIS_MNEMONIC_FSTP)cars_x87_pop(c);
   return;
  case ZYDIS_MNEMONIC_FILD:cars_x87_fild(c,rt.base,addr(false),o[0].size/8);return;
  case ZYDIS_MNEMONIC_FISTP:cars_x87_fistp(c,rt.base,addr(true),o[0].size/8);return;
  case ZYDIS_MNEMONIC_FLDCW:c.x87_control=cars_load_n(rt.base,addr(false),2);return;
  case ZYDIS_MNEMONIC_FNSTCW:cars_store_n(rt.base,addr(true),c.x87_control,2);return;
  case ZYDIS_MNEMONIC_FNSTSW:
   if(o[0].type==ZYDIS_OPERAND_TYPE_REGISTER)put(c,ZYDIS_REGISTER_AX,cars_x87_status(c));
   else cars_store_n(rt.base,addr(true),cars_x87_status(c),2);
   return;
  case ZYDIS_MNEMONIC_FCOM:case ZYDIS_MNEMONIC_FCOMP:case ZYDIS_MNEMONIC_FUCOM:case ZYDIS_MNEMONIC_FUCOMP:
   cars_x87_compare(c,load(),m==ZYDIS_MNEMONIC_FUCOM||m==ZYDIS_MNEMONIC_FUCOMP);
   if(m==ZYDIS_MNEMONIC_FCOMP||m==ZYDIS_MNEMONIC_FUCOMP)cars_x87_pop(c);
   return;
  case ZYDIS_MNEMONIC_FICOM:case ZYDIS_MNEMONIC_FICOMP:
   cars_x87_compare(c,int_load());
   if(m==ZYDIS_MNEMONIC_FICOMP)cars_x87_pop(c);
   return;
  case ZYDIS_MNEMONIC_FCOMPP:case ZYDIS_MNEMONIC_FUCOMPP:
   cars_x87_compare(c,cars_x87_get(c,1),m==ZYDIS_MNEMONIC_FUCOMPP);
   cars_x87_pop(c);cars_x87_pop(c);return;
  case ZYDIS_MNEMONIC_FCOMIP:case ZYDIS_MNEMONIC_FUCOMIP:
   cars_x87_compare_flags(c,st(o[n-1]),m==ZYDIS_MNEMONIC_FUCOMIP);return;
  case ZYDIS_MNEMONIC_FFREE:case ZYDIS_MNEMONIC_FFREEP:
   cars_require_x87(c);
   c.x87_used&=std::uint8_t(~(1u<<((c.x87_top+st(o[0]))&7)));
   if(m==ZYDIS_MNEMONIC_FFREEP)cars_x87_pop(c);
   return;
  case ZYDIS_MNEMONIC_FINCSTP:case ZYDIS_MNEMONIC_FDECSTP:
   cars_require_x87(c);
   c.x87_top=(c.x87_top+(m==ZYDIS_MNEMONIC_FINCSTP?1u:7u))&7u;
   c.x87_status&=~0x200u;
   return;
  case ZYDIS_MNEMONIC_FXCH:cars_x87_exchange(c,st(o[n-1]));return;
  case ZYDIS_MNEMONIC_FCHS:case ZYDIS_MNEMONIC_FABS:cars_x87_change_sign(c,m==ZYDIS_MNEMONIC_FABS);return;
  case ZYDIS_MNEMONIC_FSQRT:cars_x87_sqrt(c);return;
  case ZYDIS_MNEMONIC_FPREM:case ZYDIS_MNEMONIC_FPREM1:
   cars_x87_remainder(c,m==ZYDIS_MNEMONIC_FPREM1);return;
  case ZYDIS_MNEMONIC_FXAM:cars_x87_examine(c);return;
  case ZYDIS_MNEMONIC_FNINIT:c.x87_top=c.x87_used=c.x87_status=0;c.x87_control=0x037f;return;
  case ZYDIS_MNEMONIC_FNCLEX:c.x87_status&=~0x80ffu;return;
  case ZYDIS_MNEMONIC_FWAIT:case ZYDIS_MNEMONIC_FNOP:cars_require_x87(c);return;
  case ZYDIS_MNEMONIC_FLD1:case ZYDIS_MNEMONIC_FLDZ:case ZYDIS_MNEMONIC_FLDPI:case ZYDIS_MNEMONIC_FLDLG2:{
   cars_require_x87(c);
   const bool down=((c.x87_control>>10)&1)!=0;
   if(m==ZYDIS_MNEMONIC_FLD1)cars_x87_push(c,cars_x87_from_raw(0x8000000000000000ull,0x3fff));
   else if(m==ZYDIS_MNEMONIC_FLDZ)cars_x87_push(c,cars_x87_from_raw(0,0));
   else if(m==ZYDIS_MNEMONIC_FLDPI)cars_x87_push(c,cars_x87_from_raw(0xc90fdaa22168c235ull-down,0x4000));
   else cars_x87_push(c,cars_x87_from_raw(0x9a209a84fbcff799ull-down,0x3ffd));
   return;}
#define CARS_X87_NATIVE(name, mnemonic) case ZYDIS_MNEMONIC_##mnemonic:cars_x87_native(c,CarsX87Native::name);return;
  CARS_X87_NATIVE(frndint,FRNDINT)
  CARS_X87_NATIVE(fscale,FSCALE)
  CARS_X87_NATIVE(fsin,FSIN)
  CARS_X87_NATIVE(fcos,FCOS)
  CARS_X87_NATIVE(fptan,FPTAN)
  CARS_X87_NATIVE(fpatan,FPATAN)
  CARS_X87_NATIVE(f2xm1,F2XM1)
  CARS_X87_NATIVE(fyl2x,FYL2X)
#undef CARS_X87_NATIVE
  default:break;
  }
  // Select arithmetic without formatting or parsing mnemonics in the hot path.
  bool integer=false,pop=false;
  CarsX87Op kind;
  switch(m){
#define CARS_ARITHMETIC(op,kindName) \
  case ZYDIS_MNEMONIC_F##op:kind=CarsX87Op::kindName;break; \
  case ZYDIS_MNEMONIC_F##op##P:kind=CarsX87Op::kindName;pop=true;break; \
  case ZYDIS_MNEMONIC_FI##op:kind=CarsX87Op::kindName;integer=true;break;
  CARS_ARITHMETIC(ADD,add)
  CARS_ARITHMETIC(MUL,mul)
  CARS_ARITHMETIC(SUB,sub)
  CARS_ARITHMETIC(SUBR,subr)
  CARS_ARITHMETIC(DIV,div)
  CARS_ARITHMETIC(DIVR,divr)
#undef CARS_ARITHMETIC
  default:x86_trap(c,c.eip_atual,"direct context: unsupported x87 arithmetic");
  }
  const unsigned dst=n==2||pop?st(o[0]):0;
  const auto src=integer?int_load():n==2?cars_x87_get(c,st(o[1])):pop?cars_x87_get(c,0):load();
  cars_x87_binary(c,dst,src,kind);
  if(pop)cars_x87_pop(c);
 }
 void sse_step(X86Context& c,const Ins& i,const Op* o){
  const auto m=i.mnemonic;
  const auto slot=[](const Op& p){return p.reg.value-ZYDIS_REGISTER_XMM0;};
  const auto load=[&](unsigned n,bool aligned=false)->CarsVec{
   if(cars::direct::xmm(o[1]))return c.xmm[slot(o[1])];
   if(cars::direct::r32(o[1]))return {get(c,o[1].reg.value),0,0,0};
   const auto a=effective(c,o[1]);memory(c,a,n,false);
   return cars_vec_load(c,rt.base,a,n,aligned);
  };
  if(m==ZYDIS_MNEMONIC_LDMXCSR||m==ZYDIS_MNEMONIC_STMXCSR){
   const auto a=effective(c,o[0]);
   const auto store=m==ZYDIS_MNEMONIC_STMXCSR;
   memory(c,a,4,store);
   if(store)cars_store32(rt.base,a,c.mxcsr);
   else {
    const auto value=cars_load32(rt.base,a);
    if(value&0xffff0000u)throw CarsGuestFault(c.eip_atual,0xc0000096u);
    c.mxcsr=value;
   }
   return;
  }
  if(const auto mv=cars::direct::sse_move(m);mv.bytes){
   if(cars::direct::xmm(o[0])){
    cars_vec_move(c.xmm[slot(o[0])],load(mv.bytes,mv.aligned),mv.bytes,mv.lane,
     mv.half||(mv.scalar&&cars::direct::xmm(o[1])));
   }else if(cars::direct::r32(o[0])){
    put(c,o[0].reg.value,c.xmm[slot(o[1])][0]);
   }else{
    const auto a=effective(c,o[0]);memory(c,a,mv.bytes,true);
    cars_vec_store(c,rt.base,a,c.xmm[slot(o[1])],mv.bytes,mv.lane,mv.aligned);
   }
   return;
  }
  switch(m){
  case ZYDIS_MNEMONIC_CVTTSS2SI:case ZYDIS_MNEMONIC_CVTSS2SI:
  case ZYDIS_MNEMONIC_CVTTSD2SI:case ZYDIS_MNEMONIC_CVTSD2SI:{
   const bool dbl=m==ZYDIS_MNEMONIC_CVTTSD2SI||m==ZYDIS_MNEMONIC_CVTSD2SI;
   const bool trunc=m==ZYDIS_MNEMONIC_CVTTSD2SI||m==ZYDIS_MNEMONIC_CVTTSS2SI;
   put(c,o[0].reg.value,cars_sse_to_int(c,load(dbl?8:4),dbl,trunc));return;}
  case ZYDIS_MNEMONIC_PMOVMSKB:put(c,o[0].reg.value,cars_sse_movemask(c.xmm[slot(o[1])]));return;
  default:break;
  }
  const unsigned d=slot(o[0]);
  switch(m){
  case ZYDIS_MNEMONIC_MOVHLPS:case ZYDIS_MNEMONIC_MOVLHPS:
   cars_sse_half_move(c.xmm[d],c.xmm[slot(o[1])],m==ZYDIS_MNEMONIC_MOVHLPS);return;
  case ZYDIS_MNEMONIC_COMISS:case ZYDIS_MNEMONIC_UCOMISS:
   cars_sse_compare(c,c.xmm[d],load(4),m==ZYDIS_MNEMONIC_COMISS);return;
  case ZYDIS_MNEMONIC_COMISD:case ZYDIS_MNEMONIC_UCOMISD:
   cars_sse_compare64(c,c.xmm[d],load(8),m==ZYDIS_MNEMONIC_COMISD);return;
  case ZYDIS_MNEMONIC_SHUFPS:cars_sse_shuffle(c.xmm[d],load(16),o[2].imm.value.u&255u);return;
  case ZYDIS_MNEMONIC_PSHUFD:cars_sse_shuffle_dwords(c.xmm[d],load(16),o[2].imm.value.u&255u);return;
  case ZYDIS_MNEMONIC_CMPSS:case ZYDIS_MNEMONIC_CMPPS:case ZYDIS_MNEMONIC_CMPPD:
   cars_sse_cmpmask(c,d,load(m==ZYDIS_MNEMONIC_CMPSS?4:16),
    m==ZYDIS_MNEMONIC_CMPPD?2:m==ZYDIS_MNEMONIC_CMPSS?1:0,o[2].imm.value.u&7u);return;
#define CARS_SSE_EXECUTE(name, mnemonic, bytes) \
  case ZYDIS_MNEMONIC_##mnemonic:cars_sse_binary(c,d,load(bytes),CarsSse::name);return;
  CARS_SSE_BINARY_FORMS(CARS_SSE_EXECUTE)
#undef CARS_SSE_EXECUTE
  default:throw CarsGuestFault(c.eip_atual,0xc000001du);
  }
 }
 void string_step(X86Context& c,const Ins& ins,u32 ip,u32 next){
  const auto m=ins.mnemonic;
  const bool repeated=ins.attributes&(ZYDIS_ATTRIB_HAS_REP|ZYDIS_ATTRIB_HAS_REPE|ZYDIS_ATTRIB_HAS_REPNE);
  c.eip_atual=next;
  if(repeated&&!c.ecx)return;
  const unsigned n=ins.operand_width/8;
  const bool move=m==ZYDIS_MNEMONIC_MOVSB||m==ZYDIS_MNEMONIC_MOVSW||m==ZYDIS_MNEMONIC_MOVSD;
  const bool load=m==ZYDIS_MNEMONIC_LODSB||m==ZYDIS_MNEMONIC_LODSW||m==ZYDIS_MNEMONIC_LODSD;
  const bool compare=m==ZYDIS_MNEMONIC_CMPSB||m==ZYDIS_MNEMONIC_CMPSW||m==ZYDIS_MNEMONIC_CMPSD;
  const bool scan=m==ZYDIS_MNEMONIC_SCASB||m==ZYDIS_MNEMONIC_SCASW||m==ZYDIS_MNEMONIC_SCASD;
  const bool store=m==ZYDIS_MNEMONIC_STOSB||m==ZYDIS_MNEMONIC_STOSW||m==ZYDIS_MNEMONIC_STOSD;
  c.eip_atual=ip;
  if((n!=1&&n!=2&&n!=4)||!(move||load||compare||scan||store))
   x86_trap(c,ip,"direct context: unsupported string operation");
  const auto source=c.esi+((ins.attributes&ZYDIS_ATTRIB_HAS_SEGMENT_FS)?cars_fs_base(c):0u);
  const auto dest=c.edi;
  const auto delta=c.df?0u-n:n;
  u32 value=c.eax&mask(n*8);
#ifdef __ANDROID__
  // Advance over a proven continuing prefix. Execute the last comparison
  // explicitly so every flag and the stopping condition come from guest arithmetic.
  if(repeated&&!c.df&&n==1&&c.ecx>=16&&!rt.trace&&!rt.verify&&(scan||compare)){
   const bool until_equal=ins.attributes&ZYDIS_ATTRIB_HAS_REPNE;
   auto span=std::min(c.ecx,4096u-(dest&4095u));
   if(compare)span=std::min(span,4096u-(source&4095u));
   if(span>=16&&permanent(c,dest,span)&&(!compare||permanent(c,source,span))){
    const auto* d=rt.base+dest;
    u32 skip=0;
    if(scan&&until_equal){
     const auto* hit=static_cast<const std::uint8_t*>(std::memchr(d,value,span));
     skip=hit?u32(hit-d):span-1;
    }else if(compare&&!until_equal&&!std::memcmp(rt.base+source,d,span)){
     skip=span-1;
    }
    if(skip){
     if(compare){value=rt.base[source+skip];c.esi+=skip+1;}
     cars_arit_n(c,value,d[skip],8,true);
     c.edi+=skip+1;c.ecx-=skip+1;
     c.eip_atual=c.ecx&&(bool(c.zf)!=until_equal)?ip:next;
     return;
    }
   }
  }
  // Plain forward REP copies and fills only. For overlaps, fault boundaries,
  // code writes and reverse traversal preserve the scalar instruction order.
  if(repeated&&!c.df&&c.ecx>=8&&(move||store)&&!rt.trace&&!rt.verify&&rt.mapped){
   const auto count=std::min<u32>(c.ecx,4096u/n);
   const auto bytes=count*n;
   const auto end=std::uint64_t(dest)+bytes;
   const auto src_end=std::uint64_t(source)+bytes;
   if(end<=0x100000000ull&&rt.mapped(dest,bytes)&&
      (!move||(src_end<=0x100000000ull&&(src_end<=dest||end<=source)&&rt.mapped(source,bytes)))&&
      std::none_of(rt.code_regions.begin(),rt.code_regions.end(),
       [=](const auto& region){return dest<region.end&&end>region.first;})){
    memory(c,dest,bytes,true);
    if(move){
     std::memcpy(rt.base+dest,rt.base+source,bytes);
     c.esi+=bytes;
    }else if(n==1||!value){
     std::memset(rt.base+dest,value,bytes);
    }else{
     for(u32 off=0;off<bytes;off+=n)std::memcpy(rt.base+dest+off,&value,n);
    }
    c.edi+=bytes;c.ecx-=count;
    c.eip_atual=c.ecx?ip:next;
    return;
   }
  }
#endif
  if(move||load||compare){memory(c,source,n,false);value=cars_load_n(rt.base,source,n);}
  if(move||store){memory(c,dest,n,true);cars_store_n(rt.base,dest,value,n);}
  if(compare||scan){memory(c,dest,n,false);cars_arit_n(c,value,cars_load_n(rt.base,dest,n),n*8,true);}
  if(load)c.eax=(c.eax&~mask(n*8))|value;
  if(move||load||compare)c.esi+=delta;
  if(move||store||compare||scan)c.edi+=delta;
  c.eip_atual=next;
  if(repeated&&--c.ecx&&(!(compare||scan)||
     (bool(c.zf)!=bool(ins.attributes&ZYDIS_ATTRIB_HAS_REPNE))))c.eip_atual=ip;
 }
private:
 Slot* validate(X86Context& c,u32 ip,u32 from,bool aot_gap){
  const auto region=std::find_if(rt.code_regions.begin(),rt.code_regions.end(),
    [ip](const auto& r){return ip>=r.first&&ip<r.end;});
  static const std::string outside="outside-PE";
  const auto& name=region==rt.code_regions.end()?outside:region->name;
  auto& slot=slot_for(ip);
  const bool known=slot.valid && slot.ip==ip;
  if((!known||!slot.visited)&&seen.mark(ip)&&log){*log<<from<<'\t'<<ip<<'\t'<<name<<'\n';if((seen.size()&1023)==0)log->flush();}
  if(region==rt.code_regions.end()||(!region->writable&&region->name!=".text"))
   x86_trap(c,ip,"direct context: target outside admitted executable regions");
  const auto offset=std::size_t(ip-region->first);
  if(!region->writable&&offset>=region->original.size())
   x86_trap(c,ip,"direct context: no file-backed instruction");
  auto size=std::min<std::size_t>(15,region->end-ip);
  const auto* bytes=rt.base+ip;
  if(region->writable){
   while(size&&(!rt.mapped||!rt.mapped(ip,size)))--size;
  }else{
   size=std::min(size,region->original.size()-offset);
   bytes=region->original.data()+offset;
  }
  auto& result=slot.decoded;
  if(known && result.ins.length<=size &&
     std::memcmp(bytes,slot.bytes.data(),result.ins.length)==0){
   ++decode_hits;
  }else{
#if defined(__ANDROID__) && defined(CARS_AOT_ONLY)
   ++decode_misses;
   bool supplied=false;
   if(ahead&&!region->writable){
    auto* ready=ahead->cell(ip).load(std::memory_order_acquire);
    if(ready&&ready->ip==ip&&ready->decoded.ins.length<=size&&same_bytes(*ready,bytes)){
     if(slot.valid){
      auto& old=recent[recent_index(slot.ip)];
      if(old.entry==&slot)old={};
     }
     slot=*ready;++ahead->hits;supplied=true;
    }
   }
   if(!supplied&&!decode(slot,ip,bytes,size))
#else
   if(!decode(slot,ip,bytes,size))
#endif
    x86_trap(c,ip,"direct context: invalid/truncated instruction");
#if defined(__ANDROID__) && defined(CARS_AOT_ONLY)
   if(ahead&&!region->writable)ahead->offer(ip+slot.decoded.ins.length);
#endif
  }
  slot.visited=true;
  const auto& ins=result.ins;
  const auto& ops=result.ops;
  const bool supported=result.supported;
  if(!region->writable&&(!rt.mapped||!rt.mapped(ip,ins.length)||
     std::memcmp(rt.base+ip,bytes,ins.length)!=0))
   x86_trap(c,ip,"direct context: PE bytes changed");
  if(aot_gap||!supported){
   if(rt.missing_collector){
    const bool can_skip=!supported && ins.meta.branch_type==ZYDIS_BRANCH_TYPE_NONE &&
      (ins.meta.category==ZYDIS_CATEGORY_X87_ALU || ins.meta.category==ZYDIS_CATEGORY_SSE ||
       ins.meta.category==ZYDIS_CATEGORY_MMX || ins.meta.category==ZYDIS_CATEGORY_DATAXFER ||
       ins.meta.category==ZYDIS_CATEGORY_BINARY || ins.meta.category==ZYDIS_CATEGORY_LOGICAL);
    std::string hex_bytes;
    constexpr char digits[]="0123456789abcdef";
    for(unsigned j=0;j<ins.length;++j){
     hex_bytes+=digits[bytes[j]>>4];
     hex_bytes+=digits[bytes[j]&15];
    }
    rt.missing_collector->record("opcode="+cars::direct::form(ins,ops),
      std::string(aot_gap?"source=aot":"source=direct")+" bytes="+hex_bytes+" size="+std::to_string(ins.length)+" section="+name+
      " eip="+std::to_string(ip)+" from="+std::to_string(from)+(supported?" action=interpret":can_skip?" action=skip":" action=stop"));
    if(can_skip){c.eip_atual=ip+ins.length;++instructions;return nullptr;}
   }
  }
  if(!supported){
   if(log){*log<<from<<'\t'<<ip<<'\t'<<name<<":unsupported:"<<cars::direct::form(ins,ops)<<'\n';log->flush();}
   throw CarsGuestFault(ip,0xc000001du);
  }
  return &slot;
 }
 std::uint64_t transforms=0,copied=0,decode_misses=0,next_progress=0,next_report=8388608;
#if defined(__ANDROID__) && defined(CARS_SOFTFLOAT) && __has_include("cars_groups.inc")
 // Optional private grouping metadata. Never admit writable or patched
 // instructions, interior handlers or ranges that cross an execution boundary.
 template<std::size_t N>
 bool matches_group(X86Context& c,u32 ip,const std::uint8_t (&expected)[N]){
  if(!permanent(c,ip,N)&&(!rt.mapped||!rt.mapped(ip,N)))return false;
  if(std::memcmp(rt.base+ip,expected,N))return false;
  if(c.block_end>=ip&&c.block_end-ip<N)return false;
  for(const auto& r:rt.code_regions){
   if(r.writable||r.name!=".text"||ip<r.first||std::uint64_t(ip)+N>r.end)continue;
   const auto offset=ip-r.first;
   if(offset+N>r.original.size()||std::memcmp(r.original.data()+offset,expected,N))return false;
   // Sparse pages without handlers can be skipped as a unit. Recheck
   // populated pages on every use, including groups spanning pages.
   if(c.dispatch)for(unsigned i=0;i<N;){
    const auto a=ip+i;
    const auto n=std::min<unsigned>(N-i,4096-(a&4095));
    const auto& page=c.dispatch->pages[a>>12];
    if(page){
     // Compare the same live handler interval in bulk. A newly installed
     // entry must invalidate a group even if its instruction bytes match.
     static constexpr std::array<X86Handler,std::min<std::size_t>(N,4096)> empty{};
     if(std::memcmp(page.get()+(a&4095),empty.data(),n*sizeof(X86Handler)))return false;
    }
    i+=n;
   }
   return true;
  }
  return false;
 }
#include "cars_groups.inc"
#if __has_include("cars_fused.inc")
 // Private groups are restricted to unchanged read-only spans by
 // matches_group(). Never cross an installed handler or a backward edge.
 std::uint64_t fused_steps=0,fused_calls=0;
#if __has_include("cars_vertex.inc")
 struct WorkSample {
  std::uint64_t ops=0,misses=0,fast=0,groups=0,vertices=0,hits=0;
  u32 frame=0;
 } sample;
 void report_work(){
  if(rt.presents==sample.frame)return;
  const auto elapsed=rt.presents-sample.frame;
  const auto delta=instructions-sample.ops;
  if(delta>=1000000&&elapsed<=4){
   std::fprintf(stderr,"[FRAME-WORK] end=%u frames=%u ops=%llu decodes=%llu compact=%llu grouped=%llu vertices=%llu reused=%llu\n",
     rt.presents,elapsed,(unsigned long long)delta,(unsigned long long)(decode_misses-sample.misses),
     (unsigned long long)(compact_hits-sample.fast),(unsigned long long)(fused_steps-sample.groups),
     (unsigned long long)(applied-sample.vertices),(unsigned long long)(vertex_stream.reused_vertices-sample.hits));
  }
  sample={instructions,decode_misses,compact_hits,fused_steps,applied,vertex_stream.reused_vertices,rt.presents};
 }
#endif
#include "cars_fused.inc"
#if __has_include("cars_extra.inc")
#include "cars_extra.inc"
#endif
#endif
#if __has_include("cars_vertex.inc")
 VertexStream vertex_stream;
 std::uint64_t applied=0,declined=0;
#include "cars_vertex.inc"
#endif
#endif
public:
 void step(X86Context& c,u32 ip,bool aot_gap=false){
  const auto from=c.eip_atual;
  c.eip_atual=ip;
  if(instructions>=next_progress && rt.window){
   next_progress=instructions+1048576;
   rt.window->load_progress(instructions,decode_hits);
#if defined(__ANDROID__) && defined(CARS_SOFTFLOAT) && __has_include("cars_groups.inc") && __has_include("cars_fused.inc") && __has_include("cars_vertex.inc")
   report_work();
#endif
#ifdef __ANDROID__
   if(instructions>=next_report){
    next_report=instructions+8388608;
#if defined(CARS_SOFTFLOAT) && __has_include("cars_groups.inc") && __has_include("cars_vertex.inc")
    report_vertices();
#if __has_include("cars_fused.inc")
    std::fprintf(stderr,"[FUSION] frame=%u blocks=%llu operations=%llu reused_vertices=%llu\n",
      rt.presents,(unsigned long long)fused_calls,(unsigned long long)fused_steps,(unsigned long long)vertex_stream.reused_vertices);
#endif
#endif
    std::fprintf(stderr,"[CPU] interpreted=%llu l1_hits=%llu decode_hits=%llu compact=%llu\n",
       (unsigned long long)instructions,(unsigned long long)recent_hits,(unsigned long long)decode_hits,(unsigned long long)compact_hits);
   }
#if defined(CARS_AOT_ONLY)
   std::fprintf(stderr,"[WORK] frame=%u interpreted=%llu unique=%zu decodes=%llu prepared=%u reused=%llu transforms=%llu copy_bytes=%llu\n",
    rt.presents,(unsigned long long)instructions,seen.size(),
    (unsigned long long)(decode_misses),
    ahead?ahead->prepared.load():0,(unsigned long long)(ahead?ahead->hits:0),
    (unsigned long long)transforms,(unsigned long long)copied);
#endif
#endif
  }
#if defined(__ANDROID__) && defined(CARS_SOFTFLOAT) && __has_include("cars_groups.inc")
#if __has_include("cars_vertex.inc")
  if(!aot_gap&&is_vertex_start(ip)&&!rt.trace&&!rt.verify&&!rt.missing_collector&&!log){
   cars::perf::Scope vertex89(cars::perf::Vertex);
   if(vertex_step(c,ip))return;
   ++declined;
  }
#endif
  // Consume bulk prefixes before dispatching the scalar tail.
  if(!aot_gap&&grouped(c,ip))return;
#if __has_include("cars_fused.inc")
#if __has_include("cars_extra.inc")
  // Private verified blocks must pass matches_group before changing guest state.
  if(!aot_gap&&!rt.trace&&!rt.verify&&!rt.missing_collector&&!log&&run_extra(c,ip))return;
#endif
  if(!aot_gap&&fusion_candidate(ip)&&!rt.trace&&!rt.verify&&!rt.missing_collector&&!log&&run_fused(c,ip))return;
#endif
#endif
  auto& line=recent[recent_index(ip)];
  Slot* cached=line.entry;
  // Only a successful slow admission of permanent bytes populates L1.
  // Writable code is compared against live memory on every execution too.
  if(line.ip==ip&&cached&&cached->valid&&cached->ip==ip&&!aot_gap&&
     same_bytes(*cached,rt.base+ip)){
   ++recent_hits;++decode_hits;
   if(line.op!=Fast::Generic){compact(c,line);return;}
  }else{
   line={};
   cached=validate(c,ip,from,aot_gap);
   if(!cached)return;
   if(!aot_gap&&permanent(c,ip,cached->decoded.ins.length))specialize(line,*cached,ip);
  }
  execute_decoded(c,ip,cached->decoded);
 }
 // Keep the large generic decoder's stack frame off the compact path.
 // The entry check (including live bytes) is shared by both paths.
#if defined(__GNUC__) || defined(__clang__)
 __attribute__((noinline))
#endif
 void execute_decoded(X86Context& c,u32 ip,const Decoded& result){
  const auto& ins=result.ins;
  const auto& ops=result.ops;
  const auto next=ip+ins.length;
  if(result.family==Family::String){string_step(c,ins,ip,next);++instructions;return;}
  if(result.family==Family::Mmx&&mmx(c,ins,ops)){c.eip_atual=next;++instructions;return;}
  if(result.family==Family::Sse){sse_step(c,ins,ops);c.eip_atual=next;++instructions;return;}
  if(result.family==Family::X87){x87_step(c,ins,ops);c.eip_atual=next;++instructions;return;}
  auto m=ins.mnemonic;
  if(const auto flag=cars::direct::flag_condition(m);flag!=ZYDIS_MNEMONIC_INVALID){
   bool known=false;
   const bool taken=condition(c,flag,known);
   if(ins.operand_count_visible==1)write(c,ops[0],taken);
   else {
    const auto value=read(c,ops[1]); // CMOV always reads its source.
    if(taken)write(c,ops[0],value);
   }
   c.eip_atual=next;++instructions;return;
  }
  if((ins.attributes&ZYDIS_ATTRIB_HAS_LOCK)||(m==ZYDIS_MNEMONIC_XCHG&&ops[0].type==ZYDIS_OPERAND_TYPE_MEMORY)){
   const auto w=width(c,ops[0]),a=effective(c,ops[0]);
   memory(c,a,w/8,true);
   const auto rhs=ins.operand_count_visible==2?read(c,ops[1]):0u;
   const auto acc=c.eax&mask(w);
   const auto carry=c.cf;
   const auto update=[&](u32 old)->u32{
    switch(m){
    case ZYDIS_MNEMONIC_XCHG:return rhs;
    case ZYDIS_MNEMONIC_CMPXCHG:return old==acc?rhs:old;
    case ZYDIS_MNEMONIC_XADD:case ZYDIS_MNEMONIC_ADD:return old+rhs;
    case ZYDIS_MNEMONIC_ADC:return old+rhs+carry;
    case ZYDIS_MNEMONIC_SUB:return old-rhs;
    case ZYDIS_MNEMONIC_SBB:return old-rhs-carry;
    case ZYDIS_MNEMONIC_INC:return old+1;
    case ZYDIS_MNEMONIC_DEC:return old-1;
    case ZYDIS_MNEMONIC_NEG:return 0u-old;
    case ZYDIS_MNEMONIC_NOT:return ~old;
    case ZYDIS_MNEMONIC_AND:return old&rhs;
    case ZYDIS_MNEMONIC_OR:return old|rhs;
    case ZYDIS_MNEMONIC_XOR:return old^rhs;
    default:x86_trap(c,ip,"direct context: unsupported atomic operation");
    }
   };
   const auto old=cars_atomic_update(c,rt.base,a,w/8,update);
   switch(m){
   case ZYDIS_MNEMONIC_XADD:case ZYDIS_MNEMONIC_ADD:case ZYDIS_MNEMONIC_ADC:
    cars_arit_n(c,old,rhs,w,false,m==ZYDIS_MNEMONIC_ADC);
    if(m==ZYDIS_MNEMONIC_XADD)write(c,ops[1],old);
    break;
   case ZYDIS_MNEMONIC_SUB:case ZYDIS_MNEMONIC_SBB:cars_arit_n(c,old,rhs,w,true,m==ZYDIS_MNEMONIC_SBB);break;
   case ZYDIS_MNEMONIC_INC:case ZYDIS_MNEMONIC_DEC:cars_arit_n(c,old,1,w,m==ZYDIS_MNEMONIC_DEC);c.cf=carry;break;
   case ZYDIS_MNEMONIC_NEG:cars_arit_n(c,0,old,w,true);break;
   case ZYDIS_MNEMONIC_AND:case ZYDIS_MNEMONIC_OR:case ZYDIS_MNEMONIC_XOR:cars_logic_n(c,update(old),w);break;
   case ZYDIS_MNEMONIC_CMPXCHG:
    cars_arit_n(c,acc,old,w,true);
    if(!c.zf)c.eax=(c.eax&~mask(w))|old;
    break;
   case ZYDIS_MNEMONIC_XCHG:write(c,ops[1],old);break;
   default:break;
   }
   c.eip_atual=next;++instructions;return;
  }
  switch(m){
  case ZYDIS_MNEMONIC_CWDE:c.eax=std::uint32_t(cars_signed(c.eax,16u));break;
  case ZYDIS_MNEMONIC_CBW:c.eax=(c.eax&0xffff0000u)|(std::uint32_t(cars_signed(c.eax,8u))&65535u);break;
  case ZYDIS_MNEMONIC_CWD:c.edx=(c.edx&0xffff0000u)|((c.eax&0x8000u)?65535u:0u);break;
  case ZYDIS_MNEMONIC_CDQ:c.edx=(c.eax&0x80000000u)?0xffffffffu:0u;break;
  case ZYDIS_MNEMONIC_BSF:case ZYDIS_MNEMONIC_BSR:{
   const auto v=read(c,ops[1]);c.zf=!v;
   if(v)write(c,ops[0],m==ZYDIS_MNEMONIC_BSF?std::countr_zero(v):31-std::countl_zero(v));
   break;}
  case ZYDIS_MNEMONIC_BSWAP:{
   const auto v=read(c,ops[0]);
   write(c,ops[0],(v>>24)|((v>>8)&0xff00u)|((v<<8)&0xff0000u)|(v<<24));break;}
  case ZYDIS_MNEMONIC_BT:case ZYDIS_MNEMONIC_BTS:case ZYDIS_MNEMONIC_BTR:case ZYDIS_MNEMONIC_BTC:{
   const auto w=width(c,ops[0]),bit=read(c,ops[1]);
   const auto kind=m==ZYDIS_MNEMONIC_BT?0u:m==ZYDIS_MNEMONIC_BTS?1u:m==ZYDIS_MNEMONIC_BTR?2u:3u;
   if(ops[0].type==ZYDIS_OPERAND_TYPE_MEMORY){
    auto a=effective(c,ops[0]);
    if(ops[1].type!=ZYDIS_OPERAND_TYPE_IMMEDIATE){
     const auto index=cars_signed(bit,w);
     a+=static_cast<u32>((index>=0?index/w:(index-(w-1))/w)*(w/8));
    }
    memory(c,a,w/8,kind!=0);
    const auto result=cars_bit_op(c,cars_load_n(rt.base,a,w/8),bit,w,kind);
    if(kind)cars_store_n(rt.base,a,result,w/8);
   }else{
    const auto result=cars_bit_op(c,read(c,ops[0]),bit,w,kind);
    if(kind)write(c,ops[0],result);
   }
   break;}
  case ZYDIS_MNEMONIC_PUSHA:case ZYDIS_MNEMONIC_PUSHAD:case ZYDIS_MNEMONIC_POPA:case ZYDIS_MNEMONIC_POPAD:{
   const unsigned n=m==ZYDIS_MNEMONIC_PUSHAD||m==ZYDIS_MNEMONIC_POPAD?4:2;
   const bool popping=m==ZYDIS_MNEMONIC_POPA||m==ZYDIS_MNEMONIC_POPAD;
   memory(c,popping?c.esp:c.esp-8*n,8*n,!popping);
   cars_all_registers(c,rt.base,n,popping);break;}
  case ZYDIS_MNEMONIC_XLAT:{
   if(ins.attributes&ZYDIS_ATTRIB_HAS_SEGMENT_GS)throw CarsGuestFault(ip,0xc000001du);
   const auto a=c.ebx+(c.eax&255u)+((ins.attributes&ZYDIS_ATTRIB_HAS_SEGMENT_FS)?cars_fs_base(c):0u);
   memory(c,a,1,false);put(c,ZYDIS_REGISTER_AL,rt.base[a]);break;}
  case ZYDIS_MNEMONIC_SALC:put(c,ZYDIS_REGISTER_AL,c.cf?255u:0u);break;
  case ZYDIS_MNEMONIC_LOOP:case ZYDIS_MNEMONIC_LOOPE:case ZYDIS_MNEMONIC_LOOPNE:
   if(--c.ecx&&(m==ZYDIS_MNEMONIC_LOOP||(bool(c.zf)==(m==ZYDIS_MNEMONIC_LOOPE)))){
    c.eip_atual=target(c,ins,ops[0],ip);++instructions;return;
   }
   break;
  case ZYDIS_MNEMONIC_CPUID:cars_cpuid(c);break;
  case ZYDIS_MNEMONIC_RDTSC:cars_rdtsc(c);break;
  case ZYDIS_MNEMONIC_LAHF:put(c,ZYDIS_REGISTER_AH,cars_flags(c)&0xd7u);break;
  case ZYDIS_MNEMONIC_SAHF:cars_set_status_flags(c,c.eax>>8);break;
  case ZYDIS_MNEMONIC_PUSHF:case ZYDIS_MNEMONIC_PUSHFD:{
   const unsigned n=m==ZYDIS_MNEMONIC_PUSHFD?4:2;
   const auto a=c.esp-n;memory(c,a,n,true);
   cars_store_n(rt.base,a,cars_flags(c),n);c.esp=a;break;}
  case ZYDIS_MNEMONIC_POPF:case ZYDIS_MNEMONIC_POPFD:{
   const unsigned n=m==ZYDIS_MNEMONIC_POPFD?4:2;
   memory(c,c.esp,n,false);
   const auto f=cars_load_n(rt.base,c.esp,n);c.esp+=n;
   cars_set_status_flags(c,f);c.df=(f>>10)&1u;c.of=(f>>11)&1u;
   if(n==4)c.eflags_extra=0x202u|(f&0x240000u);
   break;}
  case ZYDIS_MNEMONIC_SHL:case ZYDIS_MNEMONIC_SHR:case ZYDIS_MNEMONIC_SAR:{
   const auto kind=m==ZYDIS_MNEMONIC_SHL?0u:m==ZYDIS_MNEMONIC_SHR?1u:2u;
   write(c,ops[0],cars_shift(c,read(c,ops[0]),read(c,ops[1]),kind,width(c,ops[0])));break;}
  case ZYDIS_MNEMONIC_ROL:case ZYDIS_MNEMONIC_ROR:case ZYDIS_MNEMONIC_RCL:case ZYDIS_MNEMONIC_RCR:
   write(c,ops[0],cars_rotate(c,read(c,ops[0]),width(c,ops[0]),read(c,ops[1]),
    m==ZYDIS_MNEMONIC_ROR||m==ZYDIS_MNEMONIC_RCR,m==ZYDIS_MNEMONIC_RCL||m==ZYDIS_MNEMONIC_RCR));break;
  case ZYDIS_MNEMONIC_SHLD:case ZYDIS_MNEMONIC_SHRD:
   write(c,ops[0],cars_double_shift(c,read(c,ops[0]),read(c,ops[1]),read(c,ops[2]),width(c,ops[0]),m==ZYDIS_MNEMONIC_SHRD));break;
  case ZYDIS_MNEMONIC_MUL:case ZYDIS_MNEMONIC_DIV:case ZYDIS_MNEMONIC_IDIV:
   cars_muldiv(c,read(c,ops[0]),width(c,ops[0]),m==ZYDIS_MNEMONIC_IDIV,m!=ZYDIS_MNEMONIC_MUL);break;
  case ZYDIS_MNEMONIC_IMUL:
   if(ins.operand_count_visible==1)cars_muldiv(c,read(c,ops[0]),width(c,ops[0]),true,false);
   else {
    const auto first=ins.operand_count_visible-2;
    write(c,ops[0],cars_imul_width(c,read(c,ops[first]),read(c,ops[first+1]),width(c,ops[0])));
   }
   break;
  case ZYDIS_MNEMONIC_XADD:{
   const auto lhs=read(c,ops[0]),rhs=read(c,ops[1]);
   const auto result=cars_arit_n(c,lhs,rhs,width(c,ops[0]),false);
   if(ops[0].type==ZYDIS_OPERAND_TYPE_MEMORY){
    write(c,ops[0],result);write(c,ops[1],lhs);
   }else{
    write(c,ops[1],lhs);write(c,ops[0],result);
   }
   break;}
  case ZYDIS_MNEMONIC_CMPXCHG:{
   const auto w=width(c,ops[0]),lhs=read(c,ops[0]),acc=c.eax&mask(w);
   cars_arit_n(c,acc,lhs,w,true);
   if(c.zf)write(c,ops[0],read(c,ops[1]));
   else c.eax=(c.eax&~mask(w))|lhs;
   break;}
  case ZYDIS_MNEMONIC_XCHG:{
   const auto a=read(c,ops[0]),b=read(c,ops[1]);
   write(c,ops[0],b);write(c,ops[1],a);break;}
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
  case ZYDIS_MNEMONIC_PUSH:case ZYDIS_MNEMONIC_POP:{
   const bool pushing=m==ZYDIS_MNEMONIC_PUSH;
   if(ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER){
    if(auto selector=cars::direct::flat_segment_selector(ops[0].reg.value)){
     const unsigned bytes=ins.operand_width/8;
     if(pushing){
      const auto target=c.esp-bytes;
      memory(c,target,bytes,true);
      cars_store_n(rt.base,target,*selector,bytes);
      c.esp=target;
     }else{
      memory(c,c.esp,2,false);
      if(cars_load_n(rt.base,c.esp,2)!=*selector)
       x86_trap(c,ip,"direct context: unexpected segment selector");
      c.esp+=bytes;
     }
     break;
    }
   }
   if(pushing)push(c,read(c,ops[0]));
   else {auto value=pop(c);write(c,ops[0],value);}
   break;}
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

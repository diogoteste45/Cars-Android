// General PE32 CPU backend. Executes original guest instructions, not patches.
// The only host transitions are the existing Win32/COM HLE entry points.
#pragma once
#include "hle.hpp"
#include "x87_hardware_status.hpp"
#include <unicorn/unicorn.h>
#include <unicorn/x86.h>
#include <algorithm>
#include <cstring>
#include <limits>
#include <thread>
#include <iostream>
#include <fstream>
#include <cstdlib>
#include <set>
#include <tuple>
#include <iomanip>
#include <sstream>

namespace cars::hle {
class UnicornCpu {
 uc_engine* uc=nullptr;
 uc_hook hook{}, fault_hook{}, coverage_block_hook{}, coverage_code_hook{};
 std::uint64_t bad_addr=0;int bad_size=0;uc_mem_type bad_type=UC_MEM_READ_UNMAPPED;bool bad_access=false;
 Runtime& rt;
 const GuestSpace& gs;
 u32 stop=0, end;
 static constexpr u32 api_first=0x7f000000,api_size=0x100000;
#if defined(CARS_HOST_MIXED) && !defined(__ANDROID__)
 bool mixed=false;
 uc_hook mixed_code_hook{},mixed_write_hook{};
 std::uint64_t mixed_instructions=0,mixed_entries=0,mixed_exits=0;
 u32 last_fixed_pc=0;
 std::map<unsigned,std::uint64_t> mixed_crossings;
 std::chrono::nanoseconds mixed_time{};
 static void mixed_instruction(uc_engine* engine,std::uint64_t address,std::uint32_t size,void* data) noexcept{
  auto& self=*static_cast<UnicornCpu*>(data);
  if(!size||address>0xffffffffull||address+size>0x100000000ull||
     !cars_diagnostic_address(self.rt.table,static_cast<u32>(address))||
     !cars_diagnostic_address(self.rt.table,static_cast<u32>(address+size-1))){
   uc_emu_stop(engine);
   return;
  }
  ++self.mixed_instructions;self.last_fixed_pc=static_cast<u32>(address);
 }
#if defined(CARS_DEBUG_AOT_WRITES)
 static void mixed_write(uc_engine* engine,uc_mem_type,std::uint64_t address,int size,std::int64_t,void* data) noexcept{
  if(size<=0||!cars_admitted_overlap(address,address+size))return;
  auto& self=*static_cast<UnicornCpu*>(data);
  try {
   u32 writer=0;
   uc_reg_read(engine,UC_X86_REG_EIP,&writer);
   self.coverage_error="código admitido modificado; escritor="+std::to_string(writer)+
                       "; destino="+std::to_string(address);
  } catch(...) {}
  self.coverage_failed=true;
  uc_emu_stop(engine);
 }
#endif
#endif
 std::ofstream coverage, writes;
 std::ofstream dynamic_generations;
 std::set<std::tuple<std::uint64_t,std::uint64_t,std::uint64_t>> seen_generations;
 std::set<std::pair<std::uint64_t,std::uint64_t>> seen_exclusions;
 std::pair<std::uint64_t,std::uint64_t> dynamic_block{};
 void record_dynamic(std::uint64_t address,std::uint32_t size){
  dynamic_block={address,address+size};
  previous_kind=previous_transfer=0;
  if(!dynamic_generations.is_open()||!gs.mapped(static_cast<u32>(address),size))return;
  std::uint64_t hash=14695981039346656037ull;
  for(unsigned i=0;i<size;++i)hash=(hash^gs.base[address+i])*1099511628211ull;
  if(seen_generations.emplace(address,address+size,hash).second){
   dynamic_generations<<address<<'\t'<<address+size<<'\t'<<hash<<'\n';
   dynamic_generations.flush();
  }
 }
 bool compensate_fsqrt=false;
 std::optional<std::uint16_t> fsqrt_status;
 void apply_fsqrt_status(){
  if(!fsqrt_status)return;
  const auto expected=*fsqrt_status;
  fsqrt_status.reset();
  check(uc_reg_write(uc,UC_X86_REG_FPSW,&expected),"FSQRT status compensation");
 }
 void capture_fsqrt_status(u32 pc,const std::array<std::uint8_t,15>& bytes,unsigned size){
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
  if(!compensate_fsqrt||size!=2||bytes[0]!=0xd9||bytes[1]!=0xfa)return;
  const auto in_text=std::any_of(rt.code_regions.begin(),rt.code_regions.end(),
    [pc](const auto& region){ return region.name==".text"&&pc>=region.first&&std::uint64_t(pc)+2<=region.end; });
  if(!in_text)return;
  std::uint16_t control=0,status=0,tags=0;
  rd(UC_X86_REG_FPCW,control);rd(UC_X86_REG_FPSW,status);rd(UC_X86_REG_FPTAG,tags);
  if((control&0x3f)!=0x3f||(status&0x80))return;
  const auto top=(status>>11)&7;
  alignas(8) std::array<std::uint8_t,10> operand{};
  rd(UC_X86_REG_FP0+top,operand);
  fsqrt_status=cars_fsqrt_hardware_status(control,status,((tags>>(2*top))&3)!=3,operand);
#endif
 }
 bool skip_fixed_coverage=false;
 bool fixed_address(std::uint64_t address) const {
  return std::any_of(rt.code_regions.begin(),rt.code_regions.end(),[address](const auto& region){
   return region.name=="fixed"&&address>=region.first&&address<region.end;
  });
 }
 // Measurement only: count guest instructions and section crossings without
 // reading or exporting dynamic instruction bytes. No guest memory changes.
 uc_hook measure_code_hook{},measure_write_hook{};
 bool measure_exec=false;
 std::vector<std::uint64_t> region_instructions,region_entries;
 std::set<std::size_t> written_regions;
 std::map<u32,std::size_t> last_region;
 std::map<std::tuple<unsigned,std::size_t,std::size_t>,std::uint64_t> region_edges;
 std::uint64_t measured_instructions=0;
 std::chrono::steady_clock::time_point measured_start;
 static void measure_instruction(uc_engine* u,std::uint64_t address,std::uint32_t,void* data) noexcept{
  auto& self=*static_cast<UnicornCpu*>(data);
  try{
   const auto n=self.rt.code_regions.size();
   std::size_t i=0;
   for(;i<n;++i){const auto& r=self.rt.code_regions[i];if(address>=r.first&&address<r.end)break;}
   if(i==n)return;
   ++self.measured_instructions;++self.region_instructions[i];
   const auto old=self.last_region.find(self.loaded_teb);
   if(old==self.last_region.end()||old->second!=i){
    ++self.region_entries[i];
    if(old!=self.last_region.end())++self.region_edges[{self.rt.presents,old->second,i}];
    self.last_region[self.loaded_teb]=i;
   }
  }catch(...){self.coverage_failed=true;self.coverage_error="Instruction measurement failed";uc_emu_stop(u);}
 }
 static void measure_write(uc_engine* u,uc_mem_type,std::uint64_t address,int size,std::int64_t,void* data) noexcept{
  auto& self=*static_cast<UnicornCpu*>(data);
  try{
   if(size<=0)return;
   for(std::size_t i=0;i<self.rt.code_regions.size();++i){const auto& r=self.rt.code_regions[i];
    if(address<r.end&&address+static_cast<unsigned>(size)>r.first)self.written_regions.insert(i);}
  }catch(...){self.coverage_failed=true;self.coverage_error="Write measurement failed";uc_emu_stop(u);}
 }
 void measurement_report() const {
  if(!measure_exec)return;
  const auto elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-measured_start).count();
  std::cerr<<"[MEASURE] seconds="<<elapsed<<" instructions="<<measured_instructions<<" presents="<<rt.presents<<'\n';
  for(std::size_t i=0;i<region_instructions.size();++i)
   std::cerr<<"[MEASURE-SECTION] "<<rt.code_regions[i].name<<" instructions="<<region_instructions[i]<<" entries="<<region_entries[i]<<" written="<<written_regions.contains(i)<<'\n';
  std::map<unsigned,std::uint64_t> crossings;
  for(const auto& [key,count]:region_edges){
   const auto [frame,from,to]=key;
   if(written_regions.contains(from)!=written_regions.contains(to))crossings[frame]+=count;
  }
  std::uint64_t total=0,max=0;for(const auto& [frame,count]:crossings){total+=count;if(frame<rt.presents)max=std::max(max,count);}
  std::cerr<<"[MEASURE-CROSSINGS] total="<<total<<" before_first_present="<<(crossings.contains(0)?crossings.at(0):0)<<" max_completed_interval="<<max<<" completed_present_intervals="<<rt.presents<<'\n';
 }
 uc_hook write_hook{};
 std::uint64_t audit_sequence=0;
 static void on_exec_write(uc_engine* u,uc_mem_type,std::uint64_t address,int size,std::int64_t value,void* data) noexcept {
  auto& self=*static_cast<UnicornCpu*>(data);
  try {
   if(size<=0||address>0xffffffffull)return;
   const auto end=address+static_cast<unsigned>(size);
   for(const auto& section:self.rt.code_regions){
    if(address>=section.end||end<=section.first)continue;
    if(self.skip_fixed_coverage&&!self.seen_exclusions.emplace(address,end).second)continue;
    u32 eip=0;
    if(uc_reg_read(u,UC_X86_REG_EIP,&eip)!=UC_ERR_OK)throw std::runtime_error("Cannot read writer EIP");
    self.writes<<"write\t"<<++self.audit_sequence<<'\t'<<eip<<'\t'<<address<<'\t'<<end<<'\t'<<size<<'\t';
    if(self.skip_fixed_coverage)self.writes<<'-';
    else self.writes<<"0x"<<std::hex<<static_cast<std::uint64_t>(value)<<std::dec;
    self.writes<<'\t'<<section.name<<'\n';
   }
  }catch(...){self.coverage_failed=true;self.coverage_error="Executable write audit failed";uc_emu_stop(u);}
 }
 static std::string hex_bytes(const std::vector<std::uint8_t>& data){
  std::ostringstream out;out<<std::hex<<std::setfill('0');
  for(auto b:data)out<<std::setw(2)<<unsigned(b);
  return out.str();
 }
 std::set<std::tuple<u32,u32,u32>> seen_edges;
 std::set<std::pair<u32,u32>> seen_blocks;
 u32 previous_transfer=0,previous_kind=0;
 bool coverage_failed=false;
 std::string coverage_error;
 // Inspect actual instruction bytes; recognize only near/far FF transfers
 // and return opcodes. This is telemetry, not an instruction executor.
 static unsigned transfer_kind(const std::uint8_t* bytes,unsigned n){
  unsigned i=0;
  while(i<n){
   switch(bytes[i]){case 0x26:case 0x2e:case 0x36:case 0x3e:case 0x64:case 0x65:case 0x66:case 0x67:case 0xf0:case 0xf2:case 0xf3:++i;continue;}
   break;
  }
  if(i==n)return 0;
  const auto op=bytes[i++];
  if(op==0xc2||op==0xc3||op==0xca||op==0xcb||op==0xcf)return 3;
  if(op!=0xff||i==n)return 0;
  const auto ext=(bytes[i]>>3)&7;
  return ext==2||ext==3?1:ext==4||ext==5?2:0;
 }
 void record_edge(u32 target){
  if(previous_kind&&rt.equivalence.is_open())rt.equivalence<<"edge\t"<<previous_transfer<<'\t'<<target<<'\t'<<previous_kind<<'\n';
  if(previous_kind&&seen_edges.emplace(previous_kind,previous_transfer,target).second)
   coverage<<"edge\t"<<previous_transfer<<'\t'<<target<<"\t"<<previous_kind<<"\t0\t-\n";
  previous_transfer=previous_kind=0;
 }
 static void on_coverage_block(uc_engine* u,std::uint64_t address,std::uint32_t size,void* data) noexcept{
  auto& self=*static_cast<UnicornCpu*>(data);
  try{
   if(address>=api_first&&address<api_first+api_size)return;
   if(address==self.end)return;
   if(!size||address>0xffffffffull||address+size>0x100000000ull||size>65536)
    throw std::runtime_error("Invalid coverage extent");
   self.dynamic_block={};
   if(self.skip_fixed_coverage&&(self.fixed_address(address)||self.fixed_address(address+size-1))){
    self.record_dynamic(address,size);return;
   }
   const auto it=std::find_if(self.rt.code_regions.begin(),self.rt.code_regions.end(),[&](const auto& s){return address>=s.first&&address<s.end;});
   const std::string section=it==self.rt.code_regions.end()?"outside-image":it->name;
   const auto offset=it==self.rt.code_regions.end()?0:address-it->first;
   std::vector<std::uint8_t> actual(size);
   if(!size||address>0xffffffffull||size>65536||uc_mem_read(u,address,actual.data(),size)!=UC_ERR_OK)
    throw std::runtime_error("Unreadable coverage block");
   unsigned changed=0;
   for(unsigned i=0;i<size;++i)
    if(it==self.rt.code_regions.end()||offset+i>=it->original.size()||actual[i]!=it->original[offset+i])++changed;
   if(changed&&self.skip_fixed_coverage){
    self.record_dynamic(address,size);
    if(self.writes.is_open()&&self.seen_exclusions.emplace(address,address+size).second)
     self.writes<<"blocked\t"<<++self.audit_sequence<<"\t0\t"<<address<<'\t'<<address+size<<'\t'<<size<<"\t-\t"<<section<<'\n';
    return;
   }
   if(changed||self.seen_blocks.emplace(static_cast<u32>(address),size).second)
    self.coverage<<"block\t"<<address<<"\t0\t"<<size<<'\t'<<changed<<'\t'<<section<<'\n';
   if(self.writes.is_open()&&!self.skip_fixed_coverage)self.writes<<(changed?"blocked":"block")<<'\t'<<++self.audit_sequence<<"\t0\t"<<address<<'\t'<<address+size<<'\t'<<size<<"\t-\t"<<section<<'\n';
   if(changed){
    std::vector<std::uint8_t> original;
    if(it!=self.rt.code_regions.end()&&offset<it->original.size()){
      const auto n=std::min<std::size_t>(size,it->original.size()-offset);
      original.assign(it->original.begin()+offset,it->original.begin()+offset+n);
    }
    std::cerr<<"[CODE-AUDIT] address=0x"<<std::hex<<address<<std::dec<<" section="<<section<<" file="<<hex_bytes(original)<<" memory="<<hex_bytes(actual)<<" changed="<<changed<<"/"<<size<<'\n';
    if(self.writes.is_open())self.writes.flush();
    self.coverage.flush();self.coverage_failed=true;
    self.coverage_error="AOT coverage stopped: changed/unbacked block "+std::to_string(address)+" section="+section+" bytes="+std::to_string(changed)+"/"+std::to_string(size);
    uc_emu_stop(u);
   }
  }catch(...){self.coverage_failed=true;self.coverage_error="Coverage block inspection failed";uc_emu_stop(u);}
 }
 static void on_coverage_code(uc_engine* u,std::uint64_t address,std::uint32_t size,void* data) noexcept{
  auto& self=*static_cast<UnicornCpu*>(data);
  try{
   if(self.coverage_failed){uc_emu_stop(u);return;}
   self.apply_fsqrt_status();
   if(self.skip_fixed_coverage&&(self.fixed_address(address)||
      (address>=self.dynamic_block.first&&address<self.dynamic_block.second))){
    self.previous_kind=self.previous_transfer=0;return;
   }
   self.record_edge(static_cast<u32>(address));
   if(address>=api_first&&address<api_first+api_size)return;
   std::array<std::uint8_t,15> bytes{};
   if(!size||size>bytes.size()||uc_mem_read(u,address,bytes.data(),size)!=UC_ERR_OK)
    throw std::runtime_error("Unreadable instruction in coverage");
   self.capture_fsqrt_status(static_cast<u32>(address),bytes,size);
   self.previous_kind=transfer_kind(bytes.data(),size);
   self.previous_transfer=static_cast<u32>(address);
  }catch(...){self.coverage_failed=true;self.coverage_error="Coverage edge inspection failed";uc_emu_stop(u);}
 }
 static constexpr u32 gdt=0x7de00000;
 static constexpr std::size_t quantum=100000;
 using Clock=std::chrono::steady_clock;
 struct Scheduled {
  X86Context context{};
  std::shared_ptr<Runtime::SyncObject> object;
  u32 block=0,wait_pc=0;
  Clock::time_point wake{},deadline{};
 };
 std::map<u32,Scheduled> threads;
 u32 loaded_teb=0,callback_depth=0;
 std::array<X86Handler,9> fast_handlers{};
 std::array<std::uint64_t,9> fast_counts{};
 bool disable_fast_hle=std::getenv("CARS_DISABLE_FAST_HLE")!=nullptr;
 struct ApiResult {u32 target,return_pc,eax,last_error,esp_before,esp_after;};
 std::array<ApiResult,50> api_history{};
 std::uint64_t api_history_count=0;
 void record_api_result(u32 target,u32 before,const X86Context& c){
  if(!rt.trace)return;
  api_history[api_history_count++%api_history.size()]={target,c.eip_atual,c.eax,cars_load32(gs.base,c.fs_base+0x34),before,c.esp};
 }
 void dump_api_history()const{
  const auto first=api_history_count>api_history.size()?api_history_count-api_history.size():0;
  for(auto i=first;i<api_history_count;++i){
   const auto& a=api_history[i%api_history.size()];
   const auto it=rt.api_labels.find(a.target);
   std::cerr<<"[API-RESULT] "<<(it==rt.api_labels.end()?"unlabelled":it->second)
    <<" target=0x"<<std::hex<<a.target<<" return_pc=0x"<<a.return_pc<<" eax=0x"<<a.eax
    <<" last_error=0x"<<a.last_error<<" esp_before=0x"<<a.esp_before<<" esp_after=0x"<<a.esp_after<<std::dec<<'\n';
  }
 }
 Clock::time_point measurement_deadline=Clock::time_point::max();
 void check_stop(){
  if(measure_exec&&Clock::now()>=measurement_deadline){
   std::cerr<<"[MEASURE-STOP] wall-clock measurement window completed presents="<<rt.presents<<"\n";
   throw GuestExit{124};
  }
  if(rt.window){const auto reason=rt.window->stop_reason();if(reason){std::cerr<<"[STOP] Android request="<<reason<<"\n";throw GuestExit{reason};}}
 }
 std::uint64_t normal_calls=0;
 Clock::time_point next_report=Clock::now()+std::chrono::seconds(5);
 void report(){
  if(!rt.trace||Clock::now()<next_report)return;
  next_report=Clock::now()+std::chrono::seconds(5);
  std::cerr<<"[PROGRESS] GetLastError="<<fast_counts[0]<<" SetLastError="<<fast_counts[1]<<" TlsGetValue="<<fast_counts[2]<<" GetTickCount="<<fast_counts[3]<<" timeGetTime="<<fast_counts[4]<<" heap_fast="<<(fast_counts[5]+fast_counts[6]+fast_counts[7]+fast_counts[8])<<" other_hle="<<normal_calls<<" presents="<<rt.presents<<" heap_blocks="<<rt.heap_blocks.size()<<"\n";
  for(const auto& [teb,t]:threads)std::fprintf(stderr,"[PROGRESS] tid=%u EIP=0x%08x ESP=0x%08x suspend=%u exited=%u\n",t.object->tid,t.context.eip_atual,t.context.esp,t.object->suspend,unsigned(t.object->signaled));
 }
 void select_teb(u32 teb){
  if(loaded_teb==teb)return;
  auto d=desc(teb,0xfff,0x93,4);
  check(uc_mem_write(uc,gdt+24,&d,sizeof(d)),"thread FS descriptor");
  const u32 fs=24;wr(UC_X86_REG_FS,fs);loaded_teb=teb;
 }
 Scheduled& scheduled(X86Context& c){return threads.at(c.fs_base);}
 void finish(Scheduled& t,u32 code){
  t.object->exit_code=code;t.object->signaled=true;
  // Keep reserved stack until process teardown, avoiding reuse while other
  // guest code might still be reading it. TLS is no longer active.
  rt.tls_tebs.erase(t.context.fs_base);
  std::cerr<<"[THREAD] exit tid="<<t.object->tid<<" code="<<code<<"\n";
 }

 void check(uc_err err,const char* op){if(err!=UC_ERR_OK)throw std::runtime_error(std::string("Unicorn ")+op+": "+uc_strerror(err));}
 template<class T> void wr(int reg,const T& v){check(uc_reg_write(uc,reg,&v),"reg_write");}
 template<class T> void rd(int reg,T& v){check(uc_reg_read(uc,reg,&v),"reg_read");}
 static void on_api(uc_engine* u,std::uint64_t addr,std::uint32_t,void* data){
  auto& self=*static_cast<UnicornCpu*>(data);self.stop=static_cast<u32>(addr);uc_emu_stop(u);
 }
 static bool on_fault(uc_engine*,uc_mem_type type,std::uint64_t addr,int size,std::int64_t,void* data){
  auto& self=*static_cast<UnicornCpu*>(data);self.bad_addr=addr;self.bad_size=size;self.bad_type=type;self.bad_access=true;
  return false; // never map an invalid access or skip the fault
 }
 static std::uint64_t desc(u32 base,u32 limit,unsigned access,unsigned flags){
  return (limit&0xffffull)|((std::uint64_t(base)&0xffffffull)<<16)|(std::uint64_t(access)<<40)|
   (std::uint64_t((limit>>16)&15)<<48)|(std::uint64_t(flags&15)<<52)|(std::uint64_t(base>>24)<<56);
 }
 void segments(u32 teb){
  std::array<std::uint64_t,4> entries{0,desc(0,0xfffff,0x9b,0xc),desc(0,0xfffff,0x93,0xc),desc(teb,0xfff,0x93,4)};
  check(uc_mem_map(uc,gdt,4096,UC_PROT_READ|UC_PROT_WRITE),"GDT map");
  check(uc_mem_write(uc,gdt,entries.data(),sizeof(entries)),"GDT write");
  uc_x86_mmr gdtr{};gdtr.base=gdt;gdtr.limit=sizeof(entries)-1;wr(UC_X86_REG_GDTR,gdtr);
  const u32 code=8,data=16,fs=24;wr(UC_X86_REG_CS,code);wr(UC_X86_REG_DS,data);wr(UC_X86_REG_ES,data);wr(UC_X86_REG_SS,data);wr(UC_X86_REG_FS,fs);
 }
 void load(X86Context& c){
  select_teb(c.fs_base);
  wr(UC_X86_REG_EAX,c.eax);wr(UC_X86_REG_EBX,c.ebx);wr(UC_X86_REG_ECX,c.ecx);wr(UC_X86_REG_EDX,c.edx);
  wr(UC_X86_REG_ESI,c.esi);wr(UC_X86_REG_EDI,c.edi);wr(UC_X86_REG_EBP,c.ebp);wr(UC_X86_REG_ESP,c.esp);
  const auto flags=cars_flags(c);wr(UC_X86_REG_EFLAGS,flags);
  wr(UC_X86_REG_FPCW,c.x87_control);const auto status=cars_x87_status(c);wr(UC_X86_REG_FPSW,status);
  std::uint16_t tags=0;for(unsigned i=0;i<8;++i){if(!(c.x87_used&(1u<<i)))tags|=std::uint16_t(3u<<(i*2));else{
    const auto raw=cars_x87_raw(c.x87[i]);alignas(8) std::array<std::uint8_t,10> v{};std::memcpy(v.data(),&raw.sig,8);std::memcpy(v.data()+8,&raw.exp,2);wr(UC_X86_REG_FP0+i,v);
  }}
  wr(UC_X86_REG_FPTAG,tags);wr(UC_X86_REG_MXCSR,c.mxcsr);
  for(unsigned i=0;i<8;++i){alignas(16) auto v=c.xmm[i];wr(UC_X86_REG_XMM0+i,v);}
 }
 void save(X86Context& c){
  rd(UC_X86_REG_EAX,c.eax);rd(UC_X86_REG_EBX,c.ebx);rd(UC_X86_REG_ECX,c.ecx);rd(UC_X86_REG_EDX,c.edx);
  rd(UC_X86_REG_ESI,c.esi);rd(UC_X86_REG_EDI,c.edi);rd(UC_X86_REG_EBP,c.ebp);rd(UC_X86_REG_ESP,c.esp);rd(UC_X86_REG_EIP,c.eip_atual);
  u32 flags=0;rd(UC_X86_REG_EFLAGS,flags);cars_set_status_flags(c,flags);c.of=(flags>>11)&1;c.df=(flags>>10)&1;c.eflags_extra=flags&~0xcd5u;
  rd(UC_X86_REG_FPCW,c.x87_control);std::uint16_t sw=0,tags=0;rd(UC_X86_REG_FPSW,sw);rd(UC_X86_REG_FPTAG,tags);
  c.x87_top=(sw>>11)&7;c.x87_status=sw&~0x3800u;c.x87_used=0;
  for(unsigned i=0;i<8;++i){if(((tags>>(2*i))&3)==3)continue;c.x87_used|=1u<<i;
   alignas(8) std::array<std::uint8_t,10> v{};rd(UC_X86_REG_FP0+i,v);
   std::uint64_t sig;std::uint16_t exp;std::memcpy(&sig,v.data(),8);std::memcpy(&exp,v.data()+8,2);c.x87[i]=cars_x87_from_raw(sig,exp);
  }
  rd(UC_X86_REG_MXCSR,c.mxcsr);
  for(unsigned i=0;i<8;++i){alignas(16) std::array<u32,4> v{};rd(UC_X86_REG_XMM0+i,v);c.xmm[i]=v;}
 }
public:
 UnicornCpu(Runtime& runtime,const GuestSpace& memory,u32 teb,u32 sentinel
#if defined(CARS_HOST_MIXED) && !defined(__ANDROID__)
            ,bool use_mixed=false
#endif
             ):rt(runtime),gs(memory),end(sentinel){
#if defined(CARS_HOST_MIXED) && !defined(__ANDROID__)
  mixed=use_mixed;
#endif
  check(uc_open(UC_ARCH_X86,UC_MODE_32,&uc),"open");
  try{
   // Guest physical memory is shared with HLE. No host address is a guest address.
   auto ranges=gs.ranges;std::sort(ranges.begin(),ranges.end());
   std::vector<std::pair<std::uint64_t,std::uint64_t>> merged;
   for(auto [lo,hi]:ranges){if(!merged.empty()&&lo<=merged.back().second)merged.back().second=std::max(hi,merged.back().second);else merged.emplace_back(lo,hi);}
   for(auto [lo,hi]:merged){if(lo<gdt+4096&&hi>gdt)throw std::runtime_error("GDT overlaps PE memory");if(lo<api_first+api_size&&hi>api_first)throw std::runtime_error("HLE addresses overlap PE memory");
    check(uc_mem_map_ptr(uc,lo,hi-lo,UC_PROT_READ|UC_PROT_WRITE,gs.base+lo),"shared map");}
   for(const auto& section:rt.code_regions){
    auto lo=section.first&~4095u;auto hi=(std::uint64_t(section.end)+4095)&~std::uint64_t(4095);
    check(uc_mem_protect(uc,lo,hi-lo,UC_PROT_ALL),"executable PE pages");}
   // HLE thunk region has no guest code: stop before executing it.
   check(uc_mem_map(uc,api_first,api_size,UC_PROT_READ|UC_PROT_EXEC),"HLE map");
   check(uc_hook_add(uc,&hook,UC_HOOK_CODE,reinterpret_cast<void*>(&on_api),this,api_first,api_first+api_size-1),"HLE hook");
   check(uc_hook_add(uc,&fault_hook,UC_HOOK_MEM_INVALID,reinterpret_cast<void*>(&on_fault),this,1,0),"fault hook");
#if defined(CARS_HOST_MIXED) && !defined(__ANDROID__)
   if(mixed){
    if(std::getenv("CARS_COVERAGE"))throw std::runtime_error("Coverage collection requires the original CPU backend");
    check(uc_hook_add(uc,&mixed_code_hook,UC_HOOK_CODE,reinterpret_cast<void*>(&mixed_instruction),this,1,0),"mixed boundary hook");
#if defined(CARS_DEBUG_AOT_WRITES)
    check(uc_hook_add(uc,&mixed_write_hook,UC_HOOK_MEM_WRITE,reinterpret_cast<void*>(&mixed_write),this,1,0),"mixed write hook");
#endif
   }
#endif
   if(const char* file=std::getenv("CARS_COVERAGE")){
    skip_fixed_coverage=std::getenv("CARS_COVERAGE_SKIP_FIXED")!=nullptr;
    compensate_fsqrt=skip_fixed_coverage&&std::getenv("CARS_COVERAGE_NATIVE_FSQRT")!=nullptr;
    coverage.open(file,std::ios::out|std::ios::trunc);
    if(!coverage)throw std::runtime_error("Cannot open coverage TSV");
    if(skip_fixed_coverage)if(const char* path=std::getenv("CARS_DYNAMIC_GENERATIONS")){
     dynamic_generations.open(path,std::ios::trunc);
     if(!dynamic_generations)throw std::runtime_error("Cannot open dynamic generation log");
     dynamic_generations<<"start\tend_exclusive\tfnv1a64\n";
    }
    coverage<<"kind\tsource\ttarget\tsize_or_kind\tchanged\tsection\n";
    coverage<<"# block: size_or_kind=byte count; changed=count of differing or unbacked bytes; edge: 1=indirect CALL, 2=indirect JMP, 3=RET; changed=0 (not measured for edges)\n";
    if(const char* audit=std::getenv("CARS_EXEC_WRITES")){
     writes.open(audit,std::ios::trunc);
     if(!writes)throw std::runtime_error("Cannot open executable write audit");
     writes<<"kind\tsequence\twriter_eip\tstart\tend_exclusive\tsize\tvalue_low64\tsection\n";
     check(uc_hook_add(uc,&write_hook,UC_HOOK_MEM_WRITE,reinterpret_cast<void*>(&on_exec_write),this,1,0),"executable write audit hook");
    }
    check(uc_hook_add(uc,&coverage_block_hook,UC_HOOK_BLOCK,reinterpret_cast<void*>(&on_coverage_block),this,1,0),"coverage block hook");
    check(uc_hook_add(uc,&coverage_code_hook,UC_HOOK_CODE,reinterpret_cast<void*>(&on_coverage_code),this,1,0),"coverage instruction hook");
   }
   if(std::getenv("CARS_MEASURE_EXEC")){
    measure_exec=true;measured_start=std::chrono::steady_clock::now();
    if(const char* value=std::getenv("CARS_MEASURE_SECONDS")){
     char* endptr=nullptr;const auto seconds=std::strtol(value,&endptr,10);
     if(endptr==value||*endptr||seconds<1||seconds>3600)throw std::runtime_error("Invalid CARS_MEASURE_SECONDS");
     measurement_deadline=measured_start+std::chrono::seconds(seconds);
    }
    region_instructions.resize(rt.code_regions.size());region_entries.resize(rt.code_regions.size());
    check(uc_hook_add(uc,&measure_code_hook,UC_HOOK_CODE,reinterpret_cast<void*>(&measure_instruction),this,1,0),"section measurement hook");
    check(uc_hook_add(uc,&measure_write_hook,UC_HOOK_MEM_WRITE,reinterpret_cast<void*>(&measure_write),this,1,0),"section write classification hook");
   }
   segments(teb);loaded_teb=teb;
   const std::array<const char*,9> names{"kernel32.dll!getlasterror","kernel32.dll!setlasterror","kernel32.dll!tlsgetvalue","kernel32.dll!gettickcount","winmm.dll!timegettime","kernel32.dll!heapalloc","kernel32.dll!heapfree","kernel32.dll!heaprealloc","kernel32.dll!heapsize"};
   for(unsigned i=0;i<names.size();++i)if(auto it=rt.exports.find(names[i]);it!=rt.exports.end())fast_handlers[i]=it->second;
   // HLE handlers execute outside uc_emu_start, allowing nested stdcall
   // callbacks using the same memory and a separate guest stack frame.
   rt.guest_callback=[this](X86Context& outer,u32 entry,std::span<const u32> args)->u32{
    bool executable=false;
    for(const auto& section:rt.code_regions)if(entry>=section.first&&entry<section.end){executable=true;break;}
    const auto bytes=4*(args.size()+1);
    if(!executable||outer.esp<bytes||!gs.mapped(outer.esp-static_cast<u32>(bytes),bytes))
      throw std::runtime_error("Invalid guest callback address or stack");
    auto nested=outer;nested.esp-=static_cast<u32>(bytes);
    cars_store32(gs.base,nested.esp,end);
    for(unsigned i=0;i<args.size();++i)cars_store32(gs.base,nested.esp+4+4*i,args[i]);
    nested.eip_atual=entry;++callback_depth;
    try{while(nested.eip_atual!=end)step(nested,quantum);}
    catch(...){--callback_depth;throw;}
    --callback_depth;
    if(nested.esp!=outer.esp)throw std::runtime_error("Guest callback stdcall stack imbalance");
    return nested.eax;
   };
   rt.spawn_thread=[this](X86Context& parent,u32 entry,u32 param,u32 teb,u32 top,u32 block,std::shared_ptr<Runtime::SyncObject> obj){
    Scheduled t;t.context.dispatch=rt.table;t.context.fs_base=teb;t.context.esp=top-8;t.context.eip_atual=entry;
    t.context.block_end=parent.block_end;t.context.observe_edge=parent.observe_edge;
   t.context.observe_icall=parent.observe_icall;t.context.observe_missing=parent.observe_missing;
    t.context.observe_slot_change=parent.observe_slot_change;t.context.observe_return=parent.observe_return;
    t.context.observe_thunk=parent.observe_thunk;
    cars_store32(gs.base,top-8,end);cars_store32(gs.base,top-4,param);
    rt.threads_by_tid[obj->tid]=obj;
    t.object=std::move(obj);t.block=block;threads.emplace(teb,std::move(t));
   };
   rt.defer_wait=[this](X86Context& c,u32 ms){
    if(callback_depth)throw std::runtime_error("Blocking guest callback not supported");
    auto& t=scheduled(c);auto now=Clock::now();
    if(t.wait_pc!=c.eip_atual){
     t.wait_pc=c.eip_atual;t.deadline=ms==0xffffffffu?Clock::time_point::max():now+std::chrono::milliseconds(ms);
    }
    if(now>=t.deadline){t.wait_pc=0;return true;}
    t.wake=std::min(t.deadline,now+std::chrono::milliseconds(1));return false;
   };
   rt.sleep_thread=[this](X86Context& c,u32 ms){
    if(callback_depth){std::this_thread::sleep_for(std::chrono::milliseconds(ms));return;}
    auto& t=scheduled(c);t.wake=ms==0xffffffffu?Clock::time_point::max():Clock::now()+std::chrono::milliseconds(ms);
   };
  }catch(...){uc_close(uc);uc=nullptr;throw;}
 }
 ~UnicornCpu(){
#if defined(CARS_HOST_MIXED) && !defined(__ANDROID__)
  if(mixed){
   std::vector<std::uint64_t> intervals(rt.presents,0);
   std::uint64_t displayed_crossings=0;
   for(const auto& [frame,count]:mixed_crossings)if(frame<intervals.size()){
    intervals[frame]=count;displayed_crossings+=count;
   }
   if(const char* path=std::getenv("CARS_MIXED_FRAME_METRICS")){
    std::ofstream frames(path,std::ios::trunc);
    if(frames){
     frames<<"present_interval\tcrossings\n";
     for(std::size_t i=0;i<intervals.size();++i)frames<<i<<'\t'<<intervals[i]<<'\n';
    }else std::cerr<<"[MIXED] Could not write per-Present counters\n";
   }
   std::sort(intervals.begin(),intervals.end());
   std::cerr<<"[MIXED] entries="<<mixed_entries<<" exits="<<mixed_exits
            <<" dynamic_instructions="<<mixed_instructions<<" dynamic_ns="<<mixed_time.count()
            <<" presents="<<rt.presents<<" displayed_crossings="<<displayed_crossings;
   if(!intervals.empty())
    std::cerr<<" mean_per_present="<<double(displayed_crossings)/intervals.size()
             <<" p95_per_present="<<intervals[(95ull*intervals.size()+99)/100-1];
   std::cerr<<'\n';
  }
#endif
  measurement_report();rt.guest_callback={};rt.spawn_thread={};rt.defer_wait={};rt.sleep_thread={};if(uc)uc_close(uc);}
private:
 void step(X86Context& c,std::size_t budget){
#if defined(CARS_HOST_MIXED) && !defined(__ANDROID__)
   if(mixed){
    check_stop();
    if(!cars_diagnostic_address(c.dispatch,c.eip_atual)){
     const auto source=c.eip_atual;
     auto handler=cars_lookup(c,source);
     if(!handler)throw std::runtime_error("Bloco AOT ausente após transferência; destino="+std::to_string(source));
     if(source>=api_first&&source<api_first+api_size&&c.observe_icall)c.observe_icall(c,source);
     handler(c,gs.base);
     if(cars_diagnostic_address(c.dispatch,c.eip_atual)){
      // Direct AOT stores modify shared host pages without Unicorn's write
      // notification. Drop cached translations before interpreting them again.
      const auto started=Clock::now();
      for(const auto& [lo,hi]:c.dispatch->diagnostic_regions)
       check(uc_ctl_remove_cache(uc,lo,hi),"invalidate dynamic translation cache");
      mixed_time+=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-started);
      ++mixed_entries;++mixed_crossings[rt.presents];
     }
     return;
    }
    last_fixed_pc=c.eip_atual;
    const auto start=Clock::now();
    load(c);
    const auto result=uc_emu_start(uc,c.eip_atual,end,0,budget);
    save(c);
    mixed_time+=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start);
    if(coverage_failed)throw std::runtime_error(coverage_error);
    if(result!=UC_ERR_OK)throw std::runtime_error(std::string("Falha do interpretador fixed: ")+uc_strerror(result));
    if(!cars_diagnostic_address(c.dispatch,c.eip_atual)){
     ++mixed_exits;++mixed_crossings[rt.presents];
     if(c.eip_atual!=end&&!cars_lookup(c,c.eip_atual)){
      const auto target=c.eip_atual;c.eip_atual=last_fixed_pc;
      if(c.observe_missing)c.observe_missing(c,gs.base,target);
      throw std::runtime_error("Saída de fixed sem bloco AOT; origem="+std::to_string(last_fixed_pc)+
                               "; destino="+std::to_string(target));
     }
    }
    return;
   }
#endif
   load(c);
   // These vetted HLE handlers only access data heaps, TEB/TLS, stack and EAX.
   // Keep all other x86 registers (including FPU/SSE) resident in Unicorn.
   // Bound the batch so other guest threads retain scheduling opportunities.
   for(unsigned batch=0;;++batch){
   check_stop();
   stop=0;bad_access=false;
   previous_kind=previous_transfer=0;
   const auto result=uc_emu_start(uc,c.eip_atual,end,0,budget);
   if(coverage_failed){save(c);throw std::runtime_error(coverage_error);}
   if(result==UC_ERR_OK)apply_fsqrt_status();else fsqrt_status.reset();
   if(coverage.is_open()&&result==UC_ERR_OK){u32 pc=0;rd(UC_X86_REG_EIP,pc);if(!skip_fixed_coverage||!fixed_address(pc))record_edge(pc);coverage.flush();}
   if(!disable_fast_hle&&!rt.equivalence.is_open()&&result==UC_ERR_OK&&stop&&stop<rt.thunk&&!((stop-api_first)&15)){
    auto h=cars_lookup(c,stop);
    if(h){
     auto it=std::find(fast_handlers.begin(),fast_handlers.end(),h);
     if(it!=fast_handlers.end()){
      auto i=std::size_t(it-fast_handlers.begin());++fast_counts[i];
      rd(UC_X86_REG_ESP,c.esp);rd(UC_X86_REG_EAX,c.eax);c.eip_atual=stop;c.indirect_target=stop;
      const auto api_sp=c.esp;
      h(c,gs.base);
      record_api_result(stop,api_sp,c);
      wr(UC_X86_REG_EAX,c.eax);wr(UC_X86_REG_ESP,c.esp);wr(UC_X86_REG_EIP,c.eip_atual);
      // No executable PE pages were written by these handlers.
      if(batch>=31||c.eip_atual==end){save(c);return;}
      continue;
     }
    }
   }
   save(c);
   if(c.eip_atual==end)return;
   if(result!=UC_ERR_OK){
    if(bad_access)std::fprintf(stderr,"[MEM-FAULT] EIP=0x%08x addr=0x%llx size=%d type=%d\n",c.eip_atual,static_cast<unsigned long long>(bad_addr),bad_size,int(bad_type));
    if(gs.mapped(c.esp,32)){std::fprintf(stderr,"[STACK]");for(unsigned i=0;i<8;++i)std::fprintf(stderr," %08x",cars_load32(gs.base,c.esp+4*i));std::fprintf(stderr,"\n");}
    std::fprintf(stderr,"[FAULT-REGS] EAX=%08x EBX=%08x ECX=%08x EDX=%08x ESI=%08x EDI=%08x EBP=%08x ESP=%08x FS=%08x FLAGS=%08x\n",c.eax,c.ebx,c.ecx,c.edx,c.esi,c.edi,c.ebp,c.esp,c.fs_base,cars_flags(c));
    dump_api_history();
    throw std::runtime_error(std::string("Unicorn guest fault EIP=")+std::to_string(c.eip_atual)+": "+uc_strerror(result));
   }
   if(!stop)return;
   if(stop>=rt.thunk||((stop-api_first)&15))throw std::runtime_error("Unicorn HLE address not registered");
   auto h=cars_lookup(c,stop);if(!h)throw std::runtime_error("Unicorn HLE handler missing");
   ++normal_calls;c.indirect_target=stop;if(c.observe_icall)c.observe_icall(c,stop);
   const auto api_sp=c.esp;
   h(c,gs.base);
   record_api_result(stop,api_sp,c);
   // HLE may write shared memory; invalidate translations before returning.
   check(uc_ctl_remove_cache(uc,rt.image_base,std::uint64_t(rt.image_base)+rt.image_size),"cache invalidate");
   return;
   }
 }
public:
 void run(X86Context& c,u32 entry){
  const u32 main_teb=c.fs_base;
  auto& main=threads[main_teb];main.context=c;main.context.eip_atual=entry;
  main.object=std::make_shared<Runtime::SyncObject>();main.object->tid=cars_load32(gs.base,main_teb+0x24);
  main.object->thread=true;main.object->event=true;main.object->manual=true;
  rt.threads_by_tid[main.object->tid]=main.object;
  while(!main.object->signaled){
   check_stop();
   report();
   bool runnable=false;auto now=Clock::now();auto next=Clock::time_point::max();
   for(auto& [teb,t]:threads){
    if(t.object->signaled||t.object->suspend)continue;
    if(t.wake>now){next=std::min(next,t.wake);continue;}
    runnable=true;
    const auto budget=std::size_t(std::clamp(100000+t.object->priority*15000,25000,175000));
    for(unsigned n=0;n<16&&!t.object->signaled&&!t.object->suspend;++n){
     auto& x=t.context;
     try{step(x,budget);}
     catch(const GuestThreadExit& e){finish(t,e.code);break;}
     catch(...){c=x;std::fprintf(stderr,"[THREAD] fault tid=%u EIP=0x%08x ESP=0x%08x\n",t.object->tid,x.eip_atual,x.esp);throw;}
     if(x.eip_atual==end){finish(t,x.eax);break;}
     if(t.wait_pc&&x.eip_atual!=t.wait_pc)t.wait_pc=0;
     if(t.wake>Clock::now())break;
    }
    if(main.object->signaled)break;
   }
   if(!runnable){
    if(next==Clock::time_point::max())throw std::runtime_error("All guest threads suspended or sleeping indefinitely");
    std::this_thread::sleep_until(std::min(next,Clock::now()+std::chrono::milliseconds(20)));
   }
  }
  c=main.context;
 }
};
}

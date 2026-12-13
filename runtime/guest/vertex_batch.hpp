#pragma once
#include "parallel_ranges.hpp"
#include <vector>
#include "transform_group.hpp"
#if defined(CARS_SOFTFLOAT)
namespace cars::hle {
// Host-only snapshots. A result is eligible only while its inputs and
// x87 mode still match. Masked sticky flags are merged by the caller.
struct VertexTransform {
 struct Input {
  std::array<std::uint8_t,24> vertex{};
  std::array<std::uint8_t,64> matrix{};
  std::uint16_t control=0;
  std::uint8_t top=0;
  bool operator==(const Input&) const =default;
 } in;
 std::array<std::uint8_t,28> output{};
 std::array<CarsX87Value,8> stack{};
 std::uint16_t status=0;
 bool valid=false;
 bool compute(){
  X86Context c{};
  c.x87_control=in.control;c.x87_top=in.top;
  const auto* v=in.vertex.data();
  const auto* m=in.matrix.data();
  if(!cars_affine_group(c,v,m))return false;
  // Only the final store's C1 survives. Earlier conversions still
  // round individually and accumulate masked exceptions in one scope.
  auto store_prefix=[&](unsigned offset,unsigned count){
   for(unsigned i=0;i<count;++i){
    const auto bits=extF80_to_f32(cars_x87_get(c,0)).v;
    std::memcpy(output.data()+offset+4*i,&bits,4);
    cars_x87_pop(c);
   }
  };
  // Only the final store determines C1. Accumulate sticky exception
  // flags once for all nine products, preserving each guest rounding.
  std::uint32_t normal[3],matrix[16];
  std::memcpy(normal,v+12,sizeof normal);
  std::memcpy(matrix,m,sizeof matrix);
  for(auto bits:normal){
   auto mag=bits&0x7fffffffu;
   if(mag>=0x7f800000u||(mag&&mag<0x800000u))return false;
  }
  {
   CarsX87Host scope(c);
   store_prefix(0,4);
   for(unsigned j=0;j<3;++j){
    auto product=[&](unsigned row){
     return cars_affine_product(normal[row],matrix[row*4+j],c.x87_control);
    };
    auto a=product(0),b=product(1),last=product(2);
    c.x87[(c.x87_top+2+j)&7]=last;
    c.x87[(c.x87_top+5+j)&7]=extF80_add(extF80_add(a,b),last);
   }
   c.x87_top=(c.x87_top+5)&7;
   for(unsigned j=0;j<3;++j)c.x87_used|=1u<<((c.x87_top+j)&7);
   store_prefix(16,2);
   cars_x87_raise(c,scope.exceptions());
  }
  cars_x87_store(c,output.data(),24,4);
  cars_x87_pop(c);
  stack=c.x87;status=c.x87_status;return true;
 }
 static void execute(void* data,unsigned low,unsigned high) noexcept {
  auto* items=static_cast<VertexTransform*>(data);
  for(unsigned i=low;i<high;++i){
   try{items[i].valid=items[i].compute();}
   catch(...){items[i].valid=false;}
  }
 }
};

// Both contributions for one vertex belong to the same lane. The guest
// consumes the leading slice while other cores finish the remaining ones.
// The owner must revalidate each snapshot before committing any result.
struct VertexStream {
 static constexpr unsigned capacity=256;
 // Rotate buffers on misses. A hash selects a candidate only. Compare
 // every input byte, x87 mode and secondary mask before reusing output.
 using Buffer=std::vector<VertexTransform>;
 struct Batch {
  Buffer data;
  std::array<bool,capacity> secondary{};
  unsigned count=0;
 };
 std::array<Batch,64> history;
 Buffer items=Buffer(capacity*2);
 VertexTransform* active=nullptr;
 std::uint64_t reused_vertices=0;
 bool cache_disabled=false;
 bool matches(const Batch& batch,unsigned n) const {
  if(batch.count!=n||secondary!=batch.secondary)return false;
  for(unsigned i=0;i<n;++i){
   for(unsigned j=2*i;j<=2*i+unsigned(secondary[i]);++j)
    if(!batch.data[j].valid||!(items[j].in==batch.data[j].in))return false;
  }
  return true;
 }
 std::array<bool,capacity> secondary{};
 ParallelRanges ranges;
 unsigned ready=0,count=0;
 std::uint64_t early=0;
 void reset(){ranges.join();secondary.fill(false);ready=count=0;}
 static void execute(void* data,unsigned low,unsigned high) noexcept {
  auto& s=*static_cast<VertexStream*>(data);
  for(unsigned i=low;i<high;++i)
   VertexTransform::execute(s.active,2*i,2*i+1+unsigned(s.secondary[i]));
 }
 void submit(unsigned n,unsigned budget){
  if(n>capacity)throw std::out_of_range("vertex batch");
  ranges.join();
  count=n;
  active=items.data();
  if(n>=24&&!cache_disabled){
   std::uint32_t x,y;
   std::memcpy(&x,items[0].in.vertex.data(),4);
   std::memcpy(&y,items[2*n-2].in.vertex.data()+4,4);
   auto& batch=history[((x^std::rotl(y,11)^n)*2654435761u)>>26];
   if(matches(batch,n)){
    active=batch.data.data();ready=n;reused_vertices+=n;return;
   }
   if(batch.data.empty()){
    try{batch.data.resize(capacity*2);}
    catch(const std::bad_alloc&){cache_disabled=true;}
   }
   if(!cache_disabled){
    batch.data.swap(items);
    batch.secondary=secondary;batch.count=n;
    active=batch.data.data();
   }
  }
  ready=ranges.start(this,execute,n,budget);
 }
 const VertexTransform* get(unsigned index,bool second){
  if(index>=count||(second&&!secondary[index]))return nullptr;
  if(index>=ready){ranges.join();ready=count;}
  else if(ready<count)++early;
  return &active[2*index+unsigned(second)];
 }
};
}
#endif

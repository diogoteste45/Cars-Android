#pragma once
#include "parallel_ranges.hpp"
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
  for(unsigned i=0;i<4;++i){
   cars_x87_store(c,output.data(),4*i,4);
   cars_x87_pop(c);
  }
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
   for(unsigned j=0;j<3;++j){
    auto product=[&](unsigned row){
     return extF80_mul(f32_to_extF80(float32_t{normal[row]}),
                       f32_to_extF80(float32_t{matrix[row*4+j]}));
    };
    auto a=product(0),b=product(1),last=product(2);
    c.x87[(c.x87_top+2+j)&7]=last;
    c.x87[(c.x87_top+5+j)&7]=extF80_add(extF80_add(a,b),last);
   }
   cars_x87_raise(c,scope.exceptions());
  }
  c.x87_top=(c.x87_top+5)&7;
  for(unsigned j=0;j<3;++j)c.x87_used|=1u<<((c.x87_top+j)&7);
  for(unsigned j=0;j<3;++j){
   cars_x87_store(c,output.data(),16+j*4,4);
   cars_x87_pop(c);
  }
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
}
#endif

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
  // Directions use the linear 3 x 3 portion without translation.
  for(unsigned row=0;row<3;++row){
   const auto a=cars_x87_load(c,v,12+row*4,4);
   for(unsigned j=0;j<3;++j){
    cars_x87_push(c,a);
    cars_x87_binary(c,0,cars_x87_load(c,m,row*16+j*4,4),CarsX87Op::mul);
   }
   cars_x87_exchange(c,2);
   if(row)for(unsigned j=0;j<3;++j){
    cars_x87_binary(c,3,cars_x87_get(c,0),CarsX87Op::add);
    cars_x87_pop(c);
   }
  }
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

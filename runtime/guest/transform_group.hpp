#pragma once
// Group the four columns of an affine transform. The caller must establish
// the exact instruction order and an empty x87 stack. The stores remain in
// the interpreter, so aliasing and the final store rounding are unchanged.
#if defined(CARS_SOFTFLOAT)
// The caller has excluded infinities, NaNs and subnormals. A product
// needs at most 48 significant bits and is exact in binary64. The x87
// exponent is wider, so only 24-bit precision can require rounding here.
// Intermediate C1 is overwritten by a subsequent addition or store.
inline CarsX87Value cars_affine_product(std::uint32_t a,std::uint32_t b,
                                       unsigned control){
 const double x=std::bit_cast<float>(a),y=std::bit_cast<float>(b);
 auto bits=std::bit_cast<std::uint64_t>(x*y);
 const auto sign=std::uint16_t((bits>>48)&0x8000u);
 if(!(bits<<1))return cars_x87_from_raw(0,sign);
 if((control&0x300u)==0){
  constexpr auto unit=std::uint64_t{1}<<29;
  const auto rem=bits&(unit-1);
  if(rem){
   softfloat_exceptionFlags|=softfloat_flag_inexact;
   const unsigned mode=(control>>10)&3;
   bool up=mode==0?(rem>unit/2||(rem==unit/2&&(bits&unit))):
           mode==1?sign!=0:mode==2&&sign==0;
   bits=(bits&~(unit-1))+(up?unit:0);
  }
 }
 const auto exp=unsigned((bits>>52)&2047u)+16383u-1023u;
 return cars_x87_from_raw((bits<<11)|(std::uint64_t{1}<<63),std::uint16_t(sign|exp));
}

inline bool cars_affine_group(X86Context& c,const std::uint8_t* xyz,const std::uint8_t* matrix){
 if(c.x87_used||(c.x87_control&63)!=63)return false;
 std::uint32_t raw[19];
 std::memcpy(raw,xyz,12);
 std::memcpy(raw+3,matrix,64);
 for(auto bits:raw){
  const auto magnitude=bits&0x7fffffffu;
  if(magnitude>=0x7f800000u||(magnitude&&magnitude<0x800000u))return false;
 }
 // Finite normal binary32 inputs and zero cannot overflow or underflow
 // extended exponents here. Keep guest precision and rounding at each op.
 CarsX87Host scope(c);
 CarsX87Value out[4],last[4];
 for(unsigned i=0;i<4;++i){
  auto product=[&](unsigned row){
   return cars_affine_product(raw[row],raw[3+row*4+i],c.x87_control);
  };
  const auto a=product(0),b=product(1);
  last[i]=product(2);
  out[i]=extF80_add(extF80_add(a,b),last[i]);
  if(i<3)out[i]=extF80_add(out[i],f32_to_extF80(float32_t{raw[15+i]}));
 }
 // Exception bits accumulate. Only the final arithmetic result controls C1.
 cars_x87_raise(c,scope.exceptions());
 softfloat_exceptionFlags=0;
 const auto offset=f32_to_extF80(float32_t{raw[18]});
 out[3]=cars_x87_soft_value(c,[&]{return extF80_add(out[3],offset);});
 for(unsigned i=0;i<4;++i)c.x87[(c.x87_top+i)&7]=last[i];
 c.x87[(c.x87_top+3)&7]=offset;
 c.x87_top=(c.x87_top+4)&7;
 for(unsigned i=0;i<4;++i)cars_x87_set(c,i,out[i]);
 return true;
}
#endif

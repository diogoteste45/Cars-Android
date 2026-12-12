#pragma once
// Group the four columns of an affine transform. The caller must establish
// the exact instruction order and an empty x87 stack. The stores remain in
// the interpreter, so aliasing and the final store rounding are unchanged.
#if defined(CARS_SOFTFLOAT)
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
 CarsX87Value v[3],out[4],last[4];
 for(unsigned i=0;i<3;++i)v[i]=f32_to_extF80(float32_t{raw[i]});
 for(unsigned i=0;i<4;++i){
  auto load=[&](unsigned row){return f32_to_extF80(float32_t{raw[3+row*4+i]});};
  const auto a=extF80_mul(v[0],load(0)),b=extF80_mul(v[1],load(1));
  last[i]=extF80_mul(v[2],load(2));
  out[i]=extF80_add(extF80_add(a,b),last[i]);
  if(i<3)out[i]=extF80_add(out[i],load(3));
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

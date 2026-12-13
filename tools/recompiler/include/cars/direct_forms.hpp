#pragma once
#include <Zydis/Zydis.h>
#include <string>
#include <string_view>
#include <cstdint>
#include <optional>
namespace cars::direct {
inline std::optional<unsigned> flat_segment_selector(ZydisRegister reg) {
 switch(reg) {
  case ZYDIS_REGISTER_CS: return 8;
  case ZYDIS_REGISTER_SS:
  case ZYDIS_REGISTER_DS:
  case ZYDIS_REGISTER_ES: return 16;
  case ZYDIS_REGISTER_FS: return 24;
  case ZYDIS_REGISTER_GS: return 0;
  default: return {};
 }
}
inline bool gpr(ZydisRegister r){
 return (r>=ZYDIS_REGISTER_EAX&&r<=ZYDIS_REGISTER_EDI)||(r>=ZYDIS_REGISTER_AX&&r<=ZYDIS_REGISTER_DI)||
 (r>=ZYDIS_REGISTER_AL&&r<=ZYDIS_REGISTER_BH);
}
inline bool mem(const ZydisDecodedOperand& o,bool segment=true){
 return (o.mem.base==ZYDIS_REGISTER_NONE||gpr(o.mem.base))&&
 (o.mem.index==ZYDIS_REGISTER_NONE||gpr(o.mem.index))&&(!segment||
 o.mem.segment==ZYDIS_REGISTER_NONE||o.mem.segment==ZYDIS_REGISTER_FS||o.mem.segment==ZYDIS_REGISTER_CS||
 o.mem.segment==ZYDIS_REGISTER_DS||o.mem.segment==ZYDIS_REGISTER_ES||o.mem.segment==ZYDIS_REGISTER_SS);
}
inline bool data(const ZydisDecodedOperand& o,bool write=false){
 if(o.type==ZYDIS_OPERAND_TYPE_IMMEDIATE)return !write;
 if(o.size!=8&&o.size!=16&&o.size!=32)return false;
 if(o.type==ZYDIS_OPERAND_TYPE_REGISTER)return gpr(o.reg.value);
 return o.type==ZYDIS_OPERAND_TYPE_MEMORY&&mem(o);
}

inline bool mmreg(const ZydisDecodedOperand& o){return o.type==ZYDIS_OPERAND_TYPE_REGISTER&&o.reg.value>=ZYDIS_REGISTER_MM0&&o.reg.value<=ZYDIS_REGISTER_MM7;}
inline bool mmemory(const ZydisDecodedOperand& o,unsigned n){return o.type==ZYDIS_OPERAND_TYPE_MEMORY&&o.size==n&&mem(o);}
inline bool mmx_binary_name(std::string_view m){return std::string_view("|punpcklbw|punpcklwd|punpckldq|punpckhbw|punpckhwd|punpckhdq|pand|pandn|por|pxor|paddb|paddw|paddd|psubb|psubw|psubd|pcmpeqb|pcmpeqw|pcmpeqd|pcmpgtb|pcmpgtw|pcmpgtd|pmullw|pmulhw|pmaddwd|paddsb|paddsw|psubsb|psubsw|paddusb|paddusw|psubusb|psubusw|packsswb|packssdw|packuswb|").find("|"+std::string(m)+"|")!=std::string_view::npos;}
inline bool mmx_shift_name(std::string_view m){return std::string_view("|psllw|pslld|psllq|psrlw|psrld|psrlq|psraw|psrad|").find("|"+std::string(m)+"|")!=std::string_view::npos;}
inline bool mmx_supported(const ZydisDecodedInstruction& i,const ZydisDecodedOperand* o){
 if(i.address_width!=32||(i.attributes&(ZYDIS_ATTRIB_HAS_LOCK|ZYDIS_ATTRIB_HAS_REP|ZYDIS_ATTRIB_HAS_REPE|ZYDIS_ATTRIB_HAS_REPNE)))return false;
 const std::string_view m=ZydisMnemonicGetString(i.mnemonic);
 if(m=="emms")return i.operand_count_visible==0;
 if(i.operand_count_visible!=2)return false;
 if(m=="movq")return (mmreg(o[0])&&(mmreg(o[1])||mmemory(o[1],64)))||(mmemory(o[0],64)&&mmreg(o[1]));
 if(m=="movd"){
  auto r32=[](const ZydisDecodedOperand& p){return p.type==ZYDIS_OPERAND_TYPE_REGISTER&&p.reg.value>=ZYDIS_REGISTER_EAX&&p.reg.value<=ZYDIS_REGISTER_EDI;};
  return (mmreg(o[0])&&(r32(o[1])||mmemory(o[1],32)))||((r32(o[0])||mmemory(o[0],32))&&mmreg(o[1]));
 }
 if(!mmreg(o[0]))return false;
 if(mmx_shift_name(m))return o[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE||mmreg(o[1])||mmemory(o[1],64);
 return mmx_binary_name(m)&&(mmreg(o[1])||mmemory(o[1],64)||
  ((m=="punpcklbw"||m=="punpcklwd"||m=="punpckldq")&&mmemory(o[1],32)));
}

#define CARS_SSE_BINARY_FORMS(X) \
 X(addss, ADDSS, 4) \
 X(subss, SUBSS, 4) \
 X(mulss, MULSS, 4) \
 X(divss, DIVSS, 4) \
 X(minss, MINSS, 4) \
 X(maxss, MAXSS, 4) \
 X(sqrtss, SQRTSS, 4) \
 X(cvtsi2ss, CVTSI2SS, 4) \
 X(cvtsi2sd, CVTSI2SD, 4) \
 X(cvtss2sd, CVTSS2SD, 4) \
 X(addsd, ADDSD, 8) \
 X(mulsd, MULSD, 8) \
 X(subsd, SUBSD, 8) \
 X(divsd, DIVSD, 8) \
 X(cvtsd2ss, CVTSD2SS, 8) \
 X(cvtdq2pd, CVTDQ2PD, 8) \
 X(mulps, MULPS, 16) \
 X(addps, ADDPS, 16) \
 X(subps, SUBPS, 16) \
 X(xorps, XORPS, 16) \
 X(andps, ANDPS, 16) \
 X(orps, ORPS, 16) \
 X(andnps, ANDNPS, 16) \
 X(pxor, PXOR, 16) \
 X(paddd, PADDD, 16) \
 X(unpcklps, UNPCKLPS, 16) \
 X(unpckhps, UNPCKHPS, 16) \
 X(andpd, ANDPD, 16) \
 X(orpd, ORPD, 16) \
 X(xorpd, XORPD, 16) \
 X(andnpd, ANDNPD, 16) \
 X(mulpd, MULPD, 16) \
 X(addpd, ADDPD, 16) \
 X(subpd, SUBPD, 16) \
 X(divpd, DIVPD, 16) \
 X(pcmpeqd, PCMPEQD, 16) \
 X(psubd, PSUBD, 16) \
 X(psubq, PSUBQ, 16) \
 X(pmaxsw, PMAXSW, 16) \
 X(paddb, PADDB, 16) \
 X(psubb, PSUBB, 16) \
 X(pcmpeqb, PCMPEQB, 16) \
 X(pcmpeqw, PCMPEQW, 16) \
 X(unpcklpd, UNPCKLPD, 16) \
 X(unpckhpd, UNPCKHPD, 16)
inline unsigned sse_binary_width(ZydisMnemonic m){
 switch(m){
#define CARS_SSE_WIDTH(name, mnemonic, bytes) case ZYDIS_MNEMONIC_##mnemonic:return bytes;
 CARS_SSE_BINARY_FORMS(CARS_SSE_WIDTH)
#undef CARS_SSE_WIDTH
 default:return 0;
 }
}
inline bool xmm(const ZydisDecodedOperand& o){
 return o.type==ZYDIS_OPERAND_TYPE_REGISTER&&o.reg.value>=ZYDIS_REGISTER_XMM0&&o.reg.value<=ZYDIS_REGISTER_XMM7;
}
inline bool vector_mem(const ZydisDecodedOperand& o,unsigned n){
 return o.type==ZYDIS_OPERAND_TYPE_MEMORY&&o.size==n*8&&mem(o);
}
inline bool r32(const ZydisDecodedOperand& o){
 return o.type==ZYDIS_OPERAND_TYPE_REGISTER&&o.reg.value>=ZYDIS_REGISTER_EAX&&o.reg.value<=ZYDIS_REGISTER_EDI;
}
struct SseMove {unsigned bytes{}, lane{};bool aligned{},half{},scalar{};};
inline SseMove sse_move(ZydisMnemonic m){
 switch(m){
 case ZYDIS_MNEMONIC_MOVAPS:case ZYDIS_MNEMONIC_MOVAPD:case ZYDIS_MNEMONIC_MOVDQA:return {16,0,true};
 case ZYDIS_MNEMONIC_MOVUPS:case ZYDIS_MNEMONIC_MOVUPD:case ZYDIS_MNEMONIC_MOVDQU:return {16};
 case ZYDIS_MNEMONIC_MOVSS:return {4,0,false,false,true};
 case ZYDIS_MNEMONIC_MOVSD:return {8,0,false,false,true};
 case ZYDIS_MNEMONIC_MOVLPS:case ZYDIS_MNEMONIC_MOVLPD:return {8,0,false,true};
 case ZYDIS_MNEMONIC_MOVHPS:case ZYDIS_MNEMONIC_MOVHPD:return {8,2,false,true};
 case ZYDIS_MNEMONIC_MOVD:return {4};
 case ZYDIS_MNEMONIC_MOVQ:return {8};
 default:return {};
 }
}
inline bool sse_supported(const ZydisDecodedInstruction& i,const ZydisDecodedOperand* o){
 const auto n=i.operand_count_visible;
 const auto m=i.mnemonic;
 const auto src=[&](unsigned bytes){return xmm(o[1])||vector_mem(o[1],bytes);};
 if(n==1&&(m==ZYDIS_MNEMONIC_LDMXCSR||m==ZYDIS_MNEMONIC_STMXCSR))return vector_mem(o[0],4);
 if(n<2)return false;
 if(const auto mv=sse_move(m);mv.bytes){
  if(xmm(o[0]))return mv.half?vector_mem(o[1],mv.bytes):
   src(mv.bytes)||(m==ZYDIS_MNEMONIC_MOVD&&r32(o[1]));
  return xmm(o[1])&&(vector_mem(o[0],mv.bytes)||(m==ZYDIS_MNEMONIC_MOVD&&r32(o[0])));
 }
 switch(m){
 case ZYDIS_MNEMONIC_MOVHLPS:case ZYDIS_MNEMONIC_MOVLHPS:return n==2&&xmm(o[0])&&xmm(o[1]);
 case ZYDIS_MNEMONIC_CVTTSS2SI:case ZYDIS_MNEMONIC_CVTSS2SI:return n==2&&r32(o[0])&&src(4);
 case ZYDIS_MNEMONIC_CVTTSD2SI:case ZYDIS_MNEMONIC_CVTSD2SI:return n==2&&r32(o[0])&&src(8);
 case ZYDIS_MNEMONIC_COMISS:case ZYDIS_MNEMONIC_UCOMISS:return n==2&&xmm(o[0])&&src(4);
 case ZYDIS_MNEMONIC_COMISD:case ZYDIS_MNEMONIC_UCOMISD:return n==2&&xmm(o[0])&&src(8);
 case ZYDIS_MNEMONIC_SHUFPS:case ZYDIS_MNEMONIC_PSHUFD:case ZYDIS_MNEMONIC_CMPPS:case ZYDIS_MNEMONIC_CMPPD:
  return n==3&&xmm(o[0])&&src(16)&&o[2].type==ZYDIS_OPERAND_TYPE_IMMEDIATE;
 case ZYDIS_MNEMONIC_CMPSS:return n==3&&xmm(o[0])&&src(4)&&o[2].type==ZYDIS_OPERAND_TYPE_IMMEDIATE;
 case ZYDIS_MNEMONIC_PMOVMSKB:return n==2&&r32(o[0])&&xmm(o[1]);
 default:
  if(n!=2||!xmm(o[0]))return false;
  if(m==ZYDIS_MNEMONIC_CVTSI2SS||m==ZYDIS_MNEMONIC_CVTSI2SD)return r32(o[1])||vector_mem(o[1],4);
  const auto bytes=sse_binary_width(m);return bytes&&src(bytes);
 }
}
inline bool st(const ZydisDecodedOperand& o){
 return o.type==ZYDIS_OPERAND_TYPE_REGISTER&&o.reg.value>=ZYDIS_REGISTER_ST0&&o.reg.value<=ZYDIS_REGISTER_ST7;
}
inline bool x87_supported(const ZydisDecodedInstruction& i,const ZydisDecodedOperand* o){
 const auto n=i.operand_count_visible;
 const auto fp=[&]{return vector_mem(o[0],4)||vector_mem(o[0],8);};
 const auto integer=[&]{return vector_mem(o[0],2)||vector_mem(o[0],4);};
 switch(i.mnemonic){
 case ZYDIS_MNEMONIC_FLD:case ZYDIS_MNEMONIC_FSTP:return n==1&&(st(o[0])||fp()||vector_mem(o[0],10));
 case ZYDIS_MNEMONIC_FST:return n==1&&(st(o[0])||fp());
 case ZYDIS_MNEMONIC_FILD:case ZYDIS_MNEMONIC_FISTP:return n==1&&(integer()||vector_mem(o[0],8));
 case ZYDIS_MNEMONIC_FLDCW:case ZYDIS_MNEMONIC_FNSTCW:return n==1&&vector_mem(o[0],2);
 case ZYDIS_MNEMONIC_FNSTSW:return n==1&&(vector_mem(o[0],2)||
  (o[0].type==ZYDIS_OPERAND_TYPE_REGISTER&&o[0].reg.value==ZYDIS_REGISTER_AX));
 case ZYDIS_MNEMONIC_FADD:case ZYDIS_MNEMONIC_FSUB:case ZYDIS_MNEMONIC_FSUBR:
 case ZYDIS_MNEMONIC_FMUL:case ZYDIS_MNEMONIC_FDIV:case ZYDIS_MNEMONIC_FDIVR:
  return (n==1&&(fp()||st(o[0])))||(n==2&&st(o[0])&&st(o[1]));
 case ZYDIS_MNEMONIC_FADDP:case ZYDIS_MNEMONIC_FSUBP:case ZYDIS_MNEMONIC_FSUBRP:
 case ZYDIS_MNEMONIC_FMULP:case ZYDIS_MNEMONIC_FDIVP:case ZYDIS_MNEMONIC_FDIVRP:
  return (n==1&&st(o[0]))||(n==2&&st(o[0])&&st(o[1]));
 case ZYDIS_MNEMONIC_FIADD:case ZYDIS_MNEMONIC_FISUB:case ZYDIS_MNEMONIC_FISUBR:
 case ZYDIS_MNEMONIC_FIMUL:case ZYDIS_MNEMONIC_FIDIV:case ZYDIS_MNEMONIC_FIDIVR:
 case ZYDIS_MNEMONIC_FICOM:case ZYDIS_MNEMONIC_FICOMP:return n==1&&integer();
 case ZYDIS_MNEMONIC_FCOM:case ZYDIS_MNEMONIC_FCOMP:return n==1&&(fp()||st(o[0]));
 case ZYDIS_MNEMONIC_FUCOM:case ZYDIS_MNEMONIC_FUCOMP:return n==1&&st(o[0]);
 case ZYDIS_MNEMONIC_FFREE:case ZYDIS_MNEMONIC_FFREEP:return n==1&&st(o[0]);
 case ZYDIS_MNEMONIC_FCOMIP:case ZYDIS_MNEMONIC_FUCOMIP:case ZYDIS_MNEMONIC_FXCH:
  return n>=1&&st(o[n-1]);
 case ZYDIS_MNEMONIC_FCOMPP:case ZYDIS_MNEMONIC_FUCOMPP:
 case ZYDIS_MNEMONIC_FLD1:case ZYDIS_MNEMONIC_FLDZ:case ZYDIS_MNEMONIC_FLDPI:case ZYDIS_MNEMONIC_FLDLG2:
 case ZYDIS_MNEMONIC_FPREM:case ZYDIS_MNEMONIC_FPREM1:
 case ZYDIS_MNEMONIC_FINCSTP:case ZYDIS_MNEMONIC_FDECSTP:
 case ZYDIS_MNEMONIC_FSQRT:case ZYDIS_MNEMONIC_FCHS:case ZYDIS_MNEMONIC_FABS:case ZYDIS_MNEMONIC_FXAM:
 case ZYDIS_MNEMONIC_FNINIT:case ZYDIS_MNEMONIC_FNCLEX:case ZYDIS_MNEMONIC_FWAIT:case ZYDIS_MNEMONIC_FNOP:
 case ZYDIS_MNEMONIC_FRNDINT:case ZYDIS_MNEMONIC_FSCALE:case ZYDIS_MNEMONIC_FSIN:case ZYDIS_MNEMONIC_FCOS:
 case ZYDIS_MNEMONIC_FPTAN:case ZYDIS_MNEMONIC_FPATAN:case ZYDIS_MNEMONIC_F2XM1:case ZYDIS_MNEMONIC_FYL2X:return n==0;
 default:return false;
 }
}
inline bool lockable(ZydisMnemonic m){
 switch(m){
 case ZYDIS_MNEMONIC_INC:case ZYDIS_MNEMONIC_DEC:case ZYDIS_MNEMONIC_NEG:case ZYDIS_MNEMONIC_NOT:
 case ZYDIS_MNEMONIC_ADD:case ZYDIS_MNEMONIC_ADC:case ZYDIS_MNEMONIC_SUB:case ZYDIS_MNEMONIC_SBB:
 case ZYDIS_MNEMONIC_AND:case ZYDIS_MNEMONIC_OR:case ZYDIS_MNEMONIC_XOR:
 case ZYDIS_MNEMONIC_XADD:case ZYDIS_MNEMONIC_CMPXCHG:case ZYDIS_MNEMONIC_XCHG:return true;
 default:return false;
 }
}
inline bool string_op(const ZydisDecodedInstruction& i){
 return i.address_width==32&&i.meta.category==ZYDIS_CATEGORY_STRINGOP&&
  !(i.attributes&(ZYDIS_ATTRIB_HAS_LOCK|ZYDIS_ATTRIB_HAS_SEGMENT_GS));
}
inline ZydisMnemonic flag_condition(ZydisMnemonic m){
 switch(m){
 case ZYDIS_MNEMONIC_CMOVB:case ZYDIS_MNEMONIC_SETB:return ZYDIS_MNEMONIC_JB;
 case ZYDIS_MNEMONIC_CMOVBE:case ZYDIS_MNEMONIC_SETBE:return ZYDIS_MNEMONIC_JBE;
 case ZYDIS_MNEMONIC_CMOVL:case ZYDIS_MNEMONIC_SETL:return ZYDIS_MNEMONIC_JL;
 case ZYDIS_MNEMONIC_CMOVLE:case ZYDIS_MNEMONIC_SETLE:return ZYDIS_MNEMONIC_JLE;
 case ZYDIS_MNEMONIC_CMOVNB:case ZYDIS_MNEMONIC_SETNB:return ZYDIS_MNEMONIC_JNB;
 case ZYDIS_MNEMONIC_CMOVNBE:case ZYDIS_MNEMONIC_SETNBE:return ZYDIS_MNEMONIC_JNBE;
 case ZYDIS_MNEMONIC_CMOVNL:case ZYDIS_MNEMONIC_SETNL:return ZYDIS_MNEMONIC_JNL;
 case ZYDIS_MNEMONIC_CMOVNLE:case ZYDIS_MNEMONIC_SETNLE:return ZYDIS_MNEMONIC_JNLE;
 case ZYDIS_MNEMONIC_CMOVNO:case ZYDIS_MNEMONIC_SETNO:return ZYDIS_MNEMONIC_JNO;
 case ZYDIS_MNEMONIC_CMOVNP:case ZYDIS_MNEMONIC_SETNP:return ZYDIS_MNEMONIC_JNP;
 case ZYDIS_MNEMONIC_CMOVNS:case ZYDIS_MNEMONIC_SETNS:return ZYDIS_MNEMONIC_JNS;
 case ZYDIS_MNEMONIC_CMOVNZ:case ZYDIS_MNEMONIC_SETNZ:return ZYDIS_MNEMONIC_JNZ;
 case ZYDIS_MNEMONIC_CMOVO:case ZYDIS_MNEMONIC_SETO:return ZYDIS_MNEMONIC_JO;
 case ZYDIS_MNEMONIC_CMOVP:case ZYDIS_MNEMONIC_SETP:return ZYDIS_MNEMONIC_JP;
 case ZYDIS_MNEMONIC_CMOVS:case ZYDIS_MNEMONIC_SETS:return ZYDIS_MNEMONIC_JS;
 case ZYDIS_MNEMONIC_CMOVZ:case ZYDIS_MNEMONIC_SETZ:return ZYDIS_MNEMONIC_JZ;
 default:return ZYDIS_MNEMONIC_INVALID;
 }
}
inline bool supported(const ZydisDecodedInstruction& i,const ZydisDecodedOperand* o){
 if(mmx_supported(i,o)||string_op(i))return true;
 if(i.address_width!=32||(i.attributes&(ZYDIS_ATTRIB_HAS_REP|ZYDIS_ATTRIB_HAS_REPE|ZYDIS_ATTRIB_HAS_REPNE)))return false;
 const auto n=i.operand_count_visible;
 if((i.attributes&ZYDIS_ATTRIB_HAS_LOCK)&&(!n||o[0].type!=ZYDIS_OPERAND_TYPE_MEMORY||!lockable(i.mnemonic)))return false;
 if(flag_condition(i.mnemonic)!=ZYDIS_MNEMONIC_INVALID){
  if(n==1)return o[0].size==8&&data(o[0],true);
  return n==2&&o[0].type==ZYDIS_OPERAND_TYPE_REGISTER&&(o[0].size==16||o[0].size==32)&&data(o[0],true)&&data(o[1]);
 }
 if(sse_supported(i,o)||x87_supported(i,o))return true;
 const auto target=[&]{return n==1&&((o[0].type==ZYDIS_OPERAND_TYPE_IMMEDIATE&&o[0].imm.is_relative)||(o[0].size==32&&data(o[0])));};
 switch(i.mnemonic){
 case ZYDIS_MNEMONIC_CWDE:case ZYDIS_MNEMONIC_CBW:case ZYDIS_MNEMONIC_CWD:case ZYDIS_MNEMONIC_CDQ:return n==0;
 case ZYDIS_MNEMONIC_NOP:return true;
 case ZYDIS_MNEMONIC_CLC:case ZYDIS_MNEMONIC_STC:case ZYDIS_MNEMONIC_CMC:case ZYDIS_MNEMONIC_CLD:case ZYDIS_MNEMONIC_STD:return n==0;
 case ZYDIS_MNEMONIC_BSF:case ZYDIS_MNEMONIC_BSR:
  return n==2&&o[0].type==ZYDIS_OPERAND_TYPE_REGISTER&&data(o[0],true)&&data(o[1],true);
 case ZYDIS_MNEMONIC_BT:case ZYDIS_MNEMONIC_BTS:case ZYDIS_MNEMONIC_BTR:case ZYDIS_MNEMONIC_BTC:
  return n==2&&(o[0].size==16||o[0].size==32)&&data(o[0],true)&&data(o[1]);
 case ZYDIS_MNEMONIC_BSWAP:
  return n==1&&o[0].size==32&&o[0].type==ZYDIS_OPERAND_TYPE_REGISTER&&data(o[0],true);
 case ZYDIS_MNEMONIC_PUSHA:case ZYDIS_MNEMONIC_PUSHAD:case ZYDIS_MNEMONIC_POPA:case ZYDIS_MNEMONIC_POPAD:
 case ZYDIS_MNEMONIC_XLAT:case ZYDIS_MNEMONIC_SALC:
 case ZYDIS_MNEMONIC_CPUID:case ZYDIS_MNEMONIC_RDTSC:
 case ZYDIS_MNEMONIC_PUSHF:case ZYDIS_MNEMONIC_PUSHFD:
 case ZYDIS_MNEMONIC_POPF:case ZYDIS_MNEMONIC_POPFD:
 case ZYDIS_MNEMONIC_LAHF:case ZYDIS_MNEMONIC_SAHF:return n==0;
 case ZYDIS_MNEMONIC_SHL:case ZYDIS_MNEMONIC_SHR:case ZYDIS_MNEMONIC_SAR:
 case ZYDIS_MNEMONIC_ROL:case ZYDIS_MNEMONIC_ROR:case ZYDIS_MNEMONIC_RCL:case ZYDIS_MNEMONIC_RCR:
  return n==2&&data(o[0],true)&&data(o[1]);
 case ZYDIS_MNEMONIC_SHLD:case ZYDIS_MNEMONIC_SHRD:
  return n==3&&data(o[0],true)&&(o[0].size==16||o[0].size==32)&&data(o[1])&&data(o[2]);
 case ZYDIS_MNEMONIC_MUL:case ZYDIS_MNEMONIC_DIV:case ZYDIS_MNEMONIC_IDIV:
  return n==1&&data(o[0],true);
 case ZYDIS_MNEMONIC_IMUL:
  return (n==1&&data(o[0],true))||((n==2||n==3)&&data(o[0],true)&&data(o[1])&&(n==2||data(o[2])));
 case ZYDIS_MNEMONIC_XADD:case ZYDIS_MNEMONIC_CMPXCHG:case ZYDIS_MNEMONIC_XCHG:
  return n==2&&o[0].size==o[1].size&&o[1].type==ZYDIS_OPERAND_TYPE_REGISTER&&data(o[0],true)&&data(o[1],true);
 case ZYDIS_MNEMONIC_MOV:case ZYDIS_MNEMONIC_MOVZX:case ZYDIS_MNEMONIC_MOVSX:
 case ZYDIS_MNEMONIC_ADD:case ZYDIS_MNEMONIC_ADC:case ZYDIS_MNEMONIC_SUB:case ZYDIS_MNEMONIC_SBB:
 case ZYDIS_MNEMONIC_AND:case ZYDIS_MNEMONIC_OR:case ZYDIS_MNEMONIC_XOR:return n==2&&data(o[0],true)&&data(o[1]);
 case ZYDIS_MNEMONIC_CMP:case ZYDIS_MNEMONIC_TEST:return n==2&&data(o[0])&&data(o[1]);
 case ZYDIS_MNEMONIC_LEA:return n==2&&data(o[0],true)&&o[1].type==ZYDIS_OPERAND_TYPE_MEMORY&&mem(o[1],false);
 case ZYDIS_MNEMONIC_INC:case ZYDIS_MNEMONIC_DEC:case ZYDIS_MNEMONIC_NEG:case ZYDIS_MNEMONIC_NOT:return n==1&&data(o[0],true);
 case ZYDIS_MNEMONIC_PUSH:case ZYDIS_MNEMONIC_POP:
  if(n!=1)return false;
  if(o[0].type==ZYDIS_OPERAND_TYPE_REGISTER&&flat_segment_selector(o[0].reg.value))
   return i.operand_width==16||i.operand_width==32;
  return i.operand_width==32&&data(o[0],i.mnemonic==ZYDIS_MNEMONIC_POP);
 case ZYDIS_MNEMONIC_LEAVE:return i.operand_width==32&&n==0;
 case ZYDIS_MNEMONIC_CALL:case ZYDIS_MNEMONIC_JMP:return i.operand_width==32&&target();
 case ZYDIS_MNEMONIC_RET:return i.operand_width==32&&(n==0||(n==1&&o[0].type==ZYDIS_OPERAND_TYPE_IMMEDIATE));
 case ZYDIS_MNEMONIC_JZ:case ZYDIS_MNEMONIC_JNZ:case ZYDIS_MNEMONIC_JB:case ZYDIS_MNEMONIC_JNB:
 case ZYDIS_MNEMONIC_JBE:case ZYDIS_MNEMONIC_JNBE:case ZYDIS_MNEMONIC_JL:case ZYDIS_MNEMONIC_JNL:
 case ZYDIS_MNEMONIC_JLE:case ZYDIS_MNEMONIC_JNLE:case ZYDIS_MNEMONIC_JO:case ZYDIS_MNEMONIC_JNO:
 case ZYDIS_MNEMONIC_JS:case ZYDIS_MNEMONIC_JNS:case ZYDIS_MNEMONIC_JP:case ZYDIS_MNEMONIC_JNP:
 case ZYDIS_MNEMONIC_LOOP:case ZYDIS_MNEMONIC_LOOPE:case ZYDIS_MNEMONIC_LOOPNE:
 case ZYDIS_MNEMONIC_JECXZ:return i.operand_width==32&&target();
 default:return false;
 }
}
inline std::string form(const ZydisDecodedInstruction& i,const ZydisDecodedOperand* o){
 const char* m=ZydisMnemonicGetString(i.mnemonic);
 std::string s=m?m:"unknown";
 s+=":a"+std::to_string(i.address_width)+":o"+std::to_string(i.operand_width);
 if(i.attributes&ZYDIS_ATTRIB_HAS_LOCK)s+=":lock";
 if(i.attributes&ZYDIS_ATTRIB_HAS_REP)s+=":rep";
 if(i.attributes&ZYDIS_ATTRIB_HAS_REPE)s+=":repe";
 if(i.attributes&ZYDIS_ATTRIB_HAS_REPNE)s+=":repne";
 for(unsigned k=0;k<i.operand_count_visible;++k){
  const auto& p=o[k];s+="/";
  switch(p.type){
  case ZYDIS_OPERAND_TYPE_REGISTER:s+="reg"+std::to_string(ZydisRegisterGetClass(p.reg.value));break;
  case ZYDIS_OPERAND_TYPE_MEMORY:s+="mem"+std::to_string(p.mem.segment);break;
  case ZYDIS_OPERAND_TYPE_IMMEDIATE:s+=p.imm.is_relative?"rel":p.imm.is_signed?"simm":"imm";break;
  case ZYDIS_OPERAND_TYPE_POINTER:s+="far";break;
  default:s+="other";break;
  }
  s+=std::to_string(p.size);
 }
 return s;
}
}

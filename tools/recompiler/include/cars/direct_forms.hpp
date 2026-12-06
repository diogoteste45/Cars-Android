#pragma once
#include <Zydis/Zydis.h>
#include <string>
#include <string_view>
#include <cstdint>
namespace cars::direct {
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

inline bool supported(const ZydisDecodedInstruction& i,const ZydisDecodedOperand* o){
 if(mmx_supported(i,o))return true;
 if(i.address_width!=32||(i.attributes&(ZYDIS_ATTRIB_HAS_LOCK|ZYDIS_ATTRIB_HAS_REP|ZYDIS_ATTRIB_HAS_REPE|ZYDIS_ATTRIB_HAS_REPNE)))return false;
 const auto n=i.operand_count_visible;
 const auto target=[&]{return n==1&&((o[0].type==ZYDIS_OPERAND_TYPE_IMMEDIATE&&o[0].imm.is_relative)||(o[0].size==32&&data(o[0])));};
 switch(i.mnemonic){
 case ZYDIS_MNEMONIC_CWDE:case ZYDIS_MNEMONIC_CBW:case ZYDIS_MNEMONIC_CWD:case ZYDIS_MNEMONIC_CDQ:return n==0;
 case ZYDIS_MNEMONIC_NOP:return true;
 case ZYDIS_MNEMONIC_CLC:case ZYDIS_MNEMONIC_STC:case ZYDIS_MNEMONIC_CMC:case ZYDIS_MNEMONIC_CLD:case ZYDIS_MNEMONIC_STD:return n==0;
 case ZYDIS_MNEMONIC_MOV:case ZYDIS_MNEMONIC_MOVZX:case ZYDIS_MNEMONIC_MOVSX:
 case ZYDIS_MNEMONIC_ADD:case ZYDIS_MNEMONIC_ADC:case ZYDIS_MNEMONIC_SUB:case ZYDIS_MNEMONIC_SBB:
 case ZYDIS_MNEMONIC_AND:case ZYDIS_MNEMONIC_OR:case ZYDIS_MNEMONIC_XOR:return n==2&&data(o[0],true)&&data(o[1]);
 case ZYDIS_MNEMONIC_CMP:case ZYDIS_MNEMONIC_TEST:return n==2&&data(o[0])&&data(o[1]);
 case ZYDIS_MNEMONIC_LEA:return n==2&&data(o[0],true)&&o[1].type==ZYDIS_OPERAND_TYPE_MEMORY&&mem(o[1],false);
 case ZYDIS_MNEMONIC_INC:case ZYDIS_MNEMONIC_DEC:case ZYDIS_MNEMONIC_NEG:case ZYDIS_MNEMONIC_NOT:return n==1&&data(o[0],true);
 case ZYDIS_MNEMONIC_PUSH:return i.operand_width==32&&n==1&&data(o[0]);
 case ZYDIS_MNEMONIC_POP:return i.operand_width==32&&n==1&&data(o[0],true);
 case ZYDIS_MNEMONIC_LEAVE:return i.operand_width==32&&n==0;
 case ZYDIS_MNEMONIC_CALL:case ZYDIS_MNEMONIC_JMP:return i.operand_width==32&&target();
 case ZYDIS_MNEMONIC_RET:return i.operand_width==32&&(n==0||(n==1&&o[0].type==ZYDIS_OPERAND_TYPE_IMMEDIATE));
 case ZYDIS_MNEMONIC_JZ:case ZYDIS_MNEMONIC_JNZ:case ZYDIS_MNEMONIC_JB:case ZYDIS_MNEMONIC_JNB:
 case ZYDIS_MNEMONIC_JBE:case ZYDIS_MNEMONIC_JNBE:case ZYDIS_MNEMONIC_JL:case ZYDIS_MNEMONIC_JNL:
 case ZYDIS_MNEMONIC_JLE:case ZYDIS_MNEMONIC_JNLE:case ZYDIS_MNEMONIC_JO:case ZYDIS_MNEMONIC_JNO:
 case ZYDIS_MNEMONIC_JS:case ZYDIS_MNEMONIC_JNS:case ZYDIS_MNEMONIC_JP:case ZYDIS_MNEMONIC_JNP:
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

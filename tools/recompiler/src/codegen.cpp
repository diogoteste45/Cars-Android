#include "cars/codegen.hpp"
#include "cars/direct_forms.hpp"
#include <cstdlib>
#include <Zydis/Zydis.h>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <string_view>
#include <iomanip>
#include <sstream>
#include <stdexcept>
namespace cars {
namespace {
std::string symbol(u32 va) { std::ostringstream s; s<<std::uppercase<<std::hex<<std::setfill('0')<<std::setw(8)<<va; return s.str(); }
const char* reg(ZydisRegister r) {
 switch(r) {case ZYDIS_REGISTER_EAX:return "eax"; case ZYDIS_REGISTER_ECX:return "ecx";case ZYDIS_REGISTER_EDX:return "edx";case ZYDIS_REGISTER_EBX:return "ebx";case ZYDIS_REGISTER_ESP:return "esp";case ZYDIS_REGISTER_EBP:return "ebp";case ZYDIS_REGISTER_ESI:return "esi";case ZYDIS_REGISTER_EDI:return "edi";default:return nullptr;}
}
struct SubReg { const char* base; unsigned width, shift; };
std::optional<SubReg> subreg(ZydisRegister r) {
 switch(r) {
 case ZYDIS_REGISTER_AL:return SubReg{"eax",8,0};case ZYDIS_REGISTER_AH:return SubReg{"eax",8,8};case ZYDIS_REGISTER_AX:return SubReg{"eax",16,0};
 case ZYDIS_REGISTER_BL:return SubReg{"ebx",8,0};case ZYDIS_REGISTER_BH:return SubReg{"ebx",8,8};case ZYDIS_REGISTER_BX:return SubReg{"ebx",16,0};
 case ZYDIS_REGISTER_CL:return SubReg{"ecx",8,0};case ZYDIS_REGISTER_CH:return SubReg{"ecx",8,8};case ZYDIS_REGISTER_CX:return SubReg{"ecx",16,0};
 case ZYDIS_REGISTER_DL:return SubReg{"edx",8,0};case ZYDIS_REGISTER_DH:return SubReg{"edx",8,8};case ZYDIS_REGISTER_DX:return SubReg{"edx",16,0};
 case ZYDIS_REGISTER_SI:return SubReg{"esi",16,0};case ZYDIS_REGISTER_DI:return SubReg{"edi",16,0};case ZYDIS_REGISTER_BP:return SubReg{"ebp",16,0};case ZYDIS_REGISTER_SP:return SubReg{"esp",16,0};
 default:return {};
 }
}
std::string subread(const SubReg& r) {return "((ctx."+std::string(r.base)+" >> "+std::to_string(r.shift)+"u) & "+(r.width==8?"255u)":"65535u)");}
const char* branch_condition(ZydisMnemonic m) {
 switch(m) {
 case ZYDIS_MNEMONIC_JZ:return "ctx.zf";case ZYDIS_MNEMONIC_JNZ:return "!ctx.zf";
 case ZYDIS_MNEMONIC_JB:return "ctx.cf";case ZYDIS_MNEMONIC_JNB:return "!ctx.cf";
 case ZYDIS_MNEMONIC_JBE:return "(ctx.cf || ctx.zf)";case ZYDIS_MNEMONIC_JNBE:return "(!ctx.cf && !ctx.zf)";
 case ZYDIS_MNEMONIC_JL:return "(ctx.sf != ctx.of)";case ZYDIS_MNEMONIC_JNL:return "(ctx.sf == ctx.of)";
 case ZYDIS_MNEMONIC_JLE:return "(ctx.zf || ctx.sf != ctx.of)";case ZYDIS_MNEMONIC_JNLE:return "(!ctx.zf && ctx.sf == ctx.of)";
 case ZYDIS_MNEMONIC_JO:return "ctx.of";case ZYDIS_MNEMONIC_JNO:return "!ctx.of";
 case ZYDIS_MNEMONIC_JS:return "ctx.sf";case ZYDIS_MNEMONIC_JNS:return "!ctx.sf";
 case ZYDIS_MNEMONIC_JP:return "ctx.pf";case ZYDIS_MNEMONIC_JNP:return "!ctx.pf";
 case ZYDIS_MNEMONIC_JECXZ:return "ctx.ecx == 0";
 case ZYDIS_MNEMONIC_LOOP:return "ctx.ecx != 0";
 case ZYDIS_MNEMONIC_LOOPE:return "(ctx.ecx != 0 && ctx.zf)";
 case ZYDIS_MNEMONIC_LOOPNE:return "(ctx.ecx != 0 && !ctx.zf)";
 default:return nullptr;
 }
}
const char* set_condition(ZydisMnemonic m) {
 switch(m) {
 case ZYDIS_MNEMONIC_SETB:return branch_condition(ZYDIS_MNEMONIC_JB);
 case ZYDIS_MNEMONIC_SETBE:return branch_condition(ZYDIS_MNEMONIC_JBE);
 case ZYDIS_MNEMONIC_SETL:return branch_condition(ZYDIS_MNEMONIC_JL);
 case ZYDIS_MNEMONIC_SETLE:return branch_condition(ZYDIS_MNEMONIC_JLE);
 case ZYDIS_MNEMONIC_SETNB:return branch_condition(ZYDIS_MNEMONIC_JNB);
 case ZYDIS_MNEMONIC_SETNBE:return branch_condition(ZYDIS_MNEMONIC_JNBE);
 case ZYDIS_MNEMONIC_SETNL:return branch_condition(ZYDIS_MNEMONIC_JNL);
 case ZYDIS_MNEMONIC_SETNLE:return branch_condition(ZYDIS_MNEMONIC_JNLE);
 case ZYDIS_MNEMONIC_SETNO:return branch_condition(ZYDIS_MNEMONIC_JNO);
 case ZYDIS_MNEMONIC_SETNP:return branch_condition(ZYDIS_MNEMONIC_JNP);
 case ZYDIS_MNEMONIC_SETNS:return branch_condition(ZYDIS_MNEMONIC_JNS);
 case ZYDIS_MNEMONIC_SETNZ:return branch_condition(ZYDIS_MNEMONIC_JNZ);
 case ZYDIS_MNEMONIC_SETO:return branch_condition(ZYDIS_MNEMONIC_JO);
 case ZYDIS_MNEMONIC_SETP:return branch_condition(ZYDIS_MNEMONIC_JP);
 case ZYDIS_MNEMONIC_SETS:return branch_condition(ZYDIS_MNEMONIC_JS);
 case ZYDIS_MNEMONIC_SETZ:return branch_condition(ZYDIS_MNEMONIC_JZ);
 default:return nullptr;
 }
}
const char* cmov_condition(ZydisMnemonic m) {
 switch(m) {
 case ZYDIS_MNEMONIC_CMOVB:return branch_condition(ZYDIS_MNEMONIC_JB);
 case ZYDIS_MNEMONIC_CMOVBE:return branch_condition(ZYDIS_MNEMONIC_JBE);
 case ZYDIS_MNEMONIC_CMOVL:return branch_condition(ZYDIS_MNEMONIC_JL);
 case ZYDIS_MNEMONIC_CMOVLE:return branch_condition(ZYDIS_MNEMONIC_JLE);
 case ZYDIS_MNEMONIC_CMOVNB:return branch_condition(ZYDIS_MNEMONIC_JNB);
 case ZYDIS_MNEMONIC_CMOVNBE:return branch_condition(ZYDIS_MNEMONIC_JNBE);
 case ZYDIS_MNEMONIC_CMOVNL:return branch_condition(ZYDIS_MNEMONIC_JNL);
 case ZYDIS_MNEMONIC_CMOVNLE:return branch_condition(ZYDIS_MNEMONIC_JNLE);
 case ZYDIS_MNEMONIC_CMOVNO:return branch_condition(ZYDIS_MNEMONIC_JNO);
 case ZYDIS_MNEMONIC_CMOVNP:return branch_condition(ZYDIS_MNEMONIC_JNP);
 case ZYDIS_MNEMONIC_CMOVNS:return branch_condition(ZYDIS_MNEMONIC_JNS);
 case ZYDIS_MNEMONIC_CMOVNZ:return branch_condition(ZYDIS_MNEMONIC_JNZ);
 case ZYDIS_MNEMONIC_CMOVO:return branch_condition(ZYDIS_MNEMONIC_JO);
 case ZYDIS_MNEMONIC_CMOVP:return branch_condition(ZYDIS_MNEMONIC_JP);
 case ZYDIS_MNEMONIC_CMOVS:return branch_condition(ZYDIS_MNEMONIC_JS);
 case ZYDIS_MNEMONIC_CMOVZ:return branch_condition(ZYDIS_MNEMONIC_JZ);
 default:return nullptr;
 }
}
std::optional<std::string> mem_address(const ZydisDecodedInstruction& ins,const ZydisDecodedOperand& op,bool wide=false) {
 if(ins.address_width!=32 || op.type!=ZYDIS_OPERAND_TYPE_MEMORY || (op.size!=8 && op.size!=16 && op.size!=32 && !(wide && (op.size==64 || op.size==80 || op.size==128)))) return {};
 const auto& m=op.mem;
 const bool access=ins.mnemonic!=ZYDIS_MNEMONIC_LEA;
 if(access && m.segment!=ZYDIS_REGISTER_DS && m.segment!=ZYDIS_REGISTER_SS &&
    m.segment!=ZYDIS_REGISTER_NONE && m.segment!=ZYDIS_REGISTER_FS) return {};
 std::string result="std::uint32_t("+std::to_string(static_cast<u32>(m.disp.value))+"u";
 if(m.base!=ZYDIS_REGISTER_NONE){auto r=reg(m.base);if(!r)return {};result+=" + ctx."+std::string(r);}
 if(m.index!=ZYDIS_REGISTER_NONE){auto r=reg(m.index);if(!r)return {};result+=" + ctx."+std::string(r)+" * "+std::to_string(m.scale)+"u";}
 if(access && m.segment==ZYDIS_REGISTER_FS) result+=" + cars_fs_base(ctx)";
 return result+")";
}

int xmm(const ZydisDecodedOperand& o) {
 if(o.type!=ZYDIS_OPERAND_TYPE_REGISTER || o.reg.value<ZYDIS_REGISTER_XMM0 || o.reg.value>ZYDIS_REGISTER_XMM7) return -1;
 return int(o.reg.value-ZYDIS_REGISTER_XMM0);
}
bool emit_mmx(std::ostream& out,const ZydisDecodedInstruction& i,const ZydisDecodedOperand* o){
 if(!direct::mmx_supported(i,o))return false;
 std::string m=ZydisMnemonicGetString(i.mnemonic);
 if(m=="emms"){out<<"  cars_mmx_emms(ctx);\n";return true;}
 auto read=[&](const ZydisDecodedOperand& p)->std::string{
  if(direct::mmreg(p))return "cars_mmx_read(ctx,"+std::to_string(p.reg.value-ZYDIS_REGISTER_MM0)+"u)";
  if(p.type==ZYDIS_OPERAND_TYPE_IMMEDIATE)return std::to_string(p.imm.value.u)+"ull";
  if(p.type==ZYDIS_OPERAND_TYPE_REGISTER){if(auto r=reg(p.reg.value))return "ctx."+std::string(r);}
  if(auto addr=mem_address(i,p,true))return "cars_mmx_load(base,"+*addr+","+std::to_string(p.size/8)+"u)";
  return {};
 };
 auto src=read(o[1]);if(src.empty())return false;
 if(direct::mmreg(o[0])){
  const auto dst=unsigned(o[0].reg.value-ZYDIS_REGISTER_MM0);
  if(m=="movq"||m=="movd")out<<"  cars_mmx_write(ctx,"<<dst<<"u,"<<src<<");\n";
  else out<<"  cars_mmx_binary(ctx,"<<dst<<"u,"<<src<<",CarsMmx::"<<m<<");\n";
 }else if(auto a=mem_address(i,o[0],true))out<<"  cars_mmx_enter(ctx); cars_mmx_store(base,"<<*a<<","<<src<<","<<o[0].size/8<<"u);\n";
 else if(auto r=reg(o[0].reg.value))out<<"  cars_mmx_enter(ctx); ctx."<<r<<"=std::uint32_t("<<src<<");\n";
 else return false;
 return true;
}

bool emit_sse(std::ostream& out,const ZydisDecodedInstruction& ins,const ZydisDecodedOperand* ops) {
 const std::string m=ZydisMnemonicGetString(ins.mnemonic);
 if(ins.operand_count_visible==1&&(m=="stmxcsr"||m=="ldmxcsr")&&ops[0].size==32){
  const auto addr=mem_address(ins,ops[0]);if(!addr)return false;
  if(m=="stmxcsr")out<<"  cars_store32(base,"<<*addr<<",ctx.mxcsr);\n";
  else out<<"  {const auto value=cars_load32(base,"<<*addr<<"); if(value&0xffff0000u) throw CarsGuestFault(ctx.eip_atual,0xc0000096u); ctx.mxcsr=value;}\n";
  return true;
 }
 if(ins.operand_count_visible<2) return false;
 if(xmm(ops[0])<0 && xmm(ops[1])<0 && m!="cvttss2si" && m!="cvtss2si" && m!="cvttsd2si" && m!="cvtsd2si") return false;
 const auto d=xmm(ops[0]), x=xmm(ops[1]);
 const auto a=mem_address(ins,ops[0],true), z=mem_address(ins,ops[1],true);
 const auto gd=ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER?reg(ops[0].reg.value):nullptr;
 const auto gs=ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER?reg(ops[1].reg.value):nullptr;
 auto load=[&](unsigned n,bool align=false)->std::string {
  if(x>=0) return "ctx.xmm["+std::to_string(x)+"]";
  if(z && ops[1].size==n*8) return "cars_vec_load(ctx,base,"+*z+","+std::to_string(n)+"u,"+(align?"true":"false")+")";
  if(gs && n==4) return "CarsVec{ctx."+std::string(gs)+",0,0,0}";
  return {};
 };
 if(d>=0&&x>=0&&(m=="movhlps"||m=="movlhps")){out<<"  cars_sse_half_move(ctx.xmm["<<d<<"],ctx.xmm["<<x<<"],"<<(m=="movhlps"?"true":"false")<<");\n";return true;}
 const bool full=m=="movaps"||m=="movups"||m=="movdqa"||m=="movdqu"||m=="movapd"||m=="movupd";
 const bool aligned=m=="movaps"||m=="movdqa"||m=="movapd";
 const bool half=m=="movlps"||m=="movhps"||m=="movlpd"||m=="movhpd";
 const bool scalar=m=="movss"||m=="movsd";
 if(full||half||scalar||m=="movd"||m=="movq") {
  const unsigned n=full?16:(m=="movss"||m=="movd"?4:8);
  if(d>=0) {
   if(half && !z) return false;
   auto v=load(n,aligned); if(v.empty()) return false;
   out<<"  cars_vec_move(ctx.xmm["<<d<<"],"<<v<<","<<n<<"u,"<<((m=="movhps"||m=="movhpd")?2:0)<<"u,"<<((half||(scalar&&x>=0))?"true":"false")<<");\n";
   return true;
  }
  if(x<0) return false;
  if(a && ops[0].size==n*8) {
   out<<"  cars_vec_store(ctx,base,"<<*a<<",ctx.xmm["<<x<<"],"<<n<<"u,"<<((m=="movhps"||m=="movhpd")?2:0)<<"u,"<<(aligned?"true":"false")<<");\n";return true;
  }
  if(gd && m=="movd") {out<<"  ctx."<<gd<<" = ctx.xmm["<<x<<"][0];\n";return true;}
  return false;
 }
 if(m=="cvttss2si"||m=="cvtss2si"||m=="cvttsd2si"||m=="cvtsd2si") {
  if(!gd || ops[0].size!=32) return false;
  const bool dbl=m=="cvttsd2si"||m=="cvtsd2si", trunc=m=="cvttsd2si"||m=="cvttss2si";
  auto v=load(dbl?8:4);if(v.empty())return false;
  out<<"  ctx."<<gd<<" = cars_sse_to_int(ctx,"<<v<<","<<(dbl?"true":"false")<<","<<(trunc?"true":"false")<<");\n";return true;
 }
 if(m=="pmovmskb"&&gd&&x>=0){out<<"  ctx."<<gd<<" = cars_sse_movemask(ctx.xmm["<<x<<"]);\n";return true;}
 if(m=="pextrw"&&gd&&x>=0&&ins.operand_count_visible==3&&ops[2].type==ZYDIS_OPERAND_TYPE_IMMEDIATE) {
  const unsigned lane=ops[2].imm.value.u&7u;out<<"  ctx."<<gd<<" = (ctx.xmm["<<x<<"]["<<lane/2<<"] >> "<<16*(lane%2)<<"u) & 65535u;\n";return true;
 }
 if(d<0) return false;
 if(m=="pinsrw"&&ins.operand_count_visible==3&&ops[2].type==ZYDIS_OPERAND_TYPE_IMMEDIATE) {
  std::string v;if(gs)v="ctx."+std::string(gs);else if(z&&ops[1].size==16)v="cars_load_n(base,"+*z+",2u)";else return false;
  out<<"  cars_sse_insert_word(ctx.xmm["<<d<<"],"<<v<<","<<unsigned(ops[2].imm.value.u&7)<<"u);\n";return true;
 }
 if(m=="pshufd"&&ins.operand_count_visible==3&&ops[2].type==ZYDIS_OPERAND_TYPE_IMMEDIATE) {
  auto v=load(16);if(v.empty())return false;out<<"  cars_sse_shuffle_dwords(ctx.xmm["<<d<<"],"<<v<<","<<unsigned(ops[2].imm.value.u&255)<<"u);\n";return true;
 }
 if(m=="psrlq"||m=="psllq") {
  std::string v;if(ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE)v=std::to_string(ops[1].imm.value.u&255)+"u";else{auto src=load(16);if(src.empty())return false;v="cars_vec_qword("+src+",0)";}
  out<<"  cars_sse_shift_qword(ctx.xmm["<<d<<"],"<<v<<","<<(m=="psrlq"?"true":"false")<<");\n";return true;
 }
 if((m=="cmpps"||m=="cmpss"||m=="cmppd")&&ins.operand_count_visible==3&&ops[2].type==ZYDIS_OPERAND_TYPE_IMMEDIATE){
  auto v=load(m=="cmpss"?4:16);if(v.empty())return false;out<<"  cars_sse_cmpmask(ctx,"<<d<<"u,"<<v<<","<<(m=="cmppd"?2:m=="cmpss"?1:0)<<"u,"<<unsigned(ops[2].imm.value.u&7)<<"u);\n";return true;
 }
 if(m=="comisd"||m=="ucomisd"){
  auto v=load(8);if(v.empty())return false;
  out<<"  cars_sse_compare64(ctx,ctx.xmm["<<d<<"],"<<v<<","<<(m=="comisd"?"true":"false")<<");\n";return true;
 }
 if(m=="comiss"||m=="ucomiss") {
  auto v=load(4);if(v.empty())return false;
  out<<"  cars_sse_compare(ctx,ctx.xmm["<<d<<"],"<<v<<","<<(m=="comiss"?"true":"false")<<");\n";return true;
 }
 if(m=="shufps") {
  auto v=load(16); if(v.empty()||ins.operand_count_visible!=3||ops[2].type!=ZYDIS_OPERAND_TYPE_IMMEDIATE)return false;
  out<<"  cars_sse_shuffle(ctx.xmm["<<d<<"],"<<v<<","<<unsigned(ops[2].imm.value.u&255)<<"u);\n";return true;
 }
 const auto n=cars::direct::sse_binary_width(ins.mnemonic);
 if(!n)return false;
 auto v=load(n);if(v.empty())return false;
 out<<"  cars_sse_binary(ctx,"<<d<<"u,"<<v<<",CarsSse::"<<m<<");\n";return true;
}


bool emit_x87_extra(std::ostream& out,const ZydisDecodedInstruction& ins,const ZydisDecodedOperand* ops) {
 const std::string m=ZydisMnemonicGetString(ins.mnemonic);
 auto st=[](const ZydisDecodedOperand& o)->int{return o.type==ZYDIS_OPERAND_TYPE_REGISTER && o.reg.value>=ZYDIS_REGISTER_ST0 && o.reg.value<=ZYDIS_REGISTER_ST7?int(o.reg.value-ZYDIS_REGISTER_ST0):-1;};
 const auto n=ins.operand_count_visible;
 if(m=="fxam"){out<<"  cars_x87_examine(ctx);\n";return true;}
 const std::string fi="|fiadd|fimul|fisub|fisubr|fidiv|fidivr|ficom|ficomp|";
 if(fi.find("|"+m+"|")!=std::string::npos&&n==1&&(ops[0].size==16||ops[0].size==32)){
  auto address=mem_address(ins,ops[0],true);if(!address)return false;
  const auto v="cars_x87_int_value(cars_load_n(base,"+*address+","+std::to_string(ops[0].size/8)+"u),"+std::to_string(ops[0].size/8)+"u)";
  if(m=="ficom"||m=="ficomp"){out<<"  cars_x87_compare(ctx,"<<v<<");\n";if(m=="ficomp")out<<"  cars_x87_pop(ctx);\n";}
  else out<<"  cars_x87_binary(ctx,0,"<<v<<",CarsX87Op::"<<m.substr(2)<<");\n";return true;
 }
 if(m=="fild"||m=="fistp") {
  if(n!=1 || (ops[0].size!=16&&ops[0].size!=32&&ops[0].size!=64))return false;
  const auto a=mem_address(ins,ops[0],true);if(!a)return false;
  out<<"  cars_x87_"<<m<<"(ctx,base,"<<*a<<","<<ops[0].size/8<<"u);\n";return true;
 }
 if(m=="fchs"||m=="fabs"){out<<"  cars_x87_change_sign(ctx,"<<(m=="fabs"?"true":"false")<<");\n";return true;}
 if(m=="fxch" && n>=1 && st(ops[n-1])>=0){out<<"  cars_x87_exchange(ctx,"<<st(ops[n-1])<<"u);\n";return true;}
 if(m=="fcompp"||m=="fucompp"){out<<"  cars_x87_compare(ctx,cars_x87_get(ctx,1),"<<(m=="fucompp"?"true":"false")<<"); cars_x87_pop(ctx); cars_x87_pop(ctx);\n";return true;}
 if((m=="fcomip"||m=="fucomip")&&n>=1&&st(ops[n-1])>=0){
  out<<"  cars_x87_compare_flags(ctx,"<<st(ops[n-1])<<"u,"<<(m=="fucomip"?"true":"false")<<");\n";return true;
 }
 if((m=="fcom"||m=="fcomp")&&n==1&&st(ops[0])>=0){
  out<<"  cars_x87_compare(ctx,cars_x87_get(ctx,"<<st(ops[0])<<"u));\n";
  if(m=="fcomp")out<<"  cars_x87_pop(ctx);\n";return true;
 }
 const std::string arithmetic="|fadd|fsub|fsubr|fmul|fdiv|fdivr|faddp|fsubp|fsubrp|fmulp|fdivp|fdivrp|";
 if(arithmetic.find("|"+m+"|")!=std::string::npos && n>=1 && st(ops[0])>=0 && (n==1||st(ops[1])>=0)){
  const bool pop=m.ends_with("p");
  const int dst=n==1?(pop?st(ops[0]):0):st(ops[0]);
  const int src=n==1?(pop?0:st(ops[0])):st(ops[1]);
  const auto kind=m.substr(1,m.size()-1-(pop?1:0));
  out<<"  cars_x87_binary(ctx,"<<dst<<"u,cars_x87_get(ctx,"<<src<<"u),CarsX87Op::"<<kind<<");\n";
  if(pop)out<<"  cars_x87_pop(ctx);\n";return true;
 }
 const std::string native="|frndint|fscale|fsin|fcos|fptan|fpatan|f2xm1|fyl2x|";
 if(native.find("|"+m+"|")!=std::string::npos){out<<"  cars_x87_native(ctx,CarsX87Native::"<<m<<");\n";return true;}
 return false;
}


bool emit_alu_extra(std::ostream& out,const ZydisDecodedInstruction& ins,const ZydisDecodedOperand* ops) {
 const std::string m=ZydisMnemonicGetString(ins.mnemonic);
 const auto n=ins.operand_count_visible;
 auto read=[&](const ZydisDecodedOperand& op)->std::string{
  if(op.type==ZYDIS_OPERAND_TYPE_IMMEDIATE)return std::to_string(static_cast<u32>(op.imm.is_signed?op.imm.value.s:op.imm.value.u))+"u";
  if(op.type==ZYDIS_OPERAND_TYPE_REGISTER){if(auto r=reg(op.reg.value))return "ctx."+std::string(r);if(auto r=subreg(op.reg.value))return subread(*r);}
  if(auto a=mem_address(ins,op))return "cars_load_n(base,"+*a+","+std::to_string(op.size/8)+"u)";
  return {};
 };
 auto write=[&](const ZydisDecodedOperand& op,const std::string& value)->bool{
  if(op.type==ZYDIS_OPERAND_TYPE_REGISTER){
   if(auto r=reg(op.reg.value)){out<<"ctx."<<r<<" = "<<value<<"; ";return true;}
   if(auto r=subreg(op.reg.value)){const u32 mask=((1u<<r->width)-1u)<<r->shift;out<<"ctx."<<r->base<<" = (ctx."<<r->base<<" & "<<~mask<<"u) | (("<<value<<" << "<<r->shift<<"u) & "<<mask<<"u); ";return true;}
  }if(auto a=mem_address(ins,op)){out<<"cars_store_n(base,"<<*a<<","<<value<<","<<op.size/8<<"u); ";return true;}return false;
 };
 if(m=="xlat"&&ins.address_width==32){
  // XLAT uses an unsigned AL index and implicit EBX base; flags and
  // upper EAX bits are unchanged. Respect the guest FS segment override.
  std::string address="std::uint32_t(ctx.ebx+(ctx.eax&255u))";
  for(unsigned i=0;i<ins.operand_count;++i)if(ops[i].type==ZYDIS_OPERAND_TYPE_MEMORY){
   const auto segment=ops[i].mem.segment;
   if(segment==ZYDIS_REGISTER_FS)address="std::uint32_t("+address+"+cars_fs_base(ctx))";
   else if(segment!=ZYDIS_REGISTER_DS&&segment!=ZYDIS_REGISTER_NONE&&segment!=ZYDIS_REGISTER_SS&&segment!=ZYDIS_REGISTER_ES&&segment!=ZYDIS_REGISTER_CS)return false;
  }
  out<<"  ctx.eax=(ctx.eax&0xffffff00u)|cars_load_n(base,"<<address<<",1u);\n";return true;
 }
 if(m=="xchg"&&n==2&&ops[0].size==ops[1].size&&
    (ops[0].size==8||ops[0].size==16)&&
    ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER&&ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER&&
    subreg(ops[0].reg.value)&&subreg(ops[1].reg.value)){
  // Snapshot both operands before writing; AL/AH alias the same EAX.
  out<<"  {const auto lhs="<<read(ops[0])<<", rhs="<<read(ops[1])<<"; ";
  write(ops[0],"rhs");write(ops[1],"lhs");out<<"}\n";return true;
 }
 if((m=="bt"||m=="bts"||m=="btr"||m=="btc")&&n==2&&(ops[0].size==16||ops[0].size==32)){
  if(ins.attributes&ZYDIS_ATTRIB_HAS_LOCK)return false; // LOCK bit operations need a separately validated atomic path.
  const unsigned w=ops[0].size;auto bit=read(ops[1]);if(bit.empty())return false;
  const unsigned kind=m=="bt"?0:m=="bts"?1:m=="btr"?2:3;
  if(ops[0].type==ZYDIS_OPERAND_TYPE_MEMORY){
   auto a=mem_address(ins,ops[0]);if(!a)return false;
   out<<"  cars_bit_mem(ctx,base,"<<*a<<","<<bit<<","<<w<<"u,"<<kind<<"u,"<<(ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE?"true":"false")<<");\n";return true;
  }
  auto v=read(ops[0]);if(v.empty()||ops[0].type!=ZYDIS_OPERAND_TYPE_REGISTER)return false;
  out<<"  {const auto value=cars_bit_op(ctx,"<<v<<","<<bit<<","<<w<<"u,"<<kind<<"u); ";if(kind)write(ops[0],"value");out<<"}\n";return true;
 }
 if((m=="imul"||m=="mul"||m=="idiv"||m=="div") && n>=1 && (ops[0].size==8||ops[0].size==16||ops[0].size==32)){
  const auto w=ops[0].size;
  auto v=read(ops[0]);if(v.empty())return false;
  if(n==1){out<<"  cars_muldiv(ctx,"<<v<<","<<w<<"u,"<<(m=="imul"||m=="idiv"?"true":"false")<<","<<(m=="div"||m=="idiv"?"true":"false")<<");\n";return true;}
  if(m!="imul"||n>3||ops[0].type!=ZYDIS_OPERAND_TYPE_REGISTER)return false;
  const auto a=n==2?v:read(ops[1]),z=read(ops[n-1]);if(a.empty()||z.empty())return false;
  out<<"  {const auto value=cars_imul_width(ctx,"<<a<<","<<z<<","<<w<<"u); ";write(ops[0],"value");out<<"}\n";return true;
 }
 if((m=="movzx"||m=="movsx")&&n==2&&ops[0].size==16&&ops[1].size==8&&ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER&&subreg(ops[0].reg.value)){
  auto v=read(ops[1]);if(v.empty())return false;
  out<<"  {const auto value="<<(m=="movsx"?"std::uint32_t(cars_signed(":"(")<<v<<(m=="movsx"?",8u))":")")<<"; ";write(ops[0],"value");out<<"}\n";return true;
 }
 if((m=="shld"||m=="shrd")&&n==3&&(ops[0].size==16||ops[0].size==32)){
  auto a=read(ops[0]),z=read(ops[1]),count=read(ops[2]);if(a.empty()||z.empty()||count.empty())return false;
  out<<"  {const auto value=cars_double_shift(ctx,"<<a<<","<<z<<","<<count<<","<<ops[0].size<<"u,"<<(m=="shrd"?"true":"false")<<"); ";write(ops[0],"value");out<<"}\n";return true;
 }
 return false;
}

}
using cars::direct::flat_segment_selector;

GenerateSummary generate_cpp(const Pe& pe,const Analysis& a,const std::filesystem::path& dir) {
 if(!a.complete) throw std::runtime_error("Análise incompleta: aumente o limite antes de gerar código");
 std::filesystem::create_directories(dir);
 std::ofstream h(dir/"cars_runtime.hpp"); if(!h)throw std::runtime_error("Falha ao criar cabeçalho gerado");
 h << R"CARS(#pragma once
#include <cstdint>
#include <atomic>
#include <algorithm>
#include <array>
#include <bit>
#include <cfenv>
#include <cmath>
#include <cstring>
#include <limits>
#include <thread>
#include <chrono>
#include <stdexcept>
#include <string>
#include <vector>
#include <memory>
#if defined(__x86_64__) || defined(_M_X64)
#include <xmmintrin.h>
#include <emmintrin.h>
#endif
#if defined(CARS_SOFTFLOAT)
extern "C" {
#include <softfloat.h>
}
using CarsX87Value=extFloat80_t;
#else
using CarsX87Value=long double;
#endif
struct X86Context;
using X86Handler = void (*)(X86Context&, std::uint8_t*);
struct X86Dispatch {
#if defined(CARS_HOST_MIXED) && !defined(__ANDROID__)
 std::vector<std::pair<std::uint32_t,std::uint64_t>> diagnostic_regions;
#endif
 X86Handler direct_fallback{}; // Optional runtime-owned, PE-verified interpreter.
 // Immutable mappings established before the first guest thread starts.
 std::array<std::pair<std::uint64_t,std::uint64_t>,8> permanent{};
 std::vector<std::pair<std::uint32_t,std::uint64_t>> executable; std::vector<std::unique_ptr<X86Handler[]>> pages = std::vector<std::unique_ptr<X86Handler[]>>(1u<<20);
 X86Handler collect_aot_gap{}; };
struct X86Context { void (*checkpoint)(X86Context&){}; void* checkpoint_user{}; X86Dispatch* dispatch{}; void (*observe_icall)(const X86Context&, std::uint32_t){};
                    bool (*memory_mapped)(void*,std::uint32_t,std::size_t){}; void* memory_user{};
                    void (*observe_edge)(const X86Context&,std::uint32_t,unsigned){};
                    void (*observe_missing)(const X86Context&, const std::uint8_t*, std::uint32_t){};
                    void (*observe_return)(const X86Context&, std::uint32_t, std::uint32_t){};
                    void (*observe_slot_change)(const X86Context&,std::uint32_t,std::uint32_t,std::uint32_t){};
                    void (*observe_thunk)(const X86Context&,std::uint32_t){};
                    std::array<std::array<std::uint32_t,4>,8> xmm{};
                    std::uint32_t mxcsr{0x1f80};
                    std::array<CarsX87Value,8> x87{};
                    std::uint16_t x87_control{0x037f},x87_status{};
                    std::uint8_t x87_top{},x87_used{}; std::uint32_t eax{},ecx{},edx{},ebx{},esp{},ebp{},esi{},edi{},eip_atual{},fs_base{},indirect_target{},block_end{},eflags_extra{0x202u}; std::uint8_t cf{},zf{},sf{},of{},pf{},af{},df{}; };
inline thread_local X86Context* cars_memory_context{};
struct CarsMemoryScope {
 X86Context* previous=cars_memory_context;
 explicit CarsMemoryScope(X86Context& context){cars_memory_context=&context;}
 ~CarsMemoryScope(){cars_memory_context=previous;}
};
[[noreturn]] inline void x86_trap(X86Context& ctx,std::uint32_t eip,const char* text) {ctx.eip_atual=eip;throw std::runtime_error(std::string("Instrução x86 não implementada: ")+text+" em "+std::to_string(eip));}
inline void cars_register(X86Dispatch& d,std::uint32_t address,X86Handler handler) {auto& p=d.pages[address>>12];if(!p)p=std::make_unique<X86Handler[]>(4096);p[address&4095]=handler;}
inline X86Handler cars_lookup(X86Context& c,std::uint32_t address) {if(!c.dispatch)return nullptr;auto& p=c.dispatch->pages[address>>12];return p?p[address&4095]:nullptr;}
inline std::uint32_t cars_fs_base(X86Context& ctx) {
 if(!ctx.fs_base) x86_trap(ctx,ctx.eip_atual,"TEB da thread convidada sem inicialização");
 return ctx.fs_base;
}
inline bool cars_in_exec(const X86Dispatch* d,std::uint32_t address){if(!d)return false;for(const auto& [lo,hi]:d->executable)if(address>=lo&&address<hi)return true;return false;}
inline void x86_icall(X86Context& c,std::uint8_t* base,std::uint32_t address) {if(c.checkpoint)c.checkpoint(c);auto f=cars_lookup(c,address);if(!f){if(c.dispatch&&c.dispatch->direct_fallback)f=c.dispatch->direct_fallback;else{if(c.observe_missing)c.observe_missing(c,base,address);x86_trap(c,address,"alvo indireto sem implementação");}}c.indirect_target=address;if(c.observe_icall)c.observe_icall(c,address);f(c,base);}
#if defined(CARS_HOST_MIXED) && !defined(__ANDROID__)
inline bool cars_diagnostic_address(const X86Dispatch* dispatch,std::uint32_t target) {
 if(!dispatch)return false;
 // The runner sorts and merges the intervals before guest execution.
 const auto& regions=dispatch->diagnostic_regions;
 const auto next=std::upper_bound(regions.begin(),regions.end(),target,
  [](auto address,const auto& range){return address<range.first;});
 return next!=regions.begin()&&target<(next-1)->second;
}
inline void cars_yield_diagnostic(X86Context& c,std::uint8_t*) {c.eip_atual=c.indirect_target;}
#endif
// Block mode uses the same sparse dispatch table for direct and indirect
// transfers. No host return stack is used for guest CALL/RET.
inline X86Handler cars_block_handler(X86Context& c,std::uint8_t* base,std::uint32_t address,unsigned kind){
 if(c.checkpoint)c.checkpoint(c);
 c.indirect_target=address;
 if(kind&&c.observe_edge)c.observe_edge(c,address,kind);
 auto f=cars_lookup(c,address);
 if(!f){
#if defined(CARS_HOST_MIXED) && !defined(__ANDROID__)
  if(cars_diagnostic_address(c.dispatch,address))return &cars_yield_diagnostic;
#endif
  if(c.dispatch&&c.dispatch->direct_fallback)return c.dispatch->direct_fallback;
  if(c.observe_missing)c.observe_missing(c,base,address);
  const auto message=std::string("bloco AOT sem implementação; destino=")+std::to_string(address);
  x86_trap(c,c.eip_atual,message.c_str());
 }
#if defined(__clang__)
 // Clang transfers directly. The portable scheduler observes the eventual
 // handler call itself, so tracing here would record it twice on GCC.
 if(kind&&c.observe_icall)c.observe_icall(c,address);
#endif
 return f;
}
inline void cars_dynamic_jump(X86Context& c,std::uint8_t* base,std::uint32_t address){
 c.indirect_target=address;
 if(!cars_in_exec(c.dispatch,address)){const auto msg=std::string("JMP fora de secao executavel, alvo=")+std::to_string(address);x86_trap(c,c.eip_atual,msg.c_str());}
 auto f=cars_lookup(c,address);
 if(!f){if(c.dispatch&&c.dispatch->direct_fallback)f=c.dispatch->direct_fallback;else{if(c.observe_missing)c.observe_missing(c,base,address);x86_trap(c,address,"alvo indireto sem implementação");}}
 if(c.observe_icall)c.observe_icall(c,address);
 f(c,base);
}
inline std::uint32_t cars_arit_n(X86Context& c, std::uint32_t a, std::uint32_t b,
                                unsigned width, bool sub, bool use_carry = false) {
 const std::uint32_t mask = std::uint32_t((std::uint64_t{1} << width) - 1);
 const std::uint32_t sign = 1u << (width - 1);
 a &= mask;
 b &= mask;
 const auto rhs = std::uint64_t(b) + (use_carry && c.cf ? 1u : 0u);
 const auto wide = sub ? std::uint64_t(a) - rhs : std::uint64_t(a) + rhs;
 const auto r = std::uint32_t(wide) & mask;
 c.cf = sub ? a < rhs : wide > mask;
 c.zf = r == 0;
 c.sf = (r & sign) != 0;
 c.of = ((sub ? (a ^ b) : ~(a ^ b)) & (a ^ r) & sign) != 0;
 c.af = ((a ^ b ^ r) & 0x10u) != 0;
 auto low_byte = std::uint8_t(r);
 low_byte ^= low_byte >> 4;
 low_byte ^= low_byte >> 2;
 low_byte ^= low_byte >> 1;
 c.pf = (~low_byte) & 1u;
 return r;
}
inline std::uint32_t cars_arit(X86Context& c, std::uint32_t a, std::uint32_t b, bool sub,
                              bool use_carry = false) {
 return cars_arit_n(c, a, b, 32, sub, use_carry);
}
inline std::uint32_t cars_logic_n(X86Context& c,std::uint32_t r,unsigned width) {
 r&=std::uint32_t((std::uint64_t{1}<<width)-1u);c.cf=0;c.of=0;c.zf=(r==0);c.sf=(r>>(width-1u))&1u;
 auto v=std::uint8_t(r);v^=v>>4;v^=v>>2;v^=v>>1;c.pf=(~v)&1u;return r;
}
inline std::uint32_t cars_logic(X86Context& c,std::uint32_t r) {
 c.cf=0;c.of=0;c.zf=(r==0);c.sf=(r>>31)&1;
 auto v=std::uint8_t(r);v^=v>>4;v^=v>>2;v^=v>>1;c.pf=(~v)&1;
 // AF não é definido pelo x86 para operações lógicas; mantemos o valor anterior.
 return r;
}
inline std::uint32_t cars_imul(X86Context& c,std::uint32_t a,std::uint32_t b) {
 const auto sa=(a&0x80000000u)?std::int64_t(a)-4294967296ll:std::int64_t(a);
 const auto sb=(b&0x80000000u)?std::int64_t(b)-4294967296ll:std::int64_t(b);
 const auto product=sa*sb;c.cf=c.of=(product < -2147483648ll || product > 2147483647ll);
 return std::uint32_t(product); // As demais flags são indefinidas pelo x86.
}

struct CarsGuestFault : std::runtime_error {
 std::uint32_t address,code,flags{},parameter_count{};
 std::array<std::uint32_t,15> parameters{};
 CarsGuestFault(std::uint32_t ip,std::uint32_t exception):std::runtime_error("Exceção x86 do convidado (SEH pendente) em "+std::to_string(ip)),address(ip),code(exception){}
};
inline void cars_check_memory(std::uint32_t address,unsigned bytes,bool writing) {
 const auto end=std::uint64_t(address)+bytes;
 auto* context=cars_memory_context;
#if defined(__ANDROID__) && defined(CARS_AOT_ONLY)
 if(bytes&&context&&context->dispatch){
  for(const auto& [lo,hi]:context->dispatch->permanent){
   if(!hi)break;
   if(address>=lo&&end<=hi)return;
  }
 }
#endif
 if(bytes&&end<=0x100000000ull&&
    (!context||!context->memory_mapped||context->memory_mapped(context->memory_user,address,bytes)))return;
 CarsGuestFault fault(context?context->eip_atual:0,0xc0000005u);
 fault.flags=0;fault.parameter_count=2;fault.parameters[0]=writing?1u:0u;fault.parameters[1]=address;
 throw fault;
}
inline std::int64_t cars_signed(std::uint32_t x,unsigned w) {
 const auto mask=(std::uint64_t{1}<<w)-1;
 const auto v=std::uint64_t(x)&mask;
 return v&(std::uint64_t{1}<<(w-1))?std::int64_t(v)-std::int64_t(mask+1):std::int64_t(v);
}
inline std::uint32_t cars_imul_width(X86Context& c,std::uint32_t a,std::uint32_t b,unsigned w){
 const auto product=cars_signed(a,w)*cars_signed(b,w);
 const auto limit=std::int64_t{1}<<(w-1);
 c.cf=c.of=product<-limit||product>=limit;
 return std::uint32_t(product)&std::uint32_t((std::uint64_t{1}<<w)-1);
}
inline void cars_muldiv(X86Context& c,std::uint32_t src,unsigned w,bool sign,bool divide){
 const auto mask=(std::uint64_t{1}<<w)-1,lo=std::uint64_t(c.eax)&mask;
 const auto hi=w==8?std::uint64_t((c.eax>>8)&255u):std::uint64_t(c.edx)&mask;
 const auto divisor=std::uint64_t(src)&mask;
 auto write=[&](std::uint64_t a,std::uint64_t d){
  if(w==8)c.eax=(c.eax&0xffff0000u)|std::uint32_t((a&255)|((d&255)<<8));
  else {c.eax=(c.eax&~std::uint32_t(mask))|std::uint32_t(a&mask);c.edx=(c.edx&~std::uint32_t(mask))|std::uint32_t(d&mask);}
 };
 if(!divide){
  const auto product=sign?std::uint64_t(cars_signed(c.eax,w)*cars_signed(src,w)):lo*divisor;
  const auto low=std::uint32_t(product&mask);const auto high=(product>>w)&mask;
  c.cf=c.of=sign?high!=(cars_signed(low,w)<0?mask:0):high!=0;
  write(low,high);return;
 }
 const auto fault=[&](std::uint32_t code){throw CarsGuestFault(c.eip_atual,code);};
 if(!divisor)fault(0xc0000094u);
 const auto raw=(hi<<w)|lo;
 if(sign){
  const auto dividend=w==32?std::bit_cast<std::int64_t>(raw):cars_signed(std::uint32_t(raw),2*w);
  const auto d=cars_signed(src,w),limit=std::int64_t{1}<<(w-1);
  if(dividend==std::numeric_limits<std::int64_t>::min()&&d==-1)fault(0xc0000095u);
  const auto q=dividend/d;
  if(q<-limit||q>=limit)fault(0xc0000095u);
  write(std::uint64_t(q),std::uint64_t(dividend%d));
 }else{
  const auto q=raw/divisor;
  if(q>mask)fault(0xc0000095u);
  write(q,raw%divisor);
 }
}
inline std::uint32_t cars_double_shift(X86Context& c,std::uint32_t a,std::uint32_t b,unsigned count,unsigned w,bool right){
 const unsigned n=count&31u;const auto mask=(std::uint64_t{1}<<w)-1;
 a&=std::uint32_t(mask);b&=std::uint32_t(mask);
 if(!n)return a;
 if(n>w)x86_trap(c,c.eip_atual,"SHLD/SHRD contagem indefinida");
 const auto v=right?((std::uint64_t(b)<<w)|a)>>n:((std::uint64_t(a)<<w)|b)>>(w-n);
 const auto r=std::uint32_t(v&mask);
 const bool carry=right?((a>>(n-1))&1u):((a>>(w-n))&1u);
 const auto old_of=c.of;cars_logic_n(c,r,w);c.cf=carry;
 c.of=n==1?((a^r)>>(w-1))&1u:old_of;return r;
}

inline std::uint32_t cars_shift(X86Context& c,std::uint32_t a,std::uint32_t count,
                               unsigned kind,unsigned width) {
 const auto mask=std::uint32_t((std::uint64_t{1}<<width)-1);
 const auto sign=std::uint32_t{1}<<(width-1);
 const unsigned n=count&31u;
 a&=mask;
 if(!n) return a;
 const auto old_of=c.of;
 auto r=a;
 bool carry=false;
 for(unsigned step=0;step<n;++step) {
  carry=kind==0?(r&sign)!=0:(r&1u)!=0;
  r=kind==0?(r<<1)&mask:(r>>1)|((kind==2 && (a&sign))?sign:0u);
 }
 cars_logic_n(c,r,width);
 c.cf=carry;
 c.of=n==1?(kind==0?((r&sign)!=0)!=carry:kind==1&&(a&sign)!=0):old_of;
 return r;
}
inline std::uint32_t cars_load_n(const std::uint8_t* base,std::uint32_t a,unsigned n) {cars_check_memory(a,n,false);std::uint32_t v=0;for(unsigned i=0;i<n;++i)v|=std::uint32_t(base[std::uint32_t(a+i)])<<(i*8);return v;}
// CMOV lê o operando de memória mesmo quando a condição é falsa.
inline std::uint32_t cars_read_cmov(const volatile std::uint8_t* base, std::uint32_t a, unsigned n) {
 cars_check_memory(a,n,false);
 std::uint32_t value = 0;
 for(unsigned i = 0; i < n; ++i) value |= std::uint32_t(base[std::uint32_t(a+i)]) << (i*8);
 return value;
}
#if defined(CARS_DEBUG_AOT_WRITES) && !defined(__ANDROID__)
inline thread_local std::uint32_t cars_writer_eip{};
inline bool cars_admitted_overlap(std::uint64_t start,std::uint64_t end);
inline void cars_check_code_write(std::uint32_t address,unsigned bytes) {
 const auto end=std::uint64_t(address)+bytes;
 if(bytes && (cars_admitted_overlap(address,end) ||
              (end>0x100000000ull && cars_admitted_overlap(0,end-0x100000000ull))))
  throw std::runtime_error("código admitido modificado; escritor="+std::to_string(cars_writer_eip)+
                           "; destino="+std::to_string(address));
}
#else
inline void cars_check_code_write(std::uint32_t,unsigned) {}
#endif
inline void cars_store_n(std::uint8_t* base,std::uint32_t a,std::uint32_t v,unsigned n) {cars_check_memory(a,n,true);cars_check_code_write(a,n);for(unsigned i=0;i<n;++i)base[std::uint32_t(a+i)]=std::uint8_t(v>>(i*8));}
template<class T, class Update>
inline std::uint32_t cars_atomic_update_t(X86Context& c, std::uint8_t* base, std::uint32_t address, Update update) {
 cars_check_memory(address,sizeof(T),true);
 auto* data=base+address;
#if defined(__cpp_lib_atomic_ref)
 constexpr auto alignment=std::atomic_ref<T>::required_alignment;
#else
 constexpr auto alignment=sizeof(T);
#endif
 if(reinterpret_cast<std::uintptr_t>(data)%alignment)
  x86_trap(c,c.eip_atual,"operando atômico desalinhado");
 cars_check_code_write(address,sizeof(T));
 auto* pointer=reinterpret_cast<T*>(data);
#if defined(__cpp_lib_atomic_ref)
 std::atomic_ref<T> word(*pointer);
 auto old=word.load();
 while(!word.compare_exchange_weak(old,static_cast<T>(update(old)))) {}
#else
 // libc++ do NDK r28 não disponibiliza atomic_ref. Mantém as mesmas ordens da versão C++.
 auto old=__atomic_load_n(pointer,__ATOMIC_SEQ_CST);
 while(!__atomic_compare_exchange_n(pointer,&old,static_cast<T>(update(old)),true,
                                    __ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST)) {}
#endif
 return old;
}
template<class Update>
inline std::uint32_t cars_atomic_update(X86Context& c, std::uint8_t* base, std::uint32_t address,
                                      unsigned bytes, Update update) {
 if(bytes==1) return cars_atomic_update_t<std::uint8_t>(c,base,address,update);
 if(bytes==2) return cars_atomic_update_t<std::uint16_t>(c,base,address,update);
 return cars_atomic_update_t<std::uint32_t>(c,base,address,update);
}
inline std::uint32_t cars_rotate(X86Context& c, std::uint32_t value, unsigned width,
                                unsigned count, bool right, bool through_carry) {
 const auto mask=std::uint32_t((std::uint64_t{1}<<width)-1);
 const auto sign=std::uint32_t{1}<<(width-1);
 value&=mask;
 count&=31;
 const auto steps=through_carry?count%(width+1):count;
 if(!steps) return value;
 bool carry=c.cf;
 for(unsigned i=0;i<steps;++i) {
  const bool next=right?(value&1u):(value&sign);
  const auto bit=through_carry?carry:next;
  value=right?((value>>1)|(bit?sign:0u)):(((value<<1)|unsigned(bit))&mask);
  carry=next;
 }
 c.cf=carry;
 if(count==1) c.of=right?((value ^ (value<<1)) & sign)!=0:((value&sign)!=0)!=carry;
 return value;
}
// Perfil virtual conservador. A presença de SIMD/x87 não é anunciada enquanto faltam as operações.
inline void cars_cpuid(X86Context& c) {
 const auto leaf=c.eax;
 c.eax=c.ebx=c.ecx=c.edx=0;
 if(leaf==0) {
  c.eax=1;
  c.ebx=0x52444644u; c.edx=0x6d6f6365u; c.ecx=0x55504370u; // stable 12-byte guest vendor identity; independent of project branding
 } else if(leaf==1) {
  c.eax=0x00000600u;
  c.edx=(1u<<4)|(1u<<15); // TSC e CMOV
 } else if(leaf==0x80000000u) c.eax=0x80000000u;
}
inline void cars_rdtsc(X86Context& c) {
 const auto now=std::chrono::steady_clock::now().time_since_epoch();
 const auto ticks=static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
 c.eax=static_cast<std::uint32_t>(ticks);
 c.edx=static_cast<std::uint32_t>(ticks>>32);
}
inline std::uint32_t cars_flags(const X86Context& c) {
 return c.eflags_extra | c.cf | (c.pf<<2) | (c.af<<4) | (c.zf<<6) |
        (c.sf<<7) | (c.df<<10) | (c.of<<11);
}
inline void cars_set_status_flags(X86Context& c,std::uint32_t flags) {
 c.cf=flags&1; c.pf=(flags>>2)&1; c.af=(flags>>4)&1; c.zf=(flags>>6)&1; c.sf=(flags>>7)&1;
}
inline void cars_all_registers(X86Context& c, std::uint8_t* base, unsigned bytes, bool pop) {
 std::uint32_t* const regs[]={&c.eax,&c.ecx,&c.edx,&c.ebx,&c.esp,&c.ebp,&c.esi,&c.edi};
 if(pop) {
  for(unsigned i=8;i>0;--i) {
   if(i!=5) {
    auto& reg=*regs[i-1];
    const auto value=cars_load_n(base,c.esp,bytes);
    reg=bytes==4?value:(reg&0xffff0000u)|value;
   }
   c.esp+=bytes;
  }
 } else {
  const auto esp=c.esp;
  for(unsigned i=0;i<8;++i) {
   c.esp-=bytes;
   cars_store_n(base,c.esp,i==4?esp:*regs[i],bytes);
  }
 }
}

struct CarsExt80Raw {std::uint64_t sig;std::uint16_t exp;};
inline CarsExt80Raw cars_x87_raw(const CarsX87Value& value){
#if defined(CARS_SOFTFLOAT)
 return {value.signif,value.signExp};
#else
 CarsExt80Raw raw{};if constexpr(sizeof(CarsX87Value)>=10){std::memcpy(&raw.sig,&value,8);std::memcpy(&raw.exp,reinterpret_cast<const std::uint8_t*>(&value)+8,2);}return raw;
#endif
}
inline CarsX87Value cars_x87_from_raw(std::uint64_t sig,std::uint16_t exp){
 CarsX87Value value{};
#if defined(CARS_SOFTFLOAT)
 value.signif=sig;value.signExp=exp;
#else
 if constexpr(sizeof(CarsX87Value)>=10){std::memcpy(&value,&sig,8);std::memcpy(reinterpret_cast<std::uint8_t*>(&value)+8,&exp,2);}
#endif
 return value;
}
inline CarsX87Value cars_x87_from_double(double v){
#if defined(CARS_SOFTFLOAT)
 const auto old=softfloat_exceptionFlags;const auto out=f64_to_extF80(float64_t{std::bit_cast<std::uint64_t>(v)});softfloat_exceptionFlags=old;return out;
#else
 return static_cast<long double>(v);
#endif
}
inline double cars_x87_to_double(CarsX87Value v){
#if defined(CARS_SOFTFLOAT)
 const auto old=softfloat_exceptionFlags;const auto out=extF80_to_f64(v);softfloat_exceptionFlags=old;return std::bit_cast<double>(out.v);
#else
 return static_cast<double>(v);
#endif
}
#if defined(CARS_SOFTFLOAT)
inline unsigned cars_soft_flags(unsigned f){
 return ((f&softfloat_flag_invalid)?1u:0u)|((f&softfloat_flag_infinite)?4u:0u)|((f&softfloat_flag_overflow)?8u:0u)|((f&softfloat_flag_underflow)?16u:0u)|((f&softfloat_flag_inexact)?32u:0u);
}
inline bool cars_x87_denormal(CarsX87Value v){return (v.signExp&0x7fffu)==0&&v.signif!=0;}
inline bool cars_x87_nan(CarsX87Value v){return (v.signExp&0x7fffu)==0x7fffu&&(v.signif&0x7fffffffffffffffull)!=0;}
inline bool cars_x87_magnitude_greater(CarsX87Value a,CarsX87Value b){
 return (a.signExp&0x7fffu)>(b.signExp&0x7fffu)||((a.signExp&0x7fffu)==(b.signExp&0x7fffu)&&a.signif>b.signif);
}
inline std::uint_fast8_t cars_soft_round(unsigned rc){
 constexpr std::uint_fast8_t modes[]={softfloat_round_near_even,softfloat_round_min,softfloat_round_max,softfloat_round_minMag};
 return modes[rc&3];
}
#endif

inline void cars_require_x87(X86Context& c) {
#if defined(CARS_SOFTFLOAT)
 return;
#elif defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
 if constexpr (std::numeric_limits<long double>::digits == 64 && sizeof(long double) >= 10) return;
#endif
 x86_trap(c,c.eip_atual,"x87 de 80 bits indisponível nesta plataforma");
}
inline void cars_x87_raise(X86Context& c,unsigned flags) {
 c.x87_status|=flags & 0x3f;
 if(flags & ~c.x87_control & 0x3f) {
  c.x87_status|=0x80;
  x86_trap(c,c.eip_atual,"exceção x87 sem máscara");
 }
}
struct CarsX87Host {
#if defined(CARS_SOFTFLOAT)
 std::uint_fast8_t rounding=softfloat_roundingMode,precision=extF80_roundingPrecision,tininess=softfloat_detectTininess,old_flags=softfloat_exceptionFlags;
 explicit CarsX87Host(X86Context& c){
  softfloat_roundingMode=cars_soft_round(c.x87_control>>10);
  const unsigned pc=(c.x87_control>>8)&3;
  extF80_roundingPrecision=pc==0?32:pc==2?64:80;
  softfloat_detectTininess=softfloat_tininess_afterRounding;softfloat_exceptionFlags=0;
 }
 unsigned exceptions() const{return cars_soft_flags(softfloat_exceptionFlags);}
 ~CarsX87Host(){softfloat_roundingMode=rounding;extF80_roundingPrecision=precision;softfloat_detectTininess=tininess;softfloat_exceptionFlags=old_flags;}
#else
 std::fenv_t saved{};
 explicit CarsX87Host(X86Context& c) {
  cars_require_x87(c);
  if(std::feholdexcept(&saved)!=0) x86_trap(c,c.eip_atual,"falha para salvar ambiente x87 do host");
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
  const auto control=std::uint16_t((c.x87_control & 0x0f00u)|0x007fu);
  __asm__ volatile("fldcw %0" :: "m"(control));
#endif
 }
 unsigned exceptions() const {
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
  std::uint16_t status;
  __asm__ volatile("fnstsw %0" : "=am"(status));
  return status;
#else
  return 0;
#endif
 }
 ~CarsX87Host() { std::fesetenv(&saved); }
#endif
};
#if defined(CARS_SOFTFLOAT)
template<class F> CarsX87Value cars_x87_soft_value(X86Context& c,F op,unsigned extra=0){
 auto result=op();const auto flags=softfloat_exceptionFlags;
 bool rounded_up=false;
 if(flags&softfloat_flag_inexact){
  const auto rounding=softfloat_roundingMode;softfloat_roundingMode=softfloat_round_minMag;softfloat_exceptionFlags=0;
  const auto truncated=op();rounded_up=cars_x87_magnitude_greater(result,truncated);
  softfloat_roundingMode=rounding;softfloat_exceptionFlags=flags;
 }
 cars_x87_raise(c,cars_soft_flags(flags)|extra);
 c.x87_status=std::uint16_t((c.x87_status&~0x200u)|(rounded_up?0x200u:0));
 return result;
}
#endif
inline std::uint16_t cars_x87_status(const X86Context& c) {
 return std::uint16_t((c.x87_status & ~0x3800u) | (unsigned(c.x87_top)<<11));
}

enum class CarsMmx {punpcklbw,punpcklwd,punpckldq,punpckhbw,punpckhwd,punpckhdq,pand,pandn,por,pxor,paddb,paddw,paddd,psubb,psubw,psubd,pcmpeqb,pcmpeqw,pcmpeqd,pcmpgtb,pcmpgtw,pcmpgtd,pmullw,pmulhw,pmaddwd,paddsb,paddsw,psubsb,psubsw,paddusb,paddusw,psubusb,psubusw,packsswb,packssdw,packuswb,psllw,pslld,psllq,psrlw,psrld,psrlq,psraw,psrad};
// MMX aliases the physical x87 registers, not the logical ST(i) stack.
// MMX instructions set TOP=0 and mark the eight tags valid; EMMS empties tags.
inline void cars_mmx_enter(X86Context& c){cars_require_x87(c);c.x87_top=0;c.x87_used=0xff;}
inline void cars_mmx_emms(X86Context& c){c.x87_used=0;}
inline std::uint64_t cars_mmx_read(X86Context& c,unsigned i){cars_require_x87(c);return cars_x87_raw(c.x87[i]).sig;}
inline void cars_mmx_write(X86Context& c,unsigned i,std::uint64_t v){cars_mmx_enter(c);c.x87[i]=cars_x87_from_raw(v,0xffff);}
inline std::uint64_t cars_mmx_load(const std::uint8_t* b,std::uint32_t a,unsigned n){std::uint64_t v=0;for(unsigned i=0;i<n;++i)v|=std::uint64_t(b[std::uint32_t(a+i)])<<(8*i);return v;}
inline void cars_mmx_store(std::uint8_t* b,std::uint32_t a,std::uint64_t v,unsigned n){cars_check_code_write(a,n);for(unsigned i=0;i<n;++i)b[std::uint32_t(a+i)]=std::uint8_t(v>>(8*i));}
inline std::uint64_t cars_mmx_mask(unsigned w){return w==64?~std::uint64_t{0}:(std::uint64_t{1}<<w)-1;}
inline std::int64_t cars_mmx_signed(std::uint64_t a,unsigned w){auto sign=std::uint64_t{1}<<(w-1);return static_cast<std::int64_t>((a&cars_mmx_mask(w))^sign)-static_cast<std::int64_t>(sign);}
inline std::uint64_t cars_mmx_compute(std::uint64_t a,std::uint64_t b,CarsMmx op){
 using O=CarsMmx;
 switch(op){case O::pand:return a&b;case O::pandn:return ~a&b;case O::por:return a|b;case O::pxor:return a^b;default:break;}
 unsigned w=0;
 bool high=false;
 switch(op){
 case O::punpckhbw:high=true;[[fallthrough]];case O::punpcklbw:w=8;break;
 case O::punpckhwd:high=true;[[fallthrough]];case O::punpcklwd:w=16;break;
 case O::punpckhdq:high=true;[[fallthrough]];case O::punpckldq:w=32;break;
 default:break;
 }
 if(w){std::uint64_t r=0;unsigned start=high?32/w:0;for(unsigned i=0;i<32/w;++i){const auto sh=(i+start)*w;const auto mask=cars_mmx_mask(w);r|=((a>>sh)&mask)<<(2*i*w);r|=((b>>sh)&mask)<<((2*i+1)*w);}return r;}
 bool left=false,arithmetic=false,shift=false;
 switch(op){
 case O::psllw:w=16;left=true;shift=true;break;case O::pslld:w=32;left=true;shift=true;break;case O::psllq:w=64;left=true;shift=true;break;
 case O::psrlw:w=16;shift=true;break;case O::psrld:w=32;shift=true;break;case O::psrlq:w=64;shift=true;break;
 case O::psraw:w=16;shift=true;arithmetic=true;break;case O::psrad:w=32;shift=true;arithmetic=true;break;default:break;}
 if(shift){std::uint64_t r=0,mask=cars_mmx_mask(w);for(unsigned i=0;i<64;i+=w){auto v=(a>>i)&mask;auto n=std::min<std::uint64_t>(b,w-1);std::uint64_t z=0;
  if(arithmetic){z=v>>n;if(n&&(v&(std::uint64_t{1}<<(w-1))))z|=mask^(mask>>n);}
  else if(b<w)z=left?v<<b:v>>b;
  r|=(z&mask)<<i;}return r;}
 if(op==O::packsswb||op==O::packuswb||op==O::packssdw){
  w=op==O::packssdw?32:16;unsigned out=w/2;std::uint64_t r=0;const auto lo=op==O::packuswb?0:-(std::int64_t{1}<<(out-1));const auto hi=op==O::packuswb?255:(std::int64_t{1}<<(out-1))-1;
  for(unsigned j=0;j<2;++j)for(unsigned i=0;i<64/w;++i){auto v=cars_mmx_signed((j?b:a)>>(i*w),w);r|=(std::uint64_t(std::clamp(v,lo,hi))&cars_mmx_mask(out))<<((j*64/w+i)*out);}return r;
 }
 if(op==O::pmaddwd){std::uint64_t r=0;for(unsigned i=0;i<2;++i){auto x=cars_mmx_signed(a>>(i*32),16)*cars_mmx_signed(b>>(i*32),16)+cars_mmx_signed(a>>(i*32+16),16)*cars_mmx_signed(b>>(i*32+16),16);r|=std::uint64_t(std::uint32_t(x))<<(i*32);}return r;}
 switch(op){
 case O::paddb:case O::psubb:case O::pcmpeqb:case O::pcmpgtb:case O::paddsb:case O::psubsb:case O::paddusb:case O::psubusb:w=8;break;
 case O::paddw:case O::psubw:case O::pcmpeqw:case O::pcmpgtw:case O::pmullw:case O::pmulhw:case O::paddsw:case O::psubsw:case O::paddusw:case O::psubusw:w=16;break;
 default:w=32;break;}
 const auto mask=cars_mmx_mask(w);std::uint64_t r=0;
 for(unsigned i=0;i<64;i+=w){auto x=(a>>i)&mask,y=(b>>i)&mask;auto sx=cars_mmx_signed(x,w),sy=cars_mmx_signed(y,w);std::uint64_t z=0;
  switch(op){
   case O::paddb:case O::paddw:case O::paddd:z=x+y;break;
   case O::psubb:case O::psubw:case O::psubd:z=x-y;break;
   case O::pcmpeqb:case O::pcmpeqw:case O::pcmpeqd:z=x==y?mask:0;break;
   case O::pcmpgtb:case O::pcmpgtw:case O::pcmpgtd:z=sx>sy?mask:0;break;
   case O::pmullw:z=x*y;break;case O::pmulhw:z=std::uint64_t(sx*sy)>>16;break;
   case O::paddsb:case O::paddsw:case O::psubsb:case O::psubsw:{auto max=(std::int64_t{1}<<(w-1))-1;auto v=(op==O::paddsb||op==O::paddsw)?sx+sy:sx-sy;z=std::uint64_t(std::clamp(v,-max-1,max));break;}
   case O::paddusb:case O::paddusw:z=std::min(mask,x+y);break;
   case O::psubusb:case O::psubusw:z=x<y?0:x-y;break;
   default:throw std::runtime_error("unknown MMX operation");
  }r|=(z&mask)<<i;
 }return r;
}
inline void cars_mmx_binary(X86Context& c,unsigned d,std::uint64_t b,CarsMmx op){auto a=cars_mmx_read(c,d);cars_mmx_write(c,d,cars_mmx_compute(a,b,op));}

inline CarsX87Value cars_x87_get(X86Context& c,unsigned i) {
 cars_require_x87(c);
 const auto slot=(c.x87_top+i)&7;
 if(!(c.x87_used & (1u<<slot))) x86_trap(c,c.eip_atual,"pilha x87 vazia");
 return c.x87[slot];
}
inline void cars_x87_set(X86Context& c,unsigned i,CarsX87Value value) {
 const auto slot=(c.x87_top+i)&7;
 c.x87_used|=std::uint8_t(1u<<slot);
 c.x87[slot]=value;
}
inline void cars_x87_push(X86Context& c,CarsX87Value value) {
 const auto slot=(c.x87_top+7)&7;
 if(c.x87_used & (1u<<slot)) x86_trap(c,c.eip_atual,"pilha x87 cheia");
 c.x87_top=std::uint8_t(slot);
 c.x87_status&=~0x0200u;
 cars_x87_set(c,0,value);
}
inline void cars_x87_pop(X86Context& c) {
 c.x87_used&=std::uint8_t(~(1u<<c.x87_top));
 c.x87_top=std::uint8_t((c.x87_top+1)&7);
}
inline CarsX87Value cars_x87_load(X86Context& c,const std::uint8_t* b,std::uint32_t addr,unsigned bytes) {
 CarsX87Host host(c);
#if defined(CARS_SOFTFLOAT)
 std::uint64_t raw=0;for(unsigned i=0;i<std::min(bytes,8u);++i)raw|=std::uint64_t(b[std::uint32_t(addr+i)])<<(i*8);
 CarsX87Value value{};unsigned extra=0;
 if(bytes==4){const auto v=std::uint32_t(raw);value=f32_to_extF80(float32_t{v});if((v&0x7f800000u)==0&&(v&0x7fffffu))extra=2;}
 else if(bytes==8){value=f64_to_extF80(float64_t{raw});if((raw&0x7ff0000000000000ull)==0&&(raw&0xfffffffffffffull))extra=2;}
 else value=cars_x87_from_raw(raw,std::uint16_t(cars_load_n(b,addr+8,2)));
 cars_x87_raise(c,host.exceptions()|extra);return value;
#else
 volatile long double value=0;
 if(bytes==4) value=std::bit_cast<float>(cars_load_n(b,addr,4));
 else if(bytes==8) {
  const auto bits=std::uint64_t(cars_load_n(b,addr,4))|(std::uint64_t(cars_load_n(b,addr+4,4))<<32);
  value=std::bit_cast<double>(bits);
 } else {
  long double raw{};
  auto* data=reinterpret_cast<std::uint8_t*>(&raw);
  for(unsigned i=0;i<10 && i<sizeof(raw);++i) data[i]=b[std::uint32_t(addr+i)];
  value=raw;
 }
 cars_x87_raise(c,host.exceptions());
 return value;
#endif
}
inline void cars_x87_store(X86Context& c,std::uint8_t* b,std::uint32_t addr,unsigned bytes) {
 cars_check_code_write(addr,bytes);
 CarsX87Host host(c);
#if defined(CARS_SOFTFLOAT)
 const auto value=cars_x87_get(c,0);std::uint64_t raw=0;unsigned flags=0;bool up=false;
 if(bytes==10){auto v=cars_x87_raw(value);raw=v.sig;cars_store_n(b,addr+8,v.exp,2);}
 else{
  auto op=[&]()->std::uint64_t{return bytes==4?std::uint64_t(extF80_to_f32(value).v):extF80_to_f64(value).v;};
  raw=op();auto f=softfloat_exceptionFlags;flags=cars_soft_flags(f);
  if(f&softfloat_flag_inexact){auto mode=softfloat_roundingMode;softfloat_roundingMode=softfloat_round_minMag;softfloat_exceptionFlags=0;auto trunc=op();auto mask=bytes==4?0x7fffffffull:0x7fffffffffffffffull;up=(raw&mask)>(trunc&mask);softfloat_roundingMode=mode;softfloat_exceptionFlags=f;}
 }
 cars_x87_raise(c,flags);c.x87_status=std::uint16_t((c.x87_status&~0x200u)|(up?0x200u:0));
 for(unsigned i=0;i<std::min(bytes,8u);++i)b[std::uint32_t(addr+i)]=std::uint8_t(raw>>(i*8));
#else
 volatile long double value=cars_x87_get(c,0);
 unsigned flags=0;
 if(bytes==4) {
  const volatile float converted=static_cast<float>(value);
  flags=host.exceptions();
  const auto bits=std::bit_cast<std::uint32_t>(static_cast<float>(converted));
  cars_x87_raise(c,flags);
  cars_store_n(b,addr,bits,4);
 } else if(bytes==8) {
  const volatile double converted=static_cast<double>(value);
  flags=host.exceptions();
  const auto bits=std::bit_cast<std::uint64_t>(static_cast<double>(converted));
  cars_x87_raise(c,flags);
  cars_store_n(b,addr,std::uint32_t(bits),4); cars_store_n(b,addr+4,std::uint32_t(bits>>32),4);
 } else {
  const long double raw=value;
  const auto* data=reinterpret_cast<const std::uint8_t*>(&raw);
  for(unsigned i=0;i<10 && i<sizeof(raw);++i) b[std::uint32_t(addr+i)]=data[i];
 }
 c.x87_status=std::uint16_t((c.x87_status & ~0x0200u)|(flags & 0x0200u));
#endif
}
enum class CarsX87Op { add, mul, sub, subr, div, divr };
inline void cars_x87_binary(X86Context& c,unsigned dst,CarsX87Value source,CarsX87Op kind) {
 CarsX87Host host(c);
#if defined(CARS_SOFTFLOAT)
 const auto a=cars_x87_get(c,dst),b=source;
 auto op=[&](){switch(kind){
 case CarsX87Op::add:return extF80_add(a,b);
 case CarsX87Op::mul:return extF80_mul(a,b);
 case CarsX87Op::sub:return extF80_sub(a,b);
 case CarsX87Op::subr:return extF80_sub(b,a);
 case CarsX87Op::div:return extF80_div(a,b);
 case CarsX87Op::divr:return extF80_div(b,a);
 }return a;};
 cars_x87_set(c,dst,cars_x87_soft_value(c,op,(cars_x87_denormal(a)||cars_x87_denormal(b))?2u:0u));
#elif defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
 const auto a=cars_x87_get(c,dst),b=source;
 long double value{};std::uint16_t flags{};
 // Capture status immediately after arithmetic: a later FSTP overwrites C1.
#define CARS_NATIVE_X87(OP) __asm__ volatile("fldt %3; fldt %2; " #OP " %%st(1),%%st; fnstsw %1; fstpt %0; fstp %%st(0)" : "=m"(value),"=am"(flags):"m"(a),"m"(b):"st","st(1)")
 switch(kind){
 case CarsX87Op::add:CARS_NATIVE_X87(fadd);break;
 case CarsX87Op::mul:CARS_NATIVE_X87(fmul);break;
 case CarsX87Op::sub:CARS_NATIVE_X87(fsub);break;
 case CarsX87Op::subr:CARS_NATIVE_X87(fsubr);break;
 case CarsX87Op::div:CARS_NATIVE_X87(fdiv);break;
 case CarsX87Op::divr:CARS_NATIVE_X87(fdivr);break;
 }
#undef CARS_NATIVE_X87
 cars_x87_raise(c,flags);
 c.x87_status=std::uint16_t((c.x87_status&~0x0200u)|(flags&0x0200u));
 cars_x87_set(c,dst,value);
#else
 x86_trap(c,c.eip_atual,"x87 aritmetica ext80 indisponivel");
#endif
}
inline void cars_x87_sqrt(X86Context& c) {
 CarsX87Host host(c);
#if defined(CARS_SOFTFLOAT)
 const auto a=cars_x87_get(c,0);
 // A negative nonzero denormal raises invalid, not the denormal-operand flag.
 const unsigned denormal=cars_x87_denormal(a)&&!(a.signExp&0x8000u)?2u:0u;
 cars_x87_set(c,0,cars_x87_soft_value(c,[&](){return extF80_sqrt(a);},denormal));
#elif defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
 const long double input=cars_x87_get(c,0);
 long double result{};
 std::uint16_t flags{};
 __asm__ volatile("fldt %2; fsqrt; fnstsw %1; fstpt %0"
                  : "=m"(result), "=am"(flags) : "m"(input) : "st");
 cars_x87_raise(c,flags);
 c.x87_status=std::uint16_t((c.x87_status & ~0x0200u)|(flags & 0x0200u));
 cars_x87_set(c,0,result);
#else
 x86_trap(c,c.eip_atual,"FSQRT x87 de 80 bits indisponível");
#endif
}
inline void cars_x87_remainder(X86Context& c,bool nearest) {
 CarsX87Host host(c);
 const auto a=cars_x87_get(c,0),b=cars_x87_get(c,1);
#if defined(CARS_SOFTFLOAT)
 using Wide=unsigned __int128;
 const auto x=cars_x87_raw(a),y=cars_x87_raw(b);
 const unsigned xe=x.exp&0x7fffu,ye=y.exp&0x7fffu;
 const unsigned denormal=(cars_x87_denormal(a)||cars_x87_denormal(b))?2u:0u;
 if(xe==0x7fff||ye==0x7fff||!y.sig||
    (xe&&!(x.sig>>63))||(ye&&!(y.sig>>63))){
  const auto result=extF80_rem(a,b);
  const auto flags=host.exceptions();
  cars_x87_raise(c,flags);
  if(!(flags&1u))c.x87_status&=~0x4700u;
  cars_x87_set(c,0,result);return;
 }
 if(!x.sig){c.x87_status&=~0x4700u;return;}
 const int xs=std::countl_zero(x.sig),ys=std::countl_zero(y.sig);
 const int ex=int(xe?xe:1)-xs,ey=int(ye?ye:1)-ys;
 const int difference=ex-ey;
 cars_x87_raise(c,denormal);
 if(difference<-1){c.x87_status&=~0x4700u;return;}
 // x87 permits partial reduction by an implementation-dependent 32–63 bits.
 const bool incomplete=difference>=64;
 const int shift=incomplete?difference-63:0;
 const int common=std::min(ex,ey+shift);
 const auto numerator=Wide(x.sig<<xs)<<(ex-common);
 const auto divisor=Wide(y.sig<<ys)<<(ey+shift-common);
 auto quotient=numerator/divisor;
 auto magnitude=numerator%divisor;
 bool negative=(x.exp&0x8000u)!=0;
 if(nearest&&!incomplete&&(magnitude*2>divisor||(magnitude*2==divisor&&(quotient&1)))){
  ++quotient;magnitude=divisor-magnitude;negative=!negative;
 }
 const auto sign=negative?0x8000u:0u;
 std::uint64_t sig=static_cast<std::uint64_t>(magnitude);
 unsigned exponent=0;
 if(sig){
  const int normalize=std::countl_zero(sig);
  const int adjusted=common-normalize;
  sig<<=normalize;
  if(adjusted>0)exponent=unsigned(adjusted);
  else sig=1-adjusted<64?sig>>(1-adjusted):0;
 }
 cars_x87_set(c,0,cars_x87_from_raw(sig,std::uint16_t(exponent|sign)));
 if(incomplete)c.x87_status|=0x400u;
 else c.x87_status=std::uint16_t((c.x87_status&~0x4700u)|
  ((unsigned(quotient)&4u)<<6)|((unsigned(quotient)&2u)<<13)|((unsigned(quotient)&1u)<<9));
#elif defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
 CarsX87Value result{};std::uint16_t status{};
 if(nearest)
  __asm__ volatile("fldt %3; fldt %2; fprem1; fnstsw %1; fstpt %0; fstp %%st(0)"
   :"=m"(result),"=am"(status):"m"(a),"m"(b):"st");
 else
  __asm__ volatile("fldt %3; fldt %2; fprem; fnstsw %1; fstpt %0; fstp %%st(0)"
   :"=m"(result),"=am"(status):"m"(a),"m"(b):"st");
 cars_x87_raise(c,status);
 c.x87_status=std::uint16_t((c.x87_status&~0x4700u)|(status&0x4700u));
 cars_x87_set(c,0,result);
#else
 x86_trap(c,c.eip_atual,"FPREM ext80 indisponível");
#endif
}
inline void cars_x87_compare(X86Context& c,CarsX87Value right,bool unordered=false) {
 CarsX87Host host(c);
#if defined(CARS_SOFTFLOAT)
 const auto left=cars_x87_get(c,0);const bool nan=cars_x87_nan(left)||cars_x87_nan(right);
 unsigned status=0,flags=0;
 if(nan){status=0x4500;if(!unordered||extF80_isSignalingNaN(left)||extF80_isSignalingNaN(right))flags=1;}
 else{if(cars_x87_denormal(left)||cars_x87_denormal(right))flags=2;if(extF80_lt_quiet(left,right))status=0x0100;else if(extF80_eq(left,right))status=0x4000;}
 cars_x87_raise(c,flags|host.exceptions());c.x87_status=std::uint16_t((c.x87_status&~0x4700u)|status);
#elif defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
 const auto left=cars_x87_get(c,0);std::uint16_t flags{};
 if(unordered)__asm__ volatile("fldt %2; fldt %1; fucom %%st(1); fnstsw %0; fstp %%st(0); fstp %%st(0)":"=am"(flags):"m"(left),"m"(right):"st","st(1)");
 else __asm__ volatile("fldt %2; fldt %1; fcom %%st(1); fnstsw %0; fstp %%st(0); fstp %%st(0)":"=am"(flags):"m"(left),"m"(right):"st","st(1)");
 cars_x87_raise(c,flags);
 c.x87_status=std::uint16_t((c.x87_status&~0x4700u)|(flags&0x4500u));
#else
 x86_trap(c,c.eip_atual,"x87 comparacao ext80 indisponivel");
#endif
}
inline void cars_x87_fild(X86Context& c,const std::uint8_t* b,std::uint32_t a,unsigned n) {
 cars_require_x87(c);std::uint64_t raw=0;
 for(unsigned i=0;i<n;++i)raw|=std::uint64_t(b[std::uint32_t(a+i)])<<(i*8);
 if(n<8 && (raw&(std::uint64_t{1}<<(n*8-1))))raw|=~((std::uint64_t{1}<<(n*8))-1);
#if defined(CARS_SOFTFLOAT)
 cars_x87_push(c,i64_to_extF80(std::bit_cast<std::int64_t>(raw)));
#else
 cars_x87_push(c,static_cast<long double>(std::bit_cast<std::int64_t>(raw)));
#endif
}
inline void cars_x87_fistp(X86Context& c,std::uint8_t* b,std::uint32_t a,unsigned n) {
 cars_check_code_write(a,n);
 CarsX87Host host(c);
#if defined(CARS_SOFTFLOAT)
 const auto v=cars_x87_get(c,0);const auto mode=softfloat_roundingMode;
 auto op=[&](std::uint_fast8_t rounding)->std::int64_t{return n==8?extF80_to_i64(v,rounding,true):extF80_to_i32(v,rounding,true);};
 auto out=op(mode);auto f=softfloat_exceptionFlags;
 if(n==2&&(out<-32768||out>32767)){out=-32768;f=softfloat_flag_invalid;}
 if(f&softfloat_flag_invalid)out=n==2?-32768:n==4?std::numeric_limits<std::int32_t>::min():std::numeric_limits<std::int64_t>::min();
 bool up=false;if((f&softfloat_flag_inexact)&&!(f&softfloat_flag_invalid)){softfloat_exceptionFlags=0;auto trunc=op(softfloat_round_minMag);auto magnitude=[](std::int64_t x){return x<0?std::uint64_t(0)-std::uint64_t(x):std::uint64_t(x);};up=magnitude(out)>magnitude(trunc);}
 cars_x87_raise(c,cars_soft_flags(f));c.x87_status=std::uint16_t((c.x87_status&~0x200u)|(up?0x200u:0));
 for(unsigned i=0;i<n;++i)b[std::uint32_t(a+i)]=std::uint8_t(std::uint64_t(out)>>(i*8));cars_x87_pop(c);
#elif defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
 const auto v=cars_x87_get(c,0);std::uint16_t flags{};std::uint64_t raw{};
 if(n==2){std::int16_t out;__asm__ volatile("fldt %2; fistps %0; fnstsw %1":"=m"(out),"=am"(flags):"m"(v):"st");raw=std::uint16_t(out);}
 else if(n==4){std::int32_t out;__asm__ volatile("fldt %2; fistpl %0; fnstsw %1":"=m"(out),"=am"(flags):"m"(v):"st");raw=std::uint32_t(out);}
 else {std::int64_t out;__asm__ volatile("fldt %2; fistpq %0; fnstsw %1":"=m"(out),"=am"(flags):"m"(v):"st");raw=std::uint64_t(out);}
 cars_x87_raise(c,flags);c.x87_status=std::uint16_t((c.x87_status&~0x200u)|(flags&0x200u));
 for(unsigned i=0;i<n;++i)b[std::uint32_t(a+i)]=std::uint8_t(raw>>(i*8));
 cars_x87_pop(c);
#else
 x86_trap(c,c.eip_atual,"FISTP ext80 indisponível");
#endif
}
inline void cars_x87_change_sign(X86Context& c,bool abs) {
 const auto v=cars_x87_get(c,0);
#if defined(CARS_SOFTFLOAT)
 auto raw=cars_x87_raw(v);raw.exp=std::uint16_t(abs?(raw.exp&0x7fffu):(raw.exp^0x8000u));cars_x87_set(c,0,cars_x87_from_raw(raw.sig,raw.exp));
#else
 cars_x87_set(c,0,abs?std::fabs(v):-v);
#endif
 c.x87_status&=~0x200u;
}
inline void cars_x87_exchange(X86Context& c,unsigned i) {
 const auto a=cars_x87_get(c,0),b=cars_x87_get(c,i);cars_x87_set(c,0,b);cars_x87_set(c,i,a);c.x87_status&=~0x200u;
}
inline void cars_x87_compare_flags(X86Context& c,unsigned i,bool unordered) {
 CarsX87Host host(c);
#if defined(CARS_SOFTFLOAT)
 const auto a=cars_x87_get(c,0),b=cars_x87_get(c,i);const bool nan=cars_x87_nan(a)||cars_x87_nan(b);
 unsigned flags=0;bool less=false,equal=false;
 if(nan){if(!unordered||extF80_isSignalingNaN(a)||extF80_isSignalingNaN(b))flags=1;}
 else{if(cars_x87_denormal(a)||cars_x87_denormal(b))flags=2;less=extF80_lt_quiet(a,b);equal=extF80_eq(a,b);}
 cars_x87_raise(c,flags|host.exceptions());c.cf=nan||less;c.pf=nan;c.zf=nan||equal;c.of=c.sf=c.af=0;c.x87_status&=~0x200u;cars_x87_pop(c);
#elif defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
 const auto a=cars_x87_get(c,0),b=cars_x87_get(c,i);std::uint16_t sw{};unsigned char z,p,carry;
 // Compare ST0 with ST1, then empty the host stack. Guest stack is separate.
 if(unordered) {__asm__ volatile("fldt %5; fldt %4; fucomip %%st(1), %%st; setz %0; setp %1; setc %2; fnstsw %3; fstp %%st(0)":"=qm"(z),"=qm"(p),"=qm"(carry),"=am"(sw):"m"(a),"m"(b):"st","cc");}
 else {__asm__ volatile("fldt %5; fldt %4; fcomip %%st(1), %%st; setz %0; setp %1; setc %2; fnstsw %3; fstp %%st(0)":"=qm"(z),"=qm"(p),"=qm"(carry),"=am"(sw):"m"(a),"m"(b):"st","cc");}
 cars_x87_raise(c,sw);c.zf=z;c.pf=p;c.cf=carry;c.of=c.sf=c.af=0;c.x87_status&=~0x200u;cars_x87_pop(c);
#else
 x86_trap(c,c.eip_atual,"FCOMIP ext80 indisponível");
#endif
}
enum class CarsX87Native { frndint,fscale,fsin,fcos,fptan,fpatan,f2xm1,fyl2x };
inline void cars_x87_native(X86Context& c,CarsX87Native op) {
 CarsX87Host host(c);
#if defined(CARS_SOFTFLOAT)
 const auto a=cars_x87_get(c,0);
 if(op==CarsX87Native::frndint){
  cars_x87_set(c,0,cars_x87_soft_value(c,[&](){return extF80_roundToInt(a,softfloat_roundingMode,true);},cars_x87_denormal(a)?2u:0u));return;
 }
 // AArch64 binary128 libm path. This preserves ext80 inputs; hardware
 // transcendental last-bit accuracy remains subject to differential tests.
 if constexpr (sizeof(long double)==16 && std::numeric_limits<long double>::digits==113) {
  const bool two=op==CarsX87Native::fscale||op==CarsX87Native::fpatan||op==CarsX87Native::fyl2x;
  const auto b=two?cars_x87_get(c,1):a;
  auto to_quad=[](CarsX87Value v){
   auto bits=extF80_to_f128(v);long double q{};
   std::memcpy(&q,&bits,sizeof(bits));return q;
  };
  auto from_quad=[](long double q){
   float128_t bits{};std::memcpy(&bits,&q,sizeof(bits));return f128_to_extF80(bits);
  };
  const auto x=to_quad(a),y=to_quad(b);
  const unsigned input_flags=cars_soft_flags(softfloat_exceptionFlags);
  const bool trig=op==CarsX87Native::fsin||op==CarsX87Native::fcos||op==CarsX87Native::fptan;
  if(trig&&std::isfinite(x)&&std::fabs(x)>=0x1p63L){
   c.x87_status=std::uint16_t((c.x87_status&~0x200u)|0x400u);return;
  }
  if(op==CarsX87Native::f2xm1&&std::isfinite(x)&&std::fabs(x)>1.0L)
   x86_trap(c,c.eip_atual,"F2XM1 fora do dominio definido");
  struct SavedEnv {std::fenv_t saved{};bool ok=std::feholdexcept(&saved)==0;~SavedEnv(){if(ok)std::fesetenv(&saved);}} env;
  if(!env.ok)x86_trap(c,c.eip_atual,"falha salvando ambiente de ponto flutuante");
  // Scaling is an exact power-of-two operation except at the exponent limits.
  // Respect guest directed rounding at those limits before ext80 conversion.
  constexpr int rounds[]={FE_TONEAREST,FE_DOWNWARD,FE_UPWARD,FE_TOWARDZERO};
  const unsigned rc=(c.x87_control>>10)&3u;
  std::fesetround(op==CarsX87Native::fscale?rounds[rc]:FE_TONEAREST);
  long double result{};
  switch(op){
   case CarsX87Native::fscale:
    if(std::isnan(x)||std::isnan(y))result=x+y;
    else if(std::isinf(y)){
     if((y>0&&x==0)||(y<0&&std::isinf(x)))result=std::numeric_limits<long double>::quiet_NaN();
     else result=y>0?std::copysign(std::numeric_limits<long double>::infinity(),x):std::copysign(0.0L,x);
    } else result=std::scalbn(x,static_cast<int>(std::clamp(std::trunc(y),-32768.0L,32768.0L)));
    break;
   case CarsX87Native::fsin:case CarsX87Native::fcos:case CarsX87Native::fptan:{
    // Intel SDM vol. 1 §8.3.8: the x87 range-reduction constant is
    // 0.C90FDAA22168C234C * 2^2, not the full binary128 value of pi.
    constexpr long double half_pi_x87=0x1.921fb54442d184698p+0L;
    if(!std::isfinite(x)||std::fabs(x)<=half_pi_x87/2){
     result=op==CarsX87Native::fsin?std::sin(x):op==CarsX87Native::fcos?std::cos(x):std::tan(x);
    }else{
     int quadrant=0;const auto r=std::remquo(x,half_pi_x87,&quadrant);
     const auto q=static_cast<unsigned>(quadrant)&3u;
     if(op==CarsX87Native::fsin)result=q==0?std::sin(r):q==1?std::cos(r):q==2?-std::sin(r):-std::cos(r);
     else if(op==CarsX87Native::fcos)result=q==0?std::cos(r):q==1?-std::sin(r):q==2?-std::cos(r):std::sin(r);
     else result=(q&1)?-1.0L/std::tan(r):std::tan(r);
    }
    break;
   }
   case CarsX87Native::fpatan:result=std::atan2(y,x);break;
   case CarsX87Native::f2xm1:result=std::expm1(x*0.693147180559945309417232121458176568L);break;
   case CarsX87Native::fyl2x:result=y*std::log2(x);break;
   case CarsX87Native::frndint:break;
  }
  const int fe=std::fetestexcept(FE_ALL_EXCEPT);
  unsigned flags=input_flags;
  if((fe&FE_INVALID)||(std::isnan(result)&&!std::isnan(x)&&(!two||!std::isnan(y))))flags|=1u;
  if(fe&FE_DIVBYZERO)flags|=4u;
  if(fe&FE_OVERFLOW)flags|=8u;
  if(fe&FE_UNDERFLOW)flags|=16u;
  if(fe&FE_INEXACT)flags|=32u;
  if(!(flags&1u)&&(cars_x87_denormal(a)||(two&&cars_x87_denormal(b))))flags|=2u;
  // Intel transcendental results use extended precision regardless of PC.
  extF80_roundingPrecision=80;softfloat_exceptionFlags=0;
  auto out=from_quad(result);
  unsigned conversion=cars_soft_flags(softfloat_exceptionFlags);
  // Intel's indefinite value for invalid operations with non-NaN operands.
  if((flags&1u)&&!cars_x87_nan(a)&&(!two||!cars_x87_nan(b)))
   out=cars_x87_from_raw(0xc000000000000000ull,0xffffu);
  if(op==CarsX87Native::fscale&&(flags&8u)&&std::isfinite(x)&&std::isfinite(y)){
   const bool neg=std::signbit(x);
   if(rc==3||(rc==1&&!neg)||(rc==2&&neg))
    out=cars_x87_from_raw(0xffffffffffffffffull,std::uint16_t(0x7ffeu|(neg?0x8000u:0u)));
  }
  bool tiny_sin=false,tiny_sin_up=false;
  // For tiny nonzero sin inputs the true magnitude is strictly below the
  // operand, even when binary128 cannot represent the correction.
  if(op==CarsX87Native::fsin&&std::isfinite(x)&&x!=0&&std::fabs(x)<0x1p-100L){
   auto raw=cars_x87_raw(a);const bool neg=(raw.exp&0x8000u)!=0;
   const bool toward_zero=rc==3||(rc==1&&!neg)||(rc==2&&neg);
   if(toward_zero){
    const auto exponent=raw.exp&0x7fffu;
    if(exponent&&raw.sig==0x8000000000000000ull){
     raw.exp=std::uint16_t((raw.exp&0x8000u)|(exponent-1));
     raw.sig=exponent==1?0x7fffffffffffffffull:0xffffffffffffffffull;
    }else --raw.sig;
   }
   out=cars_x87_from_raw(raw.sig,raw.exp);
   tiny_sin=true;tiny_sin_up=!toward_zero;
   flags|=32u;if((raw.exp&0x7fffu)==0)flags|=16u;
   conversion=0;
  }
  bool up=tiny_sin&&tiny_sin_up;
  if(conversion&32u){
   const auto mode=softfloat_roundingMode;softfloat_roundingMode=softfloat_round_minMag;
   softfloat_exceptionFlags=0;const auto truncated=from_quad(result);softfloat_roundingMode=mode;
   up=cars_x87_magnitude_greater(out,truncated);
  }
  if(op==CarsX87Native::fcos&&std::isfinite(x)&&x!=0&&std::fabs(x)<0x1p-100L){
   // cos(x) is just below 1 for tiny, nonzero x.
   out=(rc==1||rc==3)?cars_x87_from_raw(0xffffffffffffffffull,0x3ffeu):i32_to_extF80(1);
   flags|=32u;conversion=0;up=rc==0||rc==2;
  }
  if(op==CarsX87Native::fptan&&std::isfinite(x)&&x!=0&&std::fabs(x)<0x1p-100L){
   // The hardware's tiny-argument tangent approximation returns x itself.
   out=a;flags|=32u;if(cars_x87_denormal(a))flags|=16u;
   conversion=0;up=false;
  }
  // atan(t) has strictly smaller magnitude than t for tiny nonzero t.
  // If the divisor is an exact power of two and the quotient is exactly
  // representable in ext80, preserve the direction of that tiny correction.
  if(op==CarsX87Native::fpatan&&std::isfinite(x)&&std::isfinite(y)&&x>0&&
     cars_x87_raw(a).sig==0x8000000000000000ull&&y!=0){
   const auto q=y/x;
   if(q!=0&&std::fabs(q)<0x1p-60L&&result==q){
    auto raw=cars_x87_raw(out);const bool neg=(raw.exp&0x8000u)!=0;
    const bool exact_quotient=to_quad(out)==q;
    const bool toward_zero=rc==3||(rc==1&&!neg)||(rc==2&&neg);
    if(exact_quotient&&toward_zero){
     const auto exponent=raw.exp&0x7fffu;
     if(exponent&&raw.sig==0x8000000000000000ull){
      raw.exp=std::uint16_t((raw.exp&0x8000u)|(exponent-1));
      raw.sig=exponent==1?0x7fffffffffffffffull:0xffffffffffffffffull;
     }else if(raw.sig)--raw.sig;
     out=cars_x87_from_raw(raw.sig,raw.exp);up=false;
    }else if(exact_quotient){up=true;}
    flags|=32u;
   }
  }
  if(op==CarsX87Native::fyl2x&&std::isfinite(x)&&std::isfinite(y)&&x>0&&x!=1&&y!=0){
   // The hardware logarithm is approximate even for exact powers of two.
   flags|=32u;
   if(cars_x87_denormal(b)&&(cars_x87_raw(out).exp&0x7fffu)==0)flags|=16u;
  }
  cars_x87_raise(c,flags|conversion);
  c.x87_status=std::uint16_t(c.x87_status&~0x600u);
  if(op==CarsX87Native::fptan){
   cars_x87_set(c,0,out);
   cars_x87_push(c,cars_x87_nan(out)?out:i32_to_extF80(1));
  }
  else if(op==CarsX87Native::fpatan||op==CarsX87Native::fyl2x){cars_x87_set(c,1,out);cars_x87_pop(c);}
  else cars_x87_set(c,0,out);
  if(up)c.x87_status|=0x200u;
  return;
 }
 x86_trap(c,c.eip_atual,"backend binary128 x87 indisponivel");
#elif defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
 const auto a=cars_x87_get(c,0);long double out{},extra{};std::uint16_t sw{};
 const bool two=op==CarsX87Native::fscale||op==CarsX87Native::fpatan||op==CarsX87Native::fyl2x;
 const auto b=two?cars_x87_get(c,1):0.0L;
 switch(op) {
 case CarsX87Native::frndint:__asm__ volatile("fldt %2; frndint; fnstsw %1; fstpt %0":"=m"(out),"=am"(sw):"m"(a):"st");break;
 case CarsX87Native::fsin:__asm__ volatile("fldt %2; fsin; fnstsw %1; fstpt %0":"=m"(out),"=am"(sw):"m"(a):"st");break;
 case CarsX87Native::fcos:__asm__ volatile("fldt %2; fcos; fnstsw %1; fstpt %0":"=m"(out),"=am"(sw):"m"(a):"st");break;
 case CarsX87Native::f2xm1:__asm__ volatile("fldt %2; f2xm1; fnstsw %1; fstpt %0":"=m"(out),"=am"(sw):"m"(a):"st");break;
 case CarsX87Native::fscale:__asm__ volatile("fldt %3; fldt %2; fscale; fnstsw %1; fstpt %0; fstp %%st(0)":"=m"(out),"=am"(sw):"m"(a),"m"(b):"st");break;
 case CarsX87Native::fpatan:__asm__ volatile("fldt %3; fldt %2; fpatan; fnstsw %1; fstpt %0":"=m"(out),"=am"(sw):"m"(a),"m"(b):"st");break;
 case CarsX87Native::fyl2x:__asm__ volatile("fldt %3; fldt %2; fyl2x; fnstsw %1; fstpt %0":"=m"(out),"=am"(sw):"m"(a),"m"(b):"st");break;
 case CarsX87Native::fptan:
  __asm__ volatile("fldt %3; fptan; fnstsw %%ax; movw %%ax,%2; testw $0x400,%%ax; jnz 1f; fstpt %0; fstpt %1; jmp 2f; 1: fstpt %0; 2:":"=m"(out),"=m"(extra),"=m"(sw):"m"(a):"ax","st","cc");break;
 }
 cars_x87_raise(c,sw);
 if(op==CarsX87Native::fptan&&!(sw&0x400u)){cars_x87_set(c,0,extra);cars_x87_push(c,out);}
 else if(op==CarsX87Native::fpatan||op==CarsX87Native::fyl2x){cars_x87_set(c,1,out);cars_x87_pop(c);}
 else cars_x87_set(c,0,out);
 // FPTAN's internal push clears C1 in the generic guest stack helper.
 // Restore the actual instruction's condition bits after stack mutation.
 c.x87_status=std::uint16_t((c.x87_status&~0x600u)|(sw&0x600u));
#else
 x86_trap(c,c.eip_atual,"operação x87 ext80 indisponível");
#endif
}


inline CarsX87Value cars_x87_int_value(std::uint32_t v,unsigned bytes){
 const auto signed_value=bytes==2?std::int32_t(std::bit_cast<std::int16_t>(std::uint16_t(v))):std::bit_cast<std::int32_t>(v);
#if defined(CARS_SOFTFLOAT)
 return i32_to_extF80(signed_value);
#else
 return static_cast<long double>(signed_value);
#endif
}
inline void cars_x87_examine(X86Context& c){
 const unsigned p=c.x87_top;unsigned bits=0;
 if(!(c.x87_used&(1u<<p)))bits=0x4100;
 else {const auto v=cars_x87_raw(c.x87[p]);const unsigned e=v.exp&0x7fff;
  if(v.exp&0x8000)bits|=0x0200;
  if(!e)bits|=v.sig?0x4400:0x4000;
  else if(!(v.sig>>63)){} // unsupported format
  else if(e==0x7fff)bits|=(v.sig&0x7fffffffffffffffull)?0x0100:0x0500;
  else bits|=0x0400;
 }
 c.x87_status=std::uint16_t((c.x87_status&~0x4700u)|bits);
}


inline std::uint32_t cars_bit_op(X86Context& c,std::uint32_t value,std::uint32_t index,unsigned width,unsigned kind){
 const auto mask=std::uint32_t(1)<<(index&(width-1));c.cf=(value&mask)!=0;
 switch(kind){case 1:return value|mask;case 2:return value&~mask;case 3:return value^mask;default:return value;}
}
inline void cars_bit_mem(X86Context& c,std::uint8_t* b,std::uint32_t address,std::uint32_t bit,unsigned w,unsigned kind,bool immediate){
 if(!immediate){
  const auto index=w==16?std::int32_t(std::bit_cast<std::int16_t>(std::uint16_t(bit))):std::bit_cast<std::int32_t>(bit);
  auto word=index/static_cast<std::int32_t>(w);if(index<0&&index%static_cast<std::int32_t>(w))--word;
  address+=std::uint32_t(std::int64_t(word)*(w/8));
 }
 const auto result=cars_bit_op(c,cars_load_n(b,address,w/8),bit,w,kind);
 if(kind)cars_store_n(b,address,result,w/8);
}

using CarsVec=std::array<std::uint32_t,4>;
inline CarsVec cars_vec_load(X86Context& c,const std::uint8_t* b,std::uint32_t a,unsigned n,bool aligned) {
 if(aligned && (a&15u)) x86_trap(c,c.eip_atual,"SSE acesso desalinhado");
 CarsVec v{};for(unsigned i=0;i<n;++i)v[i/4]|=std::uint32_t(b[std::uint32_t(a+i)])<<((i%4)*8);
 return v;
}
inline void cars_vec_store(X86Context& c,std::uint8_t* b,std::uint32_t a,const CarsVec& v,unsigned n,unsigned lane,bool aligned) {
 if(aligned && (a&15u)) x86_trap(c,c.eip_atual,"SSE acesso desalinhado");
 cars_check_code_write(a,n);
 for(unsigned i=0;i<n;++i)b[std::uint32_t(a+i)]=std::uint8_t(v[lane+i/4]>>((i%4)*8));
}
inline void cars_vec_move(CarsVec& d,CarsVec v,unsigned n,unsigned lane,bool preserve) {
 if(!preserve)d={};
 for(unsigned i=0;i<n/4;++i)d[lane+i]=v[i];
}
enum class CarsSse { addss,subss,mulss,divss,minss,maxss,sqrtss,mulps,addps,subps,addsd,mulsd,subsd,divsd,xorps,andps,orps,andnps,pxor,paddd,unpcklps,unpckhps,cvtsi2ss,cvtss2sd,cvtsd2ss,cvtsi2sd,andpd,orpd,xorpd,andnpd,mulpd,addpd,subpd,divpd,pcmpeqd,psubd,psubq,pmaxsw,cvtdq2pd,paddb,psubb,pcmpeqb,pcmpeqw,unpcklpd,unpckhpd };
inline std::uint64_t cars_vec_qword(const CarsVec& v,unsigned i){return std::uint64_t(v[i*2])|(std::uint64_t(v[i*2+1])<<32);}
inline void cars_vec_put_qword(CarsVec& v,unsigned i,std::uint64_t x){v[i*2]=std::uint32_t(x);v[i*2+1]=std::uint32_t(x>>32);}
inline void cars_sse_shift_qword(CarsVec& d,std::uint64_t count,bool right){for(unsigned i=0;i<2;++i){auto v=cars_vec_qword(d,i);cars_vec_put_qword(d,i,count>=64?0:right?v>>count:v<<count);}}
inline std::uint32_t cars_sse_movemask(const CarsVec& v){std::uint32_t result=0;for(unsigned i=0;i<16;++i)result|=((v[i/4]>>(8*(i%4)+7))&1u)<<i;return result;}
inline void cars_sse_insert_word(CarsVec& d,std::uint32_t v,unsigned i){const auto sh=16*(i%2);d[i/2]=(d[i/2]&~(65535u<<sh))|((v&65535u)<<sh);}
inline void cars_sse_half_move(CarsVec& d,CarsVec s,bool high_to_low){if(high_to_low){d[0]=s[2];d[1]=s[3];}else{d[2]=s[0];d[3]=s[1];}}
inline void cars_sse_shuffle_dwords(CarsVec& d,CarsVec s,unsigned imm){for(unsigned i=0;i<4;++i)d[i]=s[(imm>>(2*i))&3];}
inline void cars_sse_shuffle(CarsVec& d,CarsVec s,unsigned imm) {
 const auto a=d;d={a[imm&3],a[(imm>>2)&3],s[(imm>>4)&3],s[(imm>>6)&3]};
}
inline void cars_sse_flags(X86Context& c,unsigned flags) {
 c.mxcsr|=flags&63u;
 if((flags&63u)&~(c.mxcsr>>7))x86_trap(c,c.eip_atual,"exceção SSE sem máscara");
}
inline float cars_float(std::uint32_t v) {return std::bit_cast<float>(v);}
inline double cars_double(const CarsVec& v) {return std::bit_cast<double>(std::uint64_t(v[0])|(std::uint64_t(v[1])<<32));}
inline void cars_put_double(CarsVec& d,double v) {auto b=std::bit_cast<std::uint64_t>(v);d[0]=std::uint32_t(b);d[1]=std::uint32_t(b>>32);}
inline bool cars_snan(std::uint32_t v) {return (v&0x7f800000u)==0x7f800000u && (v&0x7fffffu) && !(v&0x400000u);}
inline void cars_sse_compare64(X86Context& c,CarsVec a,CarsVec b,bool ordered){
 auto x=cars_vec_qword(a,0),y=cars_vec_qword(b,0);
 constexpr std::uint64_t exp=0x7ff0000000000000ull,frac=0x000fffffffffffffull,sign=0x8000000000000000ull,quiet=0x0008000000000000ull;
 auto isnan=[](std::uint64_t v){return (v&exp)==exp&&(v&frac);};
 const bool nx=isnan(x),ny=isnan(y),nan=nx||ny;
 if(nan){if(ordered||(nx&&!(x&quiet))||(ny&&!(y&quiet)))cars_sse_flags(c,1);}
 else {
  auto normalize=[&](std::uint64_t v){if(!(v&exp)&&(v&frac)){if(c.mxcsr&64u)return v&sign;cars_sse_flags(c,2);}return v;};
  x=normalize(x);y=normalize(y);
 }
 const auto dx=std::bit_cast<double>(x),dy=std::bit_cast<double>(y);
 c.zf=nan||dx==dy;c.pf=nan;c.cf=nan||dx<dy;c.of=c.sf=c.af=0;
}
inline void cars_sse_compare(X86Context& c,CarsVec a,CarsVec b,bool ordered) {
 auto normalize=[&](std::uint32_t v){if((v&0x7f800000u)==0 && (v&0x7fffffu)){if(c.mxcsr&64u)return v&0x80000000u;cars_sse_flags(c,2);}return v;};
 a[0]=normalize(a[0]);b[0]=normalize(b[0]);
 const auto x=cars_float(a[0]),y=cars_float(b[0]);
 const bool nan=std::isnan(x)||std::isnan(y);
 if(nan && (ordered||cars_snan(a[0])||cars_snan(b[0])))cars_sse_flags(c,1);
 c.zf=nan||x==y;c.pf=nan;c.cf=nan||x<y;c.of=c.sf=c.af=0;
}
#if defined(__x86_64__) || defined(_M_X64)
struct CarsSseHost {
 X86Context& c; unsigned old;
 explicit CarsSseHost(X86Context& ctx):c(ctx),old(_mm_getcsr()) {
  _mm_setcsr((c.mxcsr&0xffc0u)|0x1f80u);
 }
 void finish() {cars_sse_flags(c,_mm_getcsr()&63u);}
 ~CarsSseHost(){_mm_setcsr(old);}
};
#endif

#if defined(CARS_SOFTFLOAT)
struct CarsSseSoft {
 X86Context& c;std::uint_fast8_t old_round=softfloat_roundingMode,old_flags=softfloat_exceptionFlags,old_tiny=softfloat_detectTininess;
 unsigned extra=0;
 explicit CarsSseSoft(X86Context& ctx):c(ctx){softfloat_roundingMode=cars_soft_round(c.mxcsr>>13);softfloat_exceptionFlags=0;softfloat_detectTininess=softfloat_tininess_afterRounding;}
 ~CarsSseSoft(){softfloat_roundingMode=old_round;softfloat_exceptionFlags=old_flags;softfloat_detectTininess=old_tiny;}
 template<class T> T input(T v,bool denormal_flag=true){
  constexpr T sign=T(1)<<(sizeof(T)*8-1),exponent=sizeof(T)==4?T(0x7f800000u):T(0x7ff0000000000000ull);
  if(!(v&exponent)&&(v&~(sign|exponent))){if(c.mxcsr&64u)return v&sign;if(denormal_flag)extra|=2;}
  return v;
 }
 template<class T> T output(T v){
  constexpr T sign=T(1)<<(sizeof(T)*8-1),exponent=sizeof(T)==4?T(0x7f800000u):T(0x7ff0000000000000ull);
  if((c.mxcsr&0x8000u)&&!(v&exponent)&&(v&~(sign|exponent))){extra|=48;return v&sign;}return v;
 }
 void finish(){cars_sse_flags(c,cars_soft_flags(softfloat_exceptionFlags)|extra);}
};
template<class T> inline bool cars_sse_nan(T v){
 constexpr T e=sizeof(T)==4?T(0x7f800000u):T(0x7ff0000000000000ull);
 return (v&e)==e && (v&(e-1)&~e)!=0;
}
inline std::uint32_t cars_soft_sse32(CarsSseSoft& sf,std::uint32_t a,std::uint32_t b,CarsSse op){
 const bool minmax=op==CarsSse::minss||op==CarsSse::maxss;
 const bool sqrt=op==CarsSse::sqrtss;
 const bool nan=cars_sse_nan(b)||(!sqrt&&cars_sse_nan(a));
 if(!sqrt)a=sf.input(a,!nan);b=sf.input(b,!nan);
 float32_t x{a},y{b};
 if(minmax){
  if(nan){softfloat_exceptionFlags|=softfloat_flag_invalid;return b;}
  return (op==CarsSse::minss?f32_lt_quiet(x,y):f32_lt_quiet(y,x))?a:b;
 }
 float32_t result{};
 switch(op){
 case CarsSse::addss:case CarsSse::addps:result=f32_add(x,y);break;
 case CarsSse::subss:case CarsSse::subps:result=f32_sub(x,y);break;
 case CarsSse::mulss:case CarsSse::mulps:result=f32_mul(x,y);break;
 case CarsSse::divss:result=f32_div(x,y);break;
 case CarsSse::sqrtss:result=f32_sqrt(y);break;
 default:x86_trap(sf.c,sf.c.eip_atual,"SSE32 SoftFloat op");
 }
 return sf.output(result.v);
}
inline std::uint64_t cars_soft_sse64(CarsSseSoft& sf,std::uint64_t a,std::uint64_t b,CarsSse op){
 const bool nan=cars_sse_nan(a)||cars_sse_nan(b);float64_t x{sf.input(a,!nan)},y{sf.input(b,!nan)},v{};
 switch(op){
 case CarsSse::addsd:case CarsSse::addpd:v=f64_add(x,y);break;
 case CarsSse::subsd:case CarsSse::subpd:v=f64_sub(x,y);break;
 case CarsSse::mulsd:case CarsSse::mulpd:v=f64_mul(x,y);break;
 case CarsSse::divsd:case CarsSse::divpd:v=f64_div(x,y);break;
 default:x86_trap(sf.c,sf.c.eip_atual,"SSE64 SoftFloat op");
 }return sf.output(v.v);
}
#endif


inline void cars_sse_cmpmask(X86Context& c,unsigned slot,CarsVec b,unsigned kind,unsigned pred){
 auto& d=c.xmm[slot];pred&=7;
#if defined(__x86_64__) || defined(_M_X64)
 CarsSseHost host(c);CarsVec result{};
 const auto x=std::bit_cast<__m128>(d),y=std::bit_cast<__m128>(b);
 const auto xd=std::bit_cast<__m128d>(d),yd=std::bit_cast<__m128d>(b);
#define CARS_CMP(N) case N: if(kind==2)result=std::bit_cast<CarsVec>(_mm_cmp_pd(xd,yd,N));else if(kind==1)result=std::bit_cast<CarsVec>(_mm_cmp_ss(x,y,N));else result=std::bit_cast<CarsVec>(_mm_cmp_ps(x,y,N));break
 // SSE2 named predicates are used rather than AVX-only generic intrinsics.
#undef CARS_CMP
#define CARS_CMP(N,NAME) case N: if(kind==2)result=std::bit_cast<CarsVec>(_mm_cmp##NAME##_pd(xd,yd));else if(kind==1)result=std::bit_cast<CarsVec>(_mm_cmp##NAME##_ss(x,y));else result=std::bit_cast<CarsVec>(_mm_cmp##NAME##_ps(x,y));break
 switch(pred){CARS_CMP(0,eq);CARS_CMP(1,lt);CARS_CMP(2,le);CARS_CMP(3,unord);CARS_CMP(4,neq);CARS_CMP(5,nlt);CARS_CMP(6,nle);CARS_CMP(7,ord);}
#undef CARS_CMP
 host.finish();d=result;
#elif defined(CARS_SOFTFLOAT)
 CarsSseSoft host(c);CarsVec result=d;
 const bool signal=pred==1||pred==2||pred==5||pred==6;
 auto evaluate=[&](bool nan,bool eq,bool lt){switch(pred){case 0:return !nan&&eq;case 1:return !nan&&lt;case 2:return !nan&&(lt||eq);case 3:return nan;case 4:return nan||!eq;case 5:return nan||!lt;case 6:return nan||!(lt||eq);default:return !nan;}};
 if(kind==2){for(unsigned i=0;i<2;++i){
  auto a=cars_vec_qword(d,i),v=cars_vec_qword(b,i);const bool nan=cars_sse_nan(a)||cars_sse_nan(v);
  float64_t x{host.input(a,!nan)},y{host.input(v,!nan)};
  if(nan&&(signal||f64_isSignalingNaN(x)||f64_isSignalingNaN(y)))softfloat_exceptionFlags|=softfloat_flag_invalid;
  bool yes=evaluate(nan,!nan&&f64_eq(x,y),!nan&&f64_lt_quiet(x,y));cars_vec_put_qword(result,i,yes?~std::uint64_t(0):0);
 }}else for(unsigned i=0;i<(kind==1?1u:4u);++i){
  auto a=d[i],v=b[i];const bool nan=cars_sse_nan(a)||cars_sse_nan(v);
  float32_t x{host.input(a,!nan)},y{host.input(v,!nan)};
  if(nan&&(signal||f32_isSignalingNaN(x)||f32_isSignalingNaN(y)))softfloat_exceptionFlags|=softfloat_flag_invalid;
  result[i]=evaluate(nan,!nan&&f32_eq(x,y),!nan&&f32_lt_quiet(x,y))?0xffffffffu:0u;
 }
 host.finish();d=result;
#else
 x86_trap(c,c.eip_atual,"SSE CMP backend indisponivel");
#endif
}

inline std::uint32_t cars_sse_to_int(X86Context& c,CarsVec b,bool dbl,bool trunc) {
#if defined(__x86_64__) || defined(_M_X64)
 CarsSseHost host(c);std::int32_t result;
 if(dbl) {const auto v=std::bit_cast<__m128d>(b);result=trunc?_mm_cvttsd_si32(v):_mm_cvtsd_si32(v);}
 else {const auto v=std::bit_cast<__m128>(b);result=trunc?_mm_cvttss_si32(v):_mm_cvtss_si32(v);}
 host.finish();return std::uint32_t(result);
#elif defined(CARS_SOFTFLOAT)
 CarsSseSoft host(c);const auto mode=trunc?softfloat_round_minMag:softfloat_roundingMode;
 const auto result=dbl?f64_to_i32(float64_t{host.input(cars_vec_qword(b,0),false)},mode,true):f32_to_i32(float32_t{host.input(b[0],false)},mode,true);
 const bool invalid=softfloat_exceptionFlags&softfloat_flag_invalid;host.finish();return invalid?0x80000000u:std::uint32_t(result);
#else
 if((c.mxcsr&0xffc0u)!=0x1f80u)x86_trap(c,c.eip_atual,"controle MXCSR ARM64 ainda não validado");
 const double x=dbl?cars_double(b):cars_float(b[0]);const double v=trunc?std::trunc(x):std::nearbyint(x);
 if(!std::isfinite(v)||v<-2147483648.0||v>=2147483648.0){cars_sse_flags(c,1);return 0x80000000u;}
 if(v!=x)cars_sse_flags(c,32);return std::uint32_t(static_cast<std::int32_t>(v));
#endif
}
inline void cars_sse_binary(X86Context& c,unsigned slot,CarsVec b,CarsSse op) {
 auto& d=c.xmm[slot];
 switch(op) {
 case CarsSse::xorpd:case CarsSse::xorps:case CarsSse::pxor:for(unsigned i=0;i<4;++i)d[i]^=b[i];return;
 case CarsSse::andpd:case CarsSse::andps:for(unsigned i=0;i<4;++i)d[i]&=b[i];return;
 case CarsSse::orpd:case CarsSse::orps:for(unsigned i=0;i<4;++i)d[i]|=b[i];return;
 case CarsSse::andnpd:case CarsSse::andnps:for(unsigned i=0;i<4;++i)d[i]=~d[i]&b[i];return;
 case CarsSse::pcmpeqd:for(unsigned i=0;i<4;++i)d[i]=d[i]==b[i]?0xffffffffu:0;return;
 case CarsSse::paddd:for(unsigned i=0;i<4;++i)d[i]+=b[i];return;
 case CarsSse::psubd:for(unsigned i=0;i<4;++i)d[i]-=b[i];return;
 case CarsSse::psubq:for(unsigned i=0;i<2;++i)cars_vec_put_qword(d,i,cars_vec_qword(d,i)-cars_vec_qword(b,i));return;
 case CarsSse::pmaxsw:for(unsigned i=0;i<8;++i){
  const auto sh=16*(i%2);
  const auto lhs=std::bit_cast<std::int16_t>(std::uint16_t(d[i/2]>>sh));
  const auto rhs=std::bit_cast<std::int16_t>(std::uint16_t(b[i/2]>>sh));
  cars_sse_insert_word(d,std::uint16_t(std::max(lhs,rhs)),i);
 }return;
 case CarsSse::cvtdq2pd:for(unsigned i=0;i<2;++i)
  cars_vec_put_qword(d,i,std::bit_cast<std::uint64_t>(static_cast<double>(std::bit_cast<std::int32_t>(b[i]))));return;
 case CarsSse::unpcklpd:d={d[0],d[1],b[0],b[1]};return;
 case CarsSse::unpckhpd:d={d[2],d[3],b[2],b[3]};return;
 case CarsSse::paddb:case CarsSse::psubb:case CarsSse::pcmpeqb:case CarsSse::pcmpeqw:{
  unsigned w=op==CarsSse::pcmpeqw?16:8;const unsigned mask=(1u<<w)-1;
  for(unsigned i=0;i<4;++i){std::uint32_t result=0;for(unsigned sh=0;sh<32;sh+=w){auto x=(d[i]>>sh)&mask,y=(b[i]>>sh)&mask;auto v=op==CarsSse::paddb?x+y:op==CarsSse::psubb?x-y:x==y?mask:0;result|=(v&mask)<<sh;}d[i]=result;}return;
 }
 case CarsSse::unpcklps:d={d[0],b[0],d[1],b[1]};return;
 case CarsSse::unpckhps:d={d[2],b[2],d[3],b[3]};return;
 default:break;
 }
#if defined(__x86_64__) || defined(_M_X64)
 CarsSseHost host(c);
 const auto a=std::bit_cast<__m128>(d),v=std::bit_cast<__m128>(b);
 const auto ad=std::bit_cast<__m128d>(d),vd=std::bit_cast<__m128d>(b);
 CarsVec result=d;
 switch(op) {
 case CarsSse::addss:result=std::bit_cast<CarsVec>(_mm_add_ss(a,v));break;
 case CarsSse::subss:result=std::bit_cast<CarsVec>(_mm_sub_ss(a,v));break;
 case CarsSse::mulss:result=std::bit_cast<CarsVec>(_mm_mul_ss(a,v));break;
 case CarsSse::divss:result=std::bit_cast<CarsVec>(_mm_div_ss(a,v));break;
 case CarsSse::minss:result=std::bit_cast<CarsVec>(_mm_min_ss(a,v));break;
 case CarsSse::maxss:result=std::bit_cast<CarsVec>(_mm_max_ss(a,v));break;
 case CarsSse::sqrtss:result=std::bit_cast<CarsVec>(_mm_sqrt_ss(_mm_move_ss(a,v)));break;
 case CarsSse::mulps:result=std::bit_cast<CarsVec>(_mm_mul_ps(a,v));break;
 case CarsSse::addps:result=std::bit_cast<CarsVec>(_mm_add_ps(a,v));break;
 case CarsSse::subps:result=std::bit_cast<CarsVec>(_mm_sub_ps(a,v));break;
 case CarsSse::addpd:result=std::bit_cast<CarsVec>(_mm_add_pd(ad,vd));break;
 case CarsSse::subpd:result=std::bit_cast<CarsVec>(_mm_sub_pd(ad,vd));break;
 case CarsSse::mulpd:result=std::bit_cast<CarsVec>(_mm_mul_pd(ad,vd));break;
 case CarsSse::divpd:result=std::bit_cast<CarsVec>(_mm_div_pd(ad,vd));break;
 case CarsSse::addsd:result=std::bit_cast<CarsVec>(_mm_add_sd(ad,vd));break;
 case CarsSse::mulsd:result=std::bit_cast<CarsVec>(_mm_mul_sd(ad,vd));break;
 case CarsSse::subsd:result=std::bit_cast<CarsVec>(_mm_sub_sd(ad,vd));break;
 case CarsSse::divsd:result=std::bit_cast<CarsVec>(_mm_div_sd(ad,vd));break;
 case CarsSse::cvtsi2ss:result=std::bit_cast<CarsVec>(_mm_cvtsi32_ss(a,std::bit_cast<std::int32_t>(b[0])));break;
 case CarsSse::cvtsi2sd:result=std::bit_cast<CarsVec>(_mm_cvtsi32_sd(ad,std::bit_cast<std::int32_t>(b[0])));break;
 case CarsSse::cvtss2sd:result=std::bit_cast<CarsVec>(_mm_cvtss_sd(ad,v));break;
 case CarsSse::cvtsd2ss:result=std::bit_cast<CarsVec>(_mm_cvtsd_ss(a,vd));break;
 default:x86_trap(c,c.eip_atual,"SSE op");
 }
 host.finish();d=result;
#elif defined(CARS_SOFTFLOAT)
 CarsSseSoft host(c);CarsVec result=d;
 switch(op){
 case CarsSse::cvtsi2ss:result[0]=i32_to_f32(std::bit_cast<std::int32_t>(b[0])).v;break;
 case CarsSse::cvtsi2sd:cars_vec_put_qword(result,0,i32_to_f64(std::bit_cast<std::int32_t>(b[0])).v);break;
 case CarsSse::cvtss2sd:cars_vec_put_qword(result,0,host.output(f32_to_f64(float32_t{host.input(b[0])}).v));break;
 case CarsSse::cvtsd2ss:result[0]=host.output(f64_to_f32(float64_t{host.input(cars_vec_qword(b,0))}).v);break;
 case CarsSse::addsd:case CarsSse::subsd:case CarsSse::mulsd:case CarsSse::divsd:case CarsSse::addpd:case CarsSse::subpd:case CarsSse::mulpd:case CarsSse::divpd:{unsigned n=(op==CarsSse::addpd||op==CarsSse::subpd||op==CarsSse::mulpd||op==CarsSse::divpd)?2:1;for(unsigned i=0;i<n;++i)cars_vec_put_qword(result,i,cars_soft_sse64(host,cars_vec_qword(d,i),cars_vec_qword(b,i),op));break;}
 default:{unsigned n=(op==CarsSse::addps||op==CarsSse::subps||op==CarsSse::mulps)?4:1;for(unsigned i=0;i<n;++i)result[i]=cars_soft_sse32(host,d[i],b[i],op);break;}
 }
 host.finish();d=result;
#else
 // Portable first pass: only default MXCSR, normal finite values; refuse unvalidated FP edge cases.
 if((c.mxcsr&0xffc0u)!=0x1f80u)x86_trap(c,c.eip_atual,"controle MXCSR ARM64 ainda não validado");
 auto normal=[](auto x){return std::isfinite(x)&&(x==0||std::isnormal(x));};
 auto checked=[&](auto x){if(!normal(x))x86_trap(c,c.eip_atual,"SSE ARM64 caso FP especial");return x;};
 auto fp=[&](auto x,auto y){x=checked(x);y=checked(y);using T=decltype(x);T v{};
  switch(op){
  case CarsSse::addpd:case CarsSse::addss:case CarsSse::addps:case CarsSse::addsd:v=x+y;break;
  case CarsSse::subpd:case CarsSse::subss:case CarsSse::subps:case CarsSse::subsd:v=x-y;break;
  case CarsSse::mulpd:case CarsSse::mulss:case CarsSse::mulps:case CarsSse::mulsd:v=x*y;break;
  case CarsSse::divpd:case CarsSse::divss:case CarsSse::divsd:v=x/y;break;
  case CarsSse::minss:v=x<y?x:y;break;
  case CarsSse::maxss:v=x>y?x:y;break;
  case CarsSse::sqrtss:v=std::sqrt(y);break;
  default:x86_trap(c,c.eip_atual,"SSE op ARM64");
  }return checked(v);};
 if(op==CarsSse::cvtsi2ss)d[0]=std::bit_cast<std::uint32_t>(static_cast<float>(std::bit_cast<std::int32_t>(b[0])));
 else if(op==CarsSse::cvtsi2sd)cars_put_double(d,static_cast<double>(std::bit_cast<std::int32_t>(b[0])));
 else if(op==CarsSse::cvtss2sd)cars_put_double(d,static_cast<double>(checked(cars_float(b[0]))));
 else if(op==CarsSse::cvtsd2ss)d[0]=std::bit_cast<std::uint32_t>(checked(static_cast<float>(checked(cars_double(b)))));
 else if(op==CarsSse::addpd||op==CarsSse::subpd||op==CarsSse::mulpd||op==CarsSse::divpd){for(unsigned i=0;i<2;++i){const auto a=std::bit_cast<double>(cars_vec_qword(d,i)),v=std::bit_cast<double>(cars_vec_qword(b,i));cars_vec_put_qword(d,i,std::bit_cast<std::uint64_t>(fp(a,v)));}}
 else if(op==CarsSse::addsd||op==CarsSse::subsd||op==CarsSse::mulsd||op==CarsSse::divsd)cars_put_double(d,fp(cars_double(d),cars_double(b)));
 else {const unsigned n=op==CarsSse::mulps||op==CarsSse::addps||op==CarsSse::subps?4:1;for(unsigned i=0;i<n;++i)d[i]=std::bit_cast<std::uint32_t>(fp(cars_float(d[i]),cars_float(b[i])));}
#endif
}

enum class StringOp { movs, stos, lods, cmps, scas };
enum class RepMode { none, repeat, equal, unequal };
inline void cars_string(X86Context& c, std::uint8_t* base, StringOp op, unsigned bytes,
                       RepMode rep, bool fs) {
 const bool source=op==StringOp::movs || op==StringOp::lods || op==StringOp::cmps;
 const bool dest=op!=StringOp::lods;
 const bool compare=op==StringOp::cmps || op==StringOp::scas;
 const auto delta=c.df?0u-bytes:bytes;
 while(rep==RepMode::none || c.ecx) {
  const auto src=source?cars_load_n(base,c.esi+(fs?cars_fs_base(c):0u),bytes):c.eax;
  if(op==StringOp::movs || op==StringOp::stos) cars_store_n(base,c.edi,src,bytes);
  else if(op==StringOp::lods) {
   const auto mask=std::uint32_t((std::uint64_t{1}<<(bytes*8))-1);
   c.eax=(c.eax & ~mask) | src;
  } else (void)cars_arit_n(c,src,cars_load_n(base,c.edi,bytes),bytes*8,true);
  if(source) c.esi+=delta;
  if(dest) c.edi+=delta;
  if(rep==RepMode::none) break;
  --c.ecx;
  if(compare && ((rep==RepMode::equal && !c.zf) || (rep==RepMode::unequal && c.zf))) break;
 }
}
inline void cars_store32(std::uint8_t* base,std::uint32_t a,std::uint32_t v) {cars_store_n(base,a,v,4);}
inline std::uint32_t cars_load32(const std::uint8_t* base,std::uint32_t a) {return cars_load_n(base,a,4);}
inline std::uint32_t cars_indirect_slot(X86Context& c,const std::uint8_t* base,std::uint32_t slot,std::uint32_t initial){auto actual=cars_load32(base,slot);if(c.observe_thunk)c.observe_thunk(c,slot);if(actual!=initial&&c.observe_slot_change)c.observe_slot_change(c,slot,initial,actual);return actual;}
)CARS";
 std::vector<std::pair<u64,u64>> ranges;
 if(a.verified_only) for(const auto& [start,fn]:a.functions){
  const u64 end=u64(start)+fn.decoded_bytes;
  if(!ranges.empty() && start<=ranges.back().second)
   ranges.back().second=std::max(ranges.back().second,end);
  else ranges.emplace_back(start,end);
 }
 h<<"inline bool cars_admitted_overlap(std::uint64_t start,std::uint64_t end){\n"
   <<" static constexpr std::array<std::pair<std::uint64_t,std::uint64_t>,"<<ranges.size()<<"> ranges{{";
 for(const auto& [start,end]:ranges)h<<"{"<<start<<"ull,"<<end<<"ull},";
 h<<"}};\n const auto next=std::partition_point(ranges.begin(),ranges.end(),"
   <<" [start](auto range){return range.second<=start;});\n"
   <<" return next!=ranges.end()&&next->first<end;\n}\n";
 for(const auto& [va,unused]:a.functions) { (void)unused; h<<"extern \"C\" void __imp__sub_"<<symbol(va)<<"(X86Context&, std::uint8_t*);\n"; }
 h<<"inline void cars_registrar_funcoes(X86Dispatch& d) {\n";
 for(const auto& section:pe.sections)if(section.executable())h<<"  d.executable.emplace_back("<<u64(pe.image_base)+section.rva<<"u,"<<u64(pe.image_base)+section.rva+std::max(section.raw_size,section.virtual_size)<<"ull);\n";
 for(const auto& [va,unused]:a.functions) { if(unused.instructions.empty())continue; h<<"  cars_register(d,"<<va<<"u,&__imp__sub_"<<symbol(va)<<");\n"; }
 h<<"}\n";
 if(!h)throw std::runtime_error("Falha ao gravar cabeçalho");
 ZydisDecoder decoder; if(!ZYAN_SUCCESS(ZydisDecoderInit(&decoder,ZYDIS_MACHINE_MODE_LEGACY_32,ZYDIS_STACK_WIDTH_32)))throw std::runtime_error("Falha ao iniciar Zydis");
 ZydisFormatter formatter;
 if(!ZYAN_SUCCESS(ZydisFormatterInit(&formatter,ZYDIS_FORMATTER_STYLE_INTEL)))
    throw std::runtime_error("Falha ao configurar formato Intel");
 GenerateSummary result;
 // Record actual emitter results per instruction address; conservative on any trap or missing continuation.
 std::map<u32,bool> emitted;
 std::ofstream unit;
 std::size_t index=0, written=0;
 std::size_t limit=20'000'000;
 if(const char* raw=std::getenv("CARS_AOT_UNIT_BYTES")){
  std::size_t end=0;auto n=std::stoull(raw,&end);
  if(raw[end]||n<65536||n>20000000)throw std::runtime_error("CARS_AOT_UNIT_BYTES must be 65536..20000000");
  limit=static_cast<std::size_t>(n);
 }
 const std::string prologue=std::string("#include \"cars_runtime.hpp\"\n")+
 (a.block_mode ? "#define T(a,m) do { if(ctx.dispatch && ctx.dispatch->collect_aot_gap) { ctx.indirect_target=a; return ctx.dispatch->collect_aot_gap(ctx,base); } x86_trap(ctx,a,#m); } while(false)\n"
               : "#define T(a,m) x86_trap(ctx,a,#m)\n")+

 "#if defined(__clang__)\n#define CARS_BLOCK_TRANSFER(f,target) [[clang::musttail]] return f(ctx,base)\n"
 "#else\n#define CARS_BLOCK_TRANSFER(f,target) do { (void)f; ctx.eip_atual=target; return; } while(false)\n#endif\n";

 std::ofstream jumps(dir/"saltos_indiretos.tsv");
 if(!jumps)throw std::runtime_error("Falha ao criar relatório de saltos indiretos");
 jumps<<"funcao\tendereco\tmotivo\talvo_estatico\tinstrucao\n";
 std::ofstream traps(dir/"instrucoes_nao_suportadas.txt");
 if(!traps)throw std::runtime_error("Falha ao criar relatório de instruções não suportadas");
 traps<<"Função | Endereço | Instrução ou motivo\n";
 for(const auto& [start,fn]:a.functions) {
  std::ostringstream out;
  bool local_dynamic=false;
  const auto emit_tail=[&](u32 target) {
   if(a.block_mode){
    out<<"{ auto f=cars_block_handler(ctx,base,"<<target<<"u,false); CARS_BLOCK_TRANSFER(f,"<<target<<"u); }\n";
    return;
   }
   out<<"{ auto f = cars_lookup(ctx,"<<target<<"u); if(f) f(ctx,base); else __imp__sub_"
      <<symbol(target)<<"(ctx,base); return; }\n";
  };
  ++result.functions; const auto name=symbol(start);
  out<<"extern \"C\" void __imp__sub_"<<name<<"(X86Context& ctx, std::uint8_t* base) {\n";
  if(fn.instructions.contains(start)) out<<"  goto L"<<symbol(start)<<";\n";
  else { out<<"  x86_trap(ctx,"<<start<<"u,\"entrada sem instrução analisada\");\n"; ++result.unsupported; traps<<hex(start)<<" | "<<hex(start)<<" | entrada sem instrução analisada\n"; }
  std::set<u32> checkpoint_targets=fn.direct_branches;
  for(const auto& [site,targets]:fn.switch_targets)for(auto target:targets)checkpoint_targets.insert(target);
  for(u32 ip:fn.instructions) { bool done=false; const auto traps_before=result.unsupported;
   out<<"L"<<symbol(ip)<<":\n";
   auto bytes=pe.code_view(ip); ZydisDecodedInstruction ins{}; ZydisDecodedOperand ops[ZYDIS_MAX_OPERAND_COUNT]{};
   if(bytes.empty() || !ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder,bytes.data(),bytes.size(),&ins,ops)))throw std::runtime_error("Falha ao decodificar instrução durante geração");
   out<<"  ctx.eip_atual = "<<ip<<"u;\n";
   if(ip==start||checkpoint_targets.contains(ip))out<<"  if(ctx.checkpoint)ctx.checkpoint(ctx);\n";
   if(a.verified_only)out<<"#if defined(CARS_DEBUG_AOT_WRITES) && !defined(__ANDROID__)\n"
                           "  cars_writer_eip = ctx.eip_atual;\n#endif\n";
   if(emit_mmx(out,ins,ops) || emit_sse(out,ins,ops) || emit_x87_extra(out,ins,ops) || emit_alu_extra(out,ins,ops)) {}
   else if(ins.mnemonic==ZYDIS_MNEMONIC_INT3) {out<<"  throw CarsGuestFault(ctx.eip_atual,0x80000003u);\n";done=true;}
   else if(ins.mnemonic==ZYDIS_MNEMONIC_NOP) {out<<"  // nop\n";}
   else if(ins.mnemonic==ZYDIS_MNEMONIC_CPUID) out<<"  cars_cpuid(ctx);\n";
   else if(ins.mnemonic==ZYDIS_MNEMONIC_RDTSC) out<<"  cars_rdtsc(ctx);\n";
   else if(ins.mnemonic==ZYDIS_MNEMONIC_PAUSE) out<<"  std::this_thread::yield();\n";
   else if((ins.mnemonic==ZYDIS_MNEMONIC_MOVZX || ins.mnemonic==ZYDIS_MNEMONIC_MOVSX) && ins.operand_count_visible==2 && ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[0].size==32 && reg(ops[0].reg.value) && (ops[1].size==8 || ops[1].size==16) && ((ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER && subreg(ops[1].reg.value)) || mem_address(ins,ops[1]))) {
    out<<"  { std::uint32_t v = ";
    if(ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER)out<<subread(*subreg(ops[1].reg.value));else out<<"cars_load_n(base,"<<*mem_address(ins,ops[1])<<","<<(ops[1].size/8)<<"u)";
    if(ins.mnemonic==ZYDIS_MNEMONIC_MOVSX)out<<"; v = (v ^ "<<(1u<<(ops[1].size-1))<<"u) - "<<(1u<<(ops[1].size-1))<<"u";
    out<<"; ctx."<<reg(ops[0].reg.value)<<" = v; }\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_MOV && ins.operand_count_visible==2 && ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER && subreg(ops[0].reg.value) && ((ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER && subreg(ops[1].reg.value) && ops[0].size==ops[1].size) || ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE || (ops[0].size==ops[1].size && mem_address(ins,ops[1])))) {
    const auto r=*subreg(ops[0].reg.value);const u32 mask=(r.width==8?0xffu:0xffffu)<<r.shift;
    out<<"  { const std::uint32_t v = ";
    if(ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER)out<<subread(*subreg(ops[1].reg.value));else if(ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE)out<<static_cast<u32>(ops[1].imm.value.u)<<"u";else out<<"cars_load_n(base,"<<*mem_address(ins,ops[1])<<","<<(r.width/8)<<"u)";
    out<<"; ctx."<<r.base<<" = (ctx."<<r.base<<" & "<<~mask<<"u) | ((v << "<<r.shift<<"u) & "<<mask<<"u); }\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_MOV && ins.operand_count_visible==2 && (ops[0].size==8 || ops[0].size==16) && mem_address(ins,ops[0]) && ((ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER && subreg(ops[1].reg.value) && ops[1].size==ops[0].size) || ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE)) {
    out<<"  cars_store_n(base,"<<*mem_address(ins,ops[0])<<",";
    if(ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER)out<<subread(*subreg(ops[1].reg.value));else out<<static_cast<u32>(ops[1].imm.value.u)<<"u";
    out<<","<<(ops[0].size/8)<<"u);\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_MOV && ins.operand_count_visible==2 && ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[0].size==32 && reg(ops[0].reg.value)) {
    const char* dst=reg(ops[0].reg.value);
    if(ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE) out<<"  ctx."<<dst<<" = "<<static_cast<u32>(ops[1].imm.value.u)<<"u;\n";
    else if(ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[1].size==32 && reg(ops[1].reg.value)) out<<"  ctx."<<dst<<" = ctx."<<reg(ops[1].reg.value)<<";\n";
    else if(auto addr=mem_address(ins,ops[1]); addr && ops[1].size==32) out<<"  ctx."<<dst<<" = cars_load32(base,"<<*addr<<");\n";
    else {out<<"  x86_trap(ctx,"<<ip<<"u,\"mov não suportado\");\n"; ++result.unsupported;done=true;}
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_MOV && ins.operand_count_visible==2 && ops[0].size==32 && mem_address(ins,ops[0]) && ((ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[1].size==32 && reg(ops[1].reg.value)) || ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE)) {
    out<<"  cars_store32(base,"<<*mem_address(ins,ops[0])<<",";
    if(ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER) out<<"ctx."<<reg(ops[1].reg.value); else out<<static_cast<u32>(ops[1].imm.value.u)<<"u";
    out<<");\n";
   } else if((ins.mnemonic==ZYDIS_MNEMONIC_CMP ||
              ins.mnemonic==ZYDIS_MNEMONIC_TEST || ins.mnemonic==ZYDIS_MNEMONIC_OR ||
              ins.mnemonic==ZYDIS_MNEMONIC_AND || ins.mnemonic==ZYDIS_MNEMONIC_XOR ||
              ins.mnemonic==ZYDIS_MNEMONIC_ADD || ins.mnemonic==ZYDIS_MNEMONIC_ADC ||
              ins.mnemonic==ZYDIS_MNEMONIC_SUB || ins.mnemonic==ZYDIS_MNEMONIC_SBB) &&
             ins.operand_count_visible==2 && ops[0].type==ZYDIS_OPERAND_TYPE_MEMORY &&
             (ops[0].size==8 || ops[0].size==16 || ops[0].size==32) &&
             mem_address(ins,ops[0]) &&
             (ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE ||
              (ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[1].size==ops[0].size &&
               (reg(ops[1].reg.value) || subreg(ops[1].reg.value))))) {
    const auto width=ops[0].size;
    const auto m=ins.mnemonic;
    const bool subtract=m==ZYDIS_MNEMONIC_CMP || m==ZYDIS_MNEMONIC_SUB || m==ZYDIS_MNEMONIC_SBB;
    const bool arithmetic=subtract || m==ZYDIS_MNEMONIC_ADD || m==ZYDIS_MNEMONIC_ADC;
    const bool carry=m==ZYDIS_MNEMONIC_ADC || m==ZYDIS_MNEMONIC_SBB;
    const bool write=m!=ZYDIS_MNEMONIC_CMP && m!=ZYDIS_MNEMONIC_TEST;
    const auto address=*mem_address(ins,ops[0]);
    const bool locked=ins.attributes & ZYDIS_ATTRIB_HAS_LOCK;
    out<<"  ";
    if(locked) {
     out<<"{ ";
     if(carry) out<<"const auto carry_in = ctx.cf; ";
     out<<"cars_atomic_update(ctx,base,"<<address<<","<<(width/8)<<"u,[&](std::uint32_t old) { ";
     if(carry) out<<"ctx.cf = carry_in; ";
     out<<"return ";
    } else if(write) out<<"cars_store_n(base,"<<address<<",";
    else out<<"(void)";
    out<<(arithmetic?"cars_arit_n":"cars_logic_n")<<"(ctx,";
    if(locked) out<<"old";
    else out<<"cars_load_n(base,"<<address<<","<<(width/8)<<"u)";
    if(arithmetic) out<<",";
    else if(m==ZYDIS_MNEMONIC_OR) out<<" | ";
    else if(m==ZYDIS_MNEMONIC_XOR) out<<" ^ ";
    else out<<" & ";
    if(ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE)
     out<<static_cast<u32>(ops[1].imm.is_signed?static_cast<u32>(ops[1].imm.value.s):ops[1].imm.value.u)<<"u";
    else if(const auto* full=reg(ops[1].reg.value)) out<<"ctx."<<full;
    else out<<subread(*subreg(ops[1].reg.value));
    out<<","<<width<<"u";
    if(arithmetic) out<<","<<(subtract?"true":"false")<<","<<(carry?"true":"false");
    out<<")";
    if(locked) out<<"; }); }\n";
    else {
     if(write) out<<","<<(width/8)<<"u)";
     out<<";\n";
    }
   } else if((ins.mnemonic==ZYDIS_MNEMONIC_ADD || ins.mnemonic==ZYDIS_MNEMONIC_SUB || ins.mnemonic==ZYDIS_MNEMONIC_ADC || ins.mnemonic==ZYDIS_MNEMONIC_SBB || ins.mnemonic==ZYDIS_MNEMONIC_CMP) && ins.operand_count_visible==2 && ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER && subreg(ops[0].reg.value) && (ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE || (ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[1].size==ops[0].size && subreg(ops[1].reg.value)) || (ops[1].size==ops[0].size && mem_address(ins,ops[1])))) {
    const auto dst=*subreg(ops[0].reg.value);const u32 mask=(dst.width==8?0xffu:0xffffu)<<dst.shift;
    out<<"  { const auto r = cars_arit_n(ctx,"<<subread(dst)<<",";
    if(ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE)out<<static_cast<u32>(ops[1].imm.is_signed?ops[1].imm.value.s:static_cast<ZyanI64>(ops[1].imm.value.u))<<"u";
    else if(ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER)out<<subread(*subreg(ops[1].reg.value));
    else out<<"cars_load_n(base,"<<*mem_address(ins,ops[1])<<","<<(dst.width/8)<<"u)";
    out<<","<<dst.width<<"u,"<<(ins.mnemonic==ZYDIS_MNEMONIC_ADD || ins.mnemonic==ZYDIS_MNEMONIC_ADC ? "false" : "true");
    if(ins.mnemonic==ZYDIS_MNEMONIC_ADC || ins.mnemonic==ZYDIS_MNEMONIC_SBB) out<<",true";
    out<<");";
    if(ins.mnemonic!=ZYDIS_MNEMONIC_CMP)out<<" ctx."<<dst.base<<" = (ctx."<<dst.base<<" & "<<~mask<<"u) | ((r << "<<dst.shift<<"u) & "<<mask<<"u);";else out<<" (void)r;";
    out<<" }\n";
   } else if((ins.mnemonic==ZYDIS_MNEMONIC_ADD || ins.mnemonic==ZYDIS_MNEMONIC_SUB || ins.mnemonic==ZYDIS_MNEMONIC_ADC || ins.mnemonic==ZYDIS_MNEMONIC_SBB) && ins.operand_count_visible==2 && ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[0].size==32 && reg(ops[0].reg.value) && (ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE || (ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[1].size==32 && reg(ops[1].reg.value)) || (ops[1].size==32 && mem_address(ins,ops[1])))) {
    const char* dst=reg(ops[0].reg.value);
    out<<"  ctx."<<dst<<" = cars_arit(ctx,ctx."<<dst<<",";
    if(ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE) out<<static_cast<u32>(ops[1].imm.is_signed ? ops[1].imm.value.s : static_cast<ZyanI64>(ops[1].imm.value.u))<<"u"; else if(ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER) out<<"ctx."<<reg(ops[1].reg.value); else out<<"cars_load32(base,"<<*mem_address(ins,ops[1])<<")";
    out<<","<<(ins.mnemonic==ZYDIS_MNEMONIC_SUB || ins.mnemonic==ZYDIS_MNEMONIC_SBB ? "true" : "false");
    if(ins.mnemonic==ZYDIS_MNEMONIC_ADC || ins.mnemonic==ZYDIS_MNEMONIC_SBB) out<<",true";
    out<<");\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_IMUL && ins.operand_count_visible==2 && ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[0].size==32 && reg(ops[0].reg.value) && ((ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[1].size==32 && reg(ops[1].reg.value)) || (ops[1].size==32 && mem_address(ins,ops[1])))) {
    const char* dst=reg(ops[0].reg.value);out<<"  ctx."<<dst<<" = cars_imul(ctx,ctx."<<dst<<",";
    if(ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER)out<<"ctx."<<reg(ops[1].reg.value);else out<<"cars_load32(base,"<<*mem_address(ins,ops[1])<<")";
    out<<");\n";
   } else if((ins.mnemonic==ZYDIS_MNEMONIC_ROL || ins.mnemonic==ZYDIS_MNEMONIC_ROR ||
              ins.mnemonic==ZYDIS_MNEMONIC_RCL || ins.mnemonic==ZYDIS_MNEMONIC_RCR) &&
             ins.operand_count_visible==2 &&
             ((ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER &&
               (reg(ops[0].reg.value) || subreg(ops[0].reg.value))) || mem_address(ins,ops[0])) &&
             (ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE ||
              (ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[1].reg.value==ZYDIS_REGISTER_CL))) {
    const auto width=ops[0].size;
    const auto address=mem_address(ins,ops[0]);
    const auto full=address?nullptr:reg(ops[0].reg.value);
    const auto part=address?std::optional<SubReg>{}:subreg(ops[0].reg.value);
    const auto value=address?"cars_load_n(base,"+*address+","+std::to_string(width/8)+"u)":
                      full?"ctx."+std::string(full):subread(*part);
    const auto count=ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE?
       std::to_string(ops[1].imm.value.u)+"u":"(ctx.ecx & 255u)";
    const bool right=ins.mnemonic==ZYDIS_MNEMONIC_ROR || ins.mnemonic==ZYDIS_MNEMONIC_RCR;
    const bool carry=ins.mnemonic==ZYDIS_MNEMONIC_RCR || ins.mnemonic==ZYDIS_MNEMONIC_RCL;
    out<<"  { const auto r = cars_rotate(ctx,"<<value<<","<<ops[0].size<<"u,"<<count
       <<","<<(right?"true":"false")<<","<<(carry?"true":"false")<<"); ";
    if(address) out<<"cars_store_n(base,"<<*address<<",r,"<<(width/8)<<"u);";
    else if(full) out<<value<<" = r;";
    else {
     const u32 mask=((1u<<part->width)-1u)<<part->shift;
     out<<"ctx."<<part->base<<" = (ctx."<<part->base<<" & "<<~mask<<"u) | ((r << "
        <<part->shift<<"u) & "<<mask<<"u);";
    }
    out<<" }\n";
   } else if((ins.mnemonic==ZYDIS_MNEMONIC_BT || ins.mnemonic==ZYDIS_MNEMONIC_BTS ||
              ins.mnemonic==ZYDIS_MNEMONIC_BTR || ins.mnemonic==ZYDIS_MNEMONIC_BTC) &&
             ins.operand_count_visible==2 && ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER &&
             (ops[0].size==16 || ops[0].size==32) &&
             (reg(ops[0].reg.value) || subreg(ops[0].reg.value)) &&
             (ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE ||
              (ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[1].size==ops[0].size &&
               (reg(ops[1].reg.value) || subreg(ops[1].reg.value))))) {
    const auto full=reg(ops[0].reg.value);
    const auto part=subreg(ops[0].reg.value);
    const char* dest=full?full:part->base;
    std::string index;
    if(ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE) index=std::to_string(ops[1].imm.value.u)+"u";
    else if(const auto index_reg=reg(ops[1].reg.value)) index="ctx."+std::string(index_reg);
    else index=subread(*subreg(ops[1].reg.value));
    out<<"  { const auto bit = 1u << ("<<index<<" & "<<(ops[0].size-1)<<"u);"
       <<" ctx.cf = (ctx."<<dest<<" & bit) != 0;";
    if(ins.mnemonic==ZYDIS_MNEMONIC_BTS) out<<" ctx."<<dest<<" |= bit;";
    if(ins.mnemonic==ZYDIS_MNEMONIC_BTR) out<<" ctx."<<dest<<" &= ~bit;";
    if(ins.mnemonic==ZYDIS_MNEMONIC_BTC) out<<" ctx."<<dest<<" ^= bit;";
    out<<" }\n";
   } else if((ins.mnemonic==ZYDIS_MNEMONIC_SHL || ins.mnemonic==ZYDIS_MNEMONIC_SHR ||
              ins.mnemonic==ZYDIS_MNEMONIC_SAR) && ins.operand_count_visible==2 &&
             ((ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER &&
               (reg(ops[0].reg.value) || subreg(ops[0].reg.value))) || mem_address(ins,ops[0])) &&
             (ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE ||
              (ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[1].reg.value==ZYDIS_REGISTER_CL))) {
    const auto width=ops[0].size;
    const auto address=mem_address(ins,ops[0]);
    const auto full=address?nullptr:reg(ops[0].reg.value);
    const auto part=address?std::optional<SubReg>{}:subreg(ops[0].reg.value);
    const auto value=address?"cars_load_n(base,"+*address+","+std::to_string(width/8)+"u)":
                      full?"ctx."+std::string(full):subread(*part);
    const auto count=ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE?
       std::to_string(ops[1].imm.value.u)+"u":"(ctx.ecx & 255u)";
    const unsigned kind=ins.mnemonic==ZYDIS_MNEMONIC_SHL?0:ins.mnemonic==ZYDIS_MNEMONIC_SHR?1:2;
    out<<"  { const auto r = cars_shift(ctx,"<<value<<","<<count<<","<<kind<<"u,"<<width<<"u); ";
    if(address) out<<"cars_store_n(base,"<<*address<<",r,"<<(width/8)<<"u);";
    else if(full) out<<value<<" = r;";
    else {
     const u32 mask=((1u<<part->width)-1u)<<part->shift;
     out<<"ctx."<<part->base<<" = (ctx."<<part->base<<" & "<<~mask<<"u) | ((r << "
        <<part->shift<<"u) & "<<mask<<"u);";
    }
    out<<" }\n";
   } else if((ins.mnemonic==ZYDIS_MNEMONIC_BSF || ins.mnemonic==ZYDIS_MNEMONIC_BSR) &&
             ins.operand_count_visible==2 && ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER &&
             (reg(ops[0].reg.value) || subreg(ops[0].reg.value)) && ops[0].size==ops[1].size &&
             ((ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER && (reg(ops[1].reg.value)||subreg(ops[1].reg.value))) ||
              mem_address(ins,ops[1]))) {
    const auto full=reg(ops[0].reg.value);
    const auto part=subreg(ops[0].reg.value);
    out<<"  { const std::uint32_t value = ";
    if(const auto address=mem_address(ins,ops[1])) out<<"cars_load_n(base,"<<*address<<","<<(ops[0].size/8)<<"u)";
    else if(const auto source=reg(ops[1].reg.value)) out<<"ctx."<<source;
    else out<<subread(*subreg(ops[1].reg.value));
    out<<"; ctx.zf = !value; if(value) { const auto bit = ";
    if(ins.mnemonic==ZYDIS_MNEMONIC_BSF) out<<"std::countr_zero(value); ";
    else out<<"31u - std::countl_zero(value); ";
    if(full) out<<"ctx."<<full<<" = bit;";
    else out<<"ctx."<<part->base<<" = (ctx."<<part->base<<" & 0xffff0000u) | bit;";
    out<<" } }\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_CLC || ins.mnemonic==ZYDIS_MNEMONIC_STC || ins.mnemonic==ZYDIS_MNEMONIC_CMC || ins.mnemonic==ZYDIS_MNEMONIC_CLD || ins.mnemonic==ZYDIS_MNEMONIC_STD) {
    switch(ins.mnemonic) {
     case ZYDIS_MNEMONIC_CLC:out<<"  ctx.cf = 0;\n";break;
     case ZYDIS_MNEMONIC_STC:out<<"  ctx.cf = 1;\n";break;
     case ZYDIS_MNEMONIC_CMC:out<<"  ctx.cf = !ctx.cf;\n";break;
     case ZYDIS_MNEMONIC_CLD:out<<"  ctx.df = 0;\n";break;
     case ZYDIS_MNEMONIC_STD:out<<"  ctx.df = 1;\n";break;
     default:throw std::runtime_error("Instrução de flags não reconhecida");
    }
   } else if(cmov_condition(ins.mnemonic) && ins.operand_count_visible==2 &&
             ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER &&
             (reg(ops[0].reg.value) || (ops[0].size==16 && subreg(ops[0].reg.value))) &&
             ops[1].size==ops[0].size &&
             ((ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER &&
               (reg(ops[1].reg.value) || subreg(ops[1].reg.value))) || mem_address(ins,ops[1]))) {
    out<<"  { const std::uint32_t value = ";
    if(auto address=mem_address(ins,ops[1]))
     out<<"cars_read_cmov(base,"<<*address<<","<<ops[1].size/8<<"u)";
    else if(auto source=reg(ops[1].reg.value)) out<<"ctx."<<source;
    else out<<subread(*subreg(ops[1].reg.value));
    out<<"; if ("<<cmov_condition(ins.mnemonic)<<") ";
    if(auto dest=reg(ops[0].reg.value)) out<<"ctx."<<dest<<" = value;";
    else {
     auto dest16=*subreg(ops[0].reg.value);
     out<<"ctx."<<dest16.base<<" = (ctx."<<dest16.base<<" & 0xffff0000u) | value;";
    }
    out<<" }\n";
   } else if(set_condition(ins.mnemonic) && ins.operand_count_visible==1 && ops[0].size==8 && ((ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER && subreg(ops[0].reg.value)) || mem_address(ins,ops[0]))) {
    const char* cond=set_condition(ins.mnemonic);
    if(ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER) {const auto r=*subreg(ops[0].reg.value);const u32 mask=0xffu<<r.shift;
     out<<"  ctx."<<r.base<<" = (ctx."<<r.base<<" & "<<~mask<<"u) | (std::uint32_t(!!("<<cond<<")) << "<<r.shift<<"u);\n";
    } else out<<"  cars_store_n(base,"<<*mem_address(ins,ops[0])<<",std::uint32_t(!!("<<cond<<")),1u);\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_XCHG && ins.operand_count_visible==2 && ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[0].size==32 && ops[1].size==32 && reg(ops[0].reg.value) && reg(ops[1].reg.value)) {
    out<<"  { const auto tmp = ctx."<<reg(ops[0].reg.value)<<"; ctx."<<reg(ops[0].reg.value)<<" = ctx."<<reg(ops[1].reg.value)<<"; ctx."<<reg(ops[1].reg.value)<<" = tmp; }\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_CWDE) {out<<"  ctx.eax=std::uint32_t(cars_signed(ctx.eax,16u));\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_CBW) {out<<"  ctx.eax=(ctx.eax&0xffff0000u)|(std::uint32_t(cars_signed(ctx.eax,8u))&65535u);\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_CWD) {out<<"  ctx.edx=(ctx.edx&0xffff0000u)|((ctx.eax&0x8000u)?65535u:0u);\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_CDQ) {
    out<<"  ctx.edx = (ctx.eax & 0x80000000u) ? 0xffffffffu : 0u;\n";
   } else if(ins.meta.category==ZYDIS_CATEGORY_STRINGOP && ins.address_width==32 &&
             !(ins.attributes & (ZYDIS_ATTRIB_HAS_SEGMENT_GS | ZYDIS_ATTRIB_HAS_SEGMENT_CS))) {
    const char* op=nullptr;
    unsigned bytes=0;
    switch(ins.mnemonic) {
#define CARS_STRING(b,w,d,operation) \
     case ZYDIS_MNEMONIC_##b: op=#operation; bytes=1; break; \
     case ZYDIS_MNEMONIC_##w: op=#operation; bytes=2; break; \
     case ZYDIS_MNEMONIC_##d: op=#operation; bytes=4; break;
     CARS_STRING(MOVSB,MOVSW,MOVSD,movs)
     CARS_STRING(STOSB,STOSW,STOSD,stos)
     CARS_STRING(LODSB,LODSW,LODSD,lods)
     CARS_STRING(CMPSB,CMPSW,CMPSD,cmps)
     CARS_STRING(SCASB,SCASW,SCASD,scas)
#undef CARS_STRING
     default: break;
    }
    if(op) {
     const auto rep=ins.attributes & ZYDIS_ATTRIB_HAS_REPNE?"unequal":
                    ins.attributes & ZYDIS_ATTRIB_HAS_REPE?"equal":
                    ins.attributes & ZYDIS_ATTRIB_HAS_REP?
                     (ins.mnemonic==ZYDIS_MNEMONIC_CMPSB || ins.mnemonic==ZYDIS_MNEMONIC_CMPSW ||
                      ins.mnemonic==ZYDIS_MNEMONIC_CMPSD || ins.mnemonic==ZYDIS_MNEMONIC_SCASB ||
                      ins.mnemonic==ZYDIS_MNEMONIC_SCASW || ins.mnemonic==ZYDIS_MNEMONIC_SCASD?"equal":"repeat"):"none";
     out<<"  cars_string(ctx,base,StringOp::"<<op<<","<<bytes<<"u,RepMode::"<<rep<<","
        <<(ins.attributes & ZYDIS_ATTRIB_HAS_SEGMENT_FS?"true":"false")<<");\n";
    } else {
     out<<"  T("<<ip<<",instrucao_string_sem_suporte);\n";
     ++result.unsupported;done=true;
    }
   } else if((ins.mnemonic==ZYDIS_MNEMONIC_NEG || ins.mnemonic==ZYDIS_MNEMONIC_NOT ||
              ins.mnemonic==ZYDIS_MNEMONIC_INC || ins.mnemonic==ZYDIS_MNEMONIC_DEC) &&
             ins.operand_count_visible==1 &&
             ((ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER &&
               (reg(ops[0].reg.value) || subreg(ops[0].reg.value))) || mem_address(ins,ops[0]))) {
    const auto width=ops[0].size;
    const auto m=ins.mnemonic;
    const auto address=mem_address(ins,ops[0]);
    const auto full=address?nullptr:reg(ops[0].reg.value);
    const auto part=(address || full)?std::optional<SubReg>{}:subreg(ops[0].reg.value);
    const bool locked=ins.attributes & ZYDIS_ATTRIB_HAS_LOCK;
    const auto source=locked?std::string("old"):address?"cars_load_n(base,"+*address+","+std::to_string(width/8)+"u)":
                      full?"ctx."+std::string(full):subread(*part);
    out<<"  { ";
    if(locked) out<<"cars_atomic_update(ctx,base,"<<*address<<","<<(width/8)
             <<"u,[&](std::uint32_t old) { ";
    if(m==ZYDIS_MNEMONIC_NOT) out<<"const auto r = ~("<<source<<"); ";
    else if(m==ZYDIS_MNEMONIC_NEG)
     out<<"const auto r = cars_arit_n(ctx,0u,"<<source<<","<<width<<"u,true); ";
    else {
     out<<"const auto old_cf = ctx.cf; const auto r = cars_arit_n(ctx,"<<source<<",1u,"
        <<width<<"u,"<<(m==ZYDIS_MNEMONIC_DEC?"true":"false")<<"); ctx.cf = old_cf; ";
    }
    if(locked) out<<"return r; });";
    else if(address) out<<"cars_store_n(base,"<<*address<<",r,"<<(width/8)<<"u);";
    else if(full) out<<"ctx."<<full<<" = r;";
    else {
     const u32 mask=((1u<<part->width)-1u)<<part->shift;
     out<<"ctx."<<part->base<<" = (ctx."<<part->base<<" & "<<~mask<<"u) | ((r << "
        <<part->shift<<"u) & "<<mask<<"u);";
    }
    out<<" }\n";
   } else if((ins.mnemonic==ZYDIS_MNEMONIC_XADD || ins.mnemonic==ZYDIS_MNEMONIC_CMPXCHG) &&
             ins.operand_count_visible==2 && ops[0].size==ops[1].size &&
             ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER &&
             (reg(ops[1].reg.value)||subreg(ops[1].reg.value)) &&
             ((ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER &&
               (reg(ops[0].reg.value)||subreg(ops[0].reg.value))) || mem_address(ins,ops[0]))) {
    const auto address=mem_address(ins,ops[0]);
    const unsigned width=ops[0].size;
    const auto mask=static_cast<u32>((u64{1}<<width)-1);
    const bool exchange=ins.mnemonic==ZYDIS_MNEMONIC_XADD;
    const bool lock=ins.attributes & ZYDIS_ATTRIB_HAS_LOCK;
    const auto read=[&](const auto& op) {
     if(const auto name=reg(op.reg.value)) return "ctx."+std::string(name);
     return subread(*subreg(op.reg.value));
    };
    const auto assign=[&](const auto& op,const char* name) {
     if(const auto full=reg(op.reg.value)) out<<"ctx."<<full<<" = "<<name<<"; ";
     else {
      const auto part=*subreg(op.reg.value);
      const u32 bits=mask<<part.shift;
      out<<"ctx."<<part.base<<" = (ctx."<<part.base<<" & "<<~bits<<"u) | (("<<name
         <<" << "<<part.shift<<"u) & "<<bits<<"u); ";
     }
    };
    out<<"  { const auto rhs = "<<read(ops[1])<<"; ";
    if(!exchange) out<<"const auto acc = ctx.eax & "<<mask<<"u; ";
    if(address) out<<"const auto address = "<<*address<<"; ";
    if(lock) {
     out<<"const auto old = cars_atomic_update(ctx,base,address,"<<(width/8)
        <<"u,[&](std::uint32_t value) { return "
        <<(exchange?"value + rhs":"value == acc ? rhs : value")<<"; }); ";
    } else if(address) out<<"const auto old = cars_load_n(base,address,"<<(width/8)<<"u); ";
    else out<<"const auto old = "<<read(ops[0])<<"; ";
    if(exchange) {
     if(lock) out<<"(void)cars_arit_n(ctx,old,rhs,"<<width<<"u,false); ";
     else out<<"const auto sum = cars_arit_n(ctx,old,rhs,"<<width<<"u,false); ";
     assign(ops[1],"old");
     if(address && !lock) out<<"cars_store_n(base,address,sum,"<<(width/8)<<"u); ";
     else if(!address) assign(ops[0],"sum");
    } else {
     out<<"(void)cars_arit_n(ctx,acc,old,"<<width<<"u,true); ";
     if(address && !lock) out<<"cars_store_n(base,address,ctx.zf ? rhs : old,"<<(width/8)<<"u); ";
     else if(!address) { out<<"if(ctx.zf) { "; assign(ops[0],"rhs"); out<<"} "; }
     out<<"if(!ctx.zf) ctx.eax = (ctx.eax & "<<~mask<<"u) | old; ";
    }
    out<<"}\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_XCHG && ins.operand_count_visible==2 &&
             ops[0].size==ops[1].size &&
             ((ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER && mem_address(ins,ops[0]) &&
               (reg(ops[1].reg.value) || subreg(ops[1].reg.value))) ||
              (ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER && mem_address(ins,ops[1]) &&
               (reg(ops[0].reg.value) || subreg(ops[0].reg.value))))) {
    const unsigned mem=ops[0].type==ZYDIS_OPERAND_TYPE_MEMORY?0:1, other=1-mem;
    const auto full=reg(ops[other].reg.value);
    const auto part=subreg(ops[other].reg.value);
    const auto source=full?"ctx."+std::string(full):subread(*part);
    out<<"  { const auto value = "<<source<<"; const auto old = cars_atomic_update(ctx,base,"
       <<*mem_address(ins,ops[mem])<<","<<(ops[mem].size/8)
       <<"u,[&](std::uint32_t) { return value; }); ";
    if(full) out<<source<<" = old;";
    else {
     const u32 mask=((1u<<part->width)-1u)<<part->shift;
     out<<"ctx."<<part->base<<" = (ctx."<<part->base<<" & "<<~mask<<"u) | ((old << "
        <<part->shift<<"u) & "<<mask<<"u);";
    }
    out<<" }\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_FPREM||ins.mnemonic==ZYDIS_MNEMONIC_FPREM1) {
    out<<"  cars_x87_remainder(ctx,"<<(ins.mnemonic==ZYDIS_MNEMONIC_FPREM1?"true":"false")<<");\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_FSQRT && ins.operand_count_visible==0) {
    out<<"  cars_x87_sqrt(ctx);\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_FNINIT) {
    out<<"  ctx.x87_top=ctx.x87_used=0; ctx.x87_status=0; ctx.x87_control=0x037f;\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_FNCLEX) {
    out<<"  ctx.x87_status &= ~0x80ffu;\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_FWAIT) {
    out<<"  if(ctx.x87_status & 0x80u) x86_trap(ctx,ctx.eip_atual,\"exceção x87 pendente\");\n";
   } else if((ins.mnemonic==ZYDIS_MNEMONIC_FLD || ins.mnemonic==ZYDIS_MNEMONIC_FST ||
              ins.mnemonic==ZYDIS_MNEMONIC_FSTP) && ins.operand_count_visible==1 &&
             ((ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER &&
               ops[0].reg.value>=ZYDIS_REGISTER_ST0 && ops[0].reg.value<=ZYDIS_REGISTER_ST7) ||
              ((ops[0].size==32 || ops[0].size==64 || ops[0].size==80) && mem_address(ins,ops[0],true)))) {
    if(const auto addr=mem_address(ins,ops[0],true)) {
     if(ins.mnemonic==ZYDIS_MNEMONIC_FLD)
      out<<"  cars_x87_push(ctx,cars_x87_load(ctx,base,"<<*addr<<","<<(ops[0].size/8)<<"u));\n";
     else out<<"  cars_x87_store(ctx,base,"<<*addr<<","<<(ops[0].size/8)<<"u);\n";
    } else {
     const auto slot=unsigned(ops[0].reg.value-ZYDIS_REGISTER_ST0);
     if(ins.mnemonic==ZYDIS_MNEMONIC_FLD) out<<"  cars_x87_push(ctx,cars_x87_get(ctx,"<<slot<<"u));\n";
     else out<<"  cars_x87_set(ctx,"<<slot<<"u,cars_x87_get(ctx,0));\n";
    }
    if(ins.mnemonic==ZYDIS_MNEMONIC_FSTP) out<<"  cars_x87_pop(ctx);\n";
   } else if((ins.mnemonic==ZYDIS_MNEMONIC_FLD1 || ins.mnemonic==ZYDIS_MNEMONIC_FLDZ ||
              ins.mnemonic==ZYDIS_MNEMONIC_FLDPI || ins.mnemonic==ZYDIS_MNEMONIC_FLDLG2) &&
             ins.operand_count_visible==0) {
    std::string value;
    if(ins.mnemonic==ZYDIS_MNEMONIC_FLD1)value="cars_x87_from_raw(0x8000000000000000ull,0x3fff)";
    else if(ins.mnemonic==ZYDIS_MNEMONIC_FLDZ)value="cars_x87_from_raw(0,0)";
    else if(ins.mnemonic==ZYDIS_MNEMONIC_FLDPI)value="cars_x87_from_raw((((ctx.x87_control>>10)&3u)==1||((ctx.x87_control>>10)&3u)==3)?0xc90fdaa22168c234ull:0xc90fdaa22168c235ull,0x4000)";
    else value="cars_x87_from_raw((((ctx.x87_control>>10)&3u)==1||((ctx.x87_control>>10)&3u)==3)?0x9a209a84fbcff798ull:0x9a209a84fbcff799ull,0x3ffd)";
    out<<"  cars_require_x87(ctx); cars_x87_push(ctx,"<<value<<");\n";
   } else if((ins.mnemonic==ZYDIS_MNEMONIC_FLDCW || ins.mnemonic==ZYDIS_MNEMONIC_FNSTCW) &&
             ins.operand_count_visible==1 && ops[0].size==16 && mem_address(ins,ops[0])) {
    const auto addr=*mem_address(ins,ops[0]);
    if(ins.mnemonic==ZYDIS_MNEMONIC_FLDCW) out<<"  ctx.x87_control = cars_load_n(base,"<<addr<<",2u);\n";
    else out<<"  cars_store_n(base,"<<addr<<",ctx.x87_control,2u);\n";
   } else if((ins.mnemonic==ZYDIS_MNEMONIC_FNSTSW) &&
             ins.operand_count_visible==1 && ops[0].size==16 &&
             ((ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[0].reg.value==ZYDIS_REGISTER_AX) ||
              mem_address(ins,ops[0]))) {
    if(const auto addr=mem_address(ins,ops[0])) out<<"  cars_store_n(base,"<<*addr<<",cars_x87_status(ctx),2u);\n";
    else out<<"  ctx.eax = (ctx.eax & 0xffff0000u) | cars_x87_status(ctx);\n";
   } else if((ins.mnemonic==ZYDIS_MNEMONIC_FADD || ins.mnemonic==ZYDIS_MNEMONIC_FMUL ||
              ins.mnemonic==ZYDIS_MNEMONIC_FSUB || ins.mnemonic==ZYDIS_MNEMONIC_FSUBR ||
              ins.mnemonic==ZYDIS_MNEMONIC_FDIV || ins.mnemonic==ZYDIS_MNEMONIC_FDIVR ||
              ins.mnemonic==ZYDIS_MNEMONIC_FCOM || ins.mnemonic==ZYDIS_MNEMONIC_FCOMP) &&
             ins.operand_count_visible==1 && (ops[0].size==32 || ops[0].size==64) &&
             mem_address(ins,ops[0],true)) {
    const auto addr=*mem_address(ins,ops[0],true);
    const auto* mnemonic=ZydisMnemonicGetString(ins.mnemonic);
    if(ins.mnemonic==ZYDIS_MNEMONIC_FCOM || ins.mnemonic==ZYDIS_MNEMONIC_FCOMP) {
     out<<"  cars_x87_compare(ctx,cars_x87_load(ctx,base,"<<addr<<","<<(ops[0].size/8)<<"u));\n";
     if(ins.mnemonic==ZYDIS_MNEMONIC_FCOMP) out<<"  cars_x87_pop(ctx);\n";
    } else {
     out<<"  cars_x87_binary(ctx,0,cars_x87_load(ctx,base,"<<addr<<","
        <<(ops[0].size/8)<<"u),CarsX87Op::"<<(mnemonic+1)<<");\n";
    }
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_BSWAP && ins.operand_count_visible==1 &&
             ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[0].size==32 && reg(ops[0].reg.value)) {
    const auto dst=reg(ops[0].reg.value);
    out<<"  { const auto value = ctx."<<dst<<"; ctx."<<dst
       <<" = (value << 24) | ((value << 8) & 0x00ff0000u) | "
         "((value >> 8) & 0x0000ff00u) | (value >> 24); }\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_LEA && ins.operand_count_visible==2 && ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[0].size==32 && reg(ops[0].reg.value) && mem_address(ins,ops[1])) {
    out<<"  ctx."<<reg(ops[0].reg.value)<<" = "<<*mem_address(ins,ops[1])<<";\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_LEAVE && ins.operand_width==32) {
    out<<"  ctx.esp = ctx.ebp; ctx.ebp = cars_load32(base,ctx.esp); ctx.esp += 4u;\n";
   } else if((ins.mnemonic==ZYDIS_MNEMONIC_TEST || ins.mnemonic==ZYDIS_MNEMONIC_XOR || ins.mnemonic==ZYDIS_MNEMONIC_AND || ins.mnemonic==ZYDIS_MNEMONIC_OR) && ins.operand_count_visible==2 && ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER && subreg(ops[0].reg.value) && (ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE || (ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[1].size==ops[0].size && subreg(ops[1].reg.value)) || (ops[1].size==ops[0].size && mem_address(ins,ops[1])))) {
    const auto dst=*subreg(ops[0].reg.value);const u32 mask=(dst.width==8?0xffu:0xffffu)<<dst.shift;
    out<<"  { const auto r = cars_logic_n(ctx,"<<subread(dst)<<(ins.mnemonic==ZYDIS_MNEMONIC_XOR?" ^ ":ins.mnemonic==ZYDIS_MNEMONIC_OR?" | ":" & ");
    if(ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE)out<<static_cast<u32>(ops[1].imm.value.u)<<"u";
    else if(ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER)out<<subread(*subreg(ops[1].reg.value));
    else out<<"cars_load_n(base,"<<*mem_address(ins,ops[1])<<","<<(dst.width/8)<<"u)";
    out<<","<<dst.width<<"u);";
    if(ins.mnemonic!=ZYDIS_MNEMONIC_TEST)out<<" ctx."<<dst.base<<" = (ctx."<<dst.base<<" & "<<~mask<<"u) | ((r << "<<dst.shift<<"u) & "<<mask<<"u);";else out<<" (void)r;";
    out<<" }\n";
   } else if((ins.mnemonic==ZYDIS_MNEMONIC_CMP || ins.mnemonic==ZYDIS_MNEMONIC_TEST || ins.mnemonic==ZYDIS_MNEMONIC_XOR || ins.mnemonic==ZYDIS_MNEMONIC_AND || ins.mnemonic==ZYDIS_MNEMONIC_OR) && ins.operand_count_visible==2 && ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[0].size==32 && reg(ops[0].reg.value) && (ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE || (ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[1].size==32 && reg(ops[1].reg.value)) || (ops[1].size==32 && mem_address(ins,ops[1])))) {
    const char* dst=reg(ops[0].reg.value);const auto mnemonic=ins.mnemonic;
    out<<"  "; if(mnemonic!=ZYDIS_MNEMONIC_CMP && mnemonic!=ZYDIS_MNEMONIC_TEST)out<<"ctx."<<dst<<" = ";
    if(mnemonic==ZYDIS_MNEMONIC_CMP)out<<"(void)cars_arit(ctx,ctx."<<dst<<",";
    else out<<"cars_logic(ctx,ctx."<<dst<<(mnemonic==ZYDIS_MNEMONIC_XOR?" ^ ":mnemonic==ZYDIS_MNEMONIC_OR?" | ":" & ");
    if(ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE)out<<static_cast<u32>(ops[1].imm.is_signed ? ops[1].imm.value.s : static_cast<ZyanI64>(ops[1].imm.value.u))<<"u";else if(ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER) out<<"ctx."<<reg(ops[1].reg.value); else out<<"cars_load32(base,"<<*mem_address(ins,ops[1])<<")";
    if(mnemonic==ZYDIS_MNEMONIC_CMP)out<<",true);\n";else out<<");\n";
   } else if(a.block_mode && (ins.mnemonic==ZYDIS_MNEMONIC_JMP||ins.mnemonic==ZYDIS_MNEMONIC_CALL) &&
             ins.operand_count_visible==1 && ops[0].type!=ZYDIS_OPERAND_TYPE_IMMEDIATE &&
             ops[0].size==32 && ((ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER&&reg(ops[0].reg.value))||mem_address(ins,ops[0]))){
    out<<"  {const std::uint32_t target=";
    if(ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER)out<<"ctx."<<reg(ops[0].reg.value);
    else out<<"cars_load32(base,"<<*mem_address(ins,ops[0])<<")";
    out<<"; ";
    if(ins.mnemonic==ZYDIS_MNEMONIC_CALL)out<<"ctx.esp-=4u; cars_store32(base,ctx.esp,"<<u64(ip)+ins.length<<"u); ";
    out<<"auto f=cars_block_handler(ctx,base,target,"<<(ins.mnemonic==ZYDIS_MNEMONIC_CALL?1:2)<<"u); CARS_BLOCK_TRANSFER(f,target); }\n";
    done=true;
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_JMP && fn.switch_targets.contains(ip) && mem_address(ins,ops[0])) {
    out<<"  switch(cars_load32(base,"<<*mem_address(ins,ops[0])<<")) {\n";
    const auto& table=fn.switch_targets.at(ip);
    const std::set<u32> targets(table.begin(),table.end());
    for(const auto target:targets){
      out<<"    case "<<target<<"u: ";
      if(fn.instructions.contains(target)) out<<"goto L"<<symbol(target)<<";\n";
      else if(a.functions.contains(target)) emit_tail(target);
      else {out<<"x86_trap(ctx,"<<ip<<"u,\"switch destino sem bloco\");\n";++result.unsupported;}
    }
    out<<"    default:ctx.indirect_target=cars_load32(base,"<<*mem_address(ins,ops[0])<<"); goto Ldynamic;\n  }\n";local_dynamic=true;
    done=true;
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_JMP && ins.operand_count_visible==1 && ops[0].type!=ZYDIS_OPERAND_TYPE_IMMEDIATE) {
    const auto& op=ops[0];
    const auto addr=mem_address(ins,op);
    const bool absolute=op.type==ZYDIS_OPERAND_TYPE_MEMORY && op.mem.base==ZYDIS_REGISTER_NONE &&
      op.mem.index==ZYDIS_REGISTER_NONE && (op.mem.segment==ZYDIS_REGISTER_DS||op.mem.segment==ZYDIS_REGISTER_NONE);
    const auto slot=absolute?static_cast<u32>(op.mem.disp.value):0;
    const bool iat=absolute&&addr&&std::any_of(pe.imports.begin(),pe.imports.end(),[&](const auto& imp){return imp.iat_va==slot;});
    if(iat) {
      // A statically identified IAT thunk is not an unresolved switch.
      out<<"  x86_icall(ctx,base,cars_load32(base,"<<*addr<<")); return;\n";
    } else {
      std::string reason="destino dinamico sem prova estatica",known="-";
      std::optional<u32> guarded;
      if(op.type==ZYDIS_OPERAND_TYPE_MEMORY && op.mem.index!=ZYDIS_REGISTER_NONE)reason="tabela nao reconhecida ou sem limites confirmados";
      if(absolute) {
        if(auto rva=pe.rva(slot);rva) {
          if(auto target=pe.read32(*rva);target){known=hex(*target);if(!pe.code(*target))reason="destino estatico fora de secao executavel do PE";else {reason="ponteiro estatico sem prova de imutabilidade";if(addr&&(fn.instructions.contains(*target)||(a.functions.contains(*target)&&a.functions.at(*target).instructions.contains(*target))))guarded=*target;}}
          else reason="slot sem bytes no PE";
        }else reason="slot fora do PE";
      }
      if(guarded)reason="thunk estatico com fallback dinamico";
      char assembly[384]{};ZydisFormatterFormatInstruction(&formatter,&ins,ops,ins.operand_count_visible,assembly,sizeof(assembly),ip,nullptr);
      jumps<<hex(start)<<'\t'<<hex(ip)<<'\t'<<reason<<'\t'<<known<<'\t'<<assembly<<'\n';
      out<<"  ctx.indirect_target = ";
      if(op.type==ZYDIS_OPERAND_TYPE_REGISTER && reg(op.reg.value))out<<"ctx."<<reg(op.reg.value);
      else if(addr && op.size==32){if(absolute){auto rv=pe.rva(slot);auto initial=rv?pe.read32(*rv):std::optional<u32>{};if(initial)out<<"cars_indirect_slot(ctx,base,"<<*addr<<","<<*initial<<"u)";else out<<"cars_load32(base,"<<*addr<<")";}else out<<"cars_load32(base,"<<*addr<<")";}
      else out<<"0u";
      out<<";\n";
      if(guarded){
        out<<"  if(ctx.indirect_target == "<<*guarded<<"u) ";
        if(fn.instructions.contains(*guarded))out<<"goto L"<<symbol(*guarded)<<";\n";
        else out<<"{ __imp__sub_"<<symbol(*guarded)<<"(ctx,base); return; }\n";
      }
      if(op.size==32 && (addr||(op.type==ZYDIS_OPERAND_TYPE_REGISTER&&reg(op.reg.value)))){out<<"  goto Ldynamic;\n";local_dynamic=true;}
      else {out<<"  x86_trap(ctx,"<<ip<<"u,\"JMP formato nao suportado\");\n";++result.unsupported;}
    }
    done=true;
   } else if((ins.mnemonic==ZYDIS_MNEMONIC_JMP || branch_condition(ins.mnemonic)) && ins.operand_count_visible==1 && ops[0].type==ZYDIS_OPERAND_TYPE_IMMEDIATE && ops[0].imm.is_relative) {
    ZyanU64 target=0; const bool valid=ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&ins,&ops[0],ip,&target)) && target<=0xffffffffu;
    const bool loop=ins.mnemonic==ZYDIS_MNEMONIC_LOOP || ins.mnemonic==ZYDIS_MNEMONIC_LOOPE ||
                    ins.mnemonic==ZYDIS_MNEMONIC_LOOPNE;
    auto cond=branch_condition(ins.mnemonic);
    if(loop && ins.address_width==16) {
     out<<"  ctx.ecx = (ctx.ecx & 0xffff0000u) | ((ctx.ecx - 1u) & 0xffffu);\n";
     cond=ins.mnemonic==ZYDIS_MNEMONIC_LOOPE?"((ctx.ecx & 0xffffu) && ctx.zf)":
          ins.mnemonic==ZYDIS_MNEMONIC_LOOPNE?"((ctx.ecx & 0xffffu) && !ctx.zf)":
                                             "(ctx.ecx & 0xffffu)";
    } else if(loop) out<<"  --ctx.ecx;\n";
    if(cond) out<<"  if("<<cond<<") "; else out<<"  ";
    if(valid && fn.instructions.contains(static_cast<u32>(target)))
     out<<"goto L"<<symbol(static_cast<u32>(target))<<";\n";
    else if(valid && a.functions.contains(static_cast<u32>(target))) emit_tail(static_cast<u32>(target));
    else if(valid && a.block_mode) {emit_tail(static_cast<u32>(target));++result.unsupported;}
    else {out<<"x86_trap(ctx,"<<ip<<"u,\"salto fora da função analisada\");\n";++result.unsupported;}
    if(!cond)done=true;
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_CALL && ins.operand_width==32 && ins.operand_count_visible==1 && ops[0].type==ZYDIS_OPERAND_TYPE_IMMEDIATE && ops[0].imm.is_relative) {
    ZyanU64 target=0; const u64 ret=u64(ip)+ins.length;
    if(!ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&ins,&ops[0],ip,&target)) || target>0xffffffffu || ret>0xffffffffu || (!a.block_mode && !a.functions.contains(static_cast<u32>(target)))) {
     out<<"  x86_trap(ctx,"<<ip<<"u,\"call direto sem função gerada\");\n"; ++result.unsupported;done=true;
    } else if(a.block_mode){
     out<<"  ctx.esp -= 4u; cars_store32(base,ctx.esp,"<<ret<<"u); ";
     emit_tail(static_cast<u32>(target));
     if(!a.functions.contains(static_cast<u32>(target)))++result.unsupported;
     done=true;
    } else {
     out<<"  ctx.esp -= 4u; cars_store32(base,ctx.esp,"<<ret<<"u); { auto f = cars_lookup(ctx,"<<target<<"u); if(f) f(ctx,base); else __imp__sub_"<<symbol(static_cast<u32>(target))<<"(ctx,base); }\n";
     // A CPU convidada pode substituir o endereço empilhado pelo CALL.
     out<<"  if(ctx.eip_atual != "<<ret<<"u) { if(ctx.observe_return) "
        <<"ctx.observe_return(ctx,"<<ip<<"u,"<<ret<<"u); return; }\n";
    }
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_CALL && ins.operand_width==32 && ins.operand_count_visible==1 && ((ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[0].size==32 && reg(ops[0].reg.value)) || (ops[0].size==32 && mem_address(ins,ops[0])))) {
    const u64 ret=u64(ip)+ins.length;
    if(ret>0xffffffffu) {out<<"  x86_trap(ctx,"<<ip<<"u,\"retorno excede 32 bits\");\n";++result.unsupported;done=true;}
    else {
     out<<"  { const std::uint32_t target = ";
     if(ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER)out<<"ctx."<<reg(ops[0].reg.value); else out<<"cars_load32(base,"<<*mem_address(ins,ops[0])<<")";
     out<<"; ctx.esp -= 4u; cars_store32(base,ctx.esp,"<<ret<<"u); x86_icall(ctx,base,target); }\n";
     // A CPU convidada pode substituir o endereço empilhado pelo CALL.
     out<<"  if(ctx.eip_atual != "<<ret<<"u) { if(ctx.observe_return) "
        <<"ctx.observe_return(ctx,"<<ip<<"u,"<<ret<<"u); return; }\n";
    }
   } else if((ins.mnemonic==ZYDIS_MNEMONIC_PUSH || ins.mnemonic==ZYDIS_MNEMONIC_POP) &&
             ins.operand_count_visible==1 && ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER &&
             flat_segment_selector(ops[0].reg.value) &&
             (ins.operand_width==32 || ins.operand_width==16)) {
    const unsigned bytes=ins.operand_width/8;
    const auto selector=*flat_segment_selector(ops[0].reg.value);
    if(ins.mnemonic==ZYDIS_MNEMONIC_PUSH)
     out<<"  ctx.esp -= "<<bytes<<"u; cars_store_n(base,ctx.esp,"<<selector<<"u,"<<bytes<<"u);\n";
    else
     out<<"  if(cars_load_n(base,ctx.esp,2u)!="<<selector
        <<"u) x86_trap(ctx,ctx.eip_atual,\"troca de seletor de segmento fora do GDT convidado\");\n"
        <<"  ctx.esp += "<<bytes<<"u;\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_PUSH && ins.operand_width==32 && ins.operand_count_visible==1 && (ops[0].type==ZYDIS_OPERAND_TYPE_IMMEDIATE || (ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[0].size==32 && reg(ops[0].reg.value)) || (ops[0].size==32 && mem_address(ins,ops[0])))) {
    out<<"  { const std::uint32_t v = ";
    if(ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER) out<<"ctx."<<reg(ops[0].reg.value);
    else if(ops[0].type==ZYDIS_OPERAND_TYPE_MEMORY) out<<"cars_load32(base,"<<*mem_address(ins,ops[0])<<")";
    else out<<static_cast<u32>(ops[0].imm.is_signed?ops[0].imm.value.s:static_cast<ZyanI64>(ops[0].imm.value.u))<<"u";
    out<<"; ctx.esp -= 4u; cars_store32(base,ctx.esp,v); }\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_POP && ins.operand_width==32 && ins.operand_count_visible==1 && ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[0].size==32 && reg(ops[0].reg.value)) {
    out<<"  { const auto v = cars_load32(base,ctx.esp); ctx.esp += 4u; ctx."<<reg(ops[0].reg.value)<<" = v; }\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_POP && ins.operand_width==32 &&
             ins.operand_count_visible==1 && ops[0].size==32 && mem_address(ins,ops[0])) {
    // O endereço de destino de POP [esp+deslocamento] usa o ESP já incrementado.
    out<<"  { const auto v = cars_load32(base,ctx.esp); ctx.esp += 4u; cars_store32(base,"
       <<*mem_address(ins,ops[0])<<",v); }\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_PUSHAD || ins.mnemonic==ZYDIS_MNEMONIC_PUSHA ||
             ins.mnemonic==ZYDIS_MNEMONIC_POPAD || ins.mnemonic==ZYDIS_MNEMONIC_POPA) {
    const bool pop=ins.mnemonic==ZYDIS_MNEMONIC_POPAD || ins.mnemonic==ZYDIS_MNEMONIC_POPA;
    const unsigned bytes=ins.mnemonic==ZYDIS_MNEMONIC_PUSHAD || ins.mnemonic==ZYDIS_MNEMONIC_POPAD?4:2;
    out<<"  cars_all_registers(ctx,base,"<<bytes<<"u,"<<(pop?"true":"false")<<");\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_PUSHFD || ins.mnemonic==ZYDIS_MNEMONIC_PUSHF) {
    const auto bytes=ins.mnemonic==ZYDIS_MNEMONIC_PUSHFD?4u:2u;
    out<<"  ctx.esp -= "<<bytes<<"u; cars_store_n(base,ctx.esp,cars_flags(ctx),"<<bytes<<"u);\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_POPFD || ins.mnemonic==ZYDIS_MNEMONIC_POPF) {
    const auto bytes=ins.mnemonic==ZYDIS_MNEMONIC_POPFD?4u:2u;
    out<<"  { const auto flags = cars_load_n(base,ctx.esp,"<<bytes<<"u); ctx.esp += "<<bytes<<"u;"
          " cars_set_status_flags(ctx,flags); ctx.df = (flags >> 10) & 1u; ctx.of = (flags >> 11) & 1u;";
    if(bytes==4) out<<" ctx.eflags_extra = 0x202u | (flags & 0x240000u);";
    out<<" }\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_LAHF) {
    out<<"  ctx.eax = (ctx.eax & 0xffff00ffu) | ((cars_flags(ctx) & 0xd7u) << 8);\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_SAHF) {
    out<<"  cars_set_status_flags(ctx,ctx.eax >> 8);\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_RET && (ins.length==1 || (ins.operand_count_visible==1 && ops[0].type==ZYDIS_OPERAND_TYPE_IMMEDIATE && ops[0].size==16))) {
    if(a.block_mode){
     out<<"  {const auto target=cars_load32(base,ctx.esp); ctx.esp += "<<(ins.length==1?4u:4u+static_cast<u32>(ops[0].imm.value.u))<<"u; if(target==ctx.block_end){if(ctx.observe_edge)ctx.observe_edge(ctx,target,3);ctx.eip_atual=target;return;} auto f=cars_block_handler(ctx,base,target,3); CARS_BLOCK_TRANSFER(f,target); }\n";
    }else out<<"  ctx.eip_atual = cars_load32(base,ctx.esp); ctx.esp += "<<(ins.length==1?4u:4u+static_cast<u32>(ops[0].imm.value.u))<<"u; return;\n";
    done=true;
   } else {const char* mnemonic=ZydisMnemonicGetString(ins.mnemonic);out<<"T("<<ip<<","<<(mnemonic?mnemonic:"desconhecido")<<");\n";++result.unsupported;done=true;}
   if(!done) { const u64 next=u64(ip)+ins.length;
    if(next<=0xffffffffu && fn.instructions.contains(static_cast<u32>(next))) out<<"  goto L"<<symbol(static_cast<u32>(next))<<";\n";
    else if(next<=0xffffffffu && a.functions.contains(static_cast<u32>(next))) {
     out<<"  "; emit_tail(static_cast<u32>(next));
    } else if(a.block_mode && next<=0xffffffffu) {
     out<<"  "; emit_tail(static_cast<u32>(next)); ++result.unsupported;
    } else {out<<"  x86_trap(ctx,"<<ip<<"u,\"continuação não analisada\");\n";++result.unsupported;}
   }
   {const bool ok=result.unsupported==traps_before;auto [it,new_entry]=emitted.emplace(ip,ok);if(!new_entry)it->second=it->second&&ok;}
   if(result.unsupported!=traps_before) { const char* mnemonic=ZydisMnemonicGetString(ins.mnemonic); char assembly[384]{};
    const bool formatted=ZYAN_SUCCESS(ZydisFormatterFormatInstruction(&formatter,&ins,ops,
        ins.operand_count_visible,assembly,sizeof(assembly),ip,nullptr));
    traps<<hex(start)<<" | "<<hex(ip)<<" | "<<(mnemonic?mnemonic:"desconhecido")
         <<" (instrução, alvo ou continuação não suportada) | "<<(formatted?assembly:"")<<'\n'; }
  }
  if(local_dynamic){out<<"Ldynamic:\n  if(ctx.checkpoint)ctx.checkpoint(ctx);\n  switch(ctx.indirect_target){\n";for(auto target:fn.instructions)out<<"    case "<<target<<"u: goto L"<<symbol(target)<<";\n";out<<"    default: cars_dynamic_jump(ctx,base,ctx.indirect_target); return;\n  }\n";}
  out<<"}\n";
  out<<"#if (defined(__GNUC__) || defined(__clang__)) && !defined(_MSC_VER)\nextern \"C\" void sub_"<<name<<"(X86Context&, std::uint8_t*) __attribute__((weak, alias(\"__imp__sub_"<<name<<"\")));\n#endif\n";
  const auto body=std::move(out).str();
  if(body.size()+prologue.size()>limit) throw std::runtime_error("Função "+hex(start)+" excede o limite da unidade C++");
  if(!unit.is_open() || written+body.size()>limit) {
     if(unit.is_open()) unit.close();
     if(!unit) throw std::runtime_error("Falha ao gravar arquivo gerado");
     unit.open(dir/("funcoes_"+std::to_string(index++)+".cpp"));
     if(!unit) throw std::runtime_error("Falha ao criar arquivo gerado");
     unit<<prologue;
     written=prologue.size();
  }
  unit<<body;
  written+=body.size();
 }
 if(unit.is_open()){unit.close();if(!unit)throw std::runtime_error("Falha ao gravar arquivo gerado");}
 if(!traps)throw std::runtime_error("Falha ao gravar relatório de instruções não suportadas");
 // Inventory is local to the output directory. Linear sweep includes padding/data,
 // and never counts unvisited addresses as proven AOT support.
 struct CensusCount {u64 total{},aot_unproven{},interpreter_unsupported{},both_unproven{};};
 std::map<std::pair<std::string,std::string>,CensusCount> census;
 std::set<std::string> admitted;
 for(const auto& [ip,ok]:emitted)for(const auto& section:pe.sections)
  if(u64(ip)>=u64(pe.image_base)+section.rva&&u64(ip)<u64(pe.image_base)+section.rva+section.raw_size&&section.name!="fixed")admitted.insert(section.name);
 for(const auto& section:pe.sections){
  if(!section.executable()||section.name=="fixed"||(section.name!=".text"&&!admitted.contains(section.name)))continue;
  auto raw=pe.view(section.rva);
  auto size=std::min<std::size_t>(raw.size(),section.virtual_size?std::min(section.raw_size,section.virtual_size):section.raw_size);
  for(std::size_t off=0;off<size;){
   ZydisDecodedInstruction ins{};ZydisDecodedOperand ops[ZYDIS_MAX_OPERAND_COUNT]{};
   auto ip=u32(u64(pe.image_base)+section.rva+off);
   const bool decoded=ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder,raw.data()+off,std::min<std::size_t>(15,size-off),&ins,ops));
   auto form=decoded?direct::form(ins,ops):std::string("decode-error");
   auto& row=census[{section.name,form}];++row.total;
   auto it=emitted.find(ip);
   const bool aot=decoded&&it!=emitted.end()&&it->second;
   const bool fallback=decoded&&section.name==".text"&&direct::supported(ins,ops);
   row.aot_unproven+=!aot;row.interpreter_unsupported+=!fallback;row.both_unproven+=!aot&&!fallback;
   off+=decoded?ins.length:1;
  }
 }
 std::ofstream census_out(dir/"instruction-census.tsv");
 census_out<<"section\tform\ttotal\taot_unproven\tinterpreter_unsupported\tboth_unproven\n";
 for(const auto& [key,row]:census)census_out<<key.first<<'\t'<<key.second<<'\t'<<row.total<<'\t'<<row.aot_unproven<<'\t'<<row.interpreter_unsupported<<'\t'<<row.both_unproven<<'\n';
 if(!census_out)throw std::runtime_error("Cannot write instruction census");
 return result;
}
}


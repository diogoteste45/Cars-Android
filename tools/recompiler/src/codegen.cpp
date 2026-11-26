#include "dfd/codegen.hpp"
#include <Zydis/Zydis.h>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
namespace dfd {
namespace {
std::string symbol(u32 va) { std::ostringstream s; s<<std::uppercase<<std::hex<<std::setfill('0')<<std::setw(8)<<va; return s.str(); }
const char* reg(ZydisRegister r) {
 switch(r) {case ZYDIS_REGISTER_EAX:return "eax"; case ZYDIS_REGISTER_ECX:return "ecx";case ZYDIS_REGISTER_EDX:return "edx";case ZYDIS_REGISTER_EBX:return "ebx";case ZYDIS_REGISTER_ESP:return "esp";case ZYDIS_REGISTER_EBP:return "ebp";case ZYDIS_REGISTER_ESI:return "esi";case ZYDIS_REGISTER_EDI:return "edi";default:return nullptr;}
}
}
GenerateSummary generate_cpp(const Pe& pe,const Analysis& a,const std::filesystem::path& dir) {
 if(!a.complete) throw std::runtime_error("Análise incompleta: aumente o limite antes de gerar código");
 std::filesystem::create_directories(dir);
 std::ofstream h(dir/"dfd_runtime.hpp"); if(!h)throw std::runtime_error("Falha ao criar cabeçalho gerado");
 h << R"DFD(#pragma once
#include <cstdint>
#include <stdexcept>
#include <string>
struct X86Context { std::uint32_t eax{},ecx{},edx{},ebx{},esp{},ebp{},esi{},edi{},eip_atual{}; std::uint8_t cf{},zf{},sf{},of{},pf{},af{},df{}; };
[[noreturn]] inline void x86_trap(X86Context& ctx,std::uint32_t eip,const char* text) {ctx.eip_atual=eip;throw std::runtime_error(std::string("Instrução x86 não implementada: ")+text+" em "+std::to_string(eip));}
inline std::uint32_t dfd_arit(X86Context& c,std::uint32_t a,std::uint32_t b,bool sub) {
 auto r=sub ? std::uint32_t(a-b) : std::uint32_t(a+b);
 c.cf=sub ? a<b : r<a; c.zf=(r==0); c.sf=(r>>31)&1;
 c.of=sub ? (((a^b)&(a^r))>>31)&1 : ((~(a^b)&(a^r))>>31)&1;
 c.af=((a^b^r)>>4)&1; auto v=std::uint8_t(r);v^=v>>4;v^=v>>2;v^=v>>1;c.pf=(~v)&1;
 return r;
}
inline void dfd_store32(std::uint8_t* base,std::uint32_t a,std::uint32_t v) {for(unsigned i=0;i<4;++i) base[std::uint32_t(a+i)]=std::uint8_t(v>>(i*8));}
inline std::uint32_t dfd_load32(const std::uint8_t* base,std::uint32_t a) {return std::uint32_t(base[a]) | (std::uint32_t(base[std::uint32_t(a+1)])<<8) | (std::uint32_t(base[std::uint32_t(a+2)])<<16) | (std::uint32_t(base[std::uint32_t(a+3)])<<24);}
)DFD";
 for(const auto& [va,unused]:a.functions) { (void)unused; h<<"extern \"C\" void __imp__sub_"<<symbol(va)<<"(X86Context&, std::uint8_t*);\n"; }
 if(!h)throw std::runtime_error("Falha ao gravar cabeçalho");
 ZydisDecoder decoder; if(!ZYAN_SUCCESS(ZydisDecoderInit(&decoder,ZYDIS_MACHINE_MODE_LEGACY_32,ZYDIS_STACK_WIDTH_32)))throw std::runtime_error("Falha ao iniciar Zydis");
 GenerateSummary result; std::ofstream out; size_t index=0;
 for(const auto& [start,fn]:a.functions) {
  if(index%2000==0){if(out.is_open()){out.close();if(!out)throw std::runtime_error("Falha ao gravar arquivo gerado");}out.open(dir/("funcoes_"+std::to_string(index/2000)+".cpp")); if(!out)throw std::runtime_error("Falha ao criar arquivo gerado");out<<"#include \"dfd_runtime.hpp\"\n";}
  ++index; ++result.functions; const auto name=symbol(start);
  out<<"extern \"C\" void __imp__sub_"<<name<<"(X86Context& ctx, std::uint8_t* base) {\n";
  // Esta primeira fatia gera apenas fluxo linear; qualquer fluxo não reconhecido interrompe com trap.
  u32 ip=start; bool done=false; size_t limit=0;
  while(!done && limit++<100000 && fn.instructions.contains(ip)) {
   auto bytes=pe.code_view(ip); ZydisDecodedInstruction ins{}; ZydisDecodedOperand ops[ZYDIS_MAX_OPERAND_COUNT]{};
   if(bytes.empty() || !ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder,bytes.data(),bytes.size(),&ins,ops)))throw std::runtime_error("Falha ao decodificar instrução durante geração");
   out<<"  ctx.eip_atual = "<<ip<<"u;\n";
   if(ins.mnemonic==ZYDIS_MNEMONIC_NOP) {out<<"  // nop\n";}
   else if(ins.mnemonic==ZYDIS_MNEMONIC_MOV && ins.operand_count_visible==2 && ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[0].size==32 && reg(ops[0].reg.value)) {
    const char* dst=reg(ops[0].reg.value);
    if(ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE) out<<"  ctx."<<dst<<" = "<<static_cast<u32>(ops[1].imm.value.u)<<"u;\n";
    else if(ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[1].size==32 && reg(ops[1].reg.value)) out<<"  ctx."<<dst<<" = ctx."<<reg(ops[1].reg.value)<<";\n";
    else {out<<"  x86_trap(ctx,"<<ip<<"u,\"mov não suportado\");\n"; ++result.unsupported;done=true;}
   } else if((ins.mnemonic==ZYDIS_MNEMONIC_ADD || ins.mnemonic==ZYDIS_MNEMONIC_SUB) && ins.operand_count_visible==2 && ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[0].size==32 && reg(ops[0].reg.value) && (ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE || (ops[1].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[1].size==32 && reg(ops[1].reg.value)))) {
    const char* dst=reg(ops[0].reg.value);
    out<<"  ctx."<<dst<<" = dfd_arit(ctx,ctx."<<dst<<",";
    if(ops[1].type==ZYDIS_OPERAND_TYPE_IMMEDIATE) out<<static_cast<u32>(ops[1].imm.is_signed ? ops[1].imm.value.s : static_cast<ZyanI64>(ops[1].imm.value.u))<<"u"; else out<<"ctx."<<reg(ops[1].reg.value);
    out<<","<<(ins.mnemonic==ZYDIS_MNEMONIC_SUB?"true":"false")<<");\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_CALL && ins.operand_width==32 && ins.operand_count_visible==1 && ops[0].type==ZYDIS_OPERAND_TYPE_IMMEDIATE && ops[0].imm.is_relative) {
    ZyanU64 target=0; const u64 ret=u64(ip)+ins.length;
    if(!ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&ins,&ops[0],ip,&target)) || target>0xffffffffu || ret>0xffffffffu || !a.functions.contains(static_cast<u32>(target))) {
     out<<"  x86_trap(ctx,"<<ip<<"u,\"call direto sem função gerada\");\n"; ++result.unsupported;done=true;
    } else {
     out<<"  ctx.esp -= 4u; dfd_store32(base,ctx.esp,"<<ret<<"u); __imp__sub_"<<symbol(static_cast<u32>(target))<<"(ctx,base);\n";
     out<<"  if(ctx.eip_atual != "<<ret<<"u) x86_trap(ctx,ctx.eip_atual,\"retorno divergente do call\");\n";
    }
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_PUSH && ins.operand_width==32 && ins.operand_count_visible==1 && (ops[0].type==ZYDIS_OPERAND_TYPE_IMMEDIATE || (ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[0].size==32 && reg(ops[0].reg.value)))) {
    out<<"  { const std::uint32_t v = ";
    if(ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER) out<<"ctx."<<reg(ops[0].reg.value); else out<<static_cast<u32>(ops[0].imm.is_signed?ops[0].imm.value.s:static_cast<ZyanI64>(ops[0].imm.value.u))<<"u";
    out<<"; ctx.esp -= 4u; dfd_store32(base,ctx.esp,v); }\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_POP && ins.operand_width==32 && ins.operand_count_visible==1 && ops[0].type==ZYDIS_OPERAND_TYPE_REGISTER && ops[0].size==32 && reg(ops[0].reg.value)) {
    out<<"  { const auto v = dfd_load32(base,ctx.esp); ctx.esp += 4u; ctx."<<reg(ops[0].reg.value)<<" = v; }\n";
   } else if(ins.mnemonic==ZYDIS_MNEMONIC_RET && (ins.length==1 || (ins.operand_count_visible==1 && ops[0].type==ZYDIS_OPERAND_TYPE_IMMEDIATE && ops[0].size==16))) {
    out<<"  ctx.eip_atual = dfd_load32(base,ctx.esp); ctx.esp += "<<(ins.length==1?4u:4u+static_cast<u32>(ops[0].imm.value.u))<<"u; return;\n";done=true;
   } else {const char* mnemonic=ZydisMnemonicGetString(ins.mnemonic);out<<"  x86_trap(ctx,"<<ip<<"u,\""<<(mnemonic?mnemonic:"desconhecido")<<"\");\n";++result.unsupported;done=true;}
   if(!done){u64 next=u64(ip)+ins.length;if(next>0xffffffffu){done=true;out<<"  x86_trap(ctx,"<<ip<<"u,\"endereço excede 32 bits\");\n";++result.unsupported;}else ip=static_cast<u32>(next);}
  }
  if(!done){out<<"  x86_trap(ctx,"<<ip<<"u,\"fluxo não analisado\");\n";++result.unsupported;}
  out<<"}\n";
  out<<"#if (defined(__GNUC__) || defined(__clang__)) && !defined(_MSC_VER)\nextern \"C\" void sub_"<<name<<"(X86Context&, std::uint8_t*) __attribute__((weak, alias(\"__imp__sub_"<<name<<"\")));\n#endif\n";
 }
 if(out.is_open()){out.close();if(!out)throw std::runtime_error("Falha ao gravar arquivo gerado");}
 return result;
}
}

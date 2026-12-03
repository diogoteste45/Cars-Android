// cars_poc_run <jogo.exe> <libdxvk_d3d9.so>: mapeia o PE32 no espaço convidado, liga as importações ao dispatch e executa o entry recompilado.
#include "hle.hpp"
#include "seh.hpp"
#include "aot_scheduler.hpp"
#ifdef CARS_HAS_UNICORN
#include "unicorn_cpu.hpp"
#endif
#include "import_abi.hpp"
#include "cars/pe.hpp"
#include "cars/coverage.hpp"
#include "dxvk_d3d9.hpp"
#include <algorithm>
#include <limits>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string_view>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unistd.h>
#ifdef CARS_DYNAMIC_DIAGNOSTICS
#include <Zydis/Zydis.h>
#endif
#ifndef __ANDROID__
#include <cerrno>
#include <signal.h>
#endif

namespace {

#ifdef CARS_DYNAMIC_DIAGNOSTICS
// The runtime and AOT share the register context, memory and ALU helpers.
bool step_decoded_x86(X86Context& ctx, std::uint8_t* memory, std::uint32_t ip,
                      const ZydisDecodedInstruction& ins, const ZydisDecodedOperand* ops) {
    using u32 = std::uint32_t;
    const auto next = ip + ins.length;
    const auto trap = [&](const char* message) { x86_trap(ctx, ip, message); };
    const bool locked = (ins.attributes & ZYDIS_ATTRIB_HAS_LOCK) != 0;
    if (locked && ins.mnemonic != ZYDIS_MNEMONIC_INC && ins.mnemonic != ZYDIS_MNEMONIC_DEC &&
        ins.mnemonic != ZYDIS_MNEMONIC_XCHG)
        return false;
    const auto reg = [&](ZydisRegister r) -> u32& {
        switch (ZydisRegisterGetLargestEnclosing(ZYDIS_MACHINE_MODE_LEGACY_32, r)) {
        case ZYDIS_REGISTER_EAX: return ctx.eax;
        case ZYDIS_REGISTER_ECX: return ctx.ecx;
        case ZYDIS_REGISTER_EDX: return ctx.edx;
        case ZYDIS_REGISTER_EBX: return ctx.ebx;
        case ZYDIS_REGISTER_ESP: return ctx.esp;
        case ZYDIS_REGISTER_EBP: return ctx.ebp;
        case ZYDIS_REGISTER_ESI: return ctx.esi;
        case ZYDIS_REGISTER_EDI: return ctx.edi;
        default: x86_trap(ctx, ip, "unsupported dynamic register");
        }
    };
    const auto shift = [](ZydisRegister r) {
        return r >= ZYDIS_REGISTER_AH && r <= ZYDIS_REGISTER_BH ? 8u : 0u;
    };
    const auto mask = [](unsigned width) { return u32((std::uint64_t{1} << width) - 1); };
    const auto address = [&](const ZydisDecodedOperand& op, bool use_segment) {
        u32 result = static_cast<u32>(op.mem.disp.value);
        if (op.mem.base != ZYDIS_REGISTER_NONE) result += reg(op.mem.base);
        if (op.mem.index != ZYDIS_REGISTER_NONE) result += reg(op.mem.index) * op.mem.scale;
        if (ins.address_width == 16) result &= 0xffffu;
        if (use_segment && op.mem.segment == ZYDIS_REGISTER_FS) result += cars_fs_base(ctx);
        if (use_segment && op.mem.segment == ZYDIS_REGISTER_GS) trap("unsupported dynamic GS operand");
        return result;
    };
    const auto check_memory = [&](u32 p, unsigned n) {
        if (!cars::hle::g_rt->mapped(p, n)) trap("dynamic guest memory access outside mapped ranges");
    };
    const auto read = [&](const ZydisDecodedOperand& op) -> u32 {
        if (op.type == ZYDIS_OPERAND_TYPE_IMMEDIATE)
            return op.imm.is_signed ? static_cast<u32>(op.imm.value.s) : static_cast<u32>(op.imm.value.u);
        if (op.size != 8 && op.size != 16 && op.size != 32) trap("unsupported dynamic operand width");
        if (op.type == ZYDIS_OPERAND_TYPE_REGISTER) return (reg(op.reg.value) >> shift(op.reg.value)) & mask(op.size);
        if (op.type == ZYDIS_OPERAND_TYPE_MEMORY) {
            const auto p = address(op, true);
            check_memory(p, op.size / 8);
            return cars_load_n(memory, p, op.size / 8);
        }
        x86_trap(ctx, ip, "unsupported dynamic source operand");
    };
    const auto write = [&](const ZydisDecodedOperand& op, u32 value) {
        if (op.size != 8 && op.size != 16 && op.size != 32) trap("unsupported dynamic operand width");
        if (op.type == ZYDIS_OPERAND_TYPE_REGISTER) {
            const auto offset = shift(op.reg.value);
            auto& target = reg(op.reg.value);
            target = (target & ~(mask(op.size) << offset)) | ((value & mask(op.size)) << offset);
        } else if (op.type == ZYDIS_OPERAND_TYPE_MEMORY) {
            const auto p = address(op, true);
            check_memory(p, op.size / 8);
            cars_store_n(memory, p, value, op.size / 8);
        } else trap("unsupported dynamic destination operand");
    };
    const auto push = [&](u32 value) {
        const auto stack = ctx.esp - 4u;
        check_memory(stack, 4);
        cars_store32(memory, stack, value);
        ctx.esp = stack;
    };
    const auto pop = [&] {
        check_memory(ctx.esp, 4);
        const auto value = cars_load32(memory, ctx.esp);
        ctx.esp += 4u;
        return value;
    };
    if (ins.meta.category == ZYDIS_CATEGORY_STRINGOP) {
        if (ins.address_width != 32 ||
            (ins.attributes & (ZYDIS_ATTRIB_HAS_SEGMENT_GS | ZYDIS_ATTRIB_HAS_SEGMENT_CS))) return false;
        StringOp operation;
        unsigned width;
        switch (ins.mnemonic) {
        case ZYDIS_MNEMONIC_MOVSB: operation = StringOp::movs; width = 1; break;
        case ZYDIS_MNEMONIC_MOVSW: operation = StringOp::movs; width = 2; break;
        case ZYDIS_MNEMONIC_MOVSD: operation = StringOp::movs; width = 4; break;
        case ZYDIS_MNEMONIC_STOSB: operation = StringOp::stos; width = 1; break;
        case ZYDIS_MNEMONIC_STOSW: operation = StringOp::stos; width = 2; break;
        case ZYDIS_MNEMONIC_STOSD: operation = StringOp::stos; width = 4; break;
        case ZYDIS_MNEMONIC_LODSB: operation = StringOp::lods; width = 1; break;
        case ZYDIS_MNEMONIC_LODSW: operation = StringOp::lods; width = 2; break;
        case ZYDIS_MNEMONIC_LODSD: operation = StringOp::lods; width = 4; break;
        case ZYDIS_MNEMONIC_CMPSB: operation = StringOp::cmps; width = 1; break;
        case ZYDIS_MNEMONIC_CMPSW: operation = StringOp::cmps; width = 2; break;
        case ZYDIS_MNEMONIC_CMPSD: operation = StringOp::cmps; width = 4; break;
        case ZYDIS_MNEMONIC_SCASB: operation = StringOp::scas; width = 1; break;
        case ZYDIS_MNEMONIC_SCASW: operation = StringOp::scas; width = 2; break;
        case ZYDIS_MNEMONIC_SCASD: operation = StringOp::scas; width = 4; break;
        default: return false;
        }
        const bool repeat = (ins.attributes & (ZYDIS_ATTRIB_HAS_REP | ZYDIS_ATTRIB_HAS_REPE |
                                               ZYDIS_ATTRIB_HAS_REPNE)) != 0;
        if (repeat && !ctx.ecx) {
            ctx.eip_atual = next;
            return true;
        }
        const bool fs = (ins.attributes & ZYDIS_ATTRIB_HAS_SEGMENT_FS) != 0;
        if (operation == StringOp::movs || operation == StringOp::lods || operation == StringOp::cmps)
            check_memory(ctx.esi + (fs ? cars_fs_base(ctx) : 0u), width);
        if (operation != StringOp::lods) check_memory(ctx.edi, width);
        cars_string(ctx, memory, operation, width, RepMode::none, fs);
        if (repeat) {
            --ctx.ecx;
            const bool compare = operation == StringOp::cmps || operation == StringOp::scas;
            const bool unequal = (ins.attributes & ZYDIS_ATTRIB_HAS_REPNE) != 0;
            if (ctx.ecx && (!compare || (unequal ? !ctx.zf : ctx.zf))) {
                ctx.eip_atual = ip;
                return true;
            }
        }
        ctx.eip_atual = next;
        return true;
    }
    const auto conditional = [&](ZydisMnemonic mnemonic) -> bool {
        switch (mnemonic) {
        case ZYDIS_MNEMONIC_JB: case ZYDIS_MNEMONIC_CMOVB: case ZYDIS_MNEMONIC_SETB: return ctx.cf;
        case ZYDIS_MNEMONIC_JNB: case ZYDIS_MNEMONIC_CMOVNB: case ZYDIS_MNEMONIC_SETNB: return !ctx.cf;
        case ZYDIS_MNEMONIC_JBE: case ZYDIS_MNEMONIC_CMOVBE: case ZYDIS_MNEMONIC_SETBE: return ctx.cf || ctx.zf;
        case ZYDIS_MNEMONIC_JNBE: case ZYDIS_MNEMONIC_CMOVNBE: case ZYDIS_MNEMONIC_SETNBE: return !ctx.cf && !ctx.zf;
        case ZYDIS_MNEMONIC_JZ: case ZYDIS_MNEMONIC_CMOVZ: case ZYDIS_MNEMONIC_SETZ: return ctx.zf;
        case ZYDIS_MNEMONIC_JNZ: case ZYDIS_MNEMONIC_CMOVNZ: case ZYDIS_MNEMONIC_SETNZ: return !ctx.zf;
        case ZYDIS_MNEMONIC_JO: case ZYDIS_MNEMONIC_CMOVO: case ZYDIS_MNEMONIC_SETO: return ctx.of;
        case ZYDIS_MNEMONIC_JNO: case ZYDIS_MNEMONIC_CMOVNO: case ZYDIS_MNEMONIC_SETNO: return !ctx.of;
        case ZYDIS_MNEMONIC_JS: case ZYDIS_MNEMONIC_CMOVS: case ZYDIS_MNEMONIC_SETS: return ctx.sf;
        case ZYDIS_MNEMONIC_JNS: case ZYDIS_MNEMONIC_CMOVNS: case ZYDIS_MNEMONIC_SETNS: return !ctx.sf;
        case ZYDIS_MNEMONIC_JP: case ZYDIS_MNEMONIC_CMOVP: case ZYDIS_MNEMONIC_SETP: return ctx.pf;
        case ZYDIS_MNEMONIC_JNP: case ZYDIS_MNEMONIC_CMOVNP: case ZYDIS_MNEMONIC_SETNP: return !ctx.pf;
        case ZYDIS_MNEMONIC_JL: case ZYDIS_MNEMONIC_CMOVL: case ZYDIS_MNEMONIC_SETL: return ctx.sf != ctx.of;
        case ZYDIS_MNEMONIC_JNL: case ZYDIS_MNEMONIC_CMOVNL: case ZYDIS_MNEMONIC_SETNL: return ctx.sf == ctx.of;
        case ZYDIS_MNEMONIC_JLE: case ZYDIS_MNEMONIC_CMOVLE: case ZYDIS_MNEMONIC_SETLE: return ctx.zf || ctx.sf != ctx.of;
        case ZYDIS_MNEMONIC_JNLE: case ZYDIS_MNEMONIC_CMOVNLE: case ZYDIS_MNEMONIC_SETNLE: return !ctx.zf && ctx.sf == ctx.of;
        case ZYDIS_MNEMONIC_JCXZ: return (ctx.ecx & 0xffffu) == 0;
        case ZYDIS_MNEMONIC_JECXZ: return ctx.ecx == 0;
        default: return false;
        }
    };
    switch (ins.mnemonic) {
    case ZYDIS_MNEMONIC_XCHG: {
        const auto width = ops[0].size;
        if (width != ops[1].size || (width != 8 && width != 16 && width != 32)) return false;
        if (ops[0].type == ZYDIS_OPERAND_TYPE_REGISTER && ops[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
            const auto left = read(ops[0]);
            const auto right = read(ops[1]);
            write(ops[0], right);
            write(ops[1], left);
            break;
        }
        const auto& mem = ops[0].type == ZYDIS_OPERAND_TYPE_MEMORY ? ops[0] : ops[1];
        const auto& other = ops[0].type == ZYDIS_OPERAND_TYPE_MEMORY ? ops[1] : ops[0];
        if (mem.type != ZYDIS_OPERAND_TYPE_MEMORY || other.type != ZYDIS_OPERAND_TYPE_REGISTER) return false;
        const auto p = address(mem, true);
        check_memory(p, width / 8);
        const auto value = read(other);
        const auto previous = cars_atomic_update(ctx, memory, p, width / 8,
            [value](u32) { return value; });
        write(other, previous);
        break;
    }
    case ZYDIS_MNEMONIC_MOVSS: case ZYDIS_MNEMONIC_MOVSD:
    case ZYDIS_MNEMONIC_MOVAPS: case ZYDIS_MNEMONIC_MOVUPS:
    case ZYDIS_MNEMONIC_MOVAPD: case ZYDIS_MNEMONIC_MOVUPD:
    case ZYDIS_MNEMONIC_MOVDQA: case ZYDIS_MNEMONIC_MOVDQU: {
        if (ins.operand_count_visible != 2) return false;
        const auto xmm = [](const ZydisDecodedOperand& op) {
            if (op.type != ZYDIS_OPERAND_TYPE_REGISTER || op.reg.value < ZYDIS_REGISTER_XMM0 ||
                op.reg.value > ZYDIS_REGISTER_XMM7) return -1;
            return static_cast<int>(op.reg.value - ZYDIS_REGISTER_XMM0);
        };
        const auto dest = xmm(ops[0]), src = xmm(ops[1]);
        const unsigned width = ins.mnemonic == ZYDIS_MNEMONIC_MOVSS ? 4 :
                               ins.mnemonic == ZYDIS_MNEMONIC_MOVSD ? 8 : 16;
        const bool aligned = ins.mnemonic == ZYDIS_MNEMONIC_MOVAPS ||
                             ins.mnemonic == ZYDIS_MNEMONIC_MOVAPD ||
                             ins.mnemonic == ZYDIS_MNEMONIC_MOVDQA;
        if (dest >= 0 && src >= 0) {
            cars_vec_move(ctx.xmm[dest], ctx.xmm[src], width, 0, width < 16);
        } else if (dest >= 0 && ops[1].type == ZYDIS_OPERAND_TYPE_MEMORY) {
            const auto p = address(ops[1], true);
            check_memory(p, width);
            ctx.xmm[dest] = cars_vec_load(ctx, memory, p, width, aligned);
        } else if (src >= 0 && ops[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
            const auto p = address(ops[0], true);
            check_memory(p, width);
            cars_vec_store(ctx, memory, p, ctx.xmm[src], width, 0, aligned);
        } else return false;
        break;
    }
    case ZYDIS_MNEMONIC_MOV:
    case ZYDIS_MNEMONIC_MOVZX:
        write(ops[0], read(ops[1]));
        break;
    case ZYDIS_MNEMONIC_LEA:
        if (ops[1].type != ZYDIS_OPERAND_TYPE_MEMORY) return false;
        write(ops[0], address(ops[1], false));
        break;
    case ZYDIS_MNEMONIC_FPREM:
    case ZYDIS_MNEMONIC_FPREM1:
        cars_x87_remainder(ctx, ins.mnemonic == ZYDIS_MNEMONIC_FPREM1);
        break;
    case ZYDIS_MNEMONIC_CLC: ctx.cf = 0; break;
    case ZYDIS_MNEMONIC_STC: ctx.cf = 1; break;
    case ZYDIS_MNEMONIC_CMC: ctx.cf = !ctx.cf; break;
    case ZYDIS_MNEMONIC_CLD: ctx.df = 0; break;
    case ZYDIS_MNEMONIC_STD: ctx.df = 1; break;
    case ZYDIS_MNEMONIC_LAHF:
        ctx.eax = (ctx.eax & 0xffff00ffu) | ((cars_flags(ctx) & 0xd7u) << 8);
        break;
    case ZYDIS_MNEMONIC_SAHF:
        cars_set_status_flags(ctx, ctx.eax >> 8);
        break;
    case ZYDIS_MNEMONIC_PUSHF:
    case ZYDIS_MNEMONIC_PUSHFD: {
        const unsigned bytes = ins.mnemonic == ZYDIS_MNEMONIC_PUSHFD ? 4 : 2;
        const auto stack = ctx.esp - bytes;
        check_memory(stack, bytes);
        cars_store_n(memory, stack, cars_flags(ctx), bytes);
        ctx.esp = stack;
        break;
    }
    case ZYDIS_MNEMONIC_POPF:
    case ZYDIS_MNEMONIC_POPFD: {
        const unsigned bytes = ins.mnemonic == ZYDIS_MNEMONIC_POPFD ? 4 : 2;
        check_memory(ctx.esp, bytes);
        const auto flags = cars_load_n(memory, ctx.esp, bytes);
        ctx.esp += bytes;
        cars_set_status_flags(ctx, flags);
        ctx.df = (flags >> 10) & 1u;
        ctx.of = (flags >> 11) & 1u;
        if (bytes == 4) ctx.eflags_extra = 0x202u | (flags & 0x240000u);
        break;
    }
    case ZYDIS_MNEMONIC_PUSHA:
    case ZYDIS_MNEMONIC_PUSHAD:
    case ZYDIS_MNEMONIC_POPA:
    case ZYDIS_MNEMONIC_POPAD: {
        const bool pop_all = ins.mnemonic == ZYDIS_MNEMONIC_POPA || ins.mnemonic == ZYDIS_MNEMONIC_POPAD;
        const unsigned bytes = ins.mnemonic == ZYDIS_MNEMONIC_PUSHA || ins.mnemonic == ZYDIS_MNEMONIC_POPA ? 2 : 4;
        check_memory(pop_all ? ctx.esp : ctx.esp - 8 * bytes, 8 * bytes);
        cars_all_registers(ctx, memory, bytes, pop_all);
        break;
    }
    case ZYDIS_MNEMONIC_PUSH:
        if (ins.operand_width != 32) return false;
        push(read(ops[0]));
        break;
    case ZYDIS_MNEMONIC_POP:
        if (ins.operand_width != 32 || ops[0].type != ZYDIS_OPERAND_TYPE_REGISTER) return false;
        write(ops[0], pop());
        break;
    case ZYDIS_MNEMONIC_CALL:
    case ZYDIS_MNEMONIC_JMP: {
        if (ins.meta.branch_type == ZYDIS_BRANCH_TYPE_FAR || ins.operand_width != 32) return false;
        auto target = read(ops[0]);
        if (ops[0].type == ZYDIS_OPERAND_TYPE_IMMEDIATE && ops[0].imm.is_relative) target += next;
        if (ins.mnemonic == ZYDIS_MNEMONIC_CALL) push(next);
        ctx.eip_atual = target;
        return true;
    }
    case ZYDIS_MNEMONIC_RET:
        if (ins.meta.branch_type == ZYDIS_BRANCH_TYPE_FAR || ins.operand_width != 32) return false;
        ctx.eip_atual = pop();
        if (ins.operand_count_visible == 1) ctx.esp += read(ops[0]);
        return true;
    case ZYDIS_MNEMONIC_MUL: case ZYDIS_MNEMONIC_IMUL:
    case ZYDIS_MNEMONIC_DIV: case ZYDIS_MNEMONIC_IDIV: {
        const unsigned count = ins.operand_count_visible;
        const auto width = ops[0].size;
        if (width != 8 && width != 16 && width != 32) return false;
        if (count == 1) {
            cars_muldiv(ctx, read(ops[0]), width,
                ins.mnemonic == ZYDIS_MNEMONIC_IMUL || ins.mnemonic == ZYDIS_MNEMONIC_IDIV,
                ins.mnemonic == ZYDIS_MNEMONIC_DIV || ins.mnemonic == ZYDIS_MNEMONIC_IDIV);
        } else if (ins.mnemonic == ZYDIS_MNEMONIC_IMUL && (count == 2 || count == 3) &&
                   ops[0].type == ZYDIS_OPERAND_TYPE_REGISTER) {
            const auto left = read(ops[count - 2]);
            const auto right = read(ops[count - 1]);
            write(ops[0], cars_imul_width(ctx, left, right, width));
        } else return false;
        break;
    }
    case ZYDIS_MNEMONIC_NEG:
        write(ops[0], cars_arit_n(ctx, 0, read(ops[0]), ops[0].size, true));
        break;
    case ZYDIS_MNEMONIC_NOT:
        write(ops[0], ~read(ops[0]));
        break;
    case ZYDIS_MNEMONIC_CDQ:
        ctx.edx = (ctx.eax & 0x80000000u) ? 0xffffffffu : 0;
        break;
    case ZYDIS_MNEMONIC_MOVSX: {
        const auto width = ops[1].size;
        if (width != 8 && width != 16) return false;
        const auto sign = 1u << (width - 1);
        const auto value = read(ops[1]);
        write(ops[0], (value ^ sign) - sign);
        break;
    }
    case ZYDIS_MNEMONIC_LEAVE: {
        if (ins.operand_width != 32) return false;
        check_memory(ctx.ebp, 4);
        const auto previous = cars_load32(memory, ctx.ebp);
        ctx.esp = ctx.ebp + 4u;
        ctx.ebp = previous;
        break;
    }
    case ZYDIS_MNEMONIC_INC:
    case ZYDIS_MNEMONIC_DEC: {
        const auto carry = ctx.cf;
        const auto width = ops[0].size;
        if (width != 8 && width != 16 && width != 32) return false;
        const bool decrement = ins.mnemonic == ZYDIS_MNEMONIC_DEC;
        const auto update = [&](u32 old) {
            const auto result = cars_arit_n(ctx, old, 1, width, decrement);
            ctx.cf = carry;
            return result;
        };
        if (locked) {
            if (ops[0].type != ZYDIS_OPERAND_TYPE_MEMORY) return false;
            const auto p = address(ops[0], true);
            check_memory(p, width / 8);
            cars_atomic_update(ctx, memory, p, width / 8, update);
        } else {
            write(ops[0], update(read(ops[0])));
        }
        break;
    }
    case ZYDIS_MNEMONIC_JB:
    case ZYDIS_MNEMONIC_JNB:
    case ZYDIS_MNEMONIC_JBE:
    case ZYDIS_MNEMONIC_JNBE:
    case ZYDIS_MNEMONIC_JZ:
    case ZYDIS_MNEMONIC_JNZ:
    case ZYDIS_MNEMONIC_JO:
    case ZYDIS_MNEMONIC_JNO:
    case ZYDIS_MNEMONIC_JS:
    case ZYDIS_MNEMONIC_JNS:
    case ZYDIS_MNEMONIC_JP:
    case ZYDIS_MNEMONIC_JNP:
    case ZYDIS_MNEMONIC_JL:
    case ZYDIS_MNEMONIC_JNL:
    case ZYDIS_MNEMONIC_JLE:
    case ZYDIS_MNEMONIC_JNLE:
    case ZYDIS_MNEMONIC_JCXZ:
    case ZYDIS_MNEMONIC_JECXZ:
        if (ins.operand_width != 32 || ops[0].type != ZYDIS_OPERAND_TYPE_IMMEDIATE ||
            !ops[0].imm.is_relative) return false;
        ctx.eip_atual = conditional(ins.mnemonic) ? next + read(ops[0]) : next;
        return true;
    case ZYDIS_MNEMONIC_CMOVB:
    case ZYDIS_MNEMONIC_CMOVNB:
    case ZYDIS_MNEMONIC_CMOVBE:
    case ZYDIS_MNEMONIC_CMOVNBE:
    case ZYDIS_MNEMONIC_CMOVZ:
    case ZYDIS_MNEMONIC_CMOVNZ:
    case ZYDIS_MNEMONIC_CMOVO:
    case ZYDIS_MNEMONIC_CMOVNO:
    case ZYDIS_MNEMONIC_CMOVS:
    case ZYDIS_MNEMONIC_CMOVNS:
    case ZYDIS_MNEMONIC_CMOVP:
    case ZYDIS_MNEMONIC_CMOVNP:
    case ZYDIS_MNEMONIC_CMOVL:
    case ZYDIS_MNEMONIC_CMOVNL:
    case ZYDIS_MNEMONIC_CMOVLE:
    case ZYDIS_MNEMONIC_CMOVNLE:
    {
        if (ops[0].size != 16 && ops[0].size != 32) return false;
        const auto source = read(ops[1]); // A memory operand is read even if the move is not taken.
        if (conditional(ins.mnemonic)) write(ops[0], source);
        break;
    }
    case ZYDIS_MNEMONIC_SETB:
    case ZYDIS_MNEMONIC_SETNB:
    case ZYDIS_MNEMONIC_SETBE:
    case ZYDIS_MNEMONIC_SETNBE:
    case ZYDIS_MNEMONIC_SETZ:
    case ZYDIS_MNEMONIC_SETNZ:
    case ZYDIS_MNEMONIC_SETO:
    case ZYDIS_MNEMONIC_SETNO:
    case ZYDIS_MNEMONIC_SETS:
    case ZYDIS_MNEMONIC_SETNS:
    case ZYDIS_MNEMONIC_SETP:
    case ZYDIS_MNEMONIC_SETNP:
    case ZYDIS_MNEMONIC_SETL:
    case ZYDIS_MNEMONIC_SETNL:
    case ZYDIS_MNEMONIC_SETLE:
    case ZYDIS_MNEMONIC_SETNLE:
        write(ops[0], conditional(ins.mnemonic) ? 1u : 0u);
        break;
    case ZYDIS_MNEMONIC_ADD:
    case ZYDIS_MNEMONIC_ADC:
    case ZYDIS_MNEMONIC_SUB:
    case ZYDIS_MNEMONIC_SBB:
    case ZYDIS_MNEMONIC_CMP: {
        const auto left = read(ops[0]), right = read(ops[1]);
        const bool sub = ins.mnemonic != ZYDIS_MNEMONIC_ADD && ins.mnemonic != ZYDIS_MNEMONIC_ADC;
        const bool carry = ins.mnemonic == ZYDIS_MNEMONIC_ADC || ins.mnemonic == ZYDIS_MNEMONIC_SBB;
        const auto result = cars_arit_n(ctx, left, right, ops[0].size, sub, carry);
        if (ins.mnemonic != ZYDIS_MNEMONIC_CMP) write(ops[0], result);
        break;
    }
    case ZYDIS_MNEMONIC_SHL:
    case ZYDIS_MNEMONIC_SHR:
    case ZYDIS_MNEMONIC_SAR: {
        const auto value = read(ops[0]);
        const auto count = read(ops[1]);
        if (!(count & 31u)) break;
        const unsigned kind = ins.mnemonic == ZYDIS_MNEMONIC_SHL ? 0 :
                              ins.mnemonic == ZYDIS_MNEMONIC_SHR ? 1 : 2;
        write(ops[0], cars_shift(ctx, value, count, kind, ops[0].size));
        break;
    }
    case ZYDIS_MNEMONIC_ROL:
    case ZYDIS_MNEMONIC_ROR:
    case ZYDIS_MNEMONIC_RCL:
    case ZYDIS_MNEMONIC_RCR: {
        const auto value = read(ops[0]);
        const auto count = read(ops[1]);
        const bool right = ins.mnemonic == ZYDIS_MNEMONIC_ROR || ins.mnemonic == ZYDIS_MNEMONIC_RCR;
        const bool carry = ins.mnemonic == ZYDIS_MNEMONIC_RCL || ins.mnemonic == ZYDIS_MNEMONIC_RCR;
        if (!(count & 31u)) break;
        const auto result = cars_rotate(ctx, value, ops[0].size, count, right, carry);
        write(ops[0], result);
        break;
    }
    case ZYDIS_MNEMONIC_XOR:
    case ZYDIS_MNEMONIC_AND:
    case ZYDIS_MNEMONIC_OR:
    case ZYDIS_MNEMONIC_TEST: {
        const auto left = read(ops[0]), right = read(ops[1]);
        const auto value = ins.mnemonic == ZYDIS_MNEMONIC_XOR ? left ^ right :
                           ins.mnemonic == ZYDIS_MNEMONIC_OR ? left | right : left & right;
        const auto result = cars_logic_n(ctx, value, ops[0].size);
        if (ins.mnemonic != ZYDIS_MNEMONIC_TEST) write(ops[0], result);
        break;
    }
    default:
        return false;
    }
    ctx.eip_atual = next;
    return true;
}
#endif
#ifndef __ANDROID__
thread_local const X86Context* active_guest = nullptr;
void signal_snapshot(int number, siginfo_t* info, void*) {
    const auto saved_errno = errno;
    const auto* ctx = active_guest;
    if (ctx) {
        char line[256];
        auto* cursor = line;
        const auto append = [&](const char* value) {
            while (*value) *cursor++ = *value++;
        };
        const auto hex = [&](const char* name, std::uintptr_t value, unsigned width) {
            append(name);
            for (unsigned i = width; i > 0; --i)
                *cursor++ = "0123456789abcdef"[(value >> ((i - 1) * 4)) & 15];
        };
        append("[CARS] Snapshot Linux");
        hex(" sinal=0x", static_cast<unsigned>(number), 2);
        if (number != SIGUSR1 && info) hex(" host_va=0x", reinterpret_cast<std::uintptr_t>(info->si_addr), sizeof(std::uintptr_t) * 2);
        hex(" EIP=0x", ctx->eip_atual, 8);
        hex(" EAX=0x", ctx->eax, 8);
        hex(" EBX=0x", ctx->ebx, 8);
        hex(" ECX=0x", ctx->ecx, 8);
        hex(" EDX=0x", ctx->edx, 8);
        hex(" ESI=0x", ctx->esi, 8);
        hex(" EDI=0x", ctx->edi, 8);
        hex(" EBP=0x", ctx->ebp, 8);
        hex(" ESP=0x", ctx->esp, 8);
        *cursor++ = '\n';
        (void)write(STDERR_FILENO, line, static_cast<std::size_t>(cursor - line));
    }
    errno = saved_errno;
    if (number != SIGUSR1) (void)kill(getpid(), number); // SA_RESETHAND restaura o tratamento fatal.
}
class GuestSignalProbe {
    static constexpr int signals[] = {SIGUSR1, SIGSEGV, SIGBUS, SIGILL, SIGFPE};
    struct sigaction previous[5]{};
    bool installed[5]{};
public:
    explicit GuestSignalProbe(const X86Context* context) {
        if (!context) return;
        active_guest = context;
        for (unsigned i = 0; i < 5; ++i) {
            struct sigaction action {};
            sigemptyset(&action.sa_mask);
            action.sa_sigaction = &signal_snapshot;
            action.sa_flags = SA_SIGINFO | (signals[i] == SIGUSR1 ? SA_RESTART : SA_RESETHAND);
            installed[i] = sigaction(signals[i], &action, &previous[i]) == 0;
        }
    }
    ~GuestSignalProbe() {
        for (unsigned i = 0; i < 5; ++i)
            if (installed[i]) sigaction(signals[i], &previous[i], nullptr);
        active_guest = nullptr;
    }
};
#endif
void log_registers(const X86Context& ctx) {
    std::cerr << std::hex << " EIP=0x" << ctx.eip_atual << " EAX=0x" << ctx.eax
              << " EBX=0x" << ctx.ebx << " ECX=0x" << ctx.ecx << " EDX=0x" << ctx.edx
              << " ESI=0x" << ctx.esi << " EDI=0x" << ctx.edi << " EBP=0x" << ctx.ebp
              << " ESP=0x" << ctx.esp << std::dec << '\n';
}
std::uint32_t address_from_env(const char* key) {
    const char* raw = std::getenv(key);
    if (!raw || !*raw) return 0;
    char* end = nullptr;
    const auto value = std::strtoull(raw, &end, 0);
    if (*end || !value || value > 0xffffffffu)
        throw std::runtime_error(std::string("Endereço de sondagem inválido em ") + key);
    return static_cast<std::uint32_t>(value);
}
void trace_winmain(X86Context& ctx, std::uint8_t* base) {
    auto& rt = *cars::hle::g_rt;
    if (ctx.eip_atual == rt.winmain_callsite) {
        if(rt.measure_thunks){std::lock_guard lock(rt.thunk_mutex);rt.thunk_crt_complete=true;}
        std::cerr << "[MARCO A] WinMain 0x" << std::hex << rt.winmain_address
                  << " chamado de 0x" << rt.winmain_callsite << std::dec << '\n';
        log_registers(ctx);
    }
    rt.winmain(ctx, base);
}
void trace_missing(const X86Context& ctx, const std::uint8_t* base, std::uint32_t target) {
    const auto& rt = *cars::hle::g_rt;
    for(const auto& api:rt.recent_api_calls)std::cerr<<"[RECENT-API] "<<api<<"\n";
    if(const char* file=std::getenv("CARS_MISSING_EDGES")){std::ofstream log(file,std::ios::app);log<<"missing\t"<<ctx.eip_atual<<'\t'<<target<<"\n";}
    std::cerr << "[CARS] Alvo indireto 0x" << std::hex << target << " desde 0x" << ctx.eip_atual << std::dec;
    for (const auto& section : rt.code_regions) {
        if (target < section.first || target >= section.end) continue;
        const auto offset = target - section.first;
        std::cerr << ", seção " << section.name;
        if (offset < section.original.size()) {
            const auto bytes = std::min<std::size_t>(16, section.original.size() - offset);
            unsigned changes = 0;
            for (std::size_t i = 0; i < bytes; ++i)
                changes += section.original[offset + i] != base[target + i];
            std::cerr << ", bytes divergentes do PE=" << changes << '/' << bytes;
        } else {
            std::cerr << ", endereço sem bytes no arquivo";
        }
        std::cerr << '\n';
        return;
    }
    std::cerr << ", fora das seções executáveis do PE\n";
}
void measure_thunk(const X86Context& ctx,std::uint32_t slot){
    auto& rt=*cars::hle::g_rt;
    std::lock_guard lock(rt.thunk_mutex);
    // Keep first 600 present intervals, then aggregate remaining intervals.
    const auto frame=std::min(rt.thunk_frame,600u);
    ++rt.thunk_counts[{rt.thunk_crt_complete?1u:0u,frame,ctx.eip_atual,slot}];
}
struct ThunkReport {
    cars::hle::Runtime& rt;
    ~ThunkReport(){
        if(!rt.measure_thunks)return;
        std::lock_guard lock(rt.thunk_mutex);
        std::cerr<<"[THUNK-METRIC] crt_complete="<<rt.thunk_crt_complete<<" presents="<<rt.thunk_frame<<" frame>=600 aggregated\n";
        for(const auto& [key,count]:rt.thunk_counts)
            std::cerr<<"[THUNK-COUNT]\t"<<key[0]<<'\t'<<key[1]<<'\t'<<std::hex<<key[2]<<'\t'<<key[3]<<std::dec<<'\t'<<count<<'\n';
    }
};
void trace_slot_change(const X86Context& ctx,std::uint32_t slot,std::uint32_t initial,std::uint32_t actual){
    std::cerr<<"[THUNK-MUTADO] EIP=0x"<<std::hex<<ctx.eip_atual<<" slot=0x"<<slot<<" PE=0x"<<initial<<" atual=0x"<<actual<<std::dec<<'\n';
}
void trace_return(const X86Context& ctx, std::uint32_t callsite, std::uint32_t expected) {
    std::cerr << "[CARS] RET de CALL em 0x" << std::hex << callsite << " esperava 0x" << expected
              << " mas seguiu para 0x" << ctx.eip_atual << " (ESP=0x" << ctx.esp << ')'
              << std::dec << '\n';
}
void trace_edge(const X86Context& ctx,std::uint32_t target,unsigned kind){
    auto& rt=*cars::hle::g_rt;
    if(rt.equivalence.is_open())rt.equivalence<<"edge\t"<<ctx.eip_atual<<'\t'<<target<<'\t'<<kind<<'\n';
}
void trace_api(const X86Context& ctx, std::uint32_t target) {
    if(auto* w=cars::hle::g_rt->window)if(int reason=w->stop_reason())throw cars::hle::GuestExit{reason};
    const auto& labels = cars::hle::g_rt->api_labels;
    const auto it = labels.find(target);
    if (it == labels.end()) return;
    auto& r=*cars::hle::g_rt;
    std::ostringstream event;event<<"api\t"<<cars::hle::lower(it->second);
    bool known=false;
    for(const auto& abi:cars::hle::import_abi){
        if(cars::hle::lower(std::string(abi.name))!=cars::hle::lower(it->second))continue;
        known=true;
        for(unsigned i=0;i<abi.words;++i){
            const auto at=std::uint64_t(ctx.esp)+4+4*i;
            if(at>0xffffffffull||!r.mapped(static_cast<std::uint32_t>(at),4)){event<<"\t?";continue;}
            event<<'\t'<<cars_load32(r.base,static_cast<std::uint32_t>(at));
        }
        break;
    }
    if(!known)event<<"\t?";
    if(r.equivalence.is_open())r.equivalence<<event.str()<<'\n';
    r.recent_api_calls.push_back(event.str()+" eip="+std::to_string(ctx.eip_atual)+" esp="+std::to_string(ctx.esp));
    if(r.recent_api_calls.size()>50)r.recent_api_calls.pop_front();
    auto count=++r.api_trace_counts[target];
    if(!std::getenv("CARS_TRACE_FULL")&&count>8&&(count&(count-1)))return;
    std::cerr << "[API] " << it->second << " count="<<count<<" tid="<<cars_load32(r.base,ctx.fs_base+0x24);
    log_registers(ctx);
}
void missing_import(X86Context& ctx, std::uint8_t* base) {
    const auto& pending = cars::hle::g_rt->unresolved_imports;
    const auto it = pending.find(ctx.indirect_target);
    if (it == pending.end()) throw std::runtime_error("Thunk de importação sem identificação");
    if (cars::hle::g_rt->lenient_imports) {
        const auto key = cars::hle::lower(it->second);
        for (const auto& abi : cars::hle::import_abi) {
            if (cars::hle::lower(std::string(abi.name)) != key) continue;
            std::cerr << "[FALTA] " << it->second << " (chamado de 0x" << std::hex
                      << ctx.eip_atual << std::dec << ")\n";
            cars::hle::return_missing_import(ctx, base, abi);
            return;
        }
    }
    throw std::runtime_error("Import sem HLE chamado: " + it->second +
                             " (EIP convidado " + std::to_string(ctx.eip_atual) + ")");
}
}

int cars::hle::run_guest(const char* pe_path, const char* library_path, WindowBackend& window, bool lenient_imports) {
    using namespace cars;
    try {
        const auto pe = Pe::load(pe_path);
        hle::GuestSpace gs;
        gs.map_rw(pe.image_base, pe.image_size);
        if (auto h = pe.view(0); !h.empty()) std::memcpy(gs.base + pe.image_base, h.data(), h.size());
        hle::Runtime rt; rt.base = gs.base; rt.lenient_imports = lenient_imports;
        rt.measure_thunks=std::getenv("CARS_MEASURE_THUNKS")!=nullptr;
        ThunkReport thunk_report{rt};
        const long host_page=sysconf(_SC_PAGESIZE);
        if(host_page!=4096&&host_page!=16384&&host_page!=65536)
            throw std::runtime_error("Unsupported host memory page size");
        rt.vm_page_size=static_cast<u32>(host_page);
        if(pe.image_base<Runtime::vm_end && u64(pe.image_base)+pe.image_size>Runtime::vm_begin)
            throw std::runtime_error("PE overlaps guest virtual memory arena");
        rt.vm_apply=[&gs](u32 address,u32 size,u32 protect){
            if(address<Runtime::vm_begin||u64(address)+size>Runtime::vm_end)return false;
            // AOT code is compiled elsewhere; x86 guest pages must never be host-executable.
            int access=PROT_NONE;
            if(protect==2||protect==0x10||protect==0x20)access=PROT_READ;
            else if(protect==4||protect==0x40)access=PROT_READ|PROT_WRITE;
            if(mprotect(gs.base+address,size,access)!=0)return false;
            if(!protect)madvise(gs.base+address,size,MADV_DONTNEED);
            return true;
        };
        rt.vm_map_file=[&gs,&rt](u32 address,u32 size,int fd,std::uint64_t offset){
            const auto page=rt.vm_page_size;
            if(!size||address<Runtime::vm_begin||u64(address)+size>Runtime::vm_end||
               address%page||size%page||offset%page||offset>std::uint64_t(std::numeric_limits<off_t>::max()))return false;
            // The arena was reserved in GuestSpace. Only this checked interval
            // may be replaced by a read-only file-backed mapping.
            return mmap(gs.base+address,size,PROT_READ,MAP_SHARED|MAP_FIXED,fd,static_cast<off_t>(offset))!=MAP_FAILED;
        };
        rt.vm_unmap_file=[&gs,&rt](u32 address,u32 size){
            if(!size||address<Runtime::vm_begin||u64(address)+size>Runtime::vm_end||
               address%rt.vm_page_size||size%rt.vm_page_size)return false;
            return mmap(gs.base+address,size,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED|MAP_NORESERVE,-1,0)!=MAP_FAILED;
        };
        rt.mapped=[&gs,&rt](u32 a,std::size_t n){return gs.mapped(a,n)||rt.vm_mapped(a,n);};
        rt.image_base = pe.image_base;
        rt.image_size = pe.image_size;
        rt.game_root = std::filesystem::canonical(std::filesystem::absolute(pe_path).parent_path());
#ifndef __ANDROID__
        if (const char* game_dir = std::getenv("CARS_GAME_DIR"); game_dir && *game_dir) {
            rt.game_root = std::filesystem::canonical(game_dir);
            if (!std::filesystem::is_directory(rt.game_root / "data"))
                throw std::runtime_error("CARS_GAME_DIR precisa apontar para a pasta com data/");
        }
#endif
        rt.image_name = "C:\\" + std::filesystem::path(pe_path).filename().string();
        for (const auto& s : pe.sections) {
            auto v = pe.view(s.rva);
            const std::size_t n = std::min<std::size_t>(v.size(), s.virtual_size ? std::min(s.virtual_size, s.raw_size) : s.raw_size);
            if (n) std::memcpy(gs.base + pe.image_base + s.rva, v.data(), n);
            if (s.executable()) {
                const u32 b = pe.image_base + s.rva, e = b + std::max(s.virtual_size, s.raw_size);
                rt.code_regions.push_back({s.name, b, e, v.first(n)});
                rt.text_begin = rt.text_begin ? std::min(rt.text_begin, b) : b; rt.text_end = std::max(rt.text_end, e);
            }
        }
        constexpr u32 stack_limit = 0x00200000;
        constexpr u32 stack_base = 0x00300000;
        constexpr u32 teb = 0x001FC000;
        constexpr u32 peb = 0x001FD000;
        if (pe.image_base < stack_base && u64(pe.image_base) + pe.image_size > teb)
            throw std::runtime_error("Imagem PE sobrepõe o TEB, PEB ou a pilha do convidado");
        gs.map_rw(teb, stack_limit - teb);
        gs.map_rw(stack_limit, stack_base - stack_limit);
        cars_store32(rt.base, teb + 0x00, 0xffffffffu);          // fim da cadeia de registros SEH
        cars_store32(rt.base, teb + 0x04, stack_base);
        cars_store32(rt.base, teb + 0x08, stack_limit);
        cars_store32(rt.base, teb + 0x18, teb);
        cars_store32(rt.base, teb + 0x20, 4);                  // ID do processo convidado
        cars_store32(rt.base, teb + 0x24, 8);                  // ID da thread inicial
        cars_store32(rt.base, teb + 0x30, peb);
        cars_store32(rt.base, peb + 0x08, pe.image_base);
#ifdef CARS_REAL_D3D9
        rt.heap_end=0x11000000; // 16 MiB bounded COM/shadow arena; stops before the Win32 heap.
#ifdef __ANDROID__
        rt.heap_arena_end=0x21000000; // 256 MiB demand-paged Win32 heap; not precommitted.
#endif
#endif
        gs.map_rw(rt.heap, rt.heap_end - rt.heap);             // objetos COM e vtables
        if (pe.image_base < rt.heap_arena_end && u64(pe.image_base) + pe.image_size > rt.heap_arena_begin)
            throw std::runtime_error("Imagem PE sobrepõe a arena dos heaps convidados");
        gs.map_rw(rt.heap_arena_begin, rt.heap_arena_end - rt.heap_arena_begin);
        const auto command_line = "\"" + rt.image_name + "\"";
        if (command_line.size() + 1 > rt.heap_end - rt.heap)
            throw std::runtime_error("Linha de comando não cabe no heap convidado");
        rt.command_line = rt.heap;
        std::memcpy(rt.base + rt.command_line, command_line.c_str(), command_line.size() + 1);
        rt.heap += static_cast<u32>((command_line.size() + 16) & ~std::size_t{15});
        const bool emulate=
#if defined(CARS_AOT_ONLY)
            false;
#elif defined(CARS_UNICORN_ONLY)
            true;
#else
            std::getenv("CARS_CPU_UNICORN")!=nullptr;
#endif
#ifndef CARS_HAS_UNICORN
        if(emulate)throw std::runtime_error("Runner compilado sem Unicorn");
#endif
        auto table = std::make_unique<X86Dispatch>();          // 8 MiB: fora da pilha do host
#ifndef CARS_UNICORN_ONLY
        if(!emulate)cars_registrar_funcoes(*table);
#endif                         // funções geradas, por endereço x86
#if defined(CARS_HOST_MIXED) && defined(CARS_HAS_UNICORN) && !defined(__ANDROID__)
        if (!emulate && std::getenv("CARS_CPU_MIXED")) {
            for (const auto& section : rt.code_regions)
                if (section.name == "fixed") table->diagnostic_regions.emplace_back(section.first,section.end);
            if (const char* path=std::getenv("CARS_DYNAMIC_GENERATIONS")) {
                for(const auto& [start,end]:cars::read_dynamic_generation_ranges(path)){
                    const auto source=std::find_if(rt.code_regions.begin(),rt.code_regions.end(),
                        [start,end](const auto& section){return start>=section.first&&end<=section.end;});
                    if(source==rt.code_regions.end())continue;
#if defined(CARS_DEBUG_AOT_WRITES)
                    if(cars_admitted_overlap(start,end))
                        throw std::runtime_error("Diagnostic region overlaps admitted AOT code");
#endif
                    table->diagnostic_regions.emplace_back(start,end);
                }
            }
            auto& regions=table->diagnostic_regions;
            std::sort(regions.begin(),regions.end());
            auto output=regions.begin();
            for(auto range:regions){
                if(output!=regions.begin()&&range.first<=(output-1)->second)
                    (output-1)->second=std::max((output-1)->second,range.second);
                else *output++=range;
            }
            regions.erase(output,regions.end());
            if (table->diagnostic_regions.empty())
                throw std::runtime_error("CARS_CPU_MIXED precisa de uma região fixed no PE");
        }
        const bool mixed = !table->diagnostic_regions.empty();
#endif
        if (!emulate && std::getenv("CARS_CPU_INTERPRETER")) {
            const char* path = std::getenv("CARS_DYNAMIC_GENERATIONS");
            if (!path) throw std::runtime_error("CARS_CPU_INTERPRETER requires CARS_DYNAMIC_GENERATIONS");
            auto& ranges = table->dynamic_ranges;
            // AOT is resolved first. Any unverified executable-writable target
            // can only run from the guest bytes through the dynamic interpreter.
            for (const auto& section : pe.sections) {
                constexpr u32 image_scn_mem_write = 0x80000000u;
                if (!section.executable() ||
                    (section.name != "fixed" && !(section.characteristics & image_scn_mem_write)))
                    continue;
                const auto first = pe.image_base + section.rva;
                const auto end = std::uint64_t(first) + std::max(section.virtual_size, section.raw_size);
                if (end > first) ranges.emplace_back(first, end);
            }
            for (const auto& [start, end] : cars::read_dynamic_generation_ranges(path)) {
                const auto belongs = std::any_of(rt.code_regions.begin(), rt.code_regions.end(),
                    [start, end](const auto& section) { return start >= section.first && end <= section.end; });
                if (belongs) ranges.emplace_back(start, end);
            }
            if (ranges.empty()) throw std::runtime_error("No dynamic guest ranges");
            std::sort(ranges.begin(), ranges.end());
            auto output = ranges.begin();
            for (const auto& range : ranges) {
                if (output != ranges.begin() && range.first <= (output - 1)->second)
                    (output - 1)->second = std::max((output - 1)->second, range.second);
                else *output++ = range;
            }
            ranges.erase(output, ranges.end());
            table->dynamic_handler = [](X86Context& ctx, std::uint8_t* memory) {
                const auto ip = ctx.indirect_target;
                ctx.eip_atual = ip;
                const auto& intervals = ctx.dispatch->dynamic_ranges;
                const auto next = std::upper_bound(intervals.begin(), intervals.end(), ip,
                    [](auto address, const auto& range) { return address < range.first; });
                const auto end = (next - 1)->second;
                if (std::uint64_t(ip) + 5 <= end && memory[ip] == 0xe8) {
                    const auto next_ip = ip + 5u;
                    const auto target = next_ip + cars_load32(memory, ip + 1u);
                    const auto stack = ctx.esp - 4u;
                    cars_store32(memory, stack, next_ip);
                    ctx.esp = stack;
                    ctx.eip_atual = target;
                    return;
                }
                if (memory[ip] == 0x90) {
                    ++ctx.eip_atual;
                    return;
                }
                if (std::uint64_t(ip) + 2 <= end && memory[ip] == 0xd9 && memory[ip + 1] == 0xfa) {
                    cars_x87_sqrt(ctx);
                    ctx.eip_atual += 2;
                    return;
                }
#ifdef CARS_DYNAMIC_DIAGNOSTICS
                ZydisDecoder decoder;
                ZydisDecodedInstruction instruction;
                ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT];
                if (ZYAN_SUCCESS(ZydisDecoderInit(&decoder, ZYDIS_MACHINE_MODE_LEGACY_32, ZYDIS_STACK_WIDTH_32)) &&
                    ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder, memory + ip,
                        std::min<std::uint64_t>(15, end - ip), &instruction, operands))) {
                    if (step_decoded_x86(ctx, memory, ip, instruction, operands)) return;
                    const auto message = std::string("dynamic instruction not implemented: ") +
                        ZydisMnemonicGetString(instruction.mnemonic) +
                        ((instruction.attributes & ZYDIS_ATTRIB_HAS_LOCK) ? " (LOCK)" : "");
                    x86_trap(ctx, ip, message.c_str());
                }
#endif
                x86_trap(ctx, ip, "instruction outside the dynamic interpreter subset");
            };
        }
        rt.table = table.get();
        rt.unicorn_execution=emulate;

        rt.window = &window;
        if(!emulate){
            // AOT guest callbacks use exactly the same generated dispatch table.
            // No executable address is interpreted, and missing code traps.
            auto callback=[&](X86Context& outer,u32 entry,std::span<const u32> args,bool callee_pops)->u32{
                constexpr u32 callback_end=0x7efe0000;
                const auto bytes=4*(args.size()+1);
                if(!cars_in_exec(rt.table,entry)||outer.esp<bytes||!gs.mapped(outer.esp-static_cast<u32>(bytes),bytes))
                    throw std::runtime_error("Invalid AOT callback address or stack");
                X86Context nested=outer;nested.esp-=static_cast<u32>(bytes);nested.eip_atual=entry;nested.block_end=callback_end;
                cars_store32(rt.base,nested.esp,callback_end);
                for(size_t i=0;i<args.size();++i)cars_store32(rt.base,nested.esp+4+4*i,args[i]);
                while(nested.eip_atual!=callback_end){
                    if(int reason=window.stop_reason())throw GuestExit{reason};
                    x86_icall(nested,rt.base,nested.eip_atual);
                }
                const auto expected=outer.esp-(callee_pops?0u:static_cast<u32>(4*args.size()));
                if(nested.esp!=expected)throw std::runtime_error("AOT callback stack imbalance");
                return nested.eax;
            };
            rt.guest_callback=[callback](X86Context& outer,u32 entry,std::span<const u32> args){return callback(outer,entry,args,true);};
            rt.guest_callback_cdecl=[callback](X86Context& outer,u32 entry,std::span<const u32> args){return callback(outer,entry,args,false);};
        }
        // The guest may execute a substantial CRT initialization before
        // requesting graphics. Do not require a GPU before Direct3DCreate9.
        std::unique_ptr<graphics::DxvkD3d9> backend;
        rt.create_d3d9 = [&](unsigned sdk) -> void* {
            if(!backend)backend=std::make_unique<graphics::DxvkD3d9>(library_path);
            return backend->create_instance(sdk);
        };
        if(const char* file=std::getenv("CARS_EQ_TRACE")){
            if(emulate&&!std::getenv("CARS_COVERAGE"))throw std::runtime_error("Unicorn equivalence requires CARS_COVERAGE");
            rt.equivalence.open(file,std::ios::trunc);
            if(!rt.equivalence)throw std::runtime_error("Cannot open equivalence trace");
        }
        rt.trace = std::getenv("CARS_TRACE") != nullptr || std::getenv("CARS_COVERAGE") != nullptr || rt.equivalence.is_open(); rt.verify = std::getenv("CARS_VERIFY") != nullptr;
        rt.verify_triangle = rt.verify && std::getenv("CARS_VERIFY_TRIANGLE") != nullptr;
        rt.verify_indexed_quad = rt.verify && std::getenv("CARS_VERIFY_INDEXED_QUAD") != nullptr;
        if (const char* m = std::getenv("CARS_EXPECT_MUL")) rt.expect_mul = std::atoi(m);

        struct Cleanup {
            hle::Runtime& rt;
            ~Cleanup() {
                hle::release_all(rt);
                for (const auto& [handle, native] : rt.hwnds) {
                    (void)handle;
                    rt.window->destroy(native);
                }
            }
        } cleanup{rt};
        hle::ImportTable imports; hle::init_win32(imports); hle::init_d3d9(rt, imports);
        rt.exports = imports;
        for (const auto& [key, handler] : imports) {
            (void)handler;
            const auto dll = key.substr(0, key.find('!'));
            bool found = false;
            for (const auto& [handle, module] : rt.modules) {
                (void)handle;
                if (module.name == dll) { found = true; break; }
            }
            if (!found) rt.modules.emplace(rt.next_module++, hle::Runtime::Module{dll, 1});
        }
        for (const auto& imp : pe.imports) {                   // preenche a IAT com endereços de thunk registrados no dispatch
            auto it = imports.find(hle::lower(imp.dll) + "!" + hle::lower(imp.name));
            if (it != imports.end()) {
                auto [thunk, inserted] = rt.import_thunks.try_emplace(it->first, 0);
                if (inserted) thunk->second = hle::alloc_thunk(rt, it->second);
                if (rt.trace) rt.api_labels.try_emplace(thunk->second, imp.dll + "!" + imp.name);
                cars_store32(rt.base, imp.iat_va, thunk->second);
                continue;
            }
            const auto thunk = hle::alloc_thunk(rt, &missing_import);
            const auto name = imp.dll + "!" + imp.name;
            rt.unresolved_imports.emplace(thunk, name);
            if(rt.trace)std::cerr<<"[MISSING-IMPORT] "<<name<<'\n';
            if (rt.trace) rt.api_labels.emplace(thunk, name);
            cars_store32(rt.base, imp.iat_va, thunk);
        }

        X86Context ctx; ctx.dispatch = table.get(); ctx.fs_base = teb;
        if(rt.measure_thunks)ctx.observe_thunk=&measure_thunk;
        if (rt.trace) {
            ctx.observe_icall = &trace_api;
            ctx.observe_edge = &trace_edge;

            ctx.observe_slot_change = &trace_slot_change;
            ctx.observe_return = &trace_return;
        }
        if (rt.trace || std::getenv("CARS_MISSING_EDGES"))
            ctx.observe_missing = &trace_missing;
        constexpr u32 sentinel = 0x7EFF0000;
        ctx.block_end=sentinel;
        ctx.esp = stack_base - 0x10 - 4; cars_store32(rt.base, ctx.esp, sentinel);
        rt.winmain_address = address_from_env("CARS_WINMAIN_VA");
        rt.winmain_callsite = address_from_env("CARS_WINMAIN_CALLSITE");
        if (!emulate && (rt.winmain_address || rt.winmain_callsite)) {
            if (!rt.winmain_address || !rt.winmain_callsite)
                throw std::runtime_error("Sondagem do WinMain exige endereço e origem da chamada");
            rt.winmain = cars_lookup(ctx, rt.winmain_address);
            if (!rt.winmain) throw std::runtime_error("WinMain da sondagem sem função gerada");
            cars_register(*table, rt.winmain_address, &trace_winmain);
        }
        auto entry = cars_lookup(ctx, pe.image_base + pe.entry_rva);
        if (!emulate&&!entry) throw std::runtime_error("entry sem função gerada");
        int code = 0;
        try {
            if (rt.trace) std::cerr << "[CARS] Entrada PE 0x" << std::hex << pe.image_base + pe.entry_rva
                                    << std::dec << ", imports sem HLE=" << rt.unresolved_imports.size() << '\n';
#ifndef __ANDROID__
            const GuestSignalProbe signals(rt.trace ? &ctx : nullptr);
#endif
#ifdef CARS_HAS_UNICORN
            if(emulate){std::cerr<<"[UNICORN] Original PE32 CPU backend\n";hle::UnicornCpu cpu(rt,gs,teb,sentinel);cpu.run(ctx,pe.image_base+pe.entry_rva);}
#if defined(CARS_HOST_MIXED) && !defined(__ANDROID__)
            else if(mixed){
                std::cerr<<"[AOT] Modo misto de diagnóstico no PC\n";
                hle::UnicornCpu cpu(rt,gs,teb,sentinel,true);
                cpu.run(ctx,pe.image_base+pe.entry_rva);
            }
#endif
            else
#endif
            {
            std::cerr<<"[AOT] Generated CPU functions; no emulation\n";
            ctx.eip_atual=pe.image_base+pe.entry_rva;
            AotScheduler scheduler(rt,ctx,sentinel);
            scheduler.run(ctx);
            }
            code = static_cast<int>(ctx.eax);
        } catch (const hle::GuestExit& e) { code = e.code; }
        catch (const CarsGuestFault& e) {
            const auto snapshot=hle::snapshot_seh(rt,ctx,e);
            std::cerr<<"[CARS] Excecao convidada code=0x"<<std::hex<<e.code<<" eip=0x"<<e.address<<std::dec<<" cadeia_SEH="<<snapshot.chain.size()<<" valida="<<snapshot.valid_chain<<"; despacho/unwind pendentes\n";
            for(const auto& [frame,handler]:snapshot.chain)std::cerr<<"[SEH] frame=0x"<<std::hex<<frame<<" handler=0x"<<handler<<std::dec<<"\n";
            throw;
        }
        catch (const std::exception&) {
            if (table->dynamic_handler) std::cerr << "[CARS] Presents=" << rt.presents << " status=trap\n";
#if defined(CARS_HOST_MIXED) && !defined(__ANDROID__)
            if(!cars_diagnostic_address(ctx.dispatch,ctx.eip_atual))
#endif
            {
                std::cerr << "[CARS] Estado na interrupção:";
                log_registers(ctx);
            }
            throw;
        }
        std::cerr << "[CARS] Presents=" << rt.presents << " verificados=" << rt.verified << " saída=" << code << '\n';
        if (rt.verify && (rt.verified != rt.presents || !rt.presents)) return 3;
        if (const char* expected = std::getenv("CARS_EXPECT_FRAMES"); expected && rt.verify) {
            const auto count = std::strtoul(expected, nullptr, 10);
            if (rt.presents != count || rt.verified != count) {
                std::cerr << "[ERRO] Quantidade de quadros verificados divergente. Esperado: " << count << '\n';
                return 3;
            }
        }
        return code;
    } catch (const std::exception& e) { std::cerr << "[ERRO] " << e.what() << '\n'; return 2; }
}

#if !defined(__ANDROID__) && !defined(CARS_RUNNER_NO_MAIN)
int main(int argc, char** argv) {
#ifdef CARS_DYNAMIC_DIAGNOSTICS
    if (argc == 2 && std::string_view(argv[1]) == "--test-own-interpreter") {
        ZydisDecoder decoder;
        if (!ZYAN_SUCCESS(ZydisDecoderInit(&decoder, ZYDIS_MACHINE_MODE_LEGACY_32, ZYDIS_STACK_WIDTH_32)))
            return 1;
        X86Context ctx{};
        ctx.eax = 17;
        ctx.ecx = 2;
        ctx.cf = 1;
        const std::uint8_t instructions[]{0x91, 0x48}; // XCHG EAX,ECX; DEC EAX
        for (const auto byte : instructions) {
            ZydisDecodedInstruction ins;
            ZydisDecodedOperand ops[ZYDIS_MAX_OPERAND_COUNT];
            if (!ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder, &byte, 1, &ins, ops)) ||
                !step_decoded_x86(ctx, nullptr, ctx.eip_atual, ins, ops)) return 1;
        }
        if (ctx.eax != 1 || ctx.ecx != 17 || ctx.cf != 1 || ctx.zf || ctx.eip_atual != 2)
            return 1;
        const std::uint8_t shift[]{0xd1, 0xe9}; // SHR ECX,1
        ZydisDecodedInstruction ins;
        ZydisDecodedOperand ops[ZYDIS_MAX_OPERAND_COUNT];
        if (!ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder, shift, sizeof shift, &ins, ops)) ||
            !step_decoded_x86(ctx, nullptr, ctx.eip_atual, ins, ops) ||
            ctx.ecx != 8 || ctx.cf != 1 || ctx.of || ctx.zf || ctx.eip_atual != 4)
            return 1;
        const std::uint8_t cmov[]{0x0f, 0x4f, 0xc1}; // CMOVG EAX, ECX
        if (!ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder, cmov, sizeof cmov, &ins, ops)) ||
            !step_decoded_x86(ctx, nullptr, ctx.eip_atual, ins, ops) ||
            ctx.eax != 8 || ctx.ecx != 8 || ctx.cf != 1 || ctx.eip_atual != 7)
            return 1;
        ctx.zf = 1;
        ctx.ecx = 6;
        if (!step_decoded_x86(ctx, nullptr, ctx.eip_atual, ins, ops) ||
            ctx.eax != 8 || !ctx.zf || ctx.eip_atual != 10)
            return 1;
        const std::uint8_t clc = 0xf8;
        if (!ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder, &clc, 1, &ins, ops)) ||
            !step_decoded_x86(ctx, nullptr, ctx.eip_atual, ins, ops) || ctx.cf ||
            !ctx.zf || ctx.eip_atual != 11)
            return 1;
        const std::uint8_t movsd[]{0xf2, 0x0f, 0x10, 0xc1}; // MOVSD XMM0,XMM1
        ctx.xmm[0] = {1, 2, 3, 4};
        ctx.xmm[1] = {5, 6, 7, 8};
        if (!ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder, movsd, sizeof movsd, &ins, ops)) ||
            !step_decoded_x86(ctx, nullptr, ctx.eip_atual, ins, ops) ||
            ctx.xmm[0] != CarsVec{5, 6, 3, 4} || ctx.eip_atual != 15)
            return 1;
        const std::uint8_t imul[]{0x6b, 0xc1, 0xfe}; // IMUL EAX,ECX,-2
        if (!ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder, imul, sizeof imul, &ins, ops)) ||
            !step_decoded_x86(ctx, nullptr, ctx.eip_atual, ins, ops) ||
            ctx.eax != static_cast<std::uint32_t>(-12) || ctx.cf || ctx.of || ctx.eip_atual != 18)
            return 1;
        const std::uint8_t fprem[]{0xd9, 0xf8};
        cars_x87_set(ctx, 0, cars_x87_from_double(-17.0));
        cars_x87_set(ctx, 1, cars_x87_from_double(3.0));
        if (!ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder, fprem, sizeof fprem, &ins, ops)) ||
            !step_decoded_x86(ctx, nullptr, ctx.eip_atual, ins, ops) ||
            cars_x87_to_double(cars_x87_get(ctx, 0)) != -2.0 ||
            (ctx.x87_status & 0x4700u) != 0x0300u || ctx.eip_atual != 20)
            return 1;
        cars_x87_set(ctx, 0, cars_x87_from_double(10.5));
        cars_x87_remainder(ctx, true);
        if (cars_x87_to_double(cars_x87_get(ctx, 0)) != -1.5 ||
            (ctx.x87_status & 0x4700u) != 0x0100u)
            return 1;
        std::cout << "[SELF-TEST] XCHG, DEC, SHR, CMOVG, CLC, MOVSD, IMUL and FPREM passed\n";
        return 0;
    }
#endif
    const bool lenient = argc == 4 && std::string_view(argv[3]) == "--lenient-imports";
    if (lenient) {
        const auto actions = std::getenv("GITHUB_ACTIONS");
        if (!actions || std::string_view(actions) != "true") {
            std::cerr << "--lenient-imports é exclusivo da sondagem no CI\n";
            return 2;
        }
    }
    if (argc != 3 && !lenient) { std::cerr << "Uso: cars_poc_run <jogo.exe> <libdxvk_d3d9.so>\n"; return 2; }
    if (setenv("DXVK_WSI_DRIVER", "SDL2", 1) != 0) {
        std::cerr << "Falha ao selecionar o backend SDL2 do DXVK Native\n";
        return 2;
    }
    try {
        auto window = cars::hle::make_sdl2_window();
        return cars::hle::run_guest(argv[1], argv[2], *window, lenient);
    } catch (const std::exception& e) {
        std::cerr << "[ERRO] " << e.what() << '\n';
        return 2;
    }
}
#endif

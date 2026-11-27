#!/usr/bin/env python3
"""Extrai de codegen.cpp o cabeçalho X86Context/X86Dispatch (texto literal que o gerador grava) para testar o HLE sem Zydis."""
import sys
s = open(sys.argv[1], encoding='utf-8').read()
a = s.index('R"DFD(') + 6; b = s.index(')DFD"')
open(sys.argv[2], 'w', encoding='utf-8').write(s[a:b] + "\ninline void dfd_registrar_funcoes(X86Dispatch&) {}\n")

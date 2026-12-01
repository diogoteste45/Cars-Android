#!/usr/bin/env python3
"""Extrai de codegen.cpp o cabeçalho X86Context/X86Dispatch (texto literal que o gerador grava) para testar o HLE sem Zydis."""
import sys
s = open(sys.argv[1], encoding='utf-8').read()
a = s.index('R"CARS(') + 6; b = s.index(')CARS"')
open(sys.argv[2], 'w', encoding='utf-8').write(s[a:b] + "\ninline void cars_registrar_funcoes(X86Dispatch&) {}\n")

# Validação da fase 1

Executado em Linux x86-64, CMake 3.31.6:

- GCC 14.2, Release, `CARS_PARSER_ONLY=ON`: compilação e CTest `parser_pe32` aprovados (1/1).
- Clang 17, Debug, AddressSanitizer + UndefinedBehaviorSanitizer, `CARS_PARSER_ONLY=ON`: compilação e CTest `parser_pe32` aprovados (1/1).
- GCC C++20, `-fsyntax-only` para CLI, relatório e teste de descoberta: aprovado. Não testa integração ou execução desses componentes.

O teste do parser contém múltiplas verificações de um PE sintético: imagem, entry, seções, IAT, exports, relocação HIGHLOW, leituras fora de limites, MZ inválido, PE64/arquitetura incorreta, truncamento, sobreposição e aviso de relocação malformada.

Pendente: obtenção de Zydis/toml++ (DNS do GitHub indisponível no ambiente), compilação integrada e execução de `discovery_pe32` em Linux/Windows. O teste integrado está escrito e exercita as fontes de descoberta, CALL IAT, indiretos, candidato jump table, branch condicional, orçamento e TOML. Nenhum executável completo foi produzido; nenhum teste com jogo real foi realizado.

Reproduzir teste offline do parser:

```sh
cmake -S . -B build-parser -DCARS_PARSER_ONLY=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build-parser --config Release
ctest --test-dir build-parser -C Release --output-on-failure
```

Critério para fechar fase 1: CI integrado verde em Windows x64 e Linux x64, relatório revisado sobre fixture e, idealmente, sobre um PE32 real fornecido pelo usuário. A fase 2 permanece bloqueada até aprovação.

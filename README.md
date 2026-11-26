# DFDRecomp

Recompilador estático experimental de Windows x86 PE32 para C++20, com destino final Android ARM64. Esta entrega é exclusivamente a fase 1: análise de binários, sem tradução nem execução de código do jogo.

## Organização

```
DFDRecomp/
  tools/recompiler/include/dfd/   # interfaces PE e análise
  tools/recompiler/src/           # parser, descoberta, TOML, relatório, CLI
  third_party/                    # dependências Git (inicialização abaixo)
  configs/                        # configuração por jogo
  tests/                          # PE sintético e testes CTest
  runtime/                        # reservado para fase 5/6
  android/                        # reservado para fase 6
  scripts/                        # bootstrap dos submódulos
  docs/                           # arquitetura e estado de validação
  .github/workflows/phase1.yml    # CI Windows e Linux
  CMakeLists.txt
```

## Compilar

Requisitos: CMake 3.24+, Git e compilador C++20 de 64 bits (MSVC 2022 ou GCC/Clang recente). Dependências fixadas em Zydis v4.1.1 e toml++ v3.4.0. Após clonar, execute na raiz:

```sh
cmake -P scripts/deps.cmake
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

O script adiciona os dois submódulos, fixa as versões e inicializa o Zycore recursivamente. Alternativamente, use `cmake -S . -B build -DDFD_FETCH_DEPS=ON -DCMAKE_BUILD_TYPE=Release`. Ambos exigem acesso à rede na primeira preparação. No Windows, use um terminal do Visual Studio com ferramentas x64; se necessário, configure com `-G "Visual Studio 17 2022" -A x64`.

### Analisar um jogo

Linux:

```sh
./build/dfdrecomp jogo.exe configs/example.toml relatorio.json
```

Windows:

```powershell
.\build\Release\dfdrecomp.exe jogo.exe configs\example.toml relatorio.json
```

O executável é somente lido, não executado. VA usa o ImageBase preferencial da imagem e RVA é relativo a ele. Os códigos de saída são 0 (análise terminou dentro do orçamento, não implica cobertura total), 1 (erro fatal), 2 (uso incorreto), 3 (limite de análise atingido; relatório parcial gravado).

## Fase 1

Parser PE32/I386, descoberta recursiva via Zydis, entry point, exports, relocações HIGHLOW, candidatos de vtables em .rdata, CALLs diretos, configuração TOML, .pdata opcional e relatório JSON. Jump tables são apenas candidatos nesta fase. A contagem de funções representa candidatos, não funções verificadas. A cobertura não é garantida. Não há geração de código nem execução do jogo.

O parser isolado foi compilado e testado localmente. A validação integrada depende do CI. Não avançar à fase 2 sem aprovação.

### Candidatos em .rdata

Ponteiros isolados são registrados em `rdata_isolated_candidates` sem serem tratados automaticamente como funções. Sequências de dois ou mais ponteiros para código são candidatas a vtables e analisadas após as entradas de maior confiança. Isso é uma heurística: pode omitir funções válidas ou incluir dados; use `functions_va` ou `functions_rva` para adicionar alvos conhecidos. `complete_within_budget` não garante cobertura completa.

## Fase 2 — início experimental

`dfdrecomp --emit jogo.exe configs/example.toml relatorio.json codigo_gerado` gera arquivos C++ em lotes de até 2000 funções e um cabeçalho de contexto. A implementação inicial cobre somente MOV, ADD e SUB de 32 bits entre registradores ou com imediato, NOP e RET simples. Qualquer outra instrução encontrada no fluxo linear emite um trap explícito; o total de traps é exibido. A geração falha caso a análise tenha esgotado o orçamento. Não gera ainda memória geral, demais operações aritméticas, chamadas, saltos, importações ou execução de jogos. A geração usa estado no contexto diretamente; alocação local e otimização de flags virão mais tarde. Alias fraco só é disponibilizado em GCC/Clang fora de MSVC; hooks portáveis no MSVC ainda não estão implementados. Ao compilar código gerado com MSVC, use `/EHs` para permitir que traps atravessem funções `extern C`.

O teste CTest `executar_cpp_gerado` gera C++ a partir de um PE sintético, compila para o PC e testa registradores, retorno em pilha e trap. Um teste com um executável compilado em MSVC x86 e os testes diferenciais da fase 3 permanecem pendentes.

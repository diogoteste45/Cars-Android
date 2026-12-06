# Cars Android

Recompilador estático experimental de Windows x86 PE32 para C++20, com destino final Android ARM64. Esta entrega é exclusivamente a fase 1: análise de binários, sem tradução nem execução de código do jogo.

## Organização

```
CarsRecomp/
  tools/recompiler/include/cars/   # interfaces PE e análise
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

O script adiciona os dois submódulos, fixa as versões e inicializa o Zycore recursivamente. Alternativamente, use `cmake -S . -B build -DCARS_FETCH_DEPS=ON -DCMAKE_BUILD_TYPE=Release`. Ambos exigem acesso à rede na primeira preparação. No Windows, use um terminal do Visual Studio com ferramentas x64; se necessário, configure com `-G "Visual Studio 17 2022" -A x64`.

### Analisar um jogo

Linux:

```sh
./build/carsrecomp jogo.exe configs/example.toml relatorio.json
```

Windows:

```powershell
.\build\Release\carsrecomp.exe jogo.exe configs\example.toml relatorio.json
```

O executável é somente lido, não executado. VA usa o ImageBase preferencial da imagem e RVA é relativo a ele. Os códigos de saída são 0 (análise terminou dentro do orçamento, não implica cobertura total), 1 (erro fatal), 2 (uso incorreto), 3 (limite de análise atingido; relatório parcial gravado).

## Fase 1

Parser PE32/I386, descoberta recursiva via Zydis, entry point, exports, relocações HIGHLOW, candidatos de vtables em .rdata, CALLs diretos, configuração TOML, .pdata opcional e relatório JSON. Jump tables são apenas candidatos nesta fase. A contagem de funções representa candidatos, não funções verificadas. A cobertura não é garantida. Não há geração de código nem execução do jogo.

O parser isolado foi compilado e testado localmente. A validação integrada depende do CI. Não avançar à fase 2 sem aprovação.

### Candidatos em .rdata

Ponteiros isolados são registrados em `rdata_isolated_candidates` sem serem tratados automaticamente como funções. Sequências de dois ou mais ponteiros para código são candidatas a vtables e analisadas após as entradas de maior confiança. Isso é uma heurística: pode omitir funções válidas ou incluir dados; use `functions_va` ou `functions_rva` para adicionar alvos conhecidos. `complete_within_budget` não garante cobertura completa.

## Fase 2 — implementação experimental

`carsrecomp --emit jogo.exe configs/example.toml relatorio.json codigo_gerado` gera C++ em lotes de até 2000 funções e um cabeçalho com o contexto x86. O conjunto inicial inclui MOV de 32 bits entre registradores, imediatos e memória; ADD, SUB, CMP, TEST, XOR, AND e OR de registrador com registrador, imediato ou memória; INC, DEC, NEG, NOT, XCHG, CDQ, LEA, LEAVE, CLC, STC, CMC, CLD e STD; PUSH e POP de 32 bits; RET; CALL direto e indireto por registrador ou memória; NOP; e JMP/Jcc relativos dentro da função analisada. FS, GS, outras larguras e instruções não implementadas produzem trap explícito. A geração rejeita análises que esgotaram o orçamento e grava endereços e mnemônicos dos traps em `instrucoes_nao_suportadas.txt`.

Para chamadas indiretas e hooks, crie um `X86Dispatch`, chame `cars_registrar_funcoes(tabela)`, atribua `ctx.dispatch = &tabela` e substitua um endereço com `cars_register(tabela, endereco, handler)`. A tabela usa páginas de ponteiros indexadas pelo endereço x86. O registro deve ser feito antes de executar threads; mutações concorrentes não são sincronizadas. Chamadas diretas consultam o hook registrado ou chamam a implementação gerada; alvos indiretos ausentes produzem trap. Alias fraco está disponível em GCC/Clang fora de MSVC; o registro explícito funciona também no MSVC. Compile o código gerado com MSVC usando `/EHs` para permitir que traps atravessem funções `extern C`.

A cobertura ainda é parcial: faltam instruções inteiras, saltos para fora da função, APIs importadas, memória segmentada, fallback Unicorn e runtime. A geração não significa que um jogo possa ser executado. O teste CTest `executar_cpp_gerado` compila e executa código gerado de um PE sintético no PC, incluindo pilha, memória, saltos, chamadas e hooks. Permanecem necessários testes com PE compilado em MSVC x86 e os testes diferenciais da fase 3.

Na Fase 2, o gerador também traduz `ADC` e `SBB` com destino em registrador de 8, 16 ou 32 bits, e `CMOVcc` com destino de 16 ou 32 bits. As condições de `CMOVcc` reutilizam as expressões dos saltos. O operando de memória é lido mesmo quando a condição é falsa, conforme o manual IA-32 da Intel.

Referências de arquitetura: [RunnerRecompiled](https://github.com/singlemate/RunnerRecompiled) e [SwARc](https://github.com/JTM-rootstorm/SwARc).

## Referências de arquitetura e licenças

- [Toby Tomkinson — Skyrim_Android](https://github.com/ttom795/Skyrim_Android): Vulkan 1.1/DXVK Native 1.9.2b, ordenação ARM, fallback de formatos, seleção de pasta, diagnóstico e builds limitados por RAM. A [licença](https://github.com/ttom795/Skyrim_Android/blob/main/LICENSE.md) restringe binários e componentes proprietários; somente ideias documentadas são usadas, sem copiar código ou APK.
- [VinTeRuS — mafia2-re](https://github.com/VinTeRuS/mafia2-re): host Win32/D3D9, FFmpeg somente Bink, difftest e input automatizado. Sem licença independente na raiz; respeitamos os termos do README. Nenhum código desse port foi incorporado neste patch. CarsRecomp mantém implementação própria, não comercial e sem paywall.
- DXVK e SDL2: preservar os avisos zlib originais; FFmpeg: observar a licença da configuração efetivamente utilizada. Não distribuir arquivos ou fontes gerados do jogo. APKs de diagnóstico com código recompilado ficam estritamente privados.

Ordem de aceitação: primeiro frame Linux x64, depois ARM64; no Android Vulkan 1.1 será o caminho principal após adaptação e testes (sistema e Turnip), DXVK 3.1.1 experimental. Meta final: menu, corrida, controles, 10 min sem crash e FPS registrado. Nenhuma dessas metas de jogabilidade foi atingida ainda.

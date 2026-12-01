# Inicialização do Cars no Linux x64

| Falha observada | Correção | Commit | Progresso verificado |
| --- | --- | --- | --- |
| `GetVersionExA` ausente | Perfil Windows XP SP3 | `f5c50122be19` | CRT chamou `GetVersionExA` com 148 bytes e avançou até `GetModuleHandleA`. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46155088414) |
| `GetModuleHandleA` ausente | Módulos e processo Win32, com tabela de imports | `75f3e51f0be0` | Retornou a base `0x400000` e avançou até `HeapCreate`. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46155956934/artifacts/15268165339) |
| Falta de registro do estado | Consultas de processo e até 200 chamadas no ZIP | `67399670b53e` | Passou por `GetModuleHandleA` e registrou a parada em `HeapCreate`, EIP `0x691563`. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46156325919/artifacts/15267762517) |
| `HeapCreate` ausente | Família Heap sobre memória convidada | `7c9946530f61` | Parou em `AND [ebp-4], 0`, EIP `0x69BAD2`. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46156489023/artifacts/15268240182) |
| `AND` em memória | Família ALU binária em memória | `e1313a6e6a6c` | Passou pelo AND e tentou chamar indiretamente `0x69BA76`, que não estava na descoberta estática. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46156764330/artifacts/15267818341) |
| Export `InitializeCriticalSectionAndSpinCount` ausente | Seções críticas com mutex recursivo | `3b6348944f11` | Inicializou as seções e tentou chamar o alvo indireto `0x692E14` durante a seleção Fls/Tls. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46156862716/artifacts/15267589337) |
| Alvo indireto `0x692E14` ausente | Seed da descoberta, ambiente e Tls* no TEB | `b82870a199e2` | Passou por `TlsAlloc`, `TlsSetValue` e `GetStartupInfoA`; parou em `GetStdHandle`. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46157166497/artifacts/15267639515) |
| `GetStdHandle` ausente | Handles padrão e `GetFileType` | `c452e88574f9` | Passou por `GetStdHandle` e `GetFileType`, parou em `INC [esi+8]`. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46157427870/artifacts/15267824626) |
| `INC` em memória | Família unária de ALU; endereço do RET da fixture corrigido em commit separado | `3e1a2fa863c6` | Passou pelos 3 handles, leu o ambiente em UTF-16 e parou em `WideCharToMultiByte`. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46157549225/artifacts/15268840289) |
| `WideCharToMultiByte` ausente | Conversões ANSI/OEM, GetACP e GetCPInfo | `d31a9473059b` | Converteu o ambiente, leu a página de código do CRT e parou em `STOSD` no EIP `0x697308`. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46157883339/artifacts/15268811143) |
| `STOSD` ausente | Operações de string com repetição e DF; teste corrigido para serializar DF numericamente | `eb7249208eaf` | Passou por `STOSD` e parou em `GetStringTypeW`. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46158241132/artifacts/15269025813) |
| `GetStringTypeW` ausente | Classificação e mapeamento de caracteres | `6bc537b94817` | Passou por GetStringTypeW, LCMapStringW e conversões. Parou em `JMP [0x00E9C350]`, EIP `0x691647`. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46158566426/artifacts/15268817363) |
| `JMP [0x00E9C350]` ausente | Salto indireto sem empilhar retorno | `9fe66aa8d1d9` | Encontrou alvo não descoberto em `0xED6140` na seção `by.SKULL`. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46158905240/artifacts/15268418134) |
| Alvo indireto `0xED6140` ausente | Seed no TOML e marcador do WinMain | `a8d004db31f3` | Entrou no código descoberto e parou em `PUSHAD` no EIP `0x96CE60`, antes do WinMain. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46159203638/artifacts/15268827105) |
| `PUSHAD` ausente | Família de pilha e flags; 15.576 estados no Unicorn | `b78a6772afab` | Passou por PUSHAD e PUSHFD, parou em `LOCK DEC` no EIP `0x96CE67`. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46159526622/artifacts/15268878909) |
| `LOCK DEC` ausente | ALU atômica, XCHG e captura do watchdog | `b2a424c21805` | Passou pelo LOCK DEC e parou em ROR no EIP `0x96CEA4`. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46159931636/artifacts/15269004354) |
| `ROR` ausente | Rotações, LOOP, PAUSE e testes de bit | `595e9a073a80` | Passou pelo trecho e tentou saltar para `0x96CFBA`, alvo ausente na descoberta. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46160091034/artifacts/15269119281) |
| Alvo `0x96CFBA` ausente | Seed na descoberta do PE | `851d625e1bfe` | Alvo executado; parou em `SHL CL,3` no EIP `0x96D078`. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46160433756/artifacts/15269785687) |
| `SHL CL,3` ausente | Shifts parciais, rotações em memória e bit scan | `68382b8295e8` | Passou pelos shifts e parou em `CPUID` no EIP `0x96D191` (folha 1). [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46160719730/artifacts/15269462744) |
| `CPUID` ausente | Perfil virtual e RDTSC | `9da100aa485b` | Testes do perfil passaram; sondagem terminou com código 2 e gerou [ZIP](https://github.com/diogoteste45/Cars-Android/actions/runs/46161020839/artifacts/15270405440). |
| Diagnóstico de alvo indireto incompleto | Exibe origem, seção e divergência dos bytes | `8615e1285b6b` | Após CPUID, salto de `0x96D1AE` a `0x97E703` em `deviance`, com 0/16 bytes alterados. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46161368549/artifacts/15270505063) |
| Alvo `0x97E703` ausente | Seed em seção executável com bytes confirmados | `bfba19f1d46e` | Executou o alvo e parou em XADD, EIP `0x97E80E`. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46161619457/artifacts/15269951600) |
| `XADD` ausente | XADD, CMPXCHG e Interlocked | `0449f4c1a1db` | Passou pelo XADD e por três alvos. O próximo alvo confirmado foi 0x96E035. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46162004137/artifacts/15270507114) |
| Destinos após `0x96E035` | Descoberta iterativa confirmou `0x980D62` e `0x9809A7` | `05f61613d4b9` | Executou os dois destinos e parou em BSWAP no EIP `0x980B5B`. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46181882103/artifacts/15277959608) |
| `BSWAP EBP` ausente | Troca de bytes de registradores x86 de 32 bits | `ef4ecaa0f4b4` | Passou pelo BSWAP e por `0x9704A2`. Parou em um retorno divergente para `0x51AEB7`. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46182585096/artifacts/15278114400) |
| Retorno com endereço trocado | Dispatcher retoma no EIP efetivo e preserva ESP | `280ae571c3d7` | Passou por `0x51AEB7`, `0x69758F` e `0x69757F`; `0x6975A1` confirmado na quarta rodada. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46183139139/artifacts/15278239416) |
| `std::atomic_ref` ausente no NDK r28 | Intrínsecos com ordem sequencial em 8, 16 e 32 bits | `5b55e3d75260` | APK do PoC CPU ARM64 compila. [CI](https://github.com/diogoteste45/Cars-Android/actions/runs/46183617047) |
| Retornos intermediários no CRT | Novas seeds e teste de queda entre blocos | `cac0d83b3e3d` | Passou por 0x69B21D, 0x691008 e 0x68C3B8. Parou em FLD no EIP `0x6914D5`. [Log](https://github.com/diogoteste45/Cars-Android/actions/runs/46183898336/artifacts/15279336113) |

| x87 após FLD no CRT | Stores preservam C1 e 16 casos de arredondamento conferidos contra CPU nativa | `87e5c66` | Sondagem local Linux x64 passou do FLD e parou no alvo estático 0x68CCBA; bytes 0/16 divergentes do PE. |
| Alvo 0x68CCBA | Seed confirmada adicionada ao TOML | — | Sondagem local executou esse destino e parou no alvo 0x693287, também com 0/16 bytes divergentes. WinMain ainda não atingido. |

## Sonda Android de inicialização

`android/cars-probe` compila o código gerado do Cars para ARM64 e empacota um
APK privado de diagnóstico. Não inclui o PE e exige selecionar o mesmo
executável, validado por SHA-256. A compilação NDK r28c, a assinatura, o manifesto,
a ABI e o alinhamento foram conferidos localmente. Não foi testado em aparelho.
O x87 continua indisponível no ARM64 e a sonda não renderiza o jogo; não representa
um marco de jogabilidade. Os testes locais do recompilador passaram (4/4 CTest,
24.816 estados Unicorn e 16 stores x87 contra CPU nativa).

## 2026-12-01: CRT após renomeação

Sondagem privada [46622581312](https://github.com/diogoteste45/Cars-Android/actions/runs/46622581312) avançou por 0x6964A6 e 0x6989A5 (0/16 bytes divergentes) e parou em SetUnhandledExceptionFilter. Este patch persiste ambos os destinos, implementa o registro atômico do filtro com retorno do anterior, sem entrega de exceções SEH, e corrige o oráculo CPUID para preservar os 12 bytes originais. Validação do novo patch pendente.

CI [46623797296](https://github.com/diogoteste45/Cars-Android/actions/runs/46623797296): regressões Linux/Windows aprovadas; sondagem ultrapassou SetUnhandledExceptionFilter e confirmou os destinos 0x6923BC, 0x71170B, 0x71172D, 0x711743 (0/16 bytes alterados). O último ainda não foi executado. Persistidos os quatro destinos; limite de sondagem ampliado para 12 rodadas. Corrigida a extração do cabeçalho sintético do PoC D3D9 (delimitador renomeado, comprimento calculado).

CI [46625500742](https://github.com/diogoteste45/Cars-Android/actions/runs/46625500742): os alvos 0x711210 e 0x709880 confirmados (0/16 bytes alterados). Próximo trap real FSQRT em 0x709886. Este patch adiciona FSQRT x87 no host x64 e inclui a instrução na fixture diferencial do Unicorn; ARM64 ainda precisa de um backend ext80. Não foi verificado neste commit. Varredura de tabelas de ponteiros em todas as seções é opcional, ativa na sondagem CI; não se simula execução de alvos desconhecidos.

Varredura ampla medida no CI 46626721962: 338.803 traps, 370.118.732 bytes de C++ em 19 unidades, e runner não chegou ao jogo dentro do timeout. A opção permanece disponível, mas foi retirada da execução padrão; comparação de traps deve usar a configuração restrita. SSE em lote: 41 mnemônicos, 99 formas e 6.336 estados planejados; primeiro CI detectou quatro formas de memória não emitidas, corrigidas neste commit. ARM64 SSE é inicialmente limitado a valores FP normais e MXCSR padrão; x87 ext80 ARM64 ainda não implementado. Nenhum resultado diferencial novo aprovado até a validação.

FCOMIP: CI 46628231896 mostrou EFLAGS=0x001 vs Unicorn=0x801 (OF preservado). Intel SDM vol.2 FCOMI/FCOMIP/FUCOMI/FUCOMIP exige OF/SF/AF zero. Repro físico local x86-64 confirmou CF=1 e OF=SF=AF=0 para 1<2, TOP 7 após pop, inclusive precisões 24/53/64. QEMU upstream corrigiu esse comportamento (commit 0924d9). O teste exige todas as seis flags corretas, contabiliza divergências do Unicorn e acrescenta oráculo nativo com NaN, zeros, infinitos, denormais, 8 TOP, 3 precisões, 4 arredondamentos. Novo CI ainda não validado.

Entradas sem instrução no inventário 15479330117 (todas rdata_pointer): 0x444965 LES, 0x504341 IN, 0x626546 BOUND, 0x696843 IN (provável dado); 0x6C6F63/0x6D6874 falha de decode; 0x1810181/0x1820182 padding zero. Mantidas como diagnósticos, não escondidas. Lote ALU cobre IMUL 1/2/3, MUL, IDIV/DIV 8/16/32, extensão 8→16 e SHLD/SHRD. Exceção do convidado é tipada com código e EIP, sem divisão insegura no host; entrega pela cadeia SEH ainda não implementada. Teste diferencial cobre falhas e sucesso em x64/ARM64. JMP tabelas, SSE2 restante, FI*, SoftFloat e SEH pendentes.

Implementação conservadora de switch: CMP índice32, imediato; JA default; JMP [índice*4+tabela], instruções contíguas, tabela de até 4096 entradas em dados do PE, todos os destinos executáveis. Descobre blocos locais e gera switch com rótulos; valida o endereço lido em execução, sem despacho de destino desconhecido. Demais formas ainda estritas. Fixture de descoberta adicionada; teste de execução e medição pendentes.

Segundo lote SSE2: MOVLPD/MOVHPD/MOVAPD/MOVUPD, operações double packed, lógica PD, PCMPEQD, PSHUFD, PSLLQ/PSRLQ, PEXTRW/PINSRW. Foram adicionadas 68 formas à fixture com nova seção sintética; execução diferencial pendente.

Novo oráculo: execução física x86-64 por asm inline das tabelas ALU/SSE/x87; geração de vetores sintéticos versionáveis e replay idêntico x64/ARM64, com máscaras documentadas. FXSAVE guarda MXCSR e campos ext80. A divergência de FCOMIP já foi resolvida (CI 46629704801). O gate estrito ainda não foi validado: ARM64 x87 não implementado e SSE ARM64 tem limitações de MXCSR e casos FP especiais. Não interpretar um inventário como execução do jogo.

Native golden CI 46631755805: ALU 5760/5760 em x64 e ARM64 (519 #DE); SSE x64 10688/10688, ARM64 7887/10688; x87 x64 4427/4704, ARM64 indisponível. Dados versionados 9bfdf08. Diferenças x87 observadas: C1 lido após store (que o altera), comparações C++ não reportavam denormal corretamente. Corrigido capturando FNSTSW imediatamente após instrução nativa; resultado ainda depende de novo teste. Saltos indiretos não comprovados agora produzem TSV e trap sem dispatch; IAT comprovada e switch com destinos comprovados permanecem. Breakpoint INT3 alcançado produz exceção tipada, sem SEH completo ainda.

Primeira integração ARM64 ext80: Berkeley SoftFloat 3e fixado, especialização 8086-SSE, precisão 32/64/80 da biblioteca correspondendo a significandos 24/53/64 do x87, estado thread-local, formato bruto 80 bits no contexto. Aritmética, load/store, conversões e comparações iniciais. FRNDINT implementado; FSCALE/transcendentais ainda trap. CI e APK não validados. Não confundir com conformidade bit a bit completa.

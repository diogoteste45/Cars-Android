# Estudo de referências

Levantamento inicial por metadados, READMEs e licenças disponíveis. A coluna de licença indica o SPDX anunciado, quando disponível. Nenhum código foi reutilizado. Ausência de evidência sobre uma dimensão não confirma ausência da funcionalidade.

| Projeto | Lição ou hipótese a avaliar | Licença anunciada | Decisão |
|---|---|---|---|
| [Guuzzeji/sneaky-whopper-recomp](https://github.com/Guuzzeji/sneaky-whopper-recomp) | Burger King: Sneak King (original Xbox) statically recompiled into a native Windows PC port, plus an experimental WebAssembly browser build. No emulator. Bring your own disc. For the memes. | Não confirmada | Adaptar ideias após teste |
| [misyltoad/dxvk-native](https://github.com/misyltoad/dxvk-native) | Ponte D3D9/11 nativa. Verificar ABI e WSI antes de trocar runtime. | Zlib | Adaptar ideias após teste |
| [VinTeRuS/mafia2-re](https://github.com/VinTeRuS/mafia2-re) | AOT x86 com HLE Win32/D3D9 próprio. Comparar contratos da API e ABI. | Não confirmada | Adaptar ideias após teste |
| [VinTeRuS/proto-re](https://github.com/VinTeRuS/proto-re) | Arquitetura ainda sem evidência suficiente. | Não confirmada | Adaptar ideias após teste |
| [VinTeRuS/spore-re](https://github.com/VinTeRuS/spore-re) | Native Android port of Spore via static x86 recompilation. | Não confirmada | Adaptar ideias após teste |
| [WinterSnowfall/d7vk](https://github.com/WinterSnowfall/d7vk) | D3D3–7 → Vulkan. Fora do caminho D3D9. | Zlib | Ignorar nesta etapa |
| [Aghostinbloom/otogi2-recomp](https://github.com/Aghostinbloom/otogi2-recomp) | Native Windows port of Otogi 2: Immortal Warriors (original Xbox) by static recompilation. No game data included. | MIT | Adaptar ideias após teste |
| [codepdbh/blur-android-evolved](https://github.com/codepdbh/blur-android-evolved) | AOT ARM64 + D3D9/DXVK. Comparar waits, prioridades e AAudio quando o código estiver acessível. | Não confirmada | Adaptar ideias após teste |
| [codepdbh/nfsu2-recompiled](https://github.com/codepdbh/nfsu2-recompiled) | AOT x86 → C sobre pcrecomp. Comparar pacing e estabilidade do áudio. | Não confirmada | Adaptar ideias após teste |
| [doitsujin/dxvk](https://github.com/doitsujin/dxvk) | D3D8–11 → Vulkan. Comparar capacidades reais e correção de formatos. | Zlib | Adaptar ideias após teste |
| [fbraz3/GeneralsX](https://github.com/fbraz3/GeneralsX) | Command and Conquer: Generals - Zero Hour | Não confirmada | Adaptar ideias após teste |
| [mininxd/NFSU2-Revived-Android](https://github.com/mininxd/NFSU2-Revived-Android) | Arquitetura ainda sem evidência suficiente. | Não confirmada | Adaptar ideias após teste |
| [molotovgit/CnC-Generals-ZeroHour-Android](https://github.com/molotovgit/CnC-Generals-ZeroHour-Android) | SDL3 + D3D8/DXVK em Mali. Referência de integração e toque. | Não confirmada | Adaptar ideias após teste |
| [phys-winner/pc_decomp_ut3](https://github.com/phys-winner/pc_decomp_ut3) | AOT Win32/D3D9 com GLES, DXVK e Turnip. Comparar recursos por backend. | GPL-3.0 | Adaptar ideias após teste |
| [sp00nznet/pcrecomp](https://github.com/sp00nznet/pcrecomp) | Lifter x86 → C. Usar fixtures sintéticas e validar formas isoladas. | MIT | Adaptar ideias após teste |
| [sp00nznet/xboxrecomp](https://github.com/sp00nznet/xboxrecomp) | Turn any Xbox game binary into a native Windows executable. No emulation. No interpreter. Just raw, recompiled C. | MIT | Adaptar ideias após teste |
| [tarek369/GeneralsZH-Android](https://github.com/tarek369/GeneralsZH-Android) | C&C Generals Zero Hour running natively on Android tablets (arm64-v8a) via DXVK→Vulkan. First-ever DXVK build for Android. | GPL-3.0 | Adaptar ideias após teste |
| [ttom795/Skyrim_Android](https://github.com/ttom795/Skyrim_Android) | A static recompilation of Skyrim (2011) for Android devices. | Não confirmada | Adaptar ideias após teste |
| [zwaetschge/hatintime-android](https://github.com/zwaetschge/hatintime-android) | Port AOT com caches de shader/pipeline documentados. Medir partida fria e quente. | Não confirmada | Adaptar ideias após teste |
| [zwaetschge/theforest-android](https://github.com/zwaetschge/theforest-android) | Build-it-yourself Android (arm64) port of the PC game The Forest via static recompilation - bring your own copy, no game files included | MIT | Adaptar ideias após teste |

Referências irmãs NFSU1/MW e os exemplos de CONSOLIDATION.md ainda não foram confirmados individualmente. O README do Blur e do NFSU2 não foi recuperado; seus metadados estavam acessíveis. Wait*, cursores DirectSound, vtables, Lock com sombra, UBWC/MSAA, SCALED/BC, I/O, SAF, ciclo de vida e medições em Adreno 610 exigem auditoria de fontes e testes por projeto.

## Ordem do backlog

1. Consolidar a integração e verificar o CI. O commit a13e63e inclui espera com predicado e prazo, checkpoints de cerca de 2 ms e teste sintético pareado de 5 s com piso de 90%. O teste usa sequência PCM sintética, sem passar pelo mixer DirectSound. Investigar música repetida e espera da thread principal com os logs de escalonamento, incluindo retornos imediatos de Wait*.
2. Validar isolamento e exportação de erros. Separar trap por bloco ausente de encerramento em segundo plano. reason=13/importance=400 isolados não atribuem uma causa.
3. Medir AOT, HLE, Lock/Unlock, Present e I/O por fase para explicar os 6 FPS a 540p. Compartilhar armazenamento de arquivos .pak com cursores independentes só após medir.
4. CI público com fixture sintética. APK do jogo construído no ambiente do chat e entregue ao dono.
5. Comparar DXVK 1.10.3 com o backend 3.x relaxado em Turnip. O [upstream](https://github.com/doitsujin/dxvk/wiki/Driver-support) lista Vulkan 1.1 para 1.10.3 e não oferece suporte Android de primeira parte. Vulkan 1.1.128 é candidato a teste, não comprovação de compatibilidade com WSI ou D3D9. Medir cache frio/quente, igualdade de imagem e frametime no aparelho.

## JIT ou threads?

O README de A Hat in Time documenta caches de shader/pipeline. Isso não mede ganho de JIT de CPU no Cars. No registro anterior, o menu lento chegou a zero instruções de fallback; JIT não trata essa amostra. O tempo de espera da thread principal aponta para a primeira comparação útil: repetir o teste dos Wait* no escalonador atual e medir progresso no aparelho. Ainda não há evidência comparável de que o runtime do Blur resolva esse caso. Adotar threads concorrentes exigiria confirmar sincronização, timers, handles e atomicidade ARM.

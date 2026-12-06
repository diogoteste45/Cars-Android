# Arquitetura e contrato por fase

## Fase 1 — análise offline

`Pe::parse/load` → mapeamento RVA/VA, diretórios → `discover` (Zydis) → `write_report`. Separação entre endereços x86 de 32 bits e offsets de arquivo do host. Nenhum código x86 é executado.

## Fases futuras (planejamento, não implementadas)

2. IR e emissão C++20: X86Context, registradores locais, aritmética/flags, memória little-endian, calls diretas e dispatch. Assinatura `extern "C" void __imp__sub_XXXXXXXX(X86Context&, uint8_t*)`. Para hooks, alias fraco em ELF (Android/Linux) e mecanismo equivalente a definir/testar em COFF/MSVC; não pressupor que atributo GNU funcione no Windows. Traps explícitos. Teste com PE32 compilado pelo usuário em MSVC x86; executar binário recompilado x64 no host.
3. Harness diferencial com Unicorn: mesmo estado inicial, páginas e stack, comparação de registradores, flags definidas e memória modificada; testes de casos-limite e seeds reproduzíveis. Gate obrigatório antes da fase 4.
4. x87 double/softfloat 80-bit seletivo, SSE/SSE2 com intrinsics portáveis e NEON no destino, jump tables e overrides TOML, SEH e cookie /GS. Repetir testes diferenciais.
5. Runtime: espaço virtual guest 4 GiB, mapear imagem em base_host + VA_guest, heaps, pilhas, VirtualAlloc/VirtualProtect, pthreads ou equivalente host, TLS, fibers, sincronização e HLE Win32 por nome, IAT, dispatch, fallback Unicorn com limite de passos e log. Primeiro console, depois programa D3D9 no PC. APIs ausentes geram trap/log, jamais sucesso silencioso.
6. Android NDK r28/Clang 19, ARM64 baseline e variante armv8.2-a+rcpc com LSE; validar recursos de CPU também com HWCAP antes de carregar biblioteca otimizada. SDL3, DXVK/Vulkan, áudio AAudio/OpenSL, texturas BCn→ETC2 conforme suporte, Turnip/libadrenotools, ADPF, overlay, Kotlin e importação de jogo do usuário. Cache de pipeline Vulkan precisa ser compatível com o dispositivo/driver, não universal. Cache de shaders por hash não garante compatibilidade; shader substituto deve ser opt-in, visível e registrado. CARS_* para ajustes. Não distribuir arquivos de jogos.
7. Vivacidade de flags, inlining, LTO/PGO e perfis de desempenho, com regressão diferencial.

Cada fase requer aprovação explícita para iniciar a próxima. Runtime e Android estão reservados, sem código fictício.

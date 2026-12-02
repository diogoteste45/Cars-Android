# Referências de recompilação x86 para Android

- [RunnerRecompiled — desenho do lifter](https://github.com/singlemate/RunnerRecompiled/blob/main/pc/LIFTER-DESIGN.md): espaço convidado de 32 bits, pilha para CALL/RET e testes comparativos. O projeto relata execução em aparelhos específicos; isso não demonstra compatibilidade do CarsRecomp. Projeto licenciado sob MIT. Não copiamos código.
- [Ultimate Spider-Man para Android](https://github.com/deivid22srk/Ultimate_Spider_Man_Android): descreve geração antes da compilação, serviços Win32/D3D9 e atenção à ordenação de memória entre x86 e ARM. O próprio README informa que o port ainda não foi verificado em execução. Não copiamos código.

Em CarsRecomp, PUSH/POP e RET imediato são gerados em C++ com pilha convidada. A sincronização entre threads e a ordenação ARM ainda não estão implementadas e deverão ser tratadas no runtime. Essas referências não substituem testes diferenciais nem estabelecem compatibilidade com jogos diferentes.

## Plano Android (proposto pelo dono, ainda não validado)

- Priorizar DXVK Native 1.10.3 para Vulkan 1.1, após confirmar a disponibilidade e ABI da base nativa; manter 3.1.1 experimental. Testar sistema e Turnip. WSI: extent real da janela, uma superfície viva por ANativeWindow, tratar perda de superfície e registrar currentTransform/preTransform.
- Validar opções MSAA/UBWC e defrag contra a versão real do DXVK (não assumir suporte a chaves de versões novas). Diagnóstico com logs; jogo sem escrita síncrona. Nunca remover features obrigatórias sem fallback explícito.
- Lock D3D9 permanece por segurança até comprovar uso de uma única thread; opção de desligar só com testes de corrida e sincronização. Afinidade opcional baseada em topologia disponível e testes térmicos, sem fixar todas as threads nos mesmos núcleos.
- Cache de pipeline em pausa/fechamento; descritores compartilhados com leitura posicional (pread), sem compartilhar posição de arquivo entre threads. Driver alternativo selecionado pelo usuário, sistema por padrão. Nenhum código proprietário copiado.
- Primeiro frame Linux antes de ativar estas mudanças no APK do jogo.

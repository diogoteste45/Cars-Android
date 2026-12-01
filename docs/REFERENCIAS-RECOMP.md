# Referências de recompilação x86 para Android

- [RunnerRecompiled — desenho do lifter](https://github.com/singlemate/RunnerRecompiled/blob/main/pc/LIFTER-DESIGN.md): espaço convidado de 32 bits, pilha para CALL/RET e testes comparativos. O projeto relata execução em aparelhos específicos; isso não demonstra compatibilidade do CarsRecomp. Projeto licenciado sob MIT. Não copiamos código.
- [Ultimate Spider-Man para Android](https://github.com/deivid22srk/Ultimate_Spider_Man_Android): descreve geração antes da compilação, serviços Win32/D3D9 e atenção à ordenação de memória entre x86 e ARM. O próprio README informa que o port ainda não foi verificado em execução. Não copiamos código.

Em CarsRecomp, PUSH/POP e RET imediato são gerados em C++ com pilha convidada. A sincronização entre threads e a ordenação ARM ainda não estão implementadas e deverão ser tratadas no runtime. Essas referências não substituem testes diferenciais nem estabelecem compatibilidade com jogos diferentes.
